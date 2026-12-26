// G4 Linux's help service, shared by api/help/*: the reports Macs send, and the remote
// help sessions their owners start.
//
// A session: the Mac (g4-help-agent, as root, started by its owner in Help Improve G4
// Linux) starts one and gets an id and a secret; it then asks every few seconds for new
// messages, acts on the ones signed with the G4 Linux team's key (Ed25519; the key is
// in the Mac's package, the website never has it) and posts what came of each. The team
// (scripts/g4-remote.mjs) sees the sessions, sends signed messages and reads the output.
// Messages: run (a command), note (what was found or fixed, shown to the Mac's owner),
// put (a file for the Mac, in parts) and get (a file from it). A session lasts four
// hours unless its Mac asks for longer (its owner's /etc/g4linux/help.conf), 48 at most,
// and everything kept for it goes with it.
//
// Live sessions are kept in Redis (Upstash); reports, and files on their way, in a
// private Blob store.
import crypto from "node:crypto";
import { Redis } from "@upstash/redis";
import * as blob from "@vercel/blob";

export const SESSION_SECONDS = 4 * 3600;
export const MAX_SESSION_SECONDS = 48 * 3600;
// How long a session asks to last: {hours} from its Mac, 1 to 48; four hours otherwise.
export function sessionSeconds(b) {
  const h = Number(b && b.hours);
  return Number.isFinite(h) && h >= 1 ? Math.min(Math.round(h * 3600), MAX_SESSION_SECONDS) : SESSION_SECONDS;
}
// What is left of a session (its messages and results live as long as it does).
export function sessionTtl(meta) {
  const left = Math.ceil((Number(meta.expires) - Date.now()) / 1000);
  return Number.isFinite(left) ? Math.max(60, Math.min(left, MAX_SESSION_SECONDS)) : SESSION_SECONDS;
}
// A file moves in parts no bigger than this: a function's request is at most 4.5 MB.
export const PART_BYTES = 3 * 1024 * 1024;
// All that one session's Mac may send as files.
export const SESSION_BYTES = 256 * 1024 * 1024;
const MAX_BODY = 1024 * 1024;

let redis;
// Whether the Redis database (Upstash) is connected: help sessions need it; reports don't.
export const hasDb = () => Boolean(process.env.KV_REST_API_URL || process.env.UPSTASH_REDIS_REST_URL);
export function db() {
  if (!hasDb()) throw new HttpError(503, "G4 Linux's help sessions aren't open yet: try again later");
  redis ??= new Redis({
    url: process.env.KV_REST_API_URL || process.env.UPSTASH_REDIS_REST_URL,
    token: process.env.KV_REST_API_TOKEN || process.env.UPSTASH_REDIS_REST_TOKEN,
  });
  return redis;
}

// Private files: Vercel Blob. (scripts/tests/help-server.mjs swaps in a folder.)
let files = {
  async put(path, body, type = "application/octet-stream") {
    await blob.put(path, body, { access: "private", contentType: type, addRandomSuffix: false, allowOverwrite: true });
  },
  async get(path) {
    const got = await blob.get(path, { access: "private", useCache: false });
    return got && got.statusCode === 200 ? got.stream : null;
  },
  async list(prefix) {
    const out = [];
    let cursor;
    do {
      const r = await blob.list({ prefix, cursor, limit: 1000 });
      out.push(...r.blobs.map((b) => ({ path: b.pathname, size: b.size, at: b.uploadedAt })));
      cursor = r.hasMore ? r.cursor : undefined;
    } while (cursor);
    return out;
  },
  async del(paths) {
    if (paths.length) await blob.del(paths);
  },
};
export const store = () => files;
// (Vercel takes at most 1,000 at a time; a Mac that was worked on for two days can have more.)
export async function removeFiles(paths) {
  for (let i = 0; i < paths.length; i += 500) await files.del(paths.slice(i, i + 500));
}
export function useFiles(f) {
  files = f;
}

export function json(body, status = 200) {
  return new Response(JSON.stringify(body), {
    status,
    headers: { "Content-Type": "application/json", "Cache-Control": "no-store" },
  });
}

export async function body(request, limit = MAX_BODY) {
  const text = await request.text();
  if (text.length > limit) throw new HttpError(413, "too large");
  try {
    return JSON.parse(text || "{}");
  } catch {
    throw new HttpError(400, "not JSON");
  }
}

