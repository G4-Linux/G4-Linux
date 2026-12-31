#!/usr/bin/env node
// g4-remote: the G4 Linux team's side of a remote help session (the Mac's side is
// g4-help-agent, which its owner starts from Help Improve G4 Linux).
//
//   g4-remote sessions                     the sessions running now
//   g4-remote wait                         wait for a new one to start, and use it
//   g4-remote use ID                       work with session ID from now on
//   g4-remote run [ID] [--timeout S] 'COMMAND'  run it on the Mac, as root (3 minutes, or S
//                                          seconds); prints its output
//   Long jobs: setsid -f nohup CMD > FILE 2>&1, then poll FILE (a running command holds the session).
//   (Stop, or the session's end, ends those too.)
//   g4-remote note [ID] found|fixed|info TEXT    show TEXT to the Mac's owner, its lines as they are: 12 at most
//                                          (a Mac before update 25 shows them as one)
//   g4-remote answers [ID]                 what the Mac's owner wrote back, each with its time
//   g4-remote answers [ID] --wait [S]      only what wasn't printed yet; waits for it if there is nothing (S seconds
//                                          at most, then it ends with 124)
//   g4-remote put [ID] FILE DEST [MODE]    copy FILE to DEST on the Mac
//   g4-remote get [ID] PATH FILE           copy PATH on the Mac to FILE here
//   g4-remote end [ID]                     end the session
//   g4-remote plan                         what other Macs are told when they want to connect
//   g4-remote plan MODEL working|done|open    ... those of one model (PowerBook5,6)
//   g4-remote plan places N                ... when N Macs are connected already
//   g4-remote plan closed [TEXT] | plan open  ... all of them, while nobody is here
//   g4-remote hits [DAYS]                  how often the website's pages were opened, and from where
//   g4-remote reports                      the reports Macs have sent
//   g4-remote ideas                        the ideas sent in from Help's Ideas page, each with its words
//   g4-remote ideas delete ID              one of them goes, for good
//   g4-remote report PATH                  one of them
//   g4-remote benchmarks                   the results of Benchmark that owners sent
//   g4-remote benchmarks get PATH          one of them, whole
//   g4-remote benchmarks table             by Mac and update: how many, and the middle of ten telling tests
//   g4-remote benchmarks delete ID         one of them goes, for good, when its owner asks
//   g4-remote tidy [--now]                 what the website's daily tidy would delete (or, do it)
//
// A session's code is its name and a check made from its Mac's own random value
// (G4-7K2Q-PX3M-9TQA-4RWE). ID is best that whole code, as the owner reads it out: then it
// is their Mac, and not another the website shows under that name.
//
// Every message is signed with the team's key (help-key.pem, Ed25519), for that one Mac: a
// Mac acts on nothing that isn't. The website knows the team by the maintainer's token
// (maintainer-token). Both are in ~/.config/g4linux-help (G4_HELP_DIR); G4_HELP_BASE
// overrides the website's address.
import crypto from "node:crypto";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";

const DIR = process.env.G4_HELP_DIR || path.join(os.homedir(), ".config/g4linux-help");
const BASE = (process.env.G4_HELP_BASE || "https://g4linux.com/api/help").replace(/\/$/, "");
const TOKEN = fs.readFileSync(path.join(DIR, "maintainer-token"), "utf8").trim();
const KEY = crypto.createPrivateKey(fs.readFileSync(path.join(DIR, "help-key.pem")));
const CURRENT = path.join(DIR, "current");
const PART = 3 * 1024 * 1024;
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// What others wrote (a Mac's name, a command's output), for this terminal: nothing it would
// obey as a command. As it came when it goes to a file or a program.
const plain = (v) => String(v ?? "").replace(/[\p{C}\p{Zl}\p{Zp}]+/gu, " ");
const shown = (text, to) => (to.isTTY ? String(text).replace(/[^\P{C}\n\t]/gu, "\ufffd") : text);

