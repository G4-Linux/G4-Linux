#!/usr/bin/env node
// SPDX-License-Identifier: GPL-2.0-or-later
// The help service's limits, expiry and deletion, against a local copy of it (help-server.mjs):
//   scripts/tests/help-limits.mjs       (Node, with site/node_modules; nothing leaves this computer)
import fs from "node:fs";
import net from "node:net";
import os from "node:os";
import path from "node:path";
import { spawn } from "node:child_process";
import { fileURLToPath } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url)), dir = fs.mkdtempSync(path.join(os.tmpdir(), "help-limits-"));
const port = await new Promise((ok) => { const s = net.createServer().listen(0, "127.0.0.1", () => { const p = s.address().port; s.close(() => ok(p)); }); });
const T = "team-token", B = `http://127.0.0.1:${port}/api/help`;
const server = spawn(process.execPath, [path.join(here, "help-server.mjs"), String(port), dir],
  { env: { ...process.env, G4_HELP_MAINTAINER_TOKEN: T, CRON_SECRET: "cron-word", G4_HELP_REPORT_DAYS: "90" }, stdio: ["ignore", "pipe", "ignore"] });
await new Promise((ok) => server.stdout.on("data", (d) => String(d).includes("help service on") && ok()));
let failed = 0;
const check = (what, ok, more = "") => { console.log(`${ok ? "PASS" : "FAIL"} ${what}${ok ? "" : ` ${JSON.stringify(more)}`}`); if (!ok) failed++; };
async function ask(method, where, { token, body, raw, ip } = {}) {
  const r = await fetch(`${B}/${where}`, { method, body: raw ?? (body && JSON.stringify(body)),
    headers: { ...(token && { Authorization: `Bearer ${token}` }), ...(ip && { "x-real-ip": ip }) } });
  const text = await r.text();
  try { return { code: r.status, ...JSON.parse(text) }; } catch { return { code: r.status, text }; }
}
const team = (method, op, more = {}) => ask(method, `admin?op=${op}`, { token: T, ...more });
const start = (ip, more = {}) => ask("POST", "session", { ip, body: { model: "PowerBook6,8", name: "PowerBook G4", version: "27", edition: "public", nonce: "n".repeat(22), ...more } });
const files = () => (fs.existsSync(dir) ? fs.readdirSync(dir, { recursive: true, withFileTypes: true }).filter((f) => f.isFile()).length : 0);
try {
  const a = await start("192.0.2.1", { name: "Mac\u001b[2J\u202e\nx" });
  check("a session starts", a.code === 200 && a.secret, a);
  const list = await team("GET", "sessions");
  check("what a Mac says of itself has nothing a terminal obeys", list.sessions?.length === 1 && !/[\p{C}]/u.test(list.sessions[0].name), list);

  const up = (name, n, s = a) => ask("POST", `file?id=${s.id}&name=${name}&part=${n}`, { token: s.secret, raw: Buffer.alloc(3 * 1024 * 1024, n) });
  let r = await up("wanted.bin", 0);
  check("a file nobody asked for is refused, and not as if the session were over", r.code === 409 && files() === 0, r);
  const { seq } = await team("POST", "reserve", { body: { id: a.id } });
  r = await team("POST", "send", { body: { id: a.id, seq, type: "get", payload: JSON.stringify({ path: "/x", name: "wanted.bin" }), sig: "s" } });
  check("the team asks for one", r.code === 200, r);
  r = await up("wanted.bin", 0);
  check("...and it's taken", r.code === 200 && files() === 1, r);
  let sent = 1;
  while (sent < 200 && (r = await up("wanted.bin", sent)).code === 200) sent++;
  check("...up to 256 MB in a session", r.code === 413 && sent === 85, { sent, r });

  r = await ask("POST", "result", { token: a.secret, body: { id: a.id, seq: 9999, status: "done" } });
  check("a result for a message there never was is refused", r.code === 409, r);
  r = await ask("POST", "result", { token: a.secret, body: { id: a.id, seq, status: "done" } });
  check("...and one for a message there was, taken", r.code === 200, r);

  await team("POST", "plan", { body: { places: 20 } });                      // (one Mac of each model, and room for all of these)
  let codes = [];
  for (let i = 0; i < 8; i++) codes.push((await start("192.0.2.2", { model: `Test${i},1` })).code);
  check("one sender starts six sessions an hour at most", codes.join() === "200,200,200,200,200,200,429,429", codes);
  check("...and others still can", (await start("192.0.2.3", { model: "Test9,1" })).code === 200);
  codes = [];
  for (let i = 0; i < 12; i++) codes.push((await ask("POST", "report", { ip: "192.0.2.4", body: { model: "PowerBook6,8", report: "x", answers: { "a\u001b": "b\u001b[2J" } } })).code);
  check("one sender sends ten reports an hour at most", codes.filter((c) => c === 200).length === 10 && codes.at(-1) === 429, codes);

  // A session whose time was up with nobody there: its files, and an old report, by their dates.
  const long = new Date(Date.now() - 100 * 86400 * 1000);
  const put = (p, at) => { fs.mkdirSync(path.dirname(path.join(dir, p)), { recursive: true }); fs.writeFileSync(path.join(dir, p), "old"); if (at) fs.utimesSync(path.join(dir, p), at, at); };
  put("files/G4-AAAA-AAAA/out/left.bin/000", long); put("reports/2026-09-01/R-old.json", long);
  for (const f of fs.readdirSync(path.join(dir, `files/${a.id}/out/wanted.bin`))) fs.utimesSync(path.join(dir, `files/${a.id}/out/wanted.bin`, f), long, long);
  const before = files();
  r = await ask("GET", "tidy");
  check("a stranger can't start the tidy", r.code === 403 && files() === before, r);
  r = await ask("GET", "tidy?dry=1", { token: T });
  check("the team sees what it would delete, and nothing goes", r.dry && r.files === 1 && r.reports === 1 && files() === before, r);
  r = await ask("GET", "tidy", { token: "cron-word" });
  check("the daily tidy deletes those, and a running session's files stay", r.code === 200 && files() === before - 2 &&
    fs.existsSync(path.join(dir, `files/${a.id}/out/wanted.bin/000`)), r);
  for (let i = 0; i < 1200; i++) put(`files/${a.id}/out/many-${i}.txt/000`);     // (after two days' work on one Mac)
  r = await ask("DELETE", `session?id=${a.id}`, { token: a.secret });
  const gone = await ask("GET", `poll?id=${a.id}&after=0`, { token: a.secret });
  const still = await team("GET", "sessions");
  check("a session that's stopped takes its files with it, more than a thousand too", r.code === 200 && gone.code === 404 && files() === fs.readdirSync(path.join(dir, "reports"), { recursive: true }).filter((f) => f.endsWith(".json")).length && still.code === 200, { r, gone, still: still.code, files: files() });
} finally {
  server.kill();
  fs.rmSync(dir, { recursive: true, force: true });
}
console.log(`help-limits: ${failed} failed`);
process.exit(failed ? 1 : 0);
