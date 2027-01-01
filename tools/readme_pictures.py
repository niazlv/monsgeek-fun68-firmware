#!/usr/bin/env python3
"""The pictures of README.md, taken from the keytrace app in its demo mode: no keyboard is needed or touched.

    uv run --with playwright --with pillow python tools/readme_pictures.py [effects] [app] [map]   # all without a word

docs/img/effects.webp is the lighting engine of the firmware itself (firmware/src/fx.c as WebAssembly), frame by frame on
a clock of ours, so the picture does not depend on how fast this computer draws.
CHROME=/path/to/chrome-headless-shell takes a browser that is installed already."""
import asyncio
import functools
import http.server
import io
import os
import sys
import threading

from PIL import Image
from playwright.async_api import async_playwright

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
IMG = os.path.join(ROOT, "docs", "img")
STEP = 80  # ms between the frames
# effect, frames, what is typed meanwhile; 58 in two colours: crests blue, troughs orange, dark where they cancel
SHOW = [(37, 34, ""), (57, 30, ""), (38, 28, ""), (51, 36, "keytrace"), (58, 48, "slslslslsl"), (45, 30, "")]
TABS = {"stats": 1000, "settings": 900, "light": 740, "modes": 900}


class Server(http.server.ThreadingHTTPServer):
    request_queue_size = 256  # with the usual 5 a page that loads all its scripts at once loses some of them


class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *a):
        pass


def serve():
    srv = Server(("127.0.0.1", 0), functools.partial(Quiet, directory=os.path.join(ROOT, "app")))
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    return f"http://127.0.0.1:{srv.server_address[1]}/?demo"


URL = serve()


async def effects(browser):
    page = await (await browser.new_context(viewport={"width": 1280, "height": 900}, service_workers="block")).new_page()
    await page.clock.install()
    await page.goto(URL)
    await page.clock.run_for(1500)
    await page.click('.tabs .tab[data-view="light"]')
    await page.clock.run_for(500)
    case = page.locator("#lt-case")
    await page.evaluate("document.getElementById('lt-auto').checked = false")  # only our own typing
    shots = []
    for effect, frames, text in SHOW:
        await page.evaluate("e => document.querySelector(`.lt-tile[data-e=\"${e}\"]`).click()", effect)
        await page.evaluate("""two => {
            const c = document.querySelector('#lt-sws input[data-sw="0"]');
            c.value = two ? '#ff4000' : '#ffffff';
            c.dispatchEvent(new Event('input', { bubbles: true }));
            document.querySelector(`#lt-mode button[data-m="${two ? 2 : 1}"]`).click();
        }""", effect == 58)
        await page.evaluate("scrollTo(0, 0)")
        await page.clock.run_for(900)
        for i in range(frames):
            if text and i % 4 == 1 and i // 4 < len(text):
                await page.keyboard.press(text[i // 4])
            await page.clock.run_for(STEP)
            im = Image.open(io.BytesIO(await case.screenshot())).convert("RGB")
            shots.append(im.resize((960, im.height * 960 // im.width), Image.LANCZOS))
    out = os.path.join(IMG, "effects.webp")
    shots[0].save(out, save_all=True, append_images=shots[1:], duration=STEP, loop=0, quality=70, method=4)
    print(out, len(shots), "frames", os.path.getsize(out), "bytes")


async def app(browser):
    async def one(view, height):
        ctx = await browser.new_context(viewport={"width": 1280, "height": height}, service_workers="block", device_scale_factor=1.5)
        page = await ctx.new_page()
        await page.goto(URL)
        await page.wait_for_timeout(900)
        assert await page.locator(".tabs .tab").count() == 12, "a module of the app did not load"
        await page.click(f'.tabs .tab[data-view="{view}"]')
        if view == "settings":  # a key picked: the panel below the keys is alive
            await page.locator("#view-settings .kb >> text=W").first.click()
        await page.wait_for_timeout(1500)
        await page.evaluate("scrollTo(0, 0)")
        await page.screenshot(path=f"{IMG}/app-{view}.png")
        await ctx.close()

    await asyncio.gather(*[one(v, h) for v, h in TABS.items()])


async def size_map(browser):
    page = await browser.new_page(viewport={"width": 1400, "height": 860})
    await page.goto("file://" + os.path.join(ROOT, "docs", "size-map.html"))
    await page.wait_for_timeout(3000)
    await page.screenshot(path=f"{IMG}/size-map.png")


async def main():
    want = sys.argv[1:] or ["effects", "app", "map"]
    async with async_playwright() as pw:
        browser = await pw.chromium.launch(executable_path=os.environ.get("CHROME"), args=["--mute-audio"])
        await asyncio.gather(*[{"effects": effects, "app": app, "map": size_map}[w](browser) for w in want])
        await browser.close()


asyncio.run(main())