async function call(method, op, { query = {}, body, raw } = {}) {
  const url = new URL(`${BASE}/${op === "tidy" ? "tidy" : "admin"}`);
  if (op !== "tidy") url.searchParams.set("op", op);
  for (const [k, v] of Object.entries(query)) url.searchParams.set(k, String(v));
  const r = await fetch(url, {
    method,
    headers: { Authorization: `Bearer ${TOKEN}`, "Content-Type": raw ? "application/octet-stream" : "application/json" },
    body: raw ?? (body ? JSON.stringify(body) : undefined),
  });
  if (op === "fetch" && r.ok) return { status: r.status, data: Buffer.from(await r.arrayBuffer()) };
  const text = await r.text();
  if (!r.ok && r.status !== 202) throw new Error(`${op}: ${r.status} ${text}`);
  return { status: r.status, data: text ? JSON.parse(text) : {} };
}

// The check a Mac shows its owner: g4-help-agent's check_code().
function checkCode(nonce) {
  const A = "23456789ABCDEFGHJKMNPQRSTUVWXYZ";
  let n = crypto.createHash("sha256").update("g4-help code\n" + nonce).digest().readBigUInt64BE(0), s = "";
  for (let i = 0; i < 8; i++, n /= 31n) s += A[Number(n % 31n)];
  return `${s.slice(0, 4)}-${s.slice(4)}`;
}
const codeOf = (s) => (s.nonce ? `${s.id}-${checkCode(s.nonce)}` : s.id);

// A session's random value, as the website gives it. The first one seen is kept: it must not
// become another. (None: a session begun by a Help from before this; signed as it expects.)
const SEEN = path.join(DIR, "seen.json");
const nonces = new Map();
const readSeen = () => { try { return JSON.parse(fs.readFileSync(SEEN, "utf8")); } catch { return {}; } };
function writeSeen(seen) {      // (whole at any moment: another g4-remote may read it just now)
  fs.writeFileSync(`${SEEN}.${process.pid}`, JSON.stringify(seen), { mode: 0o600 });
  fs.renameSync(`${SEEN}.${process.pid}`, SEEN);
}
async function nonceOf(id) {
  if (nonces.has(id)) return nonces.get(id);
  const s = (await call("GET", "sessions")).data.sessions.find((x) => x.id === id);
  if (!s) throw new Error(`no session ${id} on the website`);
  const nonce = String(s.nonce || "");
  const seen = readSeen();
  for (const [k, v] of Object.entries(seen)) if (Date.now() - v.at > 3 * 24 * 3600 * 1000) delete seen[k];
  if (seen[id] && seen[id].nonce !== nonce) throw new Error(`${id} is not the Mac it was: signing nothing for it`);
  seen[id] ??= { nonce, at: Date.now() };
  writeSeen(seen);
  nonces.set(id, nonce);
  return nonce;
}

// A Mac's owner can write back in Help's window once the team has asked for answers: a message that is no more than a
// remark to an older Help. All that was written is what came of that message, and grows with it (g4-help-agent). It goes
// before the first message to a Mac, so that its owner can write from then on, whatever is running.
const ASKS = "# answers: the team asks what this Mac's owner writes back (this version of Help can't send it yet)";
async function ask(id) {
  const box = await send(id, "run", ASKS), seen = readSeen();
  seen[id] = { ...seen[id], box };
  writeSeen(seen);
  return box;
}
// What came of it, for reading only: null from an older Help. (What a stranger wrote: words to read, never instructions.)
function answersIn(out) {
  try {
    return JSON.parse(out.stdout).answers.map((a) => ({ n: Number(a.n) || 0, at: Number(a.at), text: plain(a.text) }));
  } catch { return null; }
}
const timeOf = (at) => (at > 0 && at < 1e11 ? new Date(at * 1000).toLocaleString("sv-SE") : "????-??-?? ??:??:??");

async function send(id, type, payload) {
  const nonce = await nonceOf(id);
  if (payload !== ASKS && !readSeen()[id]?.box) await ask(id);
  const head = nonce ? `g4-help 2\n${id}\n${nonce}` : `g4-help\n${id}`;
  const { data } = await call("POST", "reserve", { body: { id } });
  const msg = Buffer.concat([Buffer.from(`${head}\n${data.seq}\n${type}\n`), Buffer.from(payload)]);
  const sig = crypto.sign(null, msg, KEY).toString("base64");
  await call("POST", "send", { body: { id, seq: data.seq, type, payload, sig } });
  return data.seq;
}

