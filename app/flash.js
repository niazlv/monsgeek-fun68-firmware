/* keytrace module "flash": firmware update over WebHID through the vendor IAP bootloader.
 *
 * Does exactly what tools/fun68_flash.py does (MonsGeek driver CommonKBRY5088.upgrade / boot_usb / upgrade_dev).
 * Every packet is one 64-byte FEATURE report with no report ID: sendFeatureReport(0, <64 bytes>) puts the same
 * bytes on the wire as hidapi's send_feature_report([0] + 64 bytes) in the Python tool.
 *   app 3151:5030, vendor collection 0xFFFF/2 (interface 2):
 *     GET_INFOR 8F 00 00 00 00 00 00 70                 -> 8F <dev_id u32 LE> .. .. <ver lo> <ver hi>
 *     ENTER     7F 55 AA 55 AA 00 00 82 (Bit7 checksum) -> erases the app, re-enumerates as 3151:502A
 *   bootloader 3151:502A, page 0xFF01 "USB KEYBOARD BOOT":
 *     START     BA C0 <chunks u16 LE> <len u24 LE>                 -> AB C0 ...
 *     DATA      image[0x5000:] in 64-byte chunks, the last one zero-padded
 *     COMPLETE  BA C2 <chunks u16 LE> <sum u32 LE> <len u32 LE>    -> reply byte 4 == 0x55
 * The vendor bootloader (0x08000000-0x08004FFF) is never written: only image[0x5000:] is sent.
 *
 * The core (image loading and validation, packets, the whole sequence over a navigator.hid-like object, and a
 * model of the keyboard for the demo) is plain functions; it also loads in Node (module.exports at the bottom). */
