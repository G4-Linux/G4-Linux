#!/usr/bin/env node
// The small pictures that open larger (build.py enlarge()), tried with real clicks, taps and keys in Google Chrome over
// its DevTools protocol (no packages). On a computer's window (one and two dots per pixel) and a phone's:
// - scrolling the whole page fetches nothing of the large ones;
// - each one opens where it's clicked, is larger than the small one (or, on a phone, at its own size), sharp, whole and
//   inside the window; Light or Dark as the small one shows, and only that one is fetched;
// - Esc, its Close button, a click on it and a click beside it each shut it; the keys alone can do all of it.
//   G4_PREVIEW_URL=http://localhost:8027/ node site/tasman/tools/check-large.mjs
import { spawn } from "node:child_process";
import { mkdtempSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

const BASE = process.env.G4_PREVIEW_URL || "http://localhost:8027/";
const CHROME = "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome", PORT = 9347;
const chrome = spawn(CHROME, ["--headless=new", `--remote-debugging-port=${PORT}`, `--user-data-dir=${mkdtempSync(join(tmpdir(), "g4large-"))}`,
  "--disable-gpu", "about:blank"], { stdio: "ignore" });
process.on("exit", () => chrome.kill());
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
let t;
for (let i = 0; i < 50 && !t; i++) {
  try { t = (await (await fetch(`http://127.0.0.1:${PORT}/json/list`)).json()).find((x) => x.type === "page"); } catch { await sleep(200); }
}
const ws = new WebSocket(t.webSocketDebuggerUrl);
await new Promise((r) => ws.addEventListener("open", r));
let seq = 0, where = "", bad = 0, tried = 0;
const waiting = new Map();
let asked = [];
const say = (x) => { bad++; console.log(`${where}: ${x}`); };
ws.addEventListener("message", (e) => {
  const m = JSON.parse(e.data), p = m.params;
  if (m.id && waiting.has(m.id)) { waiting.get(m.id)(m); waiting.delete(m.id); }
  if (m.method === "Runtime.exceptionThrown") say(`error: ${p.exceptionDetails.text}`);
  if (m.method === "Log.entryAdded" && !/Permissions-Policy header: Unrecognized/.test(p.entry.text)) say(`log ${p.entry.level}: ${p.entry.text}`);
  if (m.method === "Network.requestWillBeSent" && /^http/.test(p.request.url)) asked.push(new URL(p.request.url).pathname);
});
const send = (method, params = {}) => new Promise((r) => { const id = ++seq; waiting.set(id, r); ws.send(JSON.stringify({ id, method, params })); });
const run = async (x) => {
  const r = (await send("Runtime.evaluate", { expression: `(async () => { ${x} })()`, awaitPromise: true, returnByValue: true })).result;
  if (r?.exceptionDetails) say(`error in the check: ${r.exceptionDetails.exception?.description || r.exceptionDetails.text}`);
  return r?.result?.value;
};
const click = async (x, y) => {
  await send("Input.dispatchMouseEvent", { type: "mouseMoved", x, y });
  for (const type of ["mousePressed", "mouseReleased"]) await send("Input.dispatchMouseEvent", { type, x, y, button: "left", clickCount: 1 });
};
const tap = async (x, y) => {
  await send("Input.dispatchTouchEvent", { type: "touchStart", touchPoints: [{ x, y }] });
  await send("Input.dispatchTouchEvent", { type: "touchEnd", touchPoints: [] });
};
const KEYS = { Escape: 27, Tab: 9, Enter: 13 };
const key = async (k) => {
  const p = { key: k, code: k, windowsVirtualKeyCode: KEYS[k], ...(k === "Enter" ? { text: "\r" } : {}) };
  await send("Input.dispatchKeyEvent", { type: k === "Enter" ? "keyDown" : "rawKeyDown", ...p });
  await send("Input.dispatchKeyEvent", { type: "keyUp", ...p });
};
for (const d of ["Runtime", "Log", "Network", "Page"]) await send(`${d}.enable`);

// The small one's place on the page, once it's in the middle of the window; null for one that isn't shown.
const place = (id) => run(`const b = document.querySelector('.enl[popovertarget="${id}"]');
  if (!b.checkVisibility({ contentVisibilityAuto: false })) return null;
  b.scrollIntoView({ block: "center", behavior: "instant" }); await new Promise((r) => requestAnimationFrame(() => setTimeout(r, 40)));
  b.scrollIntoView({ block: "center", behavior: "instant" });
  const r = b.getBoundingClientRect(), i = [...b.parentElement.querySelectorAll("img")].find((x) => x.offsetParent), s = i.getBoundingClientRect();
  return { x: r.x + r.width / 2, y: r.y + r.height / 2, w: r.width, h: r.height, sx: s.x, sy: s.y, sw: s.width, sh: s.height, inside: r.top >= 0 && r.bottom <= innerHeight,
    on: document.elementFromPoint(r.x + r.width / 2, r.y + r.height / 2) === b };`);
const state = (id) => run(`const d = document.getElementById("${id}");
  if (!d.matches(":popover-open")) return { open: false, others: document.querySelectorAll(":popover-open").length, focus: document.activeElement?.getAttribute("popovertarget") };
  const i = [...d.querySelectorAll("img")].filter((x) => x.offsetParent !== null || x.getClientRects().length), one = i[0];
  if (!one.complete) await new Promise((r) => { one.onload = one.onerror = r; setTimeout(r, 5000); });
  await Promise.all(d.getAnimations({ subtree: true }).map((a) => a.finished.catch(() => 0)));
  const r = one.getBoundingClientRect(), c = d.querySelector(".shut").getBoundingClientRect(), pan = d.querySelector(".pan");
  return { open: true, shown: i.length, src: new URL(one.currentSrc).pathname, nw: one.naturalWidth, nh: one.naturalHeight, x: r.x, y: r.y, w: r.width, h: r.height,
    closeIn: c.top >= 0 && c.right <= innerWidth + 0.5 && c.width > 40, closeX: c.x + c.width / 2, closeY: c.y + c.height / 2,
    left: pan.scrollLeft, most: pan.scrollWidth - pan.clientWidth, vw: innerWidth, vh: innerHeight, focus: document.activeElement?.className };`);

for (const [name, w, h, scale, mobile] of [["a window at two dots per pixel", 1440, 900, 2, false], ["a window at one dot per pixel", 1024, 700, 1, false], ["a phone", 390, 844, 3, true]]) {
  where = name;
  const press = mobile ? tap : click;
  await send("Emulation.setDeviceMetricsOverride", { width: w, height: h, deviceScaleFactor: scale, mobile });
  await send("Emulation.setTouchEmulationEnabled", { enabled: mobile });
  await send("Network.clearBrowserCache");
  asked = [];
  await send("Page.navigate", { url: BASE });
  await sleep(1000);
  // Scroll it all by, as a reader does, and see that nothing was fetched but the small ones.
  const all = await run(`for (let y = 0; y < document.documentElement.scrollHeight; y += innerHeight * 0.8) { scrollTo(0, y); await new Promise((r) => setTimeout(r, 25)); }
    await new Promise((r) => setTimeout(r, 400));
    const small = new Set([...document.images].filter((i) => !i.closest(".large") && i.currentSrc).map((i) => new URL(i.currentSrc).pathname));
    const only = [...document.querySelectorAll(".large source")].map((s) => new URL(s.srcset, location).pathname).filter((u) => !small.has(u));
    return { only, ids: [...document.querySelectorAll(".enl")].map((b) => b.getAttribute("popovertarget")),
      lost: [...document.querySelectorAll(".enl")].filter((b) => !document.getElementById(b.getAttribute("popovertarget"))).length };`);
  const early = all.only.filter((u) => asked.includes(u));
  if (early.length) say(`${early.length} large pictures fetched before a click, such as ${early[0]}`);
  if (all.lost) say(`${all.lost} buttons open nothing`);
  let n = 0, how = 0, sizes = [], shown = [];
  for (const id of all.ids) {
    const p = await place(id);
    if (!p) continue;
    n++; tried++; shown.push(id);
    if (!p.on) { say(`${id}: something lies over its button`); continue; }
    if (Math.abs(p.w - p.sw) > 2 || Math.abs(p.h - p.sh) > 2 || Math.abs(p.sx + p.sw / 2 - p.x) > 2) say(`${id}: its button is ${Math.round(p.w)}x${Math.round(p.h)}, the picture ${Math.round(p.sw)}x${Math.round(p.sh)}`);
    const before = asked.length;
    await press(p.x, p.y);
    let s = await state(id);
    if (!s.open) { say(`${id}: a click doesn't open it`); continue; }
    if (s.shown !== 1) say(`${id}: ${s.shown} pictures in it`);
    if (!s.nw) say(`${id}: its picture didn't come: ${s.src}`);
    if (Math.abs(s.w / s.h - s.nw / s.nh) > 0.02) say(`${id}: out of shape, ${s.w}x${s.h} from ${s.nw}x${s.nh}`);
    if (!s.closeIn) say(`${id}: its Close button is outside the window`);
    if (s.y < 0 || s.y + s.h > s.vh + 0.5) say(`${id}: taller than the window`);
    if (!mobile && (s.x < 0 || s.x + s.w > s.vw)) say(`${id}: wider than the window`);
    if (s.w * Math.min(scale, 2) > s.nw + 2) say(`${id}: larger than it's sharp: ${Math.round(s.w)} px from ${s.nw}`);
    if (s.w < p.sw * 1.15) say(`${id}: hardly larger: ${Math.round(p.sw)} to ${Math.round(s.w)} px`);
    const got = asked.slice(before).filter((u) => /\/a\/img\//.test(u));
    if (got.length > 1) say(`${id}: fetched ${got.join(" ")}`);
    sizes.push(s.w / p.sw);
    // Each way of shutting it, in turn.
    const way = how++ % (mobile ? 2 : 4);
    if (way === 0) await press(s.closeX, s.closeY);
    if (way === 1) await press(s.vw / 2, mobile ? s.vh - 6 : 6);
    if (way === 2) await key("Escape");
    if (way === 3) await press(s.x + s.w / 2, s.y + s.h / 2);
    await sleep(30);
    s = await state(id);
    if (s.open) { say(`${id}: ${["Close", "a click beside it", "Esc", "a click on it"][way]} doesn't shut it`); await run(`document.getElementById("${id}").hidePopover()`); }
  }
  sizes.sort((a, b) => a - b);
  // Dark: its dot picked, the Dark one opens, and the Light one isn't fetched.
  const two = (await run(`return [...document.querySelectorAll(".duo > .large")].map((d) => d.id);`)).filter((id) => shown.includes(id)).slice(1, 4);
  for (const id of two) {
    await place(id);
    const dot = await run(`const d = document.querySelector('label[for="' + "${id}".replace("big-", "look-") + '-d"]'); d.scrollIntoView({ block: "center", behavior: "instant" });
      await new Promise((r) => setTimeout(r, 60)); const r = d.getBoundingClientRect(); return { x: r.x + r.width / 2, y: r.y + r.height / 2 };`);
    await press(dot.x, dot.y);
    await sleep(350);
    const p = await place(id);
    await press(p.x, p.y);
    const s = await state(id);
    if (!s.open || !/-dark[-.]/.test(s.src)) say(`${id}: in Dark it opens ${s.src || "nothing"}`);
    await key("Escape");
    if ((await state(id)).open) say(`${id}: Esc doesn't shut it`);
  }
  if (!mobile) {
    // The keys alone: Tab to one, Enter opens it, Tab goes to Close, Enter shuts it, and the focus is back where it was.
    const id = two[0];
    await place(id);
    await run(`document.querySelector('label[for="' + "${id}".replace("big-", "look-") + '-l"]').click(); document.getElementById("${id}".replace("big-", "look-") + "-l").focus();`);
    await key("Tab");
    let s = await state(id);
    if (s.focus !== id) say(`${id}: Tab from its dots goes to ${s.focus}`);
    const ring = await run(`const c = getComputedStyle(document.activeElement); return c.outlineStyle + " " + c.outlineWidth;`);
    if (!/solid [23]px/.test(ring)) say(`${id}: no ring with the focus: ${ring}`);
    await key("Enter");
    s = await state(id);
    if (!s.open) say(`${id}: Enter doesn't open it`);
    if (s.focus !== "shut") await key("Tab");
    s = await state(id);
    if (s.focus !== "shut") say(`${id}: Tab in it goes to ${s.focus}`);
    await key("Enter");
    s = await state(id);
    if (s.open) say(`${id}: Enter on Close doesn't shut it`);
    if (s.focus !== id) say(`${id}: the focus went to ${s.focus} afterwards`);
  }
  // Less motion asked for: nothing moves.
  await send("Emulation.setEmulatedMedia", { features: [{ name: "prefers-reduced-motion", value: "reduce" }] });
  const moves = await run(`const c = getComputedStyle(document.querySelector(".large")); return c.transitionDuration + " " + c.transform;`);
  if (moves !== "0s none") say(`with less motion asked for, it still moves: ${moves}`);
  await send("Emulation.setEmulatedMedia", { features: [] });
  console.log(`${where}: ${n} open, ${sizes[0]?.toFixed(1)} to ${sizes.at(-1)?.toFixed(1)} times as wide as the small ones (half of them ${sizes[sizes.length >> 1]?.toFixed(1)} or more)`);
}
console.log(`${tried} opened and shut; ${bad ? bad + " problems" : "no problems"}`);
ws.close();
chrome.kill();
process.exit(bad ? 1 : 0);