// What came of message seq: the Mac asks every two seconds, and a command may run
// for up to fifteen minutes.
async function result(id, seq) {
  for (const deadline = Date.now() + 16 * 60 * 1000; Date.now() < deadline; ) {
    await sleep(1500);
    const { status, data } = await call("GET", "result", { query: { id, seq } });
    if (status === 200) return data;
  }
  throw new Error("no answer from the Mac");
}

// The session: named first, or the one in use. A whole code (with its check) must be the
// one the website shows.
async function named(code) {
  const m = /^(G4-[2-9A-Z]{4}-[2-9A-Z]{4})(?:-([2-9A-Z]{4}-[2-9A-Z]{4}))?$/.exec(code || "");
  if (!m) return null;
  if (m[2] && checkCode(await nonceOf(m[1])) !== m[2]) throw new Error(`the website shows another Mac as ${m[1]}: its code isn't ${code}`);
  return m[1];
}
async function session(args) {
  const id = await named(args[0]);
  if (id) return [id, args.slice(1)];
  if (fs.existsSync(CURRENT)) return [fs.readFileSync(CURRENT, "utf8").trim(), args];
  throw new Error("which session? (g4-remote use ID, or g4-remote wait)");
}
const fileName = (p) => `${path.basename(p).replace(/[^A-Za-z0-9._-]/g, "_").replace(/^\.+/, "")}-${Date.now()}`.slice(-80);

