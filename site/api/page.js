// The dot at the end of each page: asking for it counts the page (lib/hits.js). It comes whatever happens.
import { view, count } from "../lib/hits.js";

const DOT = Buffer.from("R0lGODlhAQABAIAAAAAAAP///yH5BAEAAAAALAAAAAABAAEAAAIBRAA7", "base64");

export async function GET(request) {
  try { const v = view(request); if (v) await count(v); } catch { /* the page matters, not the number */ }
  return new Response(DOT, { headers: { "Content-Type": "image/gif", "Cache-Control": "no-store" } });
}
