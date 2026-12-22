// GET: files whose session is over go, once a day (vercel.json's crons), and reports older
// than G4_HELP_REPORT_DAYS if that is set. (A session that ends takes its own files with it;
// this is for those that ended without: a Mac switched off for good, a request that failed.)
// By Vercel's cron, with CRON_SECRET; or by the team (g4-remote tidy), with ?dry=1 to only
// say what would go.
import crypto from "node:crypto";
import { json, handle, maintainer, tidyFiles } from "../../lib/help.js";

export const GET = handle(async (request) => {
  const said = Buffer.from(request.headers.get("authorization") || ""), want = Buffer.from(`Bearer ${process.env.CRON_SECRET || ""}`);
  const cron = Boolean(process.env.CRON_SECRET) && said.length === want.length && crypto.timingSafeEqual(said, want);
  if (!cron) maintainer(request);
  return json(await tidyFiles({ dry: new URL(request.url).searchParams.get("dry") === "1" }));
});