export async function bytes(request, limit = PART_BYTES) {
  const b = Buffer.from(await request.arrayBuffer());
  if (b.length > limit) throw new HttpError(413, "too large");
  return b;
}

export class HttpError extends Error {
  constructor(status, message) {
    super(message);
    this.status = status;
  }
}

export function handle(fn) {
  return async (request) => {
    try {
      return await fn(request);
    } catch (e) {
      if (e instanceof HttpError) return json({ error: e.message }, e.status);
      console.error(e);
      return json({ error: "something went wrong" }, 500);
    }
  };
}

// Who is asking, for limited(): Vercel's word for the sender's address, never kept as it is
// (hashed with a secret, and gone from Redis within two of limited()'s periods). "" elsewhere.
export function sender(request) {
  const ip = request.headers.get("x-real-ip") || "";
  return ip && crypto.createHmac("sha256", process.env.G4_HELP_MAINTAINER_TOKEN || "-").update(ip).digest("hex").slice(0, 24);
}

// At most `limit` of something in each `seconds`: across everyone, or for one sender if
// `what` names them. Counted in Redis; without it (or if it fails), nothing is held back: a
// report still arrives. {strict}: then nothing is let through.
export async function limited(what, limit, seconds, { strict = false } = {}) {
  if (!hasDb() && !strict) return;
  const key = `help:limit:${what}:${Math.floor(Date.now() / 1000 / seconds)}`;
  let n;
  try {
    n = await db().incr(key);
    if (n === 1) await db().expire(key, seconds * 2);
  } catch (e) {
    if (strict) throw e;
    console.error("rate limit skipped:", e.message);
    return;
  }
  if (n > limit) throw new HttpError(429, "busy: try again soon");
}

// A session's id: easy to read out ("G4-7K2Q-PX3M"), from an alphabet without 0/O, 1/I/L.
const ALPHABET = "23456789ABCDEFGHJKMNPQRSTUVWXYZ";
export function sessionId() {
  let s = "";
  for (const b of crypto.randomBytes(8)) s += ALPHABET[b % ALPHABET.length];
  return `G4-${s.slice(0, 4)}-${s.slice(4)}`;
}
export const validId = (id) => typeof id === "string" && /^G4-[2-9A-HJKMNP-Z]{4}-[2-9A-HJKMNP-Z]{4}$/.test(id);
export const validName = (n) => typeof n === "string" && /^[A-Za-z0-9._-]{1,80}$/.test(n) && !n.startsWith(".");
export function part(q) {
  const p = Number(q.get("part"));
  if (!Number.isInteger(p) || p < 0 || p > 999) throw new HttpError(400, "part 0 to 999");
  return String(p).padStart(3, "0");
}

export const secret = () => crypto.randomBytes(32).toString("base64url");
export const hash = (s) => crypto.createHash("sha256").update(String(s)).digest("hex");

function bearer(request) {
  const h = request.headers.get("authorization") || "";
  return h.startsWith("Bearer ") ? h.slice(7) : "";
}
function same(a, b) {
  const x = Buffer.from(String(a)), y = Buffer.from(String(b));
  return x.length === y.length && crypto.timingSafeEqual(x, y);
}

// A session is a Redis hash (help:s:ID): fields are set one at a time, so the Mac's
// "last seen" and the team's "ended" never overwrite each other.
export async function session(id) {
  if (!validId(id)) throw new HttpError(404, "no such session");
  const meta = await db().hgetall(`help:s:${id}`);
  if (!meta || !meta.id) throw new HttpError(404, "no such session");
  return meta;
}

// The Mac's own requests: its session's secret.
export async function macSession(request, id) {
  const meta = await session(id);
  if (!same(hash(bearer(request)), meta.secretHash)) throw new HttpError(403, "not this session's");
  return meta;
}

// The G4 Linux team's requests: the maintainer's token (an environment variable).
export function maintainer(request) {
  const want = process.env.G4_HELP_MAINTAINER_TOKEN || "";
  if (!want || !same(bearer(request), want)) throw new HttpError(403, "not the G4 Linux team");
}

