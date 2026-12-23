#!/usr/bin/env node
// SPDX-License-Identifier: GPL-2.0-or-later
// The website's count of page views (site/api/page.js, site/lib/hits.js, site/vercel.json), against a stand-in for its database:
//   scripts/tests/site-hits.mjs       (Node, with site/node_modules; nothing leaves this computer)
import fs from "node:fs";
import http from "node:http";

const db = new Map(), asked = []; let broken = false;
const run = ([c, k, ...a]) => {
  asked.push([c, k, ...a].join(" "));
  const h = db.get(k) ?? new Map();
  if (c.toLowerCase() === "hincrby") { h.set(a[0], Number(h.get(a[0]) ?? 0) + Number(a[1])); db.set(k, h); return h.get(a[0]); }
  if (c.toLowerCase() === "hgetall") return [...h].flat().map(String);
  return 1;
};
const server = http.createServer((q, s) => {
  let b = ""; q.on("data", (d) => (b += d)); q.on("end", () => {
    if (broken) { s.writeHead(500); return s.end("{}"); }
    s.writeHead(200, { "Content-Type": "application/json" }); s.end(JSON.stringify(JSON.parse(b).map((c) => ({ result: run(c) }))));
  });
});
await new Promise((ok) => server.listen(0, "127.0.0.1", ok));
process.env.KV_REST_API_URL = `http://127.0.0.1:${server.address().port}`; process.env.KV_REST_API_TOKEN = "local";
const { GET } = await import("../../site/api/page.js");
const { hits, day, PAGES, SITES } = await import("../../site/lib/hits.js");

let failed = 0;
const check = (what, ok, more = "") => { console.log(`${ok ? "PASS" : "FAIL"} ${what}${ok ? "" : ` ${JSON.stringify(more)}`}`); if (!ok) failed++; };
const MAC = "Mozilla/5.0 (X11; Linux ppc) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/18.0 Safari/605.1.15";
// The dot at the end of `page`, or the one a browser coming from `from` fetches.
const dot = (page, { from, host = "g4linux.com", ...headers } = {}) => GET(new Request(`https://${host}/api/page${from === undefined ? "" : `?from=${from}`}`,
  { headers: { "user-agent": MAC, referer: `https://${host}${page}`, "x-real-ip": "192.0.2.7", cookie: "a=b", ...headers } }));
const came = async (r) => r.status === 200 && r.headers.get("content-type") === "image/gif" && r.headers.get("cache-control") === "no-store" && (await r.arrayBuffer()).byteLength > 40;

const all = await Promise.all([dot("/"), dot("/?secret=words"), dot("/", { host: "www.g4linux.com" }), dot("/technical"), dot("/releases/"), dot("/", { from: "macrumors.com" }), dot("/", { from: "youtube.com" })]);
check("the dot comes, and isn't kept by a browser", await came(all[0]) && await came(all[6]));
check("written together: one trip to the database for all of them", asked.filter((a) => /^expire/i.test(a)).length === 1 && asked.length === 6, asked);
const none = await Promise.all([dot("/", { "user-agent": "curl/8.7.1" }), dot("/", { "user-agent": "Mozilla/5.0 (compatible; Googlebot/2.1)" }), dot("/", { "user-agent": "" }), dot("/nothing"),
  dot("/", { referer: "" }), dot("/", { referer: "https://elsewhere.example/" }), dot("/", { from: "made-up.example" }), dot("/", { from: "" })]);
check("robots, other pages, other sites' pages and made-up names aren't counted", asked.length === 6 && (await came(none[0])), asked);
await dot("/", { host: "g4linux-tasman-abc.vercel.app" });
const [today, before] = await hits(2);
check("five views, by page", today.day === day() && today.views === 5 && today.pages["/"] === 3 && today.pages["/technical"] === 1 && today.pages["/releases"] === 1 && before.views === 0, today);
check("...and the sites they came from", JSON.stringify(Object.entries(today.from).sort()) === '[["macrumors.com",1],["youtube.com",1]]', today);
check("a test address is counted apart", (await hits(1, undefined, "hits-test"))[0].views === 1);
check("nothing about the visitor is kept", !/192\.0\.2|Safari|a=b|secret/.test(JSON.stringify(asked)), asked);
broken = true; check("with the database down the dot still comes", await came(await dot("/")));

// vercel.json's rules: which site a visitor comes from, as Vercel matches them (the whole of the header).
const rules = JSON.parse(fs.readFileSync(new URL("../../site/vercel.json", import.meta.url))).headers.filter((h) => h.has);
const says = (referer) => rules.filter((r) => new RegExp(`^(?:${r.has[0].value})$`).test(referer)).map((r) => r.headers[0].value.match(/^<\/api\/page\?from=([^>]+)>; rel=preload; as=image$/)?.[1]).join();
check("a rule for each site, and no others", rules.map((r) => says(`https://${{ google: "www.google.co.nz" }[r.headers[0].value.match(/from=([^>]+)/)[1]] ?? r.headers[0].value.match(/from=([^>]+)/)[1]}/`)).join() === SITES.join());
check("they know the forum, a phone's YouTube, a short link and an address without its path", says("https://forums.macrumors.com/threads/x.1/") === "macrumors.com" && says("https://m.youtube.com/") === "youtube.com" &&
  says("https://t.co/abc") === "x.com" && says("https://www.reddit.com") === "reddit.com");
check("...and nobody who only looks like them", !says("https://g4linux.com/") && !says("https://macrumors.com.example/") && !says("https://notgithub.com/") && !says("https://example.org/?u=https://github.com/"));
check("they're for the pages that are counted", rules.every((r) => PAGES.every((p) => new RegExp(`^${r.source}$`).test(p)) && !new RegExp(`^${r.source}$`).test("/store.conf")));
server.close();
console.log(`site-hits: ${failed} failed`); process.exit(failed ? 1 : 0);
