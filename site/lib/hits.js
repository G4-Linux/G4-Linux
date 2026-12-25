// How often each page of g4linux.com is opened, and which site its visitors came from: a number for
// each day, page and site's name, in the Redis database that help sessions use. That is all: no
// address, no browser, no cookie, no script in the page, nothing that tells one visitor from another.
//
// Each page ends with a picture of one dot, /api/page: asking for it counts the page (its own address is
// the request's Referer). For a visitor from a site in SITES, vercel.json's headers have the browser ask for
// /api/page?from=SITE as well. Nothing waits for either. Robots don't fetch pictures, and those that say
// what they are aren't counted. Views are gathered for a moment and written together, so that a busy
// day costs the database little: help sessions need it more than this does.
import { Redis } from "@upstash/redis";

export const PAGES = ["/", "/technical", "/steps", "/speed", "/speed/web", "/speed/apps", "/speed/utilities", "/speed/windows", "/speed/disk", "/pictures", "/releases"];
// (vercel.json has a rule for each: site-hits.mjs compares them)
export const SITES = ["macrumors.com", "youtube.com", "github.com", "google", "duckduckgo.com", "bing.com", "reddit.com", "news.ycombinator.com", "facebook.com", "x.com"];
const OURS = /^(www\.)?g4linux\.com$|^g4-linux\.vercel\.app$/;
const ROBOT = /bot|crawl|spider|slurp|preview|scan|monitor|headless|lighthouse|facebookexternalhit|embedly|curl|wget|python|java\/|okhttp|go-http|node|axios|undici|libwww|ruby|perl|php/i;
const KEEP = 400 * 86400, MOST = 20000;       // days a number is kept; writes a day from one server at most

export const day = (now = Date.now()) => new Intl.DateTimeFormat("en-CA", { timeZone: "Pacific/Auckland" }).format(now);

// What a request for /api/page counts as, {key, field}, or null.
export function view(request, now = Date.now()) {
  const h = request.headers, u = new URL(request.url), agent = h.get("user-agent") || "";
  let from; try { from = new URL(h.get("referer")); } catch { return null; }
  if (!agent || ROBOT.test(agent) || from.hostname !== u.hostname) return null;
  const page = from.pathname.length > 1 ? from.pathname.replace(/\/$/, "") : "/", site = u.searchParams.get("from");
  if (site === null ? !PAGES.includes(page) : !SITES.includes(site)) return null;
  return { key: `${OURS.test(u.hostname) ? "hits" : "hits-test"}:${day(now)}`, field: site === null ? page : `from ${site}` };
}

let waiting = new Map(), writing = null, redis, kept = new Set(), today = "", writes = 0;
const database = () => redis ??= new Redis({
  url: process.env.KV_REST_API_URL || process.env.UPSTASH_REDIS_REST_URL,
  token: process.env.KV_REST_API_TOKEN || process.env.UPSTASH_REDIS_REST_TOKEN,
});

async function write(after) {
  await new Promise((done) => setTimeout(done, after));
  const now = waiting; waiting = new Map(); writing = null;
  if (today !== day()) { today = day(); writes = 0; kept = new Set(); }
  if ((writes += now.size) > MOST) return;
  const p = database().pipeline();
  for (const [k, n] of now) {
    const [key, field] = k.split("\n");
    p.hincrby(key, field, n);
    if (!kept.has(key)) { kept.add(key); p.expire(key, KEEP); }
  }
  await p.exec();
}

// Counts it. The promise is done when it's written.
export function count({ key, field }, after = 250) {
  const k = `${key}\n${field}`;
  waiting.set(k, (waiting.get(k) || 0) + 1);
  return writing ??= write(after).catch(() => {});
}

// The last days, newest first: [{day, views, pages: {"/": 3}, from: {"macrumors.com": 2}}].
export async function hits(days = 14, r = database(), prefix = "hits", now = Date.now()) {
  const list = [...new Set(Array.from({ length: days }, (_, i) => day(now - i * 86400000)))];
  const p = r.pipeline(); for (const d of list) p.hgetall(`${prefix}:${d}`);
  return (await p.exec()).map((all, i) => {
    const out = { day: list[i], views: 0, pages: {}, from: {} };
    for (const [field, n] of Object.entries(all || {})) {
      if (field.startsWith("from ")) out.from[field.slice(5)] = Number(n);
      else { out.pages[field] = Number(n); out.views += Number(n); }
    }
    return out;
  });
}