// Everything a session keeps, gone: when the Mac or the team ends it, or its time is up.
export async function forget(id) {
  const r = db();
  await r.del(`help:s:${id}`, `help:s:${id}:msg`, `help:s:${id}:seq`, `help:s:${id}:out`, `help:s:${id}:asked`, `help:s:${id}:bytes`);
  await removeFiles((await store().list(`files/${id}/`)).map((f) => f.path));
  await r.zrem("help:sessions", id);      // (last: if a step fails, tidySessions finds it again)
}

// Sessions whose time was up with nobody to end them (a Mac that was switched off): Redis has
// let go of them, and their files go now. Returns the sessions still running, as they are.
export async function tidySessions(most = 20) {
  const r = db(), live = [];
  for (const id of await r.zrange("help:sessions", 0, -1)) {
    const m = await r.hgetall(`help:s:${id}`);
    if (m && m.id) live.push(m);
    else if (most-- > 0) await forget(id).catch((e) => console.error("forget:", e.message));      // (tried again next time; the others are listed all the same)
  }
  return live;
}

// What the daily tidy (api/help/tidy.js) takes away: files whose session is over, and, if
// G4_HELP_REPORT_DAYS says for how long they're kept, older reports. {dry}: only says which.
export async function tidyFiles({ dry = false, now = Date.now() } = {}) {
  const live = new Set((dry ? await liveSessions() : await tidySessions(1000)).map((m) => m.id));
  const old = (await store().list("files/")).filter((f) => !live.has(f.path.split("/")[1]) && now - new Date(f.at) > 3600 * 1000);
  const days = Number(process.env.G4_HELP_REPORT_DAYS);
  const reports = days >= 1 ? (await store().list("reports/")).filter((f) => now - new Date(f.at) > days * 86400 * 1000) : [];
  const paths = [...old, ...reports].map((f) => f.path);
  if (!dry) await removeFiles(paths);
  return { dry, files: old.length, reports: reports.length, bytes: [...old, ...reports].reduce((n, f) => n + f.size, 0) };
}
async function liveSessions() {
  const r = db(), live = [];
  for (const id of await r.zrange("help:sessions", 0, -1)) {
    const m = await r.hgetall(`help:s:${id}`);
    if (m && m.id) live.push(m);
  }
  return live;
}

// One Mac of each kind is enough: what's found on it goes to all of them with Software Update,
// and an owner whose Mac isn't needed shouldn't wait for hours. So a Mac that wants to start a
// session is told so when another of its model is connected, when the team works on that model
// or has been through it, when every place is taken, or when nobody is there. Its Help app shows
// the sentence as it is (200 characters at most). The team's side is help:plan, a hash:
// "model:PowerBook5,6" ("working" or "done"), "places" and "closed" (g4-remote plan).
export const PLACES = 5;
const HERE = 10 * 60 * 1000;     // a Mac not heard from for longer than this holds nobody up
export const validModel = (m) => typeof m === "string" && /^[\w ,.-]{1,40}$/.test(m);
export async function noPlace(mac, live, now = Date.now()) {
  const plan = (await db().hgetall("help:plan")) || {};
  if (plan.closed) return String(plan.closed);
  const here = live.filter((m) => m.status !== "ended" && now - Number(m.lastSeen) < HERE);
  const state = mac.model && plan[`model:${mac.model}`], what = (mac.name || mac.model).slice(0, 60);
  if (state === "done") return `we've been through another ${what} by now, and what we found comes with Software Update. You needn't connect, but a report still helps`;
  // (Two Power Macs of one model can have different graphics cards: three of those.)
  const same = here.filter((m) => mac.model && m.model === mac.model).length;
  if (state === "working" || same >= (/^PowerMac3,/.test(mac.model) ? 3 : 1))
    return `we're already working on another ${what}. What we find comes to all of them with Software Update, so you needn't connect. A report still helps`;
  if (here.length >= (Number(plan.places) || PLACES)) return "all our places are taken just now. Please try again later, or send a report: that helps too";
  return "";
}

// Text from a Mac, or from anyone, on one line and with nothing in it that a terminal obeys
// or that turns its direction round.
export const plain = (v) => String(v).replace(/[\p{C}\p{Zl}\p{Zp}]+/gu, " ");

// What a Mac may say about itself, kept short.
export function machine(b) {
  const clip = (v, n = 80) => (typeof v === "string" ? plain(v).slice(0, n) : "");
  return { model: clip(b.model, 40), name: clip(b.name), version: clip(b.version, 20), edition: clip(b.edition, 20) };
}
