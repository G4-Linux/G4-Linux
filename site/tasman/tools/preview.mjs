#!/usr/bin/env node
// Screenshots of each section of the launch page, whole, at desktop (1440) and phone
// (390, 3x) widths, Light and Dark: Google Chrome driven over its DevTools protocol with
// Node's own WebSocket (no packages). Each section is scrolled into view, its pictures
// waited for, and captured from its top to its bottom.
//   python3 -m http.server 8027 -d site/tasman/public &
//   node site/tasman/tools/preview.mjs [ID...]     -> out/site27/preview/{desk,phone}-{light,dark}-ID.png (dark: the Dark dots)
import { spawn } from "node:child_process";
import { existsSync, mkdirSync, mkdtempSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";

let repo = dirname(fileURLToPath(import.meta.url));          // (a copy of this folder in out/ finds it too)
while (!existsSync(join(repo, ".git")) && repo !== dirname(repo)) repo = dirname(repo);
const OUT = join(repo, "out", "site27", "preview");
const URL = process.env.G4_PREVIEW_URL || "http://localhost:8027/";   // (G4_PREVIEW_URL: another server)
const CHROME = "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome";
const PORT = 9327;
mkdirSync(OUT, { recursive: true });

const profile = mkdtempSync(join(tmpdir(), "g4preview-"));
const chrome = spawn(CHROME, ["--headless=new", `--remote-debugging-port=${PORT}`, `--user-data-dir=${profile}`,
  "--hide-scrollbars", "--disable-gpu", "about:blank"], { stdio: "ignore" });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

let target;
for (let i = 0; i < 50 && !target; i++) {
  try { target = (await (await fetch(`http://127.0.0.1:${PORT}/json/list`)).json()).find((t) => t.type === "page"); }
  catch { await sleep(200); }
}
const ws = new WebSocket(target.webSocketDebuggerUrl);
await new Promise((r) => ws.addEventListener("open", r));
let seq = 0;
const waiting = new Map();
ws.addEventListener("message", (e) => {
  const m = JSON.parse(e.data);
  if (m.id && waiting.has(m.id)) { waiting.get(m.id)(m); waiting.delete(m.id); }
});
const send = (method, params = {}) => new Promise((r) => { const id = ++seq; waiting.set(id, r); ws.send(JSON.stringify({ id, method, params })); });
const evaluate = async (expr) => (await send("Runtime.evaluate", { expression: expr, awaitPromise: true, returnByValue: true })).result?.result?.value;

const views = [["desk", 1440, 1000, 1, false], ["phone", 390, 844, 3, true]];
// (The page is light throughout: "dark" is its pictures' own Light/Dark dots all set to Dark.)
const schemes = ["light", "dark"];
let ids = process.argv.slice(2);

for (const [view, w, h, scale, mobile] of views) {
  for (const scheme of schemes) {
    await send("Emulation.setDeviceMetricsOverride", { width: w, height: h, deviceScaleFactor: scale, mobile });
    await send("Emulation.setEmulatedMedia", { features: [{ name: "prefers-color-scheme", value: "light" }] });
    await send("Page.navigate", { url: URL });
    await sleep(1500);
    // (each band on its own: the floating bar stays out of the section pictures)
    await evaluate(`(() => { const s = document.createElement("style"); s.textContent = ".nav { position: static !important; }"; document.head.appendChild(s); return true; })()`);
    if (scheme === "dark")
      await evaluate(`(() => { for (const i of document.querySelectorAll("input.dot-in.d")) { i.checked = true; i.dispatchEvent(new Event("change", { bubbles: true })); } return true; })()`);
    if (!ids.length)
      ids = await evaluate(`[...document.querySelectorAll("section.band[id]")].map(s => s.id)`);
    for (const id of ids) {
      // Into view, then each picture in it loaded (lazy ones are asked for as they come near).
      const box = await evaluate(`(async () => {
        const s = document.getElementById(${JSON.stringify(id)});
        if (!s) return null;
        s.scrollIntoView();
        await new Promise(r => setTimeout(r, 400));
        // (each shown one brought on screen and decoded: in a tall section, pictures never on screen can be left
        // unpainted in the capture)
        for (const img of s.querySelectorAll("img")) {
          img.loading = "eager";
          if (!img.complete) await new Promise(r => { img.onload = img.onerror = r; setTimeout(r, 4000); });
          if (img.offsetParent) { img.scrollIntoView({ block: "center" }); await img.decode().catch(() => {}); await new Promise(r => setTimeout(r, 120)); }
        }
        s.scrollIntoView();
        await new Promise(r => setTimeout(r, 600));
        const b = s.getBoundingClientRect();
        return { x: 0, y: b.top + window.scrollY, width: document.documentElement.clientWidth, height: b.height };
      })()`);
      if (!box) { console.log(`no section ${id}`); continue; }
      const shot = await send("Page.captureScreenshot", { format: "png", captureBeyondViewport: true, clip: { ...box, scale: 1 } });
      const file = join(OUT, `${view}-${scheme}-${id}.png`);
      writeFileSync(file, Buffer.from(shot.result.data, "base64"));
    }
    console.log(`${view} ${scheme}: ${ids.length} sections`);
  }
}
ws.close();
chrome.kill();
