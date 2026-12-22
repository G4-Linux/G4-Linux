// A file on its way, in parts, for a Mac in a session:
//   GET  ?id=&name=&part=N   a part of a file the team is sending it (put)
//   POST ?id=&name=&part=N   a part of a file the team asked it for (get)
// Only a file the team asked for is taken, and so many bytes in a session: anyone can start
// a session, and this is no place to keep things. (Refused with 409 or 413: a Mac takes 403
// and 404 to mean that its session is over.)
// The team's signed message names the file and its SHA-256, which the Mac checks.
import { db, json, bytes, handle, macSession, sessionTtl, store, validName, part, SESSION_BYTES, HttpError } from "../../lib/help.js";

function where(q) {
  const id = q.get("id"), name = q.get("name");
  if (!validName(name)) throw new HttpError(400, "bad name");
  return { id, name, part: part(q) };
}

export const GET = handle(async (request) => {
  const f = where(new URL(request.url).searchParams);
  await macSession(request, f.id);
  const stream = await store().get(`files/${f.id}/in/${f.name}/${f.part}`);
  if (!stream) throw new HttpError(404, "no such part");
  return new Response(stream, { headers: { "Content-Type": "application/octet-stream", "Cache-Control": "no-store" } });
});

export const POST = handle(async (request) => {
  const f = where(new URL(request.url).searchParams);
  const meta = await macSession(request, f.id);
  const r = db(), key = `help:s:${f.id}`;
  if (!(await r.hget(`${key}:asked`, f.name))) throw new HttpError(409, "the team didn't ask for that file");
  const data = await bytes(request);
  const total = await r.incrby(`${key}:bytes`, data.length);
  await r.expire(`${key}:bytes`, sessionTtl(meta));
  if (total > SESSION_BYTES) throw new HttpError(413, "too much for one session");
  await store().put(`files/${f.id}/out/${f.name}/${f.part}`, data);
  return json({ ok: true });
});
