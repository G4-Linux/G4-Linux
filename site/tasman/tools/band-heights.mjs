// Each band's height at 1024 and 1440 wide, laid out in full (content-visibility off), for
// build.py's content-visibility estimates: tools/band-heights.json. Run after the page's
// words or pictures change (python3 site/tasman/build.py first, with the preview server up):
//   node site/tasman/tools/band-heights.mjs
import { spawn } from "node:child_process";
import { mkdtempSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
const OUT = new URL("band-heights.json", import.meta.url).pathname;
const CHROME = "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome", PORT = 9336;
const chrome = spawn(CHROME, ["--headless=new", `--remote-debugging-port=${PORT}`, `--user-data-dir=${mkdtempSync(join(tmpdir(), "bh-"))}`, "about:blank"], { stdio: "ignore" });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
let t; for (let i = 0; i < 50 && !t; i++) { try { t = (await (await fetch(`http://127.0.0.1:${PORT}/json/list`)).json()).find((x) => x.type === "page"); } catch { await sleep(200); } }
const ws = new WebSocket(t.webSocketDebuggerUrl); await new Promise((r) => ws.addEventListener("open", r));
let seq = 0; const wait = new Map();
ws.addEventListener("message", (e) => { const m = JSON.parse(e.data); if (m.id && wait.has(m.id)) { wait.get(m.id)(m); wait.delete(m.id); } });
const send = (method, params = {}) => new Promise((r) => { const id = ++seq; wait.set(id, r); ws.send(JSON.stringify({ id, method, params })); });
const ev = async (x) => (await send("Runtime.evaluate", { expression: x, returnByValue: true })).result?.result?.value;
const out = {};
for (const w of [1024, 1440]) {
	await send("Emulation.setDeviceMetricsOverride", { width: w, height: 800, deviceScaleFactor: 1, mobile: false });
	await send("Page.navigate", { url: process.env.G4_PREVIEW_URL || "http://localhost:8027/" }); await sleep(1500);
	// (set on each band by script: the page's own rules refuse a <style> element, and then this would only measure the
	// estimates that are there already)
	const all = await ev(`(() => { const b = [...document.querySelectorAll(".band")]; b.forEach((x) => x.style.setProperty("content-visibility", "visible", "important"));
		return b.length > 0 && b.every((x) => getComputedStyle(x).contentVisibility === "visible"); })()`);
	if (!all) { console.error(`band-heights: ${w}: the bands can't be laid out in full, so nothing is written`); chrome.kill(); process.exit(1); }
	await sleep(300);
	out[w] = await ev(`(() => { const o = {}; document.querySelectorAll("section.band[id]:not(.hero)").forEach((b) => { const c = getComputedStyle(b);
			// (the content box: contain-intrinsic-size gives it, inside the band's padding)
			o[b.id] = Math.round(b.getBoundingClientRect().height - parseFloat(c.paddingTop) - parseFloat(c.paddingBottom)
				- parseFloat(c.borderTopWidth) - parseFloat(c.borderBottomWidth)); }); return o; })()`);
}
writeFileSync(OUT, JSON.stringify(out, null, 1) + "\n");
console.log("band-heights:", Object.keys(out[1024]).length, "bands at 1024 and 1440");
ws.close(); chrome.kill();
