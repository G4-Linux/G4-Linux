// Results of Benchmark, from owners who chose to send one (apps/benchmark/g4-bench-send is the
// Mac's side), for a record of how fast each kind of G4 is and whether updates help:
//   POST {...}                   a result: its fields are checked one by one, and any other is left out
//   GET  ?op=sent, ?op=result&path=   the results, for the team (scripts/g4-remote.mjs benchmarks)
//   POST ?op=delete {path}       one of them goes, as its owner asked (g4-remote benchmarks delete ID)
// Nothing about the sender is kept with a result, and nothing in it says which Mac it was. They stay
// until the team deletes them: the daily tidy (tidy.js) doesn't touch them.
import crypto from "node:crypto";
import { json, body, handle, maintainer, limited, sender, store, HttpError } from "../../lib/help.js";

const MOST = 160 * 1024;     // a full run is about 75 KB
const PATH = /^benchmarks\/\d{4}-\d\d-\d\d\/B-\d{4}-\d\d-\d\d-[0-9a-f]{8}\.json$/;

// ---- What a result may have in it. A check gives the value, or undefined for one that can't be. ----
const like = (re) => (v) => (typeof v === "string" && re.test(v) ? v : undefined);
const num = (least, most) => (v) => (typeof v === "number" && Number.isFinite(v) && v >= least && v <= most ? v : undefined);
const int = (least, most) => (v) => (Number.isInteger(v) ? num(least, most)(v) : undefined);
const oneOf = (...those) => (v) => (those.includes(v) ? v : undefined);
const orNull = (check) => (v) => (v === null || v === undefined ? null : check(v));
const list = (check, least, most) => (v) => {
  if (!Array.isArray(v) || v.length < least || v.length > most) return undefined;
  const out = v.map(check);
  return out.includes(undefined) ? undefined : out;
};
const isObject = (v) => v !== null && typeof v === "object" && !Array.isArray(v);
const fields = (checks, name) => (v) => {
  if (!isObject(v)) return undefined;
  const out = {};
  for (const [k, check] of Object.entries(checks)) {
    const got = check(Object.hasOwn(v, k) ? v[k] : undefined);
    if (got === undefined) {
      if (name !== undefined) throw new HttpError(400, `its ${name}${k} isn't right`);
      return undefined;
    }
    out[k] = got;
  }
  return out;
};

const yes = oneOf(true, false), mhz = orNull(num(1, 9999)), part = orNull(num(0, 1)), degrees = orNull(num(-40, 150)), figure = num(1e-6, 1e9);
const version = /^\d+(\.\d+){0,3}[a-z]?(_[a-z]+\d*)*(-r\d+)?$/;
const packages = (v) => {
  if (v === undefined || v === null) return {};
  if (!isObject(v)) return undefined;
  return Object.fromEntries(["glibc", "webkit-gtk", "xorg-server", "mesa"].filter((k) => Object.hasOwn(v, k) && typeof v[k] === "string" && v[k].length < 32 && version.test(v[k])).map((k) => [k, v[k]]));
};
const top = {
  format: oneOf("g4-bench-summary"),
  version: oneOf(1),
  program: fields({ version: like(/^\d{1,3}\.\d{1,3}$/), compiler: orNull(like(/^gcc \d+(\.\d+){0,2}( \d{8})?$/)) }, "program's "),
  day: like(/^\d{4}-\d\d-\d\d$/),
  run: fields({ mode: oneOf("quick", "full"), rounds: int(1, 100), seconds: int(1, 100000) }, "run's "),
  mac: fields({
    model: like(/^[A-Z][A-Za-z]{2,15}\d{1,2},\d{1,2}$/), processor: orNull(like(/^7[0-9A-Z]{2,4}(\/7[0-9A-Z]{2,4})?( \(\d\.\d\))?(, altivec supported)?$/)),
    pvr: orNull(like(/^[0-9a-f]{8}$/)), processors: orNull(int(1, 8)), altivec: orNull(yes), clock_mhz: mhz, clock_top_mhz: mhz, clock_measured_mhz: mhz, bus_mhz: mhz,
    timebase_mhz: mhz, memory_mb: orNull(int(1, 65536)), graphics: orNull(like(/^[0-9a-f]{4}:[0-9a-f]{4}$/)),
    caches: list(fields({ level: orNull(int(1, 3)), type: orNull(oneOf("data", "instruction", "unified")), kb: orNull(int(1, 65536)), line: orNull(int(8, 1024)), ways: orNull(int(0, 1024)) }), 0, 8),
  }, "Mac's "),
  system: fields({
    name: orNull(like(/^G4 Linux \d+(\.\d+){0,2}( [A-Z][a-z]{2,15})?$/)), update: orNull(int(0, 999)), kernel: orNull(like(/^\d{1,3}\.\d{1,4}(\.\d{1,4})?(-g4linux(-smp)?(-r\d{1,4})?|-other)?$/)),
    c_library: orNull(like(/^glibc \d{1,3}\.\d{1,3}$/)), c_library_linked: orNull(oneOf("static", "dynamic")), c_library_code: orNull(like(/^[0-9a-f]{8}$/)),
    page_bytes: orNull(int(4096, 65536)), packages,
  }, "system's "),
  conditions: fields({
    quiet: orNull(yes), busy_before: part, busy_during: part, clock_fastest_mhz: mhz, clock_slowest_mhz: mhz, timed_by: orNull(oneOf("time base", "kernel's clock")),
    power: orNull(oneOf("mains", "battery")), up_minutes: orNull(int(0, 1e7)),
    temperatures: list(fields({ sensor: like(/^[A-Za-z0-9 ,/_+-]{1,47}$/), start: degrees, most: degrees, end: degrees }), 0, 6),
  }, "conditions' "),
  notes: list(like(/^[\x20-\x7e]{1,220}$/), 0, 12),
};
const TEST = fields({
  name: like(/^[a-z][a-z0-9]{0,11}(\.[a-z0-9][a-z0-9-]{0,23}){1,4}$/), unit: oneOf("ns", "us", "ms", "MB/s", "Mop/s", "a second"), better: oneOf("higher", "lower"),
  state: oneOf("ok", "skipped", "failed"),
});
const FIGURES = fields({
  flags: list(oneOf("clock", "load", "noisy"), 0, 3), median: figure, low: orNull(figure), high: orNull(figure), mad: orNull(num(0, 1e9)),
  rounds: list(figure, 1, 100), rounds_mhz: list(mhz, 1, 100), rounds_other: list(part, 1, 100), measured_again: int(0, 100),
});

