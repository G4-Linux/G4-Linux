// POST: a Mac sends a hardware report, and the answers to Help Improve G4 Linux's
// checks. Kept in a private Blob store for the G4 Linux team; nothing about the sender
// (such as their address) is kept with it. How long they're kept: G4_HELP_REPORT_DAYS
// (api/help/tidy.js); without it, until the team deletes them.
import crypto from "node:crypto";
import { json, body, handle, machine, limited, sender, plain, store } from "../../lib/help.js";

export const POST = handle(async (request) => {
  const who = sender(request);
  if (who) await limited(`reports:${who}`, 10, 3600);
  await limited("reports", 30, 60);
  const b = await body(request, 1024 * 1024);
  const answers = {};
  for (const [k, v] of Object.entries(b.answers || {}).slice(0, 40))
    answers[plain(k).slice(0, 40)] = plain(v).slice(0, 600);
  const id = `R-${new Date().toISOString().slice(0, 10)}-${crypto.randomBytes(4).toString("hex")}`;
  const report = { id, received: new Date().toISOString(), ...machine(b), answers, report: String(b.report || "").slice(0, 900 * 1024) };
  await store().put(`reports/${id.slice(2, 12)}/${id}.json`, JSON.stringify(report), "application/json");
  return json({ id });
});
