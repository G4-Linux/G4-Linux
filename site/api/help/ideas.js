// The Ideas page of Help Improve G4 Linux (help/g4-idea is the Mac's side):
//   GET                          the ideas the team has written up (lib/ideas.js), and how many like each
//   POST {text, model, ...}      an idea, for the team alone: kept in the private store, never shown by itself
//   POST {like: ID}              "I'd like this too"
//   GET  ?op=sent, ?op=idea&path=   the ideas sent in, for the team (scripts/g4-remote.mjs ideas)
//   POST ?op=delete {path}       one of them goes (g4-remote ideas delete ID)
// Nothing about the sender is kept with an idea: only the Mac's model and its G4 Linux.
import crypto from "node:crypto";
import { db, hasDb, json, body, handle, machine, maintainer, limited, sender, plain, store, HttpError } from "../../lib/help.js";
import { IDEAS } from "../../lib/ideas.js";

const MOST = 2000;
const PATH = /^ideas\/[0-9-]{10}\/I-[0-9-]{10}-[0-9a-f]{8}\.json$/;

async function likes() {
  if (!hasDb()) return {};
  try {
    return (await db().hgetall("help:likes")) || {};
  } catch (e) {
    console.error("likes skipped:", e.message);
    return {};
  }
}

export const GET = handle(async (request) => {
  const q = new URL(request.url).searchParams;
  if (q.get("op") === "sent") {
    maintainer(request);
    return json({ ideas: await store().list("ideas/") });
  }
  if (q.get("op") === "idea") {
    maintainer(request);
    const path = q.get("path") || "";
    if (!PATH.test(path)) throw new HttpError(400, "not an idea");
    const stream = await store().get(path);
    if (!stream) throw new HttpError(404, "no such idea");
    return new Response(stream, { headers: { "Content-Type": "application/json", "Cache-Control": "no-store" } });
  }
  const n = await likes();
  return json({ ideas: IDEAS.map((i) => ({ ...i, likes: Math.max(0, Number(n[i.id]) || 0) })) });
});

export const POST = handle(async (request) => {
  if (new URL(request.url).searchParams.get("op") === "delete") {
    maintainer(request);
    const { path } = await body(request, 1024);
    if (!PATH.test(path || "")) throw new HttpError(400, "not an idea");
    await store().del([path]);
    return json({ deleted: path });
  }
  const who = sender(request), b = await body(request, 16 * 1024);
  if (b.like !== undefined) {
    const idea = IDEAS.find((i) => i.id === b.like);
    if (!idea) throw new HttpError(404, "that idea isn't on the list any more");
    if (who) await limited(`likes:${who}`, 20, 3600);
    await limited("likes", 120, 60);
    return json({ id: idea.id, likes: await db().hincrby("help:likes", idea.id, 1) });
  }
  if (who) await limited(`ideas:${who}`, 5, 3600);
  await limited("ideas", 20, 60);
  const text = String(b.text || "").split(/\r?\n/).map((l) => plain(l).trimEnd()).join("\n").trim();
  if (text.length < 5) throw new HttpError(400, "there's nothing in it yet");
  if (text.length > MOST) throw new HttpError(413, `it's too long: ${MOST} characters at most`);
  const day = new Date().toISOString().slice(0, 10), id = `I-${day}-${crypto.randomBytes(4).toString("hex")}`;
  await store().put(`ideas/${day}/${id}.json`, JSON.stringify({ id, received: new Date().toISOString(), ...machine(b), text }), "application/json");
  return json({ id });
});
