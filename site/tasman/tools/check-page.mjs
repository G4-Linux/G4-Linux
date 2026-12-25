#!/usr/bin/env node
// What a browser says about the page: anything on its console, anything the site's security policy blocked, a request
// that failed, a picture that didn't come (the Dark ones too), a page wider than the window, two parts with one id, a
// link to a part that isn't there. At phone, tablet and desktop widths, in Google Chrome over its DevTools protocol
// (no packages). Best on a server that sends vercel.json's headers.
//   G4_PREVIEW_URL=http://localhost:8027/ node site/tasman/tools/check-page.mjs [PATH...]     (none: all of them)
import { spawn } from "node:child_process";
import { mkdtempSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

const BASE = (process.env.G4_PREVIEW_URL || "http://localhost:8027/").replace(/\/$/, "");
const PATHS = process.argv.length > 2 ? process.argv.slice(2) : ["/", "/technical", "/steps", "/speed", "/speed/web", "/speed/apps", "/speed/utilities", "/speed/windows", "/speed/disk", "/pictures", "/releases"];
const CHROME = "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome", PORT = 9341;
const chrome = spawn(CHROME, ["--headless=new", `--remote-debugging-port=${PORT}`, `--user-data-dir=${mkdtempSync(join(tmpdir(), "g4check-"))}`,
  "--disable-gpu", "about:blank"], { stdio: "ignore" });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
let t;
for (let i = 0; i < 50 && !t; i++) {
  try { t = (await (await fetch(`http://127.0.0.1:${PORT}/json/list`)).json()).find((x) => x.type === "page"); } catch { await sleep(200); }
}
const ws = new WebSocket(t.webSocketDebuggerUrl);
await new Promise((r) => ws.addEventListener("open", r));
let seq = 0, where = "", bad = 0, asked = 0;
const waiting = new Map(), hosts = new Set();
const say = (x) => { bad++; console.log(`${where}: ${x}`); };
ws.addEventListener("message", (e) => {
  const m = JSON.parse(e.data), p = m.params;
  if (m.id && waiting.has(m.id)) { waiting.get(m.id)(m); waiting.delete(m.id); }
  if (m.method === "Runtime.consoleAPICalled") say(`console ${p.type}: ${p.args.map((a) => a.value ?? a.description).join(" ")}`);
  if (m.method === "Runtime.exceptionThrown") say(`error: ${p.exceptionDetails.text}`);
  // (vercel.json's Permissions-Policy turns off two features that newer browsers no longer have: a warning, not the page's)
  if (m.method === "Log.entryAdded" && !/Permissions-Policy header: Unrecognized/.test(p.entry.text)) say(`log ${p.entry.level}: ${p.entry.text} ${p.entry.url || ""}`);
  if (m.method === "Network.requestWillBeSent" && /^http/.test(p.request.url)) { asked++; hosts.add(new URL(p.request.url).host); }
  if (m.method === "Network.responseReceived" && p.response.status >= 400) say(`${p.response.status} ${p.response.url}`);
  if (m.method === "Network.loadingFailed" && !p.canceled) say(`failed: ${p.errorText} ${p.blockedReason || ""}`);
});
const send = (method, params = {}) => new Promise((r) => { const id = ++seq; waiting.set(id, r); ws.send(JSON.stringify({ id, method, params })); });
const evaluate = async (x) => (await send("Runtime.evaluate", { expression: x, awaitPromise: true, returnByValue: true })).result?.result?.value;
for (const d of ["Runtime", "Log", "Network", "Page"]) await send(`${d}.enable`);

for (const path of PATHS) {
  for (const [w, h, scale, mobile] of [[320, 568, 2, true], [390, 844, 3, true], [768, 1024, 2, true], [1024, 700, 1, false], [1440, 900, 1, false], [1920, 1080, 2, false]]) {
    where = `${path} at ${w}`;
    await send("Emulation.setDeviceMetricsOverride", { width: w, height: h, deviceScaleFactor: scale, mobile });
    await send("Page.navigate", { url: BASE + path });
    await sleep(1200);
    const r = await evaluate(`(async () => {
      const out = [];
      const wide = () => { const d = document.documentElement; if (d.scrollWidth > d.clientWidth) out.push("wider than the window by " + (d.scrollWidth - d.clientWidth) + " px"); };
      wide();
      for (const i of document.querySelectorAll("input.dot-in.d")) { i.checked = true; i.dispatchEvent(new Event("change", { bubbles: true })); }
      let n = 0;
      for (const img of document.images) {
        img.loading = "eager";
        if (!img.complete) await new Promise((r) => { img.onload = img.onerror = r; setTimeout(r, 8000); });
        n++;
        if (!img.naturalWidth) out.push("picture didn't come: " + img.currentSrc);
        if (!img.hasAttribute("alt")) out.push("picture without words: " + img.currentSrc);
      }
      wide();
      const ids = [...document.querySelectorAll("[id]")].map((e) => e.id), twice = ids.filter((x, i) => ids.indexOf(x) !== i);
      if (twice.length) out.push("used twice: " + twice.join(" "));
      for (const a of document.querySelectorAll('a[href^="#"]')) if (a.hash.length > 1 && !document.getElementById(a.hash.slice(1))) out.push("no such part: " + a.hash);
      const small = [...document.querySelectorAll("section p, section li, footer p")].filter((e) => e.offsetParent && parseFloat(getComputedStyle(e).fontSize) < 12);
      if (small.length) out.push(small.length + " pieces of text under 12 px, such as: " + small[0].textContent.slice(0, 60));
      return { out, n, h: document.documentElement.scrollHeight };
    })()`);
    if (!r) { say("nothing came back"); continue; }
    r.out.forEach(say);
    console.log(`${where}: ${r.n} pictures, ${r.h} px tall`);
  }
}
console.log(`${asked} requests, all to ${[...hosts].join(" ")}; ${bad ? bad + " problems" : "no problems"}`);
ws.close();
chrome.kill();
process.exit(bad ? 1 : 0);
