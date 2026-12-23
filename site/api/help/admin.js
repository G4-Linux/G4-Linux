// The G4 Linux team's side (scripts/g4-remote.mjs), with the maintainer's token:
//   GET  ?op=sessions                          the sessions running now
//   POST ?op=reserve {id}                      the next message's number, to sign
//   POST ?op=send {id, seq, type, payload, sig}   a signed message: run, note, put or get
//   GET  ?op=result&id=&seq=                   what came of it, once the Mac has said
//   POST ?op=end {id}                          end a session
//   POST ?op=put&id=&name=&part=N  (bytes)     a part of a file for the Mac
//   GET  ?op=fetch&id=&name=&part=N            a part of a file from the Mac
//   GET  ?op=plan                              which models are worked on or done, the places, closed
//   POST ?op=plan {model, state} or {places} or {closed}   change that ("" takes it away)
//   GET  ?op=hits&days=N                       how often the website's pages were opened (lib/hits.js)
//   GET  ?op=reports                           the reports received
//   GET  ?op=report&path=                      one of them
import { db, json, body, bytes, handle, maintainer, session, store, validName, part, sessionTtl, tidySessions, validModel, plain, PLACES, HttpError } from "../../lib/help.js";
import { hits } from "../../lib/hits.js";

const TYPES = ["run", "note", "put", "get"];

// The Mac shows its owner whether the team is there: when it last heard from them.
async function seen(meta) {
  const now = Date.now();
  if (now - Number(meta.teamSeen) > 10000) await db().hset(`help:s:${meta.id}`, { teamSeen: now });
}

export const GET = handle(async (request) => {
  maintainer(request);
  const q = new URL(request.url).searchParams;
  const r = db();
  switch (q.get("op")) {
    case "sessions": {
      const sessions = await tidySessions();
      for (const m of sessions) delete m.secretHash;
      return json({ sessions });
    }
    case "result": {
      const meta = await session(q.get("id"));
      await seen(meta);
      const out = await r.hget(`help:s:${meta.id}:out`, String(Number(q.get("seq"))));
      return out ? json(out) : json({ pending: true }, 202);
    }
    case "fetch": {
      const meta = await session(q.get("id"));
      if (!validName(q.get("name"))) throw new HttpError(400, "bad name");
      const stream = await store().get(`files/${meta.id}/out/${q.get("name")}/${part(q)}`);
      if (!stream) throw new HttpError(404, "no such part");
      return new Response(stream, { headers: { "Content-Type": "application/octet-stream", "Cache-Control": "no-store" } });
    }
    case "plan":
      return json({ places: PLACES, ...((await r.hgetall("help:plan")) || {}) });
    case "hits":
      return json({ days: await hits(Math.min(400, Math.max(1, Number(q.get("days")) || 14)), r, q.get("test") ? "hits-test" : "hits") });
    case "reports":
      return json({ reports: await store().list("reports/") });
    case "report": {
      const path = q.get("path") || "";
      if (!/^reports\/[0-9-]+\/R-[0-9-]+-[0-9a-f]+\.json$/.test(path)) throw new HttpError(400, "not a report");
      const stream = await store().get(path);
      if (!stream) throw new HttpError(404, "no such report");
      return new Response(stream, { headers: { "Content-Type": "application/json", "Cache-Control": "no-store" } });
    }
  }
  throw new HttpError(400, "unknown op");
});

export const POST = handle(async (request) => {
  maintainer(request);
  const q = new URL(request.url).searchParams;
  const op = q.get("op");
  const r = db();
  if (op === "put") {
    const meta = await session(q.get("id"));
    if (!validName(q.get("name"))) throw new HttpError(400, "bad name");
    await store().put(`files/${meta.id}/in/${q.get("name")}/${part(q)}`, await bytes(request));
    await seen(meta);
    return json({ ok: true });
  }
  const b = await body(request, 128 * 1024);
  if (op === "plan") {
    if ("model" in b) {
      if (!validModel(b.model) || !["working", "done", ""].includes(b.state)) throw new HttpError(400, "model, and state: working, done or nothing");
      await r.hset("help:plan", { [`model:${b.model}`]: b.state });
    } else if ("places" in b) {
      if (!Number.isInteger(b.places) || b.places < 1 || b.places > 50) throw new HttpError(400, "places: 1 to 50");
      await r.hset("help:plan", { places: b.places });
    } else if (typeof b.closed === "string") {
      await r.hset("help:plan", { closed: plain(b.closed).slice(0, 199) });
    } else throw new HttpError(400, "model and state, places, or closed");
    return json({ ok: true });
  }
  const meta = await session(b.id);
  await seen(meta);
  const key = `help:s:${meta.id}`;
  switch (op) {
    case "reserve": {
      const seq = await r.incr(`${key}:seq`);
      await r.expire(`${key}:seq`, sessionTtl(meta));
      return json({ seq });
    }
    case "send": {
      if (!TYPES.includes(b.type)) throw new HttpError(400, `type: ${TYPES.join(", ")}`);
      if (typeof b.payload !== "string" || typeof b.sig !== "string") throw new HttpError(400, "payload and sig");
      if (b.payload.length > 96 * 1024) throw new HttpError(413, "too large: send a file with put");
      const m = { seq: Number(b.seq), type: b.type, payload: b.payload, sig: b.sig.slice(0, 200), at: Date.now() };
      if (b.type === "get") {      // the file the Mac may then send (api/help/file.js)
        let name;
        try { name = JSON.parse(b.payload).name; } catch {}
        if (!validName(name)) throw new HttpError(400, "bad name");
        await r.hset(`${key}:asked`, { [name]: 1 });
        await r.expire(`${key}:asked`, sessionTtl(meta));
      }
      await r.rpush(`${key}:msg`, m);
      await r.expire(`${key}:msg`, sessionTtl(meta));
      if (meta.status === "waiting") await r.hset(key, { status: "working" });
      return json({ ok: true });
    }
    case "end":
      await r.hset(key, { status: "ended" });
      return json({ ok: true });
  }
  throw new HttpError(400, "unknown op");
});
