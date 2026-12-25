// How tall each part of the long pages is, laid out in full (content-visibility off), for build.py's
// content-visibility estimates: tools/band-heights.json. The home page's bands at 1024 and 1440 wide; and the sections of
// /technical and /steps and what they're made of, whose words are as wide in every window from 804 pixels on. Run after the pages' words or
// pictures change (every update adds to /steps), with the preview built and a server on it, and then build again:
//   python3 site/tasman/build.py
//   python3 site/tasman/tools/serve.py site/tasman/public site/tasman/vercel.json 8027 &
//   node site/tasman/tools/band-heights.mjs
// With each height goes how many letters the part had, so that build.py can tell when it's time.
import { spawn } from "node:child_process";
import { mkdtempSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
const OUT = new URL("band-heights.json", import.meta.url).pathname;
const BASE = (process.env.G4_PREVIEW_URL || "http://localhost:8027/").replace(/\/$/, "");
const CHROME = "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome", PORT = 9336;
const chrome = spawn(CHROME, ["--headless=new", `--remote-debugging-port=${PORT}`, `--user-data-dir=${mkdtempSync(join(tmpdir(), "bh-"))}`, "about:blank"], { stdio: "ignore" });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
let t; for (let i = 0; i < 50 && !t; i++) { try { t = (await (await fetch(`http://127.0.0.1:${PORT}/json/list`)).json()).find((x) => x.type === "page"); } catch { await sleep(200); } }
const ws = new WebSocket(t.webSocketDebuggerUrl); await new Promise((r) => ws.addEventListener("open", r));
let seq = 0; const wait = new Map();
ws.addEventListener("message", (e) => { const m = JSON.parse(e.data); if (m.id && wait.has(m.id)) { wait.get(m.id)(m); wait.delete(m.id); } });
const send = (method, params = {}) => new Promise((r) => { const id = ++seq; wait.set(id, r); ws.send(JSON.stringify({ id, method, params })); });
const ev = async (x) => (await send("Runtime.evaluate", { expression: x, returnByValue: true, awaitPromise: true })).result?.result?.value;
const stop = (why) => { console.error(`band-heights: ${why}, so nothing is written`); chrome.kill(); process.exit(1); };

// {name: [height, letters]} of the page's parts. A name that begins with # is a selector: a list has no name of its own.
async function measure(path, width) {
	await send("Emulation.setDeviceMetricsOverride", { width, height: 800, deviceScaleFactor: 1, mobile: false });
	await send("Page.navigate", { url: BASE + path }); await sleep(1500);
	const got = await ev(`document.fonts.ready.then(() => { const parts = {};
		document.querySelectorAll("section.band[id]:not(.hero)").forEach((b) => { parts[b.id] = b; });
		document.querySelectorAll("article > section[id], article .piece").forEach((b) => { parts[b.id] = b; });
		document.querySelectorAll("article h3[id] + .key + .steps").forEach((b) => { parts["#" + b.previousElementSibling.previousElementSibling.id + "+.key+.steps"] = b; });
		const all = Object.values(parts);
		// (set on each part by script: the page's own rules refuse a <style> element, and then this would only measure the
		// estimates that are there already)
		all.forEach((x) => x.style.setProperty("content-visibility", "visible", "important"));
		if (!all.length || !all.every((x) => getComputedStyle(x).contentVisibility === "visible")) return null;
		const o = {};
		for (const [name, b] of Object.entries(parts)) { const c = getComputedStyle(b);
			// (the content box: contain-intrinsic-size gives it, inside the part's padding)
			o[name] = [b.getBoundingClientRect().height - parseFloat(c.paddingTop) - parseFloat(c.paddingBottom) - parseFloat(c.borderTopWidth)
				- parseFloat(c.borderBottomWidth), [...b.textContent.replace(/\\s+/g, "")].length]; }
		return o; })`);
	return got || stop(`${path} at ${width}: the parts can't be laid out in full`);
}
const only = (o, i, f = Math.round) => Object.fromEntries(Object.entries(o).map(([k, v]) => [k, f(v[i])]));
const home = await measure("/", 1024), out = { 1024: only(home, 0), 1440: only(await measure("/", 1440), 0), letters: { 1024: only(home, 1) } };
for (const name of ["technical", "steps"]) {
	const at = await measure("/" + name, 1024);
	for (const w of [804, 1440]) for (const [k, v] of Object.entries(await measure("/" + name, w)))
		if (Math.abs(v[0] - at[k][0]) > 1) stop(`/${name}: ${k} is ${v[0]} pixels tall at ${w} and ${at[k][0]} at 1024: one height won't do`);
	out[name] = only(at, 0, (x) => Math.round(x * 1e4) / 1e4);
	out.letters[name] = only(at, 1);
}
writeFileSync(OUT, JSON.stringify(out, null, 1) + "\n");
console.log("band-heights:", Object.keys(home).length, "bands at 1024 and 1440,", Object.keys(out.technical).length, "parts of /technical,", Object.keys(out.steps).length, "of /steps");
ws.close(); chrome.kill();