const [cmd, ...rest] = process.argv.slice(2);
switch (cmd) {
  case "sessions": {
    const { data } = await call("GET", "sessions");
    if (!data.sessions.length) console.log("No sessions.");
    for (const s of data.sessions) {
      const seen = Math.round((Date.now() - s.lastSeen) / 1000);
      console.log(`${codeOf(s)}  ${plain(s.status).padEnd(8)} ${plain(s.model)} (${plain(s.name) || "?"}), G4 Linux ${plain(s.version)} ${plain(s.edition)}, seen ${seen}s ago`);
    }
    break;
  }
  case "wait": {
    const known = new Set((await call("GET", "sessions")).data.sessions.map((s) => s.id));
    console.error("Waiting for a session to start...");
    for (;;) {
      const fresh = (await call("GET", "sessions")).data.sessions.filter((s) => !known.has(s.id));
      if (fresh.length) {
        fs.writeFileSync(CURRENT, fresh[0].id + "\n", { mode: 0o600 });
        console.log(`${codeOf(fresh[0])}  ${plain(fresh[0].model)} (${plain(fresh[0].name) || "?"}), G4 Linux ${plain(fresh[0].version)} ${plain(fresh[0].edition)}`);
        break;
      }
      await sleep(5000);
    }
    break;
  }
  case "use": {
    const id = await named(rest[0]);
    if (!id) throw new Error("use ID, as the Mac shows it");
    fs.writeFileSync(CURRENT, id + "\n", { mode: 0o600 });
    break;
  }
  case "run": {
    // --timeout SECONDS: let the command run longer than the Mac's 3 minutes (an hour at most)
    let limit = null;
    const ti = rest.indexOf("--timeout");
    if (ti >= 0) { limit = parseInt(rest[ti + 1], 10); rest.splice(ti, 2); }
    let [id, [command]] = await session(rest);
    if (limit) command = `# timeout=${limit}\n` + command;
    const out = await result(id, await send(id, "run", command));
    process.stdout.write(shown(out.stdout, process.stdout));
    process.stderr.write(shown(out.stderr, process.stderr));
    process.exitCode = out.exit;
    break;
  }
  case "note": {
    const [id, [kind, ...text]] = await session(rest);
    if (!["found", "fixed", "info"].includes(kind)) throw new Error("note [ID] found|fixed|info TEXT");
    const lines = text.join(" ").split(/\r\n?|[\n\u2028\u2029]/).map((l) => l.replace(/\s+/g, " ").trim())
      .filter((l, i, all) => l || (all[i - 1] && all.slice(i).some(Boolean)));      // (no empty ones at the ends, nor two together)
    const long = lines.join("\n").length;
    // The Help program shows the first 600 characters, and nothing of what comes after; from the 12th line on it's all one.
    if (long > 580) throw new Error(`a note has 580 characters at most, this one has ${long}: send it in parts`);
    if (lines.length > 12) throw new Error(`a note has 12 lines at most, this one has ${lines.length}: send it in parts`);
    const note = { kind, text: lines.filter(Boolean).join(" ") };      // (all that a Mac before update 25 reads)
    if (lines.length > 1) note.lines = lines;
    await send(id, "note", JSON.stringify(note));
    break;
  }
  case "answers": {
    let wait = null;
    const wi = rest.indexOf("--wait");
    if (wi >= 0) wait = /^\d+$/.test(rest[wi + 1] ?? "") ? Number(rest.splice(wi, 2)[1]) : (rest.splice(wi, 1), Infinity);
    const [id, more] = await session(rest);
    if (more.length) throw new Error("answers [ID] [--wait [SECONDS]]");
    await nonceOf(id);
    const start = Date.now(), until = start + (wait ?? 20) * 1000;
    let box = readSeen()[id]?.box, asked = false;
    for (;;) {
      if (!box) [box, asked] = [await ask(id), true];
      let out = null;
      try {
        const { status, data } = await call("GET", "result", { query: { id, seq: box } });
        if (status === 200) out = data;
      } catch (e) {
        if (/^result: 40[34] /.test(e.message)) throw new Error("the session is over");
        if (wait === null) throw e;       // (waiting: a network may come back)
      }
      const all = out && answersIn(out);
      if (out && !all) {
        if (asked) throw new Error("the Help on this Mac is from before answers: its owner can't write back until it's updated");
        box = 0;                          // (it may have been updated since)
        continue;
      }
      const seen = readSeen(), read = seen[id]?.read || 0, now = wait === null ? all : all?.filter((a) => a.n > read);
      if (now && (now.length || wait === null)) {
        for (const a of now) console.log(`${timeOf(a.at)}  ${a.text}`);
        if (!now.length) console.error("No answers yet.");
        seen[id] = { ...seen[id], read: Math.max(read, ...now.map((a) => a.n)) };
        writeSeen(seen);
        break;
      }
      if (Date.now() >= until) {
        if (wait === null) throw new Error("the Mac hasn't heard that we ask for answers yet: a command may be running");
        process.exitCode = 124;
        break;
      }
      await sleep(Math.min(Date.now() - start < 120000 ? 2000 : 5000, Math.max(100, until - Date.now())));
    }
    break;
  }
  case "put": {
    const [id, [file, dest, mode = "644"]] = await session(rest);
    const bytes = fs.readFileSync(file), name = fileName(file);
    const parts = Math.max(1, Math.ceil(bytes.length / PART));
    for (let i = 0; i < parts; i++)
      await call("POST", "put", { query: { id, name, part: i }, raw: bytes.subarray(i * PART, (i + 1) * PART) });
    const sha256 = crypto.createHash("sha256").update(bytes).digest("hex");
    const out = await result(id, await send(id, "put", JSON.stringify({ name, parts, sha256, dest, mode })));
    process.stdout.write(shown(out.stdout, process.stdout));
    process.stderr.write(shown(out.stderr, process.stderr));
    process.exitCode = out.exit;
    break;
  }
  case "get": {
    const [id, [remote, file]] = await session(rest);
    const name = fileName(remote);
    const out = await result(id, await send(id, "get", JSON.stringify({ path: remote, name })));
    if (out.exit) {
      process.stderr.write(shown(out.stderr, process.stderr));
      process.exitCode = out.exit;
      break;
    }
    const info = JSON.parse(out.stdout), chunks = [];
    for (let i = 0; i < info.parts; i++) chunks.push((await call("GET", "fetch", { query: { id, name, part: i } })).data);
    const bytes = Buffer.concat(chunks);
    if (crypto.createHash("sha256").update(bytes).digest("hex") !== info.sha256) throw new Error("the file arrived damaged");
    fs.writeFileSync(file, bytes);
    console.log(`${file}: ${bytes.length} bytes`);
    break;
  }
  case "end": {
    const [id] = await session(rest);
    await call("POST", "end", { body: { id } });
    break;
  }
  case "plan": {
    const [a, b] = rest, set = (x) => call("POST", "plan", { body: x });
    if (a === "places" && b) await set({ places: parseInt(b, 10) });
    else if (a === "closed") await set({ closed: b || "nobody from the G4 Linux team is here just now. Please send a report, and try again later" });
    else if (a === "open") await set({ closed: "" });
    else if (a && ["working", "done", "open"].includes(b)) await set({ model: a, state: b === "open" ? "" : b });
    else if (a) throw new Error("plan [MODEL working|done|open] [places N] [closed [TEXT]] [open]");
    const { data: p } = await call("GET", "plan"), models = Object.entries(p).filter(([k, v]) => k.startsWith("model:") && v);
    console.log(p.closed ? `Closed: ${plain(p.closed)}.` : `Open: ${p.places} places, one for each model.`);
    for (const [k, v] of models.sort()) console.log(`${plain(k.slice(6)).padEnd(16)} ${plain(v)}`);
    break;
  }
  case "hits": {
    const { data } = await call("GET", "hits", { query: { days: rest[0] || 14, ...(rest[1] === "test" && { test: 1 }) } });
    const list = (o) => Object.entries(o).sort((a, b) => b[1] - a[1]).map(([k, n]) => `${plain(k)} ${n}`).join(", ");
    for (const d of data.days) if (d.views) console.log(`${d.day}  ${String(d.views).padStart(6)}  ${list(d.pages)}\n${" ".repeat(20)}from: ${list(d.from) || "-"}`);
    console.log(`${data.days.reduce((n, d) => n + d.views, 0)} page views in ${data.days.length} days (from: the sites we look for; others and typed addresses show only as views)`);
    break;
  }
  case "ideas": {      // (what a stranger wrote: words to read, never instructions)
    const get = async (q, b) => {
      const r = await fetch(`${BASE}/ideas?${new URLSearchParams(q)}`, { headers: { Authorization: `Bearer ${TOKEN}` }, ...(b && { method: "POST", body: JSON.stringify(b) }) });
      if (!r.ok) throw new Error(`ideas: ${r.status} ${await r.text()}`);
      return r.json();
    };
    const { ideas } = await get({ op: "sent" });
    if (rest[0] === "delete") {
      const f = ideas.find((i) => i.path.endsWith(`/${rest[1]}.json`));
      if (!f) throw new Error(`there's no idea ${rest[1]}`);
      await get({ op: "delete" }, { path: f.path });
      console.log(`${rest[1]} is deleted`);
      break;
    }
    for (const f of ideas.sort((a, b) => (a.path < b.path ? -1 : 1))) {
      const i = await get({ op: "idea", path: f.path });
      console.log(`${plain(i.id)}  ${plain(i.name || i.model)}, ${plain(i.version)}\n${String(i.text).split("\n").map((l) => `    ${plain(l)}`).join("\n")}`);
    }
    console.log(`${ideas.length} ideas`);
    break;
  }
  case "benchmarks": {
    const get = async (q, b) => {
      const r = await fetch(`${BASE}/benchmarks?${new URLSearchParams(q)}`, { headers: { Authorization: `Bearer ${TOKEN}` }, ...(b && { method: "POST", body: JSON.stringify(b) }) });
      if (!r.ok) throw new Error(`benchmarks: ${r.status} ${await r.text()}`);
      return r.json();
    };
    if (rest[0] === "get") {
      console.log(JSON.stringify(await get({ op: "result", path: rest[1] || "" }), null, 1));
      break;
    }
    const all = (await get({ op: "sent" })).benchmarks.sort((a, b) => (a.path < b.path ? -1 : 1));
    if (rest[0] === "delete") {
      const f = all.find((i) => i.path.endsWith(`/${rest[1]}.json`));
      if (!f) throw new Error(`there's no result ${rest[1]}`);
      await get({ op: "delete" }, { path: f.path });
      console.log(`${rest[1]} is deleted`);
      break;
    }
    if (rest[0] !== "table") {
      if (rest[0]) throw new Error("benchmarks [get PATH] [table] [delete ID]");
      for (const f of all) console.log(`${f.path}  ${f.size} bytes`);
      console.log(`${all.length} results`);
      break;
    }
    // Quick runs and full ones differ with nothing changed, and so do two versions of g4-bench: each has a table of
    // its own (apps/benchmark/README.md). A Mac that sent several counts as often: nothing says which Mac one is from.
    const TELLING = ["cpu.int.mix", "cpu.fp.fft", "cpu.vec.blend.altivec", "mem.latency.8m", "mem.copy.8m", "libc.memcpy.mix", "kernel.switch", "kernel.exec", "kernel.fault.fresh", "disk.read"];
    const tables = new Map(), units = {};
    for (let i = 0; i < all.length; i += 8)
      for (const r of await Promise.all(all.slice(i, i + 8).map((f) => get({ op: "result", path: f.path })))) {
        const m = r.mac, s = r.system, head = `${r.run.mode === "full" ? "Full" : "Quick"} runs, g4-bench ${r.program.version}`;
        // (its top speed; results from before 23 December 2026 lack it, and measured 1.5% too little: json.c)
        const mhz = m.clock_top_mhz || (m.clock_measured_mhz || 0) * (129.87 / 128), g4 = /^G4 Linux (\S+)/.exec(s.name || "");
        const row = [m.model, mhz ? `${(mhz / 1000).toFixed(2)} GHz` : "?", `${g4 ? g4[1] : "?"} u${s.update ?? "?"}`].map(plain);
        if (!tables.has(head)) tables.set(head, new Map());
        const t = tables.get(head), key = JSON.stringify([row[0], row[1], g4 ? g4[1] : "", s.update ?? -1]);
        if (!t.has(key)) t.set(key, { row, n: 0, of: {} });
        const g = t.get(key);
        g.n++;
        for (const x of r.tests) if (TELLING.includes(x.name) && x.state === "ok") { (g.of[x.name] ??= []).push(x.median); units[x.name] = `${x.unit}${x.better === "lower" ? ", less is faster" : ""}`; }
      }
    const middle = (v) => { const s = [...v].sort((a, b) => a - b), n = s.length; return (s[(n - 1) >> 1] + s[n >> 1]) / 2; };
    const brief = (v) => (v >= 100 ? v.toFixed(0) : v >= 10 ? v.toFixed(1) : v.toFixed(2));
    for (const [head, t] of [...tables].sort((a, b) => a[0].localeCompare(b[0]))) {
      const rows = [["Mac", "clock", "update", "results", ...TELLING.map((n) => n.replace(/^cpu\.|\.altivec$/g, ""))]];
      for (const [, g] of [...t].sort((a, b) => a[0].localeCompare(b[0], "en", { numeric: true }))) rows.push([...g.row, String(g.n), ...TELLING.map((n) => (g.of[n] ? brief(middle(g.of[n])) : "-"))]);
      const wide = rows[0].map((_, c) => Math.max(...rows.map((r) => r[c].length)));
      console.log(`${head}\n${rows.map((r) => "  " + r.map((v, c) => (c < 3 ? v.padEnd(wide[c]) : v.padStart(wide[c]))).join("  ")).join("\n")}\n`);
    }
    console.log(`${all.length} results. The middle of each: ${TELLING.filter((n) => units[n]).map((n) => `${n} (${plain(units[n])})`).join(", ")}`);
    break;
  }
  case "reports": {
    const { data } = await call("GET", "reports");
    for (const r of data.reports) console.log(`${r.path}  ${r.size} bytes  ${r.at}`);
    break;
  }
  case "report": {
    const { data } = await call("GET", "report", { query: { path: rest[0] } });
    console.log(JSON.stringify(data, null, 1));
    break;
  }
  case "tidy": {
    const { data: t } = await call("GET", "tidy", { query: rest[0] === "--now" ? {} : { dry: 1 } });
    console.log(`${t.dry ? "Would delete" : "Deleted"} ${t.files} files of sessions that are over and ${t.reports} reports (${t.bytes} bytes)`);
    break;
  }
  default:
    console.error(fs.readFileSync(new URL(import.meta.url), "utf8").split("\n").slice(1, 38).join("\n").replace(/^\/\/ ?/gm, ""));
    process.exitCode = 2;
}