(function () {
  "use strict";

  /* ======================= core: no DOM, no device ======================= */
  const VID = 0x3151, PID_APP = 0x5030, PID_BOOT = 0x502A;
  const EXPECT_DEV_ID = 2811;
  const APP_OFFSET = 0x5000;          /* image offset of 0x08005000; below it is the vendor bootloader */
  const MAX_PAYLOAD = 0x23000;        /* the 70 pages the bootloader erases: 0x08005000-0x08027FFF */
  const REPORT_LEN = 64;              /* one feature report, no report ID (firmware/src/usb_desc.c) */
  const MAX_FILE = 16 << 20;          /* far above any real image; keeps a wrong file from eating the tab */
  const ascii = (s) => Uint8Array.from(s, (c) => c.charCodeAt(0));
  const CHIP_ID = ascii("AT32F405 8KMKB");
  const OUR_MARK = ascii("fun68-firmware");   /* USB manufacturer string of our builds */
  const VENDOR_PAGE = 0xFFFF, VENDOR_USAGE = 0x02;
  const APP_FILTER = { vendorId: VID, productId: PID_APP, usagePage: VENDOR_PAGE };
  const BOOT_FILTER = { vendorId: VID, productId: PID_BOOT };
  /* delays and timeouts of tools/fun68_flash.py, ms */
  const DELAY = {
    pollBoot: 20, bootTimeout: 50000, bootSettle: 1000,
    startPre: 10, startPost: 10, startRetry: 1000, startAttempts: 10,
    chunk: 10, completePre: 10, completePost: 100,
    pollApp: 500, appTimeout: 30000, appSettle: 1500,
  };

  class FlashError extends Error {
    constructor(code, title, detail) {
      super(detail || title);
      this.name = "FlashError";
      this.code = code;          /* cancel model noboot open start io format */
      this.title = title;        /* for people, Russian */
      this.detail = detail || "";
      this.erased = false;       /* true once the enter command went out: the app is gone, the board is in IAP */
      this.step = null;
    }
  }

  function u8(x) {
    if (x instanceof Uint8Array) return x;
    if (x instanceof ArrayBuffer) return new Uint8Array(x);
    if (ArrayBuffer.isView(x)) return new Uint8Array(x.buffer, x.byteOffset, x.byteLength);
    return Uint8Array.from(x);
  }
  function eqAt(buf, off, pat) {
    if (off < 0 || off + pat.length > buf.length) return false;
    for (let i = 0; i < pat.length; i++) if (buf[off + i] !== pat[i]) return false;
    return true;
  }
  function indexOf(buf, pat) {
    for (let i = 0; i + pat.length <= buf.length; i++) if (buf[i] === pat[0] && eqAt(buf, i, pat)) return i;
    return -1;
  }
  const hex = (b) => Array.from(b, (x) => x.toString(16).padStart(2, "0")).join(" ");      /* bytes.hex(" ") */
  const hexU = (n, w) => n.toString(16).toUpperCase().padStart(w, "0");                    /* %0wX */
  const msg = (e) => (e && (e.message || e.name)) || String(e);

  /* repr() of bytes / str, so the check lines read exactly like the Python tool's */
  function pyBytes(b) {
    let s1 = false, s2 = false;
    for (const c of b) { if (c === 0x27) s1 = true; if (c === 0x22) s2 = true; }
    const q = s1 && !s2 ? '"' : "'";
    let s = "b" + q;
    for (const c of b) {
      if (c === 0x5C) s += "\\\\";
      else if (c === q.charCodeAt(0)) s += "\\" + q;
      else if (c === 9) s += "\\t";
      else if (c === 10) s += "\\n";
      else if (c === 13) s += "\\r";
      else if (c < 0x20 || c >= 0x7F) s += "\\x" + c.toString(16).padStart(2, "0");
      else s += String.fromCharCode(c);
    }
    return s + q;
  }
  function pyStr(str) {
    const q = str.includes("'") && !str.includes('"') ? '"' : "'";
    return q + str.replace(/\\/g, "\\\\").replace(new RegExp(q, "g"), "\\" + q)
      .replace(/\n/g, "\\n").replace(/\r/g, "\\r").replace(/\t/g, "\\t") + q;
  }

  let CRC_TABLE = null;
  function crc32(b) {
    if (!CRC_TABLE) {
      CRC_TABLE = new Uint32Array(256);
      for (let n = 0; n < 256; n++) {
        let c = n;
        for (let k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >>> 1) : c >>> 1;
        CRC_TABLE[n] = c >>> 0;
      }
    }
    let c = 0xFFFFFFFF;
    for (let i = 0; i < b.length; i++) c = CRC_TABLE[(c ^ b[i]) & 0xFF] ^ (c >>> 8);
    return (c ^ 0xFFFFFFFF) >>> 0;
  }

  /* ---- ZIP (what zipfile.ZipFile + .read() do for the vendor download): central directory, stored/deflate, CRC ---- */
  function zipEntries(raw) {
    const dv = new DataView(raw.buffer, raw.byteOffset, raw.byteLength);
    let eocd = -1;
    for (let i = raw.length - 22; i >= Math.max(0, raw.length - 22 - 0xFFFF); i--)
      if (dv.getUint32(i, true) === 0x06054B50) { eocd = i; break; }
    if (eocd < 0) throw new FlashError("format", "ZIP повреждён: нет оглавления", "File is not a zip file");
    const count = dv.getUint16(eocd + 10, true), cd = dv.getUint32(eocd + 16, true);
    const out = [];
    for (let k = 0, p = cd; k < count; k++) {
      if (p + 46 > raw.length || dv.getUint32(p, true) !== 0x02014B50)
        throw new FlashError("format", "ZIP повреждён: оглавление обрывается", "Bad magic number for central directory");
      const nlen = dv.getUint16(p + 28, true), xlen = dv.getUint16(p + 30, true), clen = dv.getUint16(p + 32, true);
      out.push({
        name: new TextDecoder().decode(raw.subarray(p + 46, p + 46 + nlen)),
        flags: dv.getUint16(p + 8, true), method: dv.getUint16(p + 10, true), crc: dv.getUint32(p + 16, true),
        csize: dv.getUint32(p + 20, true), usize: dv.getUint32(p + 24, true), local: dv.getUint32(p + 42, true),
      });
      p += 46 + nlen + xlen + clen;
    }
    return out;
  }
  async function zipRead(raw, name, inflateRaw) {
    const e = zipEntries(raw).filter((x) => x.name === name).pop();   /* zipfile keeps the last entry of a name */
    if (!e) throw new FlashError("format", `В архиве нет ${name}`, `There is no item named '${name}' in the archive`);
    if (e.flags & 1) throw new FlashError("format", "Архив зашифрован", "encrypted zip entry");
    const dv = new DataView(raw.buffer, raw.byteOffset, raw.byteLength);
    if (e.local + 30 > raw.length || dv.getUint32(e.local, true) !== 0x04034B50)
      throw new FlashError("format", "ZIP повреждён", "Bad magic number for file header");
    const at = e.local + 30 + dv.getUint16(e.local + 26, true) + dv.getUint16(e.local + 28, true);
    const data = raw.subarray(at, at + e.csize);
    let out;
    if (e.method === 0) out = data.slice();
    else if (e.method === 8) out = u8(await inflateRaw(data));
    else throw new FlashError("format", "Неизвестное сжатие в ZIP", `compression method ${e.method}`);
    if (out.length !== e.usize || crc32(out) !== e.crc)
      throw new FlashError("format", "ZIP повреждён: не сходится CRC-32", `Bad CRC-32 for file '${name}'`);
    return out;
  }
  async function zipImage(raw, inflateRaw, log) {
    const members = zipEntries(raw).map((e) => `(${pyStr(e.name)}, ${e.usize})`).join(", ");
    log(`zip members: [${members}]`);
    return zipRead(raw, "firmwareFile.bin", inflateRaw);
  }

  /* load_image(): vendor ZIP, full image from 0x08000000, our app-only build from 0x08005000, or raw DEFLATE.
   * inflateRaw(bytes) -> Uint8Array (DecompressionStream("deflate-raw") in the browser, zlib.inflateRawSync in Node) */
  async function loadImage(raw, inflateRaw, log) {
    log = log || (() => {});
    raw = u8(raw);
    if (raw[0] === 0x50 && raw[1] === 0x4B) return { img: await zipImage(raw, inflateRaw, log), kind: "zip" };
    if (eqAt(raw, APP_OFFSET, CHIP_ID)) return { img: raw, kind: "full" };
    if (eqAt(raw, 0, CHIP_ID)) {     /* our own build: image starts at 0x08005000 */
      log("app-only image (starts at 0x08005000), padding the bootloader area with 0xFF");
      const img = new Uint8Array(APP_OFFSET + raw.length);
      img.fill(0xFF, 0, APP_OFFSET);
      img.set(raw, APP_OFFSET);
      return { img, kind: "app" };
    }
    let inner;
    try {
      inner = u8(await inflateRaw(raw));
    } catch (e) {
      throw new FlashError("format", "Это не прошивка: не ZIP, не сжатый DEFLATE и нет заголовка AT32F405 8KMKB",
        `not a zip, not raw deflate, not a bin: ${msg(e)}`);
    }
    if (inner[0] === 0x50 && inner[1] === 0x4B) return { img: await zipImage(inner, inflateRaw, log), kind: "deflate-zip" };
    return { img: inner, kind: "deflate" };
  }

  /* validate(): the same checks and the same printed lines as tools/fun68_flash.py */
  function validate(img) {
    img = u8(img);
    const lines = [];
    const r = { ok: true, lines, size: img.length, sp: null, reset: null };
    lines.push(`image size: ${img.length} bytes (0x${img.length.toString(16).toUpperCase()})`);
    const cid = img.subarray(APP_OFFSET, APP_OFFSET + CHIP_ID.length);
    r.cidOk = cid.length === CHIP_ID.length && eqAt(cid, 0, CHIP_ID);
    lines.push(`chip-id @0x5000: ${pyBytes(cid)} ${r.cidOk ? "OK" : "MISMATCH"}`);
    r.ok = r.ok && r.cidOk;
    r.spOk = r.rsOk = false;
    if (img.length >= 0x5208) {
      const dv = new DataView(img.buffer, img.byteOffset, img.byteLength);
      r.sp = dv.getUint32(0x5200, true);
      r.reset = dv.getUint32(0x5204, true);
      const at = r.reset - (r.reset & 1);                    /* reset & ~1 */
      r.spOk = r.sp >= 0x20000000 && r.sp <= 0x20020000;
      r.rsOk = at >= 0x08005200 && at < 0x08028000 && (r.reset & 1) === 1;
      lines.push(`vector @0x5200: SP=0x${hexU(r.sp, 8)} ${r.spOk ? "OK" : "BAD"}  Reset=0x${hexU(r.reset, 8)} ${r.rsOk ? "OK" : "BAD"}`);
    } else {
      lines.push("vector @0x5200: image too short for the vector table (the Python tool stops here)");
    }
    r.ok = r.ok && r.spOk && r.rsOk;
    const head = img.subarray(0, APP_OFFSET), seen = new Uint8Array(256);
    let uniq = 0;
    for (const b of head) if (!seen[b]) { seen[b] = 1; uniq++; }
    r.headUniq = uniq;
    r.headByte = head.length ? head[0] : null;
    lines.push(`first 0x5000 bytes: ${uniq === 1 ? `all 0x${hexU(head[0], 2)}` : `${uniq} distinct byte values (real code?)`}`);
    const payload = img.subarray(APP_OFFSET);
    r.payload = payload;
    r.sizeOk = payload.length <= MAX_PAYLOAD;
    lines.push(`fits the 70 erased pages (<= 0x23000): ${r.sizeOk ? "OK" : "TOO BIG"}`);
    r.ok = r.ok && r.sizeOk;
    const st = payloadStats(payload);
    r.chunks = st.n;
    r.sum = st.sum;
    lines.push(`payload: ${payload.length} bytes, ${st.n} chunks, sum=0x${hexU(st.sum, 8)}`);
    r.devIdCount = countDevId(payload);
    lines.push(`dev_id 2811 (FB 0A) occurrences in payload: ${r.devIdCount}`);
    r.ours = indexOf(payload, OUR_MARK) >= 0;
    return r;
  }
  function countDevId(p) {             /* bytes.count(b"\xfb\x0a"): non-overlapping */
    let n = 0;
    for (let i = 0; i + 1 < p.length; i++) if (p[i] === 0xFB && p[i + 1] === 0x0A) { n++; i++; }
    return n;
  }
  /* what the file is, for people */
  function classify(loaded, check) {
    if (check.ours) return { key: "ours", label: "наша" };
    if (loaded.kind === "app") return { key: "test", label: "тестовая" };
    if (check.devIdCount > 0) return { key: "stock", label: "заводская" };
    return { key: "full", label: "полный образ" };
  }

  /* ---- packets ---- */
  function bit7(data) {               /* byte 7 = 255 - sum(bytes 0..6) */
    const b = Array.from(data);
    while (b.length < 8) b.push(0);
    let s = 0;
    for (let i = 0; i < 7; i++) s += b[i];
    b[7] = 255 - (s & 255);
    return Uint8Array.from(b);
  }
  function pad64(data) {              /* send(): list(data) + [0] * (64 - len(data)), first 64 */
    const out = new Uint8Array(REPORT_LEN);
    const d = u8(data);
    out.set(d.subarray(0, REPORT_LEN));
    return out;
  }
  const infoPacket = () => bit7([0x8F]);
  const enterPacket = () => bit7([0x7F, 0x55, 0xAA, 0x55, 0xAA]);
  function payloadStats(payload) {
    const p = u8(payload);
    let sum = 0;
    for (let i = 0; i < p.length; i++) sum += p[i];
    return { n: Math.ceil(p.length / REPORT_LEN), L: p.length, sum };
  }
  function startPacket(n, L) {
    if (n > 0xFFFF || L > 0xFFFFFF) throw new RangeError("image too large for START");
    return Uint8Array.from([0xBA, 0xC0, n & 255, n >> 8, L & 255, (L >> 8) & 255, (L >> 16) & 255]);
  }
  function completePacket(n, sum, L) {
    if (n > 0xFFFF || L > 0xFFFFFFFF) throw new RangeError("image too large for COMPLETE");
    const s = sum % 0x100000000;      /* s & 0xFFFFFFFF */
    return Uint8Array.from([0xBA, 0xC2, n & 255, n >> 8,
      s & 255, (s >>> 8) & 255, (s >>> 16) & 255, (s >>> 24) & 255,
      L & 255, (L >>> 8) & 255, (L >>> 16) & 255, (L >>> 24) & 255]);
  }
  function packets(payload) {
    const { n, L, sum } = payloadStats(payload);
    return { n, L, sum, enter: enterPacket(), start: startPacket(n, L), complete: completePacket(n, sum, L) };
  }
  const packetLines = (p) => [`ENTER   : ${hex(p.enter)}`, `START   : ${hex(p.start)}`,
    `DATA    : ${p.n} x 64 bytes`, `COMPLETE: ${hex(p.complete)}`];
  const chunk = (payload, i) => pad64(u8(payload).subarray(i * REPORT_LEN, (i + 1) * REPORT_LEN));
  function* chunks(payload) {
    const n = Math.ceil(u8(payload).length / REPORT_LEN);
    for (let i = 0; i < n; i++) yield chunk(payload, i);
  }
  /* recv(): a 65-byte answer that starts with report ID 0 loses that byte (Chrome on macOS returns 64) */
  function replyBytes(v) {
    let r = Uint8Array.from(u8(v));
    if (r.length === 65 && r[0] === 0) r = r.subarray(1);
    return r;
  }
  function parseInfo(r) {             /* app_info(): (dev_id, version) */
    if (!r || r.length < 9 || r[0] !== 0x8F) return null;
    return { devId: (r[1] | r[2] << 8 | r[3] << 16 | r[4] << 24) >>> 0, version: r[8] << 8 | r[7] };
  }
  const ackOk = (r) => !!r && r.length > 4 && r[4] === 0x55;

  /* ---- devices ---- */
  const hasColl = (d, page, usage) => (d.collections || []).some((c) => c.usagePage === page && c.usage === usage);
  const isApp = (d) => d.vendorId === VID && d.productId === PID_APP && hasColl(d, VENDOR_PAGE, VENDOR_USAGE);
  const isBoot = (d) => d.vendorId === VID && d.productId === PID_BOOT;
  const pickApp = (list) => (list || []).find(isApp) || null;
  function pickBoot(list) {           /* next((x for x in devs if x["usage_page"] >= 0xFF00), devs[0]) */
    const b = (list || []).filter(isBoot);
    return b.find((d) => (d.collections || []).some((c) => c.usagePage >= 0xFF00)) || b[0] || null;
  }
  async function openDev(d) {         /* -> whether we opened it (and so must close it) */
    if (d.opened) return false;
    await d.open();
    return true;
  }
  async function closeDev(d, opened) {
    if (!opened) return;
    try { await d.close(); } catch (e) { /* already gone: the board resets */ }
  }
  function featureInfo(c) {
    const f = c.featureReports || [];
    if (!f.length) return " (no feature report)";
    return f.map((r) => ` feature id ${r.reportId} x ${(r.items || []).reduce((s, it) => s + it.reportSize * it.reportCount, 0) / 8} B`).join("");
  }
  const verText = (v) => (v >= 0x100 ? `${v} (0x${hexU(v, 4)})` : String(v));

  /* The whole flash() of tools/fun68_flash.py with --go, over a navigator.hid-like object.
   * env: { hid, sleep(ms), now(), request (may call requestDevice: a click is in progress),
   *        log(line), step(id, state, note), progress(done, total), critical(on),
   *        offerBootPick() -> { picked, busy, done() }   (the user picks 3151:502A in the browser's chooser) } */
  async function flashFlow(payload, env) {
    const { hid, sleep, now } = env;
    const log = env.log || (() => {}), step = env.step || (() => {}), progress = env.progress || (() => {});
    const critical = env.critical || (() => {});
    const send = (d, data) => d.sendFeatureReport(0, pad64(data));
    const recv = async (d) => replyBytes(await d.receiveFeatureReport(0));
    const res = { ok: false, back: false, info: null, before: null, inBoot: false,
      bootGoneAt: null, bootReturned: false, tEnter: null, tWrite: null, tDone: null, chunks: 0 };
    const p = packets(payload);
    res.chunks = p.n;
    let cur = "app", erased = false, boot = null, bootOpened = false, onGone = null;
    for (const l of packetLines(p)) log(l);
    try {
      step("app", "active");
      const list = await hid.getDevices();
      boot = pickBoot(list);                        /* in_boot = bool(hid.enumerate(VID, PID_BOOT)) */
      let app = boot ? null : pickApp(list);
      if (!boot && !app && env.request) {
        const picked = await hid.requestDevice({ filters: [APP_FILTER, BOOT_FILTER] });
        boot = pickBoot(picked);
        if (!boot) app = pickApp(picked);
      }
      if (!boot && !app) throw new FlashError("cancel", "Клавиатура не выбрана", "no 3151:5030 vendor interface or 3151:502A");
      res.inBoot = !!boot;
      if (!res.inBoot) {
        let info;
        try {
          info = await appInfo(app, send, recv);
        } catch (e) {
          throw new FlashError("io", "Клавиатура не ответила", msg(e));
        }
        log(`app mode, dev_id/version: ${info ? `(${info.devId}, ${info.version})` : "None"}`);
        if (!info || info.devId !== EXPECT_DEV_ID)
          throw new FlashError("model", info ? `Это не FUN68: модель ${info.devId}, а не ${EXPECT_DEV_ID}` : "Клавиатура не ответила на запрос модели",
            `refusing: device is not dev_id ${EXPECT_DEV_ID}`);
        res.before = info;
        step("app", "done", `модель ${info.devId} · версия ${verText(info.version)}`);
      } else {
        log("already in bootloader (3151:502A)");
        erased = true;
        step("app", "skip", "уже в загрузчике");
      }

      cur = "boot";
      step("boot", "active");
      critical(true);
      if (!res.inBoot) {
        erased = true;                              /* from here on the app may already be erased */
        const opened = await openDev(app);
        try { await send(app, p.enter); } catch (e) { log(`enter send error (board may already be resetting): ${msg(e)}`); }
        await closeDev(app, opened);
        log("waiting for bootloader 3151:502A ...");
        const t0 = res.tEnter = now();
        const got = await waitBoot(env, t0);
        if (!got.dev) throw new FlashError("noboot", "Загрузчик не появился за 50 с", "bootloader did not appear in 50 s");
        boot = got.dev;
        log(`bootloader ${got.manual ? "selected" : "appeared"} ${((now() - t0) / 1000).toFixed(2)} s after the enter command`);
        await sleep(DELAY.bootSettle);
      }
      log("bootloader interfaces:");
      for (const c of boot.collections || [])
        log(`   3151:502a page=0x${hexU(c.usagePage, 4)} usage=0x${hexU(c.usage, 2)} ${pyStr(boot.productName || "")}${featureInfo(c)}`);
      step("boot", "done", "3151:502A · USB KEYBOARD BOOT");

      cur = "write";
      step("write", "active", `${p.n} блоков по 64 байта`);
      try {
        bootOpened = await openDev(boot);
      } catch (e) {
        throw new FlashError("open", "Не удалось открыть загрузчик", msg(e));
      }
      onGone = (e) => { if (e.device === boot && res.bootGoneAt === null) res.bootGoneAt = now(); };
      hid.addEventListener("disconnect", onGone);
      let r = null;
      for (let attempt = 0; attempt < DELAY.startAttempts; attempt++) {
        await sleep(DELAY.startPre);
        try { await send(boot, p.start); } catch (e) { throw new FlashError("io", "Загрузчик не принял START", msg(e)); }
        await sleep(DELAY.startPost);
        try { r = await recv(boot); } catch (e) { r = null; }
        if (r && r.length) break;
        await sleep(DELAY.startRetry);
      }
      log(`START reply: ${r && r.length ? hex(r.subarray(0, 12)) : "None"}`);
      if (!r || !r.length)
        throw new FlashError("start", "Загрузчик не ответил на START", "no reply to START; board stays in bootloader, safe to retry");
      res.tWrite = now();
      progress(0, p.n);
      for (let i = 0; i < p.n; i++) {
        await sleep(DELAY.chunk);
        try { await send(boot, chunk(payload, i)); } catch (e) { throw new FlashError("io", `Связь прервалась на блоке ${i + 1} из ${p.n}`, msg(e)); }
        if (i % 200 === 0 || i === p.n - 1) log(`  chunk ${i + 1}/${p.n}`);
        progress(i + 1, p.n);
      }
      step("write", "done", `${p.n} блоков записано`);

      cur = "verify";
      step("verify", "active");
      await sleep(DELAY.completePre);
      try { await send(boot, p.complete); } catch (e) { throw new FlashError("io", "Загрузчик не принял COMPLETE", msg(e)); }
      await sleep(DELAY.completePost);
      try {
        r = await recv(boot);
      } catch (e) {
        r = null;
        log(`COMPLETE read error (board may be rebooting): ${msg(e)}`);
      }
      log(`COMPLETE reply: ${r && r.length ? hex(r.subarray(0, 12)) : "None"}`);
      await closeDev(boot, bootOpened);
      bootOpened = false;
      res.ok = ackOk(r);
      res.tDone = now();
      log(`bootloader ACK: ${res.ok ? "OK" : "not confirmed"}`);
      critical(false);
      step("verify", res.ok ? "done" : "fail", res.ok ? "загрузчик ответил 55" : "нет подтверждения");

      cur = "restart";
      step("restart", "active");
      log("waiting for app 3151:5030 ...");
      const t1 = now();
      let back = null;
      while (now() - t1 < DELAY.appTimeout) {       /* wait_for(PID_APP, 30) */
        const l2 = await hid.getDevices();
        back = pickApp(l2);
        if (back) break;
        if (res.bootGoneAt !== null && pickBoot(l2)) { res.bootReturned = true; break; }
        await sleep(DELAY.pollApp);
      }
      if (back) {
        await sleep(DELAY.appSettle);
        let info = null;
        try { info = await appInfo(back, send, recv); } catch (e) { log(`app_info error: ${msg(e)}`); }
        log(`app back, dev_id/version: ${info ? `(${info.devId}, ${info.version})` : "None"}`);
        res.back = true;
        res.info = info;
        step("restart", "done", info ? `модель ${info.devId} · версия ${verText(info.version)}` : "клавиатура вернулась");
      } else if (res.bootReturned) {
        log("bootloader came back: the new firmware handed control back (safety net)");
        step("restart", "fail", "вернулась в загрузчик");
      } else {
        log("app did not come back in 30 s; still in bootloader -> retry flash");
        step("restart", res.bootGoneAt !== null ? "skip" : "fail", res.bootGoneAt !== null ? "не видна странице" : "осталась в загрузчике");
      }
      return res;
    } catch (e) {
      const err = e instanceof FlashError ? e : new FlashError("io", "Связь с клавиатурой прервалась", msg(e));
      err.erased = erased;
      err.step = cur;
      step(cur, "fail");
      if (bootOpened) await closeDev(boot, true);
      throw err;
    } finally {
      critical(false);
      if (onGone) hid.removeEventListener("disconnect", onGone);
    }
  }
  async function appInfo(dev, send, recv) {       /* open, GET_INFOR, read, close */
    const opened = await openDev(dev);
    try {
      await send(dev, infoPacket());
      return parseInfo(await recv(dev));
    } finally {
      await closeDev(dev, opened);
    }
  }
  async function waitBoot(env, t0) {              /* poll every 20 ms for 50 s, or take what the user picked */
    const offer = env.offerBootPick ? env.offerBootPick() : null;
    try {
      for (;;) {
        if (offer && offer.picked) return { dev: offer.picked, manual: true };
        const d = pickBoot(await env.hid.getDevices());
        if (d) return { dev: d, manual: false };
        if (env.now() - t0 >= DELAY.bootTimeout && !(offer && offer.busy)) return { dev: null };
        await env.sleep(DELAY.pollBoot);
      }
    } finally {
      if (offer && offer.done) offer.done();
    }
  }

  /* ---- a model of the keyboard behind a navigator.hid-like object: the demo, and tests without a device ----
   * o: { clock: {now(), after(ms, fn)}, trace: [] (records open/close/send/recv), permitted: kinds the page may see,
   *      ephemeral: kinds whose permission ends on unplug, chooserWaits: requestDevice waits for a device,
   *      start: "app" | "boot" }. Timings are the measured ones (CHANGELOG, backups/*flash*.log). */
  function makeFakeHid(o) {
    o = o || {};
    const clock = o.clock, trace = o.trace || null;
    const permitted = new Set(o.permitted || ["app", "boot"]);
    const ephemeral = new Set(o.ephemeral || []);
    const live = new Set(), waiting = [];
    const listeners = { connect: new Set(), disconnect: new Set() };
    const model = { version: o.version || 1, image: null };
    const rec = (s) => { if (trace) trace.push(s); };
    const hex0 = (b) => Array.from(b, (x) => x.toString(16).padStart(2, "0")).join("");
    const fail = (name, text) => { const e = new Error(text); e.name = name; return e; };
    const coll = (usagePage, usage, feature) => ({ usagePage, usage, type: 1, children: [], inputReports: [], outputReports: [],
      featureReports: feature ? [{ reportId: 0, items: [{ reportSize: 8, reportCount: 64 }] }] : [] });

    class FakeDevice {
      constructor(kind) {
        this.kind = kind;
        this.vendorId = VID;
        this.productId = kind === "boot" ? PID_BOOT : PID_APP;
        this.productName = kind === "boot" ? "USB KEYBOARD BOOT" : "FUN68 custom firmware";
        this.collections = kind === "boot" ? [coll(0xFF01, 0x01, true)]
          : kind === "kbd" ? [coll(0x01, 0x06, false)] : [coll(VENDOR_PAGE, VENDOR_USAGE, true)];
        this.opened = false;
        this.resp = new Uint8Array(REPORT_LEN);
        this.rx = null;
      }
      async open() {
        if (!live.has(this)) throw fail("NotFoundError", "the device is gone");
        this.opened = true;
        rec(`open ${this.kind}`);
      }
      async close() {
        this.opened = false;
        rec(`close ${this.kind}`);
      }
      async sendFeatureReport(id, data) {
        const b = u8(data);
        if (!live.has(this) || !this.opened) throw fail("InvalidStateError", "the device is not open");
        rec(`send ${this.kind} ${id} ${hex0(b)}`);
        if (id !== 0 || b.length !== REPORT_LEN) throw fail("NotAllowedError", "feature report 0 has 64 bytes");
        if (this.kind === "boot") bootReport(this, b);
        else if (this.kind === "app") appReport(this, b);
      }
      async receiveFeatureReport(id) {
        if (!live.has(this) || !this.opened) throw fail("InvalidStateError", "the device is not open");
        rec(`recv ${this.kind} ${id}`);
        return new DataView(this.resp.slice().buffer);
      }
    }
    function appReport(d, b) {                    /* firmware/src/vendor_cmd.c */
      d.resp = b.slice();
      let s = 0;
      for (let i = 0; i < 8; i++) s += b[i];
      if (b[0] === 0x8F) {
        d.resp.set([EXPECT_DEV_ID & 255, EXPECT_DEV_ID >> 8, 0, 0], 1);
        d.resp[7] = model.version & 255;
        d.resp[8] = model.version >> 8;
      }
      if (b[0] === 0x7F && (s & 255) === 0xFF && b[1] === 0x55 && b[2] === 0xAA && b[3] === 0x55 && b[4] === 0xAA) {
        clock.after(50, () => { for (const x of [...live]) if (x.productId === PID_APP) unplug(x); });
        clock.after(1280, () => plug(new FakeDevice("boot")));
      }
    }
    function bootReport(d, b) {                   /* inferred from the driver and the flash logs */
      const s = d.rx;
      if (s && s.got < s.n) { s.buf.set(b, s.got * REPORT_LEN); s.got++; return; }
      d.resp = new Uint8Array(REPORT_LEN);
      if (b[0] === 0xBA && b[1] === 0xC0) {
        const n = b[2] | b[3] << 8, L = b[4] | b[5] << 8 | b[6] << 16;
        d.rx = { n, L, got: 0, buf: new Uint8Array(n * REPORT_LEN) };
        d.resp.set([0xAB, 0xC0, b[2], b[3]]);
        return;
      }
      if (b[0] === 0xBA && b[1] === 0xC2 && s) {
        const n = b[2] | b[3] << 8, sum = (b[4] | b[5] << 8 | b[6] << 16 | b[7] << 24) >>> 0;
        const L = (b[8] | b[9] << 8 | b[10] << 16 | b[11] << 24) >>> 0;
        let real = 0;
        for (let i = 0; i < s.L; i++) real += s.buf[i];
        const ok = n === s.n && L === s.L && (real >>> 0) === sum;
        d.resp.set([0xAB, 0xC2, b[2], b[3], ok ? 0x55 : 0xAA, b[4], b[5], b[6], b[7]]);
        d.rx = null;
        if (!ok) return;
        const img = model.image = s.buf.slice(0, s.L);
        const usb = indexOf(img, OUR_MARK) >= 0, stock = countDevId(img) > 0;
        clock.after(160, () => unplug(d));
        if (usb || stock) {
          model.version = usb ? 1 : 0x0506;
          clock.after(1160, () => { plug(new FakeDevice("kbd")); plug(new FakeDevice("app")); });
        } else {
          clock.after(2760, () => plug(new FakeDevice("boot")));     /* test image without USB: back to IAP */
        }
      }
    }
    function matches(f, d) {
      return (f.vendorId === undefined || f.vendorId === d.vendorId) && (f.productId === undefined || f.productId === d.productId) &&
        (f.usagePage === undefined || d.collections.some((c) => c.usagePage === f.usagePage &&
          (f.usage === undefined || c.usage === f.usage)));
    }
    function emit(type, d) { if (permitted.has(d.kind)) for (const f of [...listeners[type]]) f({ type, device: d }); }
    function plug(d) {
      live.add(d);
      emit("connect", d);
      for (let i = waiting.length - 1; i >= 0; i--) {
        if (!waiting[i].filters.some((f) => matches(f, d))) continue;
        permitted.add(d.kind);
        waiting.splice(i, 1)[0].resolve([d]);
      }
    }
    function unplug(d) {
      live.delete(d);
      d.opened = false;
      emit("disconnect", d);
      if (ephemeral.has(d.kind)) permitted.delete(d.kind);
    }
    if (o.start === "boot") live.add(new FakeDevice("boot"));
    else { live.add(new FakeDevice("kbd")); live.add(new FakeDevice("app")); }
    const hid = {
      async getDevices() { return [...live].filter((d) => permitted.has(d.kind)); },
      async requestDevice(opts) {
        const filters = (opts && opts.filters) || [];
        const m = [...live].filter((d) => filters.some((f) => matches(f, d)));
        if (m.length || !o.chooserWaits) { for (const d of m) permitted.add(d.kind); return m; }
        return new Promise((resolve) => waiting.push({ filters, resolve }));
      },
      addEventListener(type, f) { if (listeners[type]) listeners[type].add(f); },
      removeEventListener(type, f) { if (listeners[type]) listeners[type].delete(f); },
    };
    return { hid, model, live };
  }

  const api = {
    VID, PID_APP, PID_BOOT, EXPECT_DEV_ID, APP_OFFSET, MAX_PAYLOAD, REPORT_LEN, CHIP_ID, APP_FILTER, BOOT_FILTER, DELAY,
    FlashError, loadImage, validate, classify, zipEntries, crc32, bit7, pad64, infoPacket, enterPacket, startPacket,
    completePacket, payloadStats, packets, packetLines, chunk, chunks, replyBytes, parseInfo, ackOk, hex,
    pickApp, pickBoot, flashFlow, makeFakeHid,
  };
  if (typeof module !== "undefined" && module.exports) module.exports = api;
  if (typeof window === "undefined" || typeof document === "undefined" || !window.keytrace) return;

  /* ======================= browser: the "Прошивка" tab ======================= */
  async function inflateRawBrowser(bytes) {
    const reader = new Blob([bytes]).stream().pipeThrough(new DecompressionStream("deflate-raw")).getReader();
    const parts = [];
    let n = 0;
    for (;;) {
      const { value, done } = await reader.read();
      if (done) break;
      n += value.length;
      if (n > MAX_FILE) { reader.cancel().catch(() => {}); throw new Error("inflated data is too large"); }
      parts.push(value);
    }
    const out = new Uint8Array(n);
    let at = 0;
    for (const part of parts) { out.set(part, at); at += part.length; }
    return out;
  }
  /* sleep(ms) that is never shorter than ms and keeps its pace in a background tab: a worker's timers are not
   * throttled there, main-thread ones are (down to one wake-up a minute). A main-thread timer races it, so a
   * worker that cannot start only costs speed, never a hang. */
  function makeSleep() {
    let worker = null, seq = 0;
    const waiting = new Map();
    try {
      const src = "onmessage=function(e){setTimeout(function(){postMessage(e.data[0])},e.data[1])}";
      worker = new Worker(URL.createObjectURL(new Blob([src], { type: "text/javascript" })));
      worker.onmessage = (e) => { const f = waiting.get(e.data); if (f) f(); };
      worker.onerror = () => { worker = null; };
    } catch (e) {
      worker = null;
    }
    const tick = (ms) => new Promise((resolve) => {
      const id = ++seq;
      const done = () => { if (waiting.delete(id)) resolve(); };
      waiting.set(id, done);
      setTimeout(done, ms);
      if (worker) worker.postMessage([id, ms]);
    });
    return async (ms) => {
      const t0 = performance.now();
      for (let left = ms; left > 0; left = ms - (performance.now() - t0)) await tick(left);
    };
  }
  const esc = (s) => String(s).replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));

  const CHIP_SVG = `<svg viewBox="0 0 24 24" width="22" height="22" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" aria-hidden="true"><rect x="6" y="6" width="12" height="12" rx="2"/><rect x="9.5" y="9.5" width="5" height="5" rx="1"/><path d="M9 3v3M12 3v3M15 3v3M9 18v3M12 18v3M15 18v3M3 9h3M3 12h3M3 15h3M18 9h3M18 12h3M18 15h3"/></svg>`;
  const STEPS = [
    ["app", "Клавиатура", "3151:5030 · модель 2811"],
    ["boot", "Загрузчик", "7F 55 AA 55 AA → 3151:502A"],
    ["write", "Запись", "блоки по 64 байта"],
    ["verify", "Проверка", "сумма и длина · ответ 55"],
    ["restart", "Перезапуск", "старт новой прошивки"],
  ];
  const TEMPLATE = `
  <div class="panel fl-panel">
    <div class="panel-head fl-head">
      <div>
        <h2>Файл прошивки</h2>
        <p class="hint">Готовый файл — <a href="https://github.com/niazlv/monsgeek-fun68-firmware/releases/latest" target="_blank" rel="noopener">fun68-firmware.bin из последнего релиза</a>, своя сборка — <code>firmware/build/08_wireless.bin</code>.
          Чтобы вернуть заводскую прошивку, подойдёт загрузка вендора <code>stock/2811_v506.download</code>
          (ZIP или сжатый DEFLATE) или полный образ <code>.bin</code>.</p>
      </div>
      <span class="fl-chip" data-fl="chip">WebHID</span>
    </div>
    <label class="fl-drop" data-fl="drop">
      <input type="file" data-fl="file" accept=".bin,.download,.zip,.inflated,application/octet-stream,application/zip">
      <span class="fl-drop-icon">${CHIP_SVG}</span>
      <span class="fl-drop-text"><b data-fl="fname">Выберите файл прошивки</b><span data-fl="fsub">или перетащите его сюда · .bin или загрузка вендора</span></span>
      <span class="btn fl-drop-btn">Выбрать файл</span>
    </label>
    <div class="cards fl-cards" data-fl="cards"></div>
    <p class="fl-note" data-fl="note" hidden></p>
    <details class="fl-details" data-fl="checkbox" hidden>
      <summary>Проверка образа — как <code>tools/fun68_flash.py check</code></summary>
      <pre data-fl="check"></pre>
    </details>
  </div>

  <div class="panel fl-panel">
    <div class="panel-head fl-head">
      <div>
        <h2>Запись в клавиатуру</h2>
        <p class="hint" data-fl="devline"></p>
      </div>
    </div>
    <div class="fl-warn">
      <p><b>Что произойдёт.</b> Клавиатура перезагрузится в загрузчик вендора, и он сразу сотрёт текущую прошивку
        (0x08005000–0x08027FFF): выйти из загрузчика, не прошив, нельзя. Затем запишется выбранный файл<span data-fl="eta"></span>.</p>
      <p>Сам загрузчик (0x08000000–0x08004FFF) не записывается никогда: передаётся только образ с 0x08005000,
        поэтому прошить заново можно всегда — отсюда или из терминала. Не отключайте кабель и не закрывайте вкладку до конца записи.</p>
    </div>
    <label class="fl-confirm"><input type="checkbox" data-fl="agree">
      <span>Понимаю: текущая прошивка клавиатуры будет стёрта и заменена выбранным файлом.</span></label>
    <div class="actions fl-actions">
      <button class="btn primary" data-fl="go" disabled>Перезагрузить в загрузчик и прошить</button>
      <button class="btn primary fl-pick" data-fl="pick" hidden>Выбрать загрузчик</button>
      <span class="fl-why" data-fl="why"></span>
    </div>
    <p class="fl-live" data-fl="live" hidden></p>
    <ol class="fl-steps" data-fl="steps">${STEPS.map(([id, b, s]) => `<li data-step="${id}"><i></i><div><b>${b}</b><span>${s}</span></div></li>`).join("")}</ol>
    <div class="fl-progress" data-fl="progress" hidden>
      <div class="fl-bar"><i data-fl="bar"></i></div>
      <div class="fl-meta"><span data-fl="pcount"></span><span data-fl="ppct"></span></div>
    </div>
    <div class="fl-result" data-fl="result" hidden></div>
    <details class="fl-details" data-fl="logbox" hidden>
      <summary>Журнал — те же строки, что печатает <code>tools/fun68_flash.py</code></summary>
      <pre data-fl="log"></pre>
    </details>
  </div>`;

  function initUI() {
    const kt = window.keytrace;
    const sec = kt.addTab("flash", "Прошивка");
    sec.classList.add("fl");
    sec.innerHTML = TEMPLATE;
    const $ = (k) => sec.querySelector(`[data-fl="${k}"]`);
    const fmt = (n, d = 0) => (kt.fmt ? kt.fmt(n, d) : n.toLocaleString("ru-RU", { minimumFractionDigits: d, maximumFractionDigits: d }));
    const demo = !!kt.demo;
    const realHid = navigator.hid || null;
    const sleep = makeSleep();
    const now = () => performance.now();
    let fake = null;
    const hidFor = () => {
      if (!demo) return realHid;
      if (!fake) fake = makeFakeHid({ clock: { now, after: (ms, f) => setTimeout(f, ms) }, permitted: ["app"], ephemeral: ["boot"], chooserWaits: true });
      return fake.hid;
    };
    const st = { tok: 0, file: null, loaded: null, check: null, kind: null, error: null, busy: false, critical: false, bootVisible: false, wrote: 0 };

    /* ---------- the file ---------- */
    function card(k, v, unit, s, cls = "", vcls = "") {
      return `<div class="card ${cls}"><div class="k">${k}</div><div class="v ${vcls}">${v}${unit ? `<small>${unit}</small>` : ""}</div><div class="s">${s}</div></div>`;
    }
    function renderFile() {
      const c = st.check, cards = $("cards"), note = $("note");
      if (!c) {
        cards.innerHTML = card("Сборка", "—", "", "файл не выбран") + card("Размер", "—", "", "до 140 КБ") +
          card("Блоков", "—", "", "по 64 байта") + card("Сумма", "—", "", "байтов образа") +
          card("Заголовок", "—", "", "AT32F405 8KMKB") + card("Старт", "—", "", "векторы @0x08005200");
      } else {
        const L = c.payload.length, kind = st.kind;
        const src = { zip: "ZIP вендора", "deflate-zip": "загрузка вендора", deflate: "сжатый DEFLATE", full: "с 0x08000000", app: "с 0x08005000" }[st.loaded.kind];
        const kindSub = kind.key === "ours" ? "fun68-firmware · " + src : kind.key === "test" ? "без USB · " + src : kind.key === "stock" ? "MonsGeek · " + src : src;
        const pct = Math.min(100, L * 100 / MAX_PAYLOAD);
        cards.innerHTML =
          card("Сборка", kind.label, "", kindSub, kind.key === "test" ? "warn" : "") +
          card("Размер", fmt(L / 1024, 1), " КБ", `${fmt(L)}\u00a0байт из ${fmt(MAX_PAYLOAD)}<span class="fl-meter"><i style="width:${pct.toFixed(1)}%"></i></span>`, c.sizeOk ? "" : "bad") +
          card("Блоков", fmt(c.chunks), "", `по 64 байта · ≈\u00a0${fmt(eta(c.chunks))}\u00a0с`) +
          card("Сумма", `0x${hexU(c.sum, 8)}`, "", "байтов образа, для COMPLETE", "", "mono") +
          card("Заголовок", c.cidOk ? "OK" : "нет", "", "AT32F405 8KMKB @0x08005000", c.cidOk ? "ok" : "bad") +
          card("Старт", c.spOk && c.rsOk ? "OK" : "ошибка", "", c.sp === null ? "образ короче таблицы векторов" :
            `SP 0x${hexU(c.sp, 8)} · Reset 0x${hexU(c.reset, 8)}`, c.spOk && c.rsOk ? "ok" : "bad");
      }
      let text = "", bad = false;
      if (st.error) { text = `${st.error.title || "Файл не прочитан"}.`; bad = true; }
      else if (c && !c.ok) {
        const why = [];
        if (!c.cidOk) why.push("нет заголовка AT32F405 8KMKB на 0x08005000 — это не прошивка FUN68");
        if (c.cidOk && !(c.spOk && c.rsOk)) why.push("таблица векторов на 0x08005200 не похожа на код");
        if (!c.sizeOk) why.push(`образ больше 0x23000 байт и не поместится в стираемую область`);
        text = `Файл не прошёл проверку: ${why.join("; ")}. Прошивать его нельзя.`;
        bad = true;
      } else if (c) {
        text = st.kind.key === "ours" ? "Наша сборка: в файле только приложение с 0x08005000; при проверке область загрузчика заполнена 0xFF и не передаётся."
          : st.kind.key === "test" ? "Тестовая сборка без USB (как m0 или 01_safety_net): после записи клавиатура сама вернётся в загрузчик — так и задумано. Для работы выберите 08_wireless.bin."
          : "Полный образ от 0x08000000: первые 0x5000 байт — загрузчик вендора — не передаются, пишется только часть с 0x08005000.";
      }
      note.hidden = !text;
      note.textContent = text;
      note.classList.toggle("bad", bad);
      note.classList.toggle("warn", !bad && !!c && st.kind.key === "test");
      $("checkbox").hidden = !st.file;
      $("eta").textContent = c && c.ok ? `, около ${fmt(eta(c.chunks))}\u00a0с` : "";
      sync();
    }
    const eta = (n) => Math.ceil(n * 0.012 + 3);       /* 10 ms pause + ~2 ms transfer per chunk, plus START/COMPLETE */
    async function loadFile(file) {
      if (st.busy || !file) return;
      const tok = ++st.tok;
      Object.assign(st, { file, loaded: null, check: null, kind: null, error: null });
      $("fname").textContent = file.name;
      $("fsub").textContent = `${fmt(file.size)} байт · проверяю…`;
      const lines = [];
      try {
        if (file.size > MAX_FILE) throw new FlashError("format", "Файл слишком большой для прошивки", `${file.size} bytes`);
        const raw = new Uint8Array(await file.arrayBuffer());
        const loaded = await loadImage(raw, inflateRawBrowser, (l) => lines.push(l));
        const check = validate(loaded.img);
        lines.push(...check.lines);
        if (tok !== st.tok) return;
        Object.assign(st, { loaded, check, kind: classify(loaded, check) });
        const how = { zip: "ZIP → firmwareFile.bin", "deflate-zip": "DEFLATE → ZIP → firmwareFile.bin", deflate: "сжатый DEFLATE → полный образ",
          full: "полный образ от 0x08000000", app: "образ приложения с 0x08005000" }[loaded.kind];
        $("fsub").textContent = `${fmt(file.size)} байт · ${how}`;
      } catch (e) {
        if (tok !== st.tok) return;
        st.error = e instanceof FlashError ? e : new FlashError("format", "Файл не прочитан", msg(e));
        lines.push(`error: ${st.error.detail || msg(e)}`);
        $("fsub").textContent = `${fmt(file.size)} байт · не прошивка`;
      }
      $("check").textContent = lines.join("\n");
      renderFile();
    }
    const input = $("file"), drop = $("drop");
    input.addEventListener("change", () => { loadFile(input.files[0]); input.value = ""; });
    drop.addEventListener("dragover", (e) => { e.preventDefault(); if (!st.busy) drop.classList.add("over"); });
    drop.addEventListener("dragleave", () => drop.classList.remove("over"));
    drop.addEventListener("drop", (e) => {
      e.preventDefault();
      drop.classList.remove("over");
      if (e.dataTransfer && e.dataTransfer.files[0]) loadFile(e.dataTransfer.files[0]);
    });

    /* ---------- the device line and the button ---------- */
    function setDevline(text) { $("devline").textContent = text; }
    async function refreshDevices() {
      const chip = $("chip");
      if (demo) {
        chip.textContent = "демо";
        chip.className = "fl-chip demo";
        setDevline(`Демо-режим: клавиатура не используется и ничего не отправляется — запись идёт на модели устройства. Проверка файла настоящая.${realHid ? "" : " В этом браузере нет WebHID: для настоящей прошивки нужен Chrome или Edge."}`);
        return sync();
      }
      if (!realHid) {
        chip.textContent = "нет WebHID";
        chip.className = "fl-chip off";
        setDevline("В этом браузере нет WebHID. Откройте эту страницу в Chrome или Edge. Файл можно проверить и здесь; прошить из терминала: python3 -I tools/fun68_flash.py flash firmware/build/08_wireless.bin --go");
        return sync();
      }
      if (st.busy) return;
      try {
        const list = await realHid.getDevices();
        const boot = pickBoot(list), app = pickApp(list);
        st.bootVisible = !!boot;
        setDevline(boot ? "Клавиатура уже в загрузчике («USB KEYBOARD BOOT») — запись начнётся сразу, без перезагрузки."
          : app ? `Клавиатура доступна странице: «${app.productName || "FUN68"}». Перед записью проверим, что это FUN68 (модель 2811).`
          : "Браузер спросит, к какому устройству дать доступ: выберите клавиатуру FUN68 — или «USB KEYBOARD BOOT», если она уже в загрузчике.");
      } catch (e) {
        setDevline(`Не удалось получить список устройств: ${msg(e)}`);
      }
      sync();
    }
    function sync() {
      const go = $("go"), why = $("why"), c = st.check;
      let reason = "";
      if (st.busy) reason = "";
      else if (!demo && !realHid) reason = "Нужен WebHID: Chrome или Edge.";
      else if (!st.file) reason = "Сначала выберите файл.";
      else if (st.error || !c || !c.ok) reason = "Файл не прошёл проверку.";
      else if (!$("agree").checked) reason = "Отметьте, что понимаете последствия.";
      else if (demo) reason = "Демо: ничего не отправляется.";
      go.disabled = st.busy || !(demo || realHid) || !c || !c.ok || !!st.error || !$("agree").checked;
      go.textContent = st.bootVisible && !demo ? "Прошить (клавиатура уже в загрузчике)" : "Перезагрузить в загрузчик и прошить";
      why.textContent = reason;
      input.disabled = st.busy;
      $("agree").disabled = st.busy;
      drop.classList.toggle("disabled", st.busy);
    }
    $("agree").addEventListener("change", sync);
    if (realHid && !demo) {
      realHid.addEventListener("connect", () => refreshDevices());
      realHid.addEventListener("disconnect", () => refreshDevices());
    }
    kt.onTab((id) => { if (id === "flash") refreshDevices(); });

    /* ---------- the run ---------- */
    function setStep(id, state, note) {
      const li = sec.querySelector(`[data-step="${id}"]`);
      if (!li) return;
      li.className = state || "";
      if (note !== undefined) li.querySelector("span").textContent = note;
      const live = { app: "Проверяем клавиатуру…", boot: "Клавиатура перезагружается в загрузчик…",
        write: "Идёт запись — не отключайте кабель и не закрывайте вкладку.", verify: "Загрузчик сверяет сумму и длину…",
        restart: "Ждём, пока клавиатура перезапустится с новой прошивкой…" };
      if (state === "active") setLive(live[id]);
    }
    function resetSteps() { for (const [id, , s] of STEPS) setStep(id, "", s); }
    function setLive(text) { const el = $("live"); el.hidden = !text; el.textContent = text || ""; }
    function setProgress(i, n) {
      const box = $("progress");
      box.hidden = false;
      box.classList.toggle("done", i === n);
      const pct = n ? i * 100 / n : 0;
      $("bar").style.width = `${pct}%`;
      $("pcount").textContent = `${fmt(i)} / ${fmt(n)} блоков`;
      $("ppct").textContent = `${Math.floor(pct)} % · ${fmt((now() - st.wrote) / 1000, 1)} с`;
    }
    function addLog(line) {
      $("logbox").hidden = false;
      $("log").textContent += line + "\n";
    }
    const guard = (e) => { e.preventDefault(); e.returnValue = ""; };
    function setCritical(on) {
      if (on && !st.critical) window.addEventListener("beforeunload", guard);
      if (!on && st.critical) window.removeEventListener("beforeunload", guard);
      st.critical = on;
    }
    function offerPick(hid) {
      const btn = $("pick");
      const offer = { picked: null, busy: false, done() { btn.hidden = true; btn.onclick = null; } };
      btn.hidden = false;
      setLive("Клавиатура перезагружается в загрузчик. Нажмите «Выбрать загрузчик» и выберите в списке «USB KEYBOARD BOOT» — он появится примерно через секунду.");
      btn.onclick = async () => {
        if (offer.busy || offer.picked) return;
        offer.busy = true;
        try {
          offer.picked = pickBoot(await hid.requestDevice({ filters: [BOOT_FILTER] }));
          if (!offer.picked) setLive("Загрузчик не выбран. Нажмите «Выбрать загрузчик» ещё раз и выберите «USB KEYBOARD BOOT».");
        } catch (e) {
          setLive(`Список устройств не открылся: ${msg(e)}. Нажмите «Выбрать загрузчик» ещё раз.`);
        } finally {
          offer.busy = false;
        }
      };
      return offer;
    }
    function showResult(kind, title, html) {
      const el = $("result");
      el.hidden = false;
      el.className = `fl-result ${kind}`;
      el.innerHTML = `<b>${esc(title)}</b><div>${html}</div>`;
    }
    function binPath() {
      const name = st.file ? st.file.name : "08_wireless.bin";
      return /^(\d\d_[\w-]+|m0)\.bin$/.test(name) ? `firmware/build/${name}` : `<путь к ${name}>`;
    }
    const recovery = () => `Клавиатура осталась в загрузчике («USB KEYBOARD BOOT») — это безопасно: загрузчик вендора цел, а без прошивки клавиатура и после переподключения сама стартует в нём. ` +
      `Прошейте снова: нажмите «Прошить» и выберите «USB KEYBOARD BOOT» — или из терминала <code>${esc(`python3 -I tools/fun68_flash.py flash ${binPath()} --go`)}</code>.`;

    async function run() {
      if (st.busy || !st.check || !st.check.ok) return;
      const hid = hidFor();
      st.busy = true;
      sync();
      resetSteps();
      $("result").hidden = true;
      $("log").textContent = "";
      $("progress").hidden = true;
      const serialWasOn = !demo && kt.board && kt.board.connected;
      if (demo) addLog("# demo: a model of the keyboard, no device is used");
      const env = {
        hid, sleep, now, request: true,
        log: addLog, step: setStep, critical: setCritical,
        progress: (i, n) => { if (i === 0) st.wrote = now(); setProgress(i, n); },
        offerBootPick: () => offerPick(hid),
      };
      try {
        const r = await flashFlow(st.check.payload, env);
        const secs = r.tWrite !== null && r.tDone !== null ? fmt((r.tDone - r.tWrite) / 1000, 1) : null;
        const tail = (demo ? " Это демо: запись шла на модели, клавиатура не использовалась." : "") +
          (serialWasOn ? " Консоль отключилась при перезагрузке — нажми «Кабель» вверху." : "");
        if (r.ok && r.back) {
          const v = r.info ? `модель ${r.info.devId}, версия ${esc(verText(r.info.version))}` : "клавиатура снова на связи";
          showResult("ok", "Готово — клавиатура на новой прошивке", `Загрузчик подтвердил запись (ответ 55), клавиатура перезапустилась: ${v}. Запись заняла ${secs} с.${tail}`);
          $("agree").checked = false;
        } else if (r.ok && r.bootReturned) {
          showResult("bad", "Новая прошивка не запустилась", `Загрузчик принял образ, но клавиатура вернулась в загрузчик — сработала страховка прошивки. Для тестовых образов без USB так и задумано; для работы прошейте <code>08_wireless.bin</code>. ${recovery()}${tail}`);
        } else if (r.ok && r.bootGoneAt !== null) {
          showResult("warn", "Записано, но клавиатура не видна странице", `Загрузчик подтвердил запись (ответ 55) и ушёл с шины — новая прошивка стартовала. Проверить версию нельзя: у страницы нет доступа к новому устройству. Убедитесь, что клавиатура печатает; если в системе виден «USB KEYBOARD BOOT» — прошейте снова.${tail}`);
          $("agree").checked = false;
        } else if (r.ok) {
          showResult("bad", "Клавиатура осталась в загрузчике", `Загрузчик подтвердил запись, но за 30 с не перезапустился. ${recovery()}${tail}`);
        } else if (r.back) {
          showResult("warn", "Клавиатура вернулась, но загрузчик не подтвердил запись", `Ответ на COMPLETE без 55. Проверьте, что клавиатура работает; при сомнениях прошейте ещё раз.${tail}`);
        } else {
          showResult("bad", "Загрузчик не подтвердил запись", `Ответ на COMPLETE без 55 — сумма или длина не сошлись. ${recovery()}${tail}`);
        }
      } catch (e) {
        const err = e instanceof FlashError ? e : new FlashError("io", "Ошибка", msg(e));
        addLog(`error: ${err.detail || err.message}`);
        let html = err.detail && err.detail !== err.title ? `<code>${esc(err.detail)}</code><br>` : "";
        if (err.code === "cancel") html += "Браузер не дал доступ к устройству. Нажмите кнопку ещё раз и выберите клавиатуру FUN68 (или «USB KEYBOARD BOOT», если она уже в загрузчике).";
        else if (err.code === "noboot") html += "Отключите и снова подключите кабель: без прошивки клавиатура сама стартует в загрузчике. Затем нажмите «Прошить» и выберите «USB KEYBOARD BOOT» — или прошейте из терминала: " +
          `<code>${esc(`python3 -I tools/fun68_flash.py flash ${binPath()} --go`)}</code>.`;
        else if (err.erased) html += recovery();
        else html += "Ничего не стёрто: клавиатура работает на прежней прошивке.";
        showResult(err.erased ? "bad" : "warn", err.title, html);
      } finally {
        setCritical(false);
        setLive("");
        $("pick").hidden = true;
        st.busy = false;
        sync();
        refreshDevices();
      }
    }
    $("go").addEventListener("click", run);

    renderFile();
    refreshDevices();
  }
  initUI();
  window.keytrace.flash = api;
})();