export function result(b) {
  if (!isObject(b) || b.format !== "g4-bench-summary") throw new HttpError(400, "it isn't a result of Benchmark");
  if (b.version !== 1) throw new HttpError(400, "it's in a form this website doesn't know yet");
  const out = fields(top, "")(b);
  if (!Array.isArray(b.tests) || !b.tests.length || b.tests.length > 400) throw new HttpError(400, "its tests aren't right");
  const names = new Set();
  out.tests = b.tests.map((t) => {
    const a = TEST(t), f = a && a.state === "ok" ? FIGURES(t) : {};
    if (!a || !f || names.has(a.name) || (f.rounds && (f.rounds_mhz.length !== f.rounds.length || f.rounds_other.length !== f.rounds.length)))
      throw new HttpError(400, `its test ${a ? a.name : names.size + 1} isn't right`);
    names.add(a.name);
    return { ...a, ...f };
  });
  if (!out.tests.some((t) => t.state === "ok")) throw new HttpError(400, "there's no figure in it");
  return out;
}

export const GET = handle(async (request) => {
  maintainer(request);
  const q = new URL(request.url).searchParams;
  if (q.get("op") === "sent") return json({ benchmarks: await store().list("benchmarks/") });
  if (q.get("op") !== "result") throw new HttpError(400, "op=sent or op=result");
  const path = q.get("path") || "";
  if (!PATH.test(path)) throw new HttpError(400, "not a result");
  const stream = await store().get(path);
  if (!stream) throw new HttpError(404, "no such result");
  return new Response(stream, { headers: { "Content-Type": "application/json", "Cache-Control": "no-store" } });
});

export const POST = handle(async (request) => {
  if (new URL(request.url).searchParams.get("op") === "delete") {
    maintainer(request);
    const { path } = await body(request, 1024);
    if (!PATH.test(path || "")) throw new HttpError(400, "not a result");
    await store().del([path]);
    return json({ deleted: path });
  }
  const who = sender(request);
  if (who) await limited(`benchmarks:${who}`, 10, 3600);
  await limited("benchmarks", 30, 60);
  const what = result(await body(request, MOST));
  // The number is made from what's in the result: sent again after an answer that got lost, it's the same one, and kept once.
  const day = new Date().toISOString().slice(0, 10), id = `B-${day}-${crypto.createHash("sha256").update(JSON.stringify(what)).digest("hex").slice(0, 8)}`;
  await store().put(`benchmarks/${day}/${id}.json`, JSON.stringify({ id, received: day, ...what }), "application/json");
  return json({ id });
});
