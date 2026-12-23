// POST: a Mac starts a help session (its owner pressed Start). DELETE ?id=: it ends it.
import { db, json, body, handle, sessionId, secret, hash, machine, macSession, forget, limited, sender, tidySessions, sessionSeconds, noPlace, HttpError } from "../../lib/help.js";

export const POST = handle(async (request) => {
  // (Each sender first: one who asks too often doesn't use up everyone's.)
  const who = sender(request);
  if (who) await limited(`sessions:${who}`, 6, 3600, { strict: true });
  await limited("sessions", 30, 3600, { strict: true });
  const live = await tidySessions(3).catch((e) => (console.error("tidy:", e.message), []));
  const b = await body(request, 4096);
  const r = db(), mac = machine(b);
  const why = await noPlace(mac, live);
  if (why) throw new HttpError(409, why);
  // The Mac's own random value, part of what the team signs (g4-help-agent): kept for the
  // team to read, and given back so the Mac knows it was. Older Macs send none.
  const nonce = typeof b.nonce === "string" && /^[A-Za-z0-9_-]{22}$/.test(b.nonce) ? b.nonce : "";
  const s = secret(), now = Date.now(), seconds = sessionSeconds(b);
  for (let tries = 0; tries < 5; tries++) {
    const id = sessionId(), key = `help:s:${id}`;
    if (!(await r.hsetnx(key, "id", id))) continue;
    const expires = now + seconds * 1000;
    await r.hset(key, { secretHash: hash(s), created: now, expires, lastSeen: now, teamSeen: 0, status: "waiting", nonce, ...mac });
    await r.expire(key, seconds);
    await r.zadd("help:sessions", { score: now, member: id });
    return json({ id, secret: s, expires, nonce });
  }
  throw new HttpError(503, "try again");
});

export const DELETE = handle(async (request) => {
  const id = new URL(request.url).searchParams.get("id");
  await macSession(request, id);
  await forget(id);
  return json({ ended: true });
});
