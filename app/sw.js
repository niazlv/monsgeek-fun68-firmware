/* keytrace offline cache: the app works without the network once opened (the keyboard talks over USB anyway). */
const CACHE = "keytrace-v16";
const FILES = ["./", "index.html", "style.css", "app.js", "words.js", "icon.svg", "manifest.webmanifest",
  "settings.js", "settings.css", "flash.js", "flash.css", "owner.js", "owner.css", "scope.js", "scope.css", "soft.js", "soft.css",
  "profiles.js", "profiles.css", "light.js", "light.css", "fx.wasm", "tester.js", "tester.css", "fnkeys.js", "fnkeys.css", "modes.js", "modes.css",
  "FUN68.keylayout"];
self.addEventListener("install", (e) => e.waitUntil(caches.open(CACHE).then((c) => c.addAll(FILES))));
self.addEventListener("activate", (e) =>
  e.waitUntil(caches.keys().then((ks) => Promise.all(ks.filter((k) => k !== CACHE).map((k) => caches.delete(k))))));
self.addEventListener("fetch", (e) => {
  e.respondWith(fetch(e.request).then((r) => {
    const copy = r.clone();
    caches.open(CACHE).then((c) => c.put(e.request, copy));
    return r;
  }).catch(() => caches.match(e.request)));
});
