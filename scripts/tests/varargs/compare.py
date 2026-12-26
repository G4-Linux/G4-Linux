#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What's passed to functions with "..." against what they take, for a 32-bit big-endian processor.

  varargs.py TYPES CALLS...    TYPES: props.c's table of the libraries' properties and signals. CALLS: what the compiler's plugin (varargs.cc) wrote down.
  --own PREFIX  only calls in files that begin with PREFIX    --all  also what can't be told    --base DIR  cut DIR off the files' names

On a G4 a whole number of up to 32 bits or an address goes into one register, a 64-bit number into two (beginning at an odd one), a double into a register of its own kind.
So a wrong size doesn't only give a wrong value: everything after it is read from the wrong place, the end mark too.
Three kinds of answers: WRONG (passed otherwise than the function reads it), SIZE (a variable that's smaller or larger than what's written into it), ASK (it can't be told, with --all).
Ends with 1 if there's a WRONG or a SIZE."""
import collections, json, re, sys

W = "a 32-bit number or an address"; X = "a 64-bit number"; D = "a double"
KIND = {"gint64": X, "guint64": X, "gfloat": D, "gdouble": D}
SIZE = {"gchar": 1, "guchar": 1, "gint64": 8, "guint64": 8, "gdouble": 8}
FUND = {2: "GInterface", 3: "gchar", 4: "guchar", 5: "gboolean", 6: "gint", 7: "guint", 8: "glong", 9: "gulong", 10: "gint64", 11: "guint64", 12: "GEnum", 13: "GFlags", 14: "gfloat", 15: "gdouble",
        16: "gchararray", 17: "gpointer", 18: "GBoxed", 19: "GParam", 20: "GObject", 21: "GVariant"}
# GStreamer's own kinds of value take several arguments
GST = {"fraction": ["gint"] * 2, "int_range": ["gint"] * 2, "int64_range": ["gint64"] * 2, "double_range": ["gdouble"] * 2, "fraction_range": ["gint"] * 4, "bitmask": ["guint64"], "flagset": ["guint"] * 2}
SETS = {"g_object_set": 1, "g_object_new": 1, "gst_element_factory_make_full": 1, "gst_element_factory_create_full": 1, "g_initable_new": 3, "g_async_initable_new_async": 5, "gtk_text_buffer_create_tag": 2, "gtk_widget_new": 1,
        "soup_session_new_with_options": 0, "soup_server_new": 0, "webkit_settings_new_with_settings": 0, "webkit_website_data_manager_new": 0, "webkit_website_policies_new_with_policies": 0, "gtk_show_about_dialog": 1,
        "gtk_source_buffer_create_source_tag": 2, "g_object_new_with_properties": None}
MAKES = {"soup_session_new_with_options": "SoupSession", "soup_server_new": "SoupServer", "gtk_text_buffer_create_tag": "GtkTextTag", "gtk_source_buffer_create_source_tag": "GtkSourceTag", "webkit_settings_new_with_settings": "WebKitSettings",
         "webkit_website_data_manager_new": "WebKitWebsiteDataManager", "webkit_website_policies_new_with_policies": "WebKitWebsitePolicies", "gtk_show_about_dialog": "GtkAboutDialog"}
STYLE = {"gtk_widget_style_get": 1}; CHILD_SET = {"gtk_container_child_set": 2, "gtk_container_add_with_properties": 2}; CHILD_GET = {"gtk_container_child_get": 2}
CSS = {"font-size": "gdouble", "opacity": "gdouble", "-gtk-icon-shadow": "GBoxed"}  # everything else in GTK's CSS that has a name here is an address or an int
VNEW = {"g_variant_new": 0, "g_variant_builder_add": 1, "g_variant_dict_insert": 2, "g_settings_set": 2, "g_menu_item_set_attribute": 2, "g_menu_item_set_action_and_target": 2}
VGET = {"g_variant_get": 1, "g_variant_get_child": 2, "g_variant_lookup": 2, "g_variant_iter_next": 1, "g_variant_iter_loop": 1, "g_variant_dict_lookup": 2, "g_settings_get": 2, "g_menu_model_get_item_attribute": 3}
TRIPLES = {"gst_structure_new": 1, "gst_structure_set": 1, "gst_caps_new_simple": 1, "gst_caps_set_simple": 1}
TRIPLES_GET = {"gst_structure_get": 1}
PAIRS = {"jsc_value_function_call": 1, "jsc_value_object_invoke_method": 2, "jsc_value_constructor_call": 1}
TAGS = {"gst_tag_list_new": 0, "gst_tag_list_add": 2}
TAG64 = {"duration": "guint64", "beats-per-minute": "gdouble", "image-horizontal-ppi": "gdouble", "image-vertical-ppi": "gdouble", "capturing-shutter-speed": None}  # (a fraction: two numbers)
TAG64.update({"replaygain-" + n: "gdouble" for n in ("track-gain", "track-peak", "album-gain", "album-peak", "reference-level")})
TAG64.update({"geo-location-" + n: "gdouble" for n in ("latitude", "longitude", "elevation", "horizontal-error", "movement-speed", "movement-direction", "capture-direction")})
TAG64.update({"capturing-" + n: "gdouble" for n in ("focal-ratio", "focal-length", "focal-length-35mm", "digital-zoom-ratio", "exposure-compensation")})


def passed(a):
    if a["kind"] == "real":
        return D
    if a["kind"] in ("signed", "unsigned", "enum", "bool", "pointer"):
        return X if a["size"] == 8 else W
    return None


def last(a):
    return a.get("value") == 0 and not a.get("texts")


class Checker:
    def __init__(self, types, base, everything):
        self.prop, self.child, self.style, self.signal, self.stores, self.said, self.base, self.everything = {}, {}, {}, {}, collections.defaultdict(list), [], base, everything
        self.count, self.up, self.kin = collections.Counter(), {}, {}
        for line in open(types):
            f = line.rstrip("\n").split("\t")
            if f[0] == "K":
                self.up[f[1]] = set(f[1:])
            elif f[0] in "PCW":
                {"P": self.prop, "C": self.child, "W": self.style}[f[0]].setdefault(f[2].replace("_", "-"), {}).setdefault(f[4], []).append(f[1])
            elif f[0] == "S":
                self.signal.setdefault(f[2].replace("_", "-"), {}).setdefault((f[3], tuple(t.split(":")[-1] for t in f[4:])), []).append(f[1])

        self.gets = {k.lower(): k for k in self.up}  # gtk_cell_renderer_text_get_type: GtkCellRendererText

    def say(self, what, c, text):
        f = c["file"][len(self.base):] if c["file"].startswith(self.base) else c["file"]
        self.said.append((what, f, c["line"], c["in"], c["call"], text))

    def own(self, c):
        """what the programs' own properties, signals and lists say of themselves"""
        a = c["args"]
        if c["call"].startswith("g_param_spec_") and a and a[0].get("texts"):
            t = {"string": "gchararray", "boolean": "gboolean", "enum": "GEnum", "flags": "GFlags", "float": "gfloat", "double": "gdouble", "int64": "gint64", "uint64": "guint64", "int": "gint", "uint": "guint", "long": "glong", "ulong": "gulong", "char": "gchar", "uchar": "guchar"}.get(c["call"][13:], "gpointer")
            self.prop.setdefault(a[0]["texts"][0].replace("_", "-"), {}).setdefault(t, []).append(c["file"].split("/")[-1])
        if c["call"] == "g_signal_new" and a[0].get("texts"):
            self.signal.setdefault(a[0]["texts"][0].replace("_", "-"), {}).setdefault((self.type_of(a[7]) or "?", tuple(self.type_of(t) or "?" for t in a[9:])), []).append(c["file"].split("/")[-1])
        if c["call"] in ("gtk_list_store_new", "gtk_tree_store_new"):
            self.stores[c["file"].rsplit("/", 1)[0]].append([self.type_of(t) or "?" for t in a[1:]])

    def type_of(self, a):
        v = a.get("value")
        if v is not None:
            return FUND.get((v & ~1) >> 2) if v else None
        n = a.get("from", "")
        for g in GST:
            if n in ("_gst_%s_type" % g, "gst_%s_get_type" % g):
                return "gst:" + g
        return "GObject" if n.endswith(("_get_type", "_type")) else None

    def one(self, c, what, t, a, get):
        """one argument, a, for something of the fundamental type t; what: how to call it"""
        self.count["checked"] += 1
        if not get:
            p, w = passed(a), KIND.get(t, W)
            if p is None:
                self.say("ASK", c, "%s: %s is passed" % (what, a["type"]))
            elif p != w:
                self.say("WRONG", c, "%s takes %s (%s), and gets %s (%s%s)" % (what, w, t, p, a["type"], "" if a.get("value") is None else ", %d" % a["value"]))
            return
        if last(a):
            return
        if a["kind"] != "pointer":
            self.say("WRONG", c, "%s wants the address of a variable, and gets %s" % (what, a["type"])); return
        to, w = a.get("to"), SIZE.get(t, 4)
        if not to or to["size"] < 0:
            self.say("ASK", c, "%s: an address of nobody knows what (%s)" % (what, a["type"])); return
        real = t in ("gfloat", "gdouble")
        if to["size"] != w:
            self.say("SIZE", c, "%s is %d bytes (%s), and the variable %s has %d (%s)" % (what, w, t, a.get("of", ""), to["size"], to["type"]))
        elif real != (to["kind"] == "real") and to["kind"] != "other":
            self.say("SIZE", c, "%s is a %s, and the variable %s is a %s" % (what, t, a.get("of", ""), to["type"]))

    def related(self, is_a, owner):
        """can an object that the source calls a GtkWidget have what belongs to owner? If there's a class that is both"""
        if is_a not in self.up or owner not in self.up:
            return True
        k = (is_a, owner)
        if k not in self.kin:
            self.kin[k] = any(is_a in u and owner in u for u in self.up.values())
        return self.kin[k]

    def object(self, c):
        """the class that the source says the object is of"""
        a = c["args"][0] if c["args"] else {}
        if c["call"] in MAKES:
            return MAKES[c["call"]]
        if a.get("kind") == "pointer":
            return ((a.get("to") or {}).get("type") or "").replace("struct ", "").lstrip("_")
        n = a.get("from", "")  # g_object_new(GTK_TYPE_LABEL, ...)
        return self.gets.get(n.replace("_get_type", "").replace("_", "")) if n.endswith("_get_type") else None

    def named(self, c, first, table, get, css=False):
        a = c["args"]; i = first; it = self.object(c)
        while i < len(a):
            if last(a[i]):
                return
            if i + 1 >= len(a):
                self.say("ASK", c, "no end mark"); return
            names = [n.split("::")[-1].replace("_", "-") for n in a[i].get("texts", [])]
            if not names:
                self.say("ASK", c, "the name of argument %d isn't in the text; it gets %s" % (i + 1, a[i + 1]["type"])); i += 2; continue
            for n in names:
                kinds = table.get(n) if not css else {CSS.get(n, "gint"): ["CSS"]}
                if not kinds:
                    self.say("ASK", c, "\"%s\" isn't in the table; it gets %s" % (n, a[i + 1]["type"])); continue
                ways = {}
                for t, who in kinds.items():
                    who = who if css else [w for w in who if self.related(it, w)]
                    if not who:
                        continue
                    ways.setdefault((SIZE.get(t, 4), KIND.get(t, W)) if get else KIND.get(t, W), []).append((t, who))
                if not ways:
                    self.say("ASK", c, "\"%s\": no %s has it" % (n, it)); continue
                before = len(self.said); wrong = 0
                for w, l in ways.items():
                    who = sorted({x for _, y in l for x in y}); more = "" if len(ways) == 1 else " [of %d kinds of that name; this one: %s]" % (len(ways), ", ".join(who[:6]) + (" ..." if len(who) > 6 else ""))
                    k = len(self.said); self.one(c, "\"%s\"" % n, l[0][0], a[i + 1], get)
                    if len(self.said) > k and more:
                        wrong += self.said[-1][0] != "ASK"; self.said[-1] = (("MAYBE" if self.said[-1][0] != "ASK" else "ASK"),) + self.said[-1][1:5] + (self.said[-1][5] + more,)
                if wrong == len(ways) > 1:  # it fits none of them
                    self.said[before:] = [("SIZE" if get else "WRONG",) + x[1:] for x in self.said[before:]]
            i += 2

    def variant(self, c, at, get):
        a = c["args"]
        if at >= len(a) or not a[at].get("texts"):
            if at < len(a) and not last(a[at]):
                self.say("ASK", c, "the format isn't in the text")
            return
        for fmt in a[at]["texts"]:
            want = variant(fmt)
            rest = a[at + 1:]
            if want is None:
                self.say("ASK", c, "format \"%s\"" % fmt); continue
            if len(want) != len(rest):
                self.say("WRONG" if len(rest) < len(want) else "ASK", c, "format \"%s\" takes %d arguments, and gets %d" % (fmt, len(want), len(rest))); continue
            for t, x in zip(want, rest):
                if get and t in ("gint16", "guint16"):
                    if x.get("to") and x["to"]["size"] not in (2, -1):
                        self.say("SIZE", c, "\"%s\": 2 bytes, and the variable has %d (%s)" % (fmt, x["to"]["size"], x["to"]["type"]))
                    continue
                self.one(c, "\"%s\"" % fmt, t, x, get)

    def typed(self, c, first, get, name):
        """name, type, value (GStreamer's structures), or type, value (JavaScriptCore's)"""
        a = c["args"]; i = first
        while i < len(a):
            if name:
                if last(a[i]):
                    return
                n = (a[i].get("texts") or ["?"])[0]; i += 1
                if i >= len(a):
                    self.say("ASK", c, "no end mark"); return
            else:
                n = "argument %d" % (i + 2)
            t = self.type_of(a[i]); i += 1
            if t is None:
                if a[i - 1].get("value") not in (0, 4):
                    self.say("ASK", c, "the type of %s isn't known (%s)" % (n, a[i - 1].get("from", a[i - 1]["type"])))
                return
            for u in GST[t[4:]] if t.startswith("gst:") else [t]:
                if i >= len(a):
                    self.say("WRONG", c, "%s: too few arguments" % n); return
                self.one(c, "\"%s\"" % n, u, a[i], get); i += 1

    def tags(self, c, first):
        a = c["args"]; i = first
        while i + 1 < len(a) and not last(a[i]):
            for n in a[i].get("texts") or ["?"]:
                if n == "?" or TAG64.get(n, "") is None:
                    self.say("ASK", c, "a tag whose name isn't in the text, or a fraction: it gets %s" % a[i + 1]["type"])
                else:
                    self.one(c, "tag \"%s\"" % n, TAG64.get(n, "gint"), a[i + 1], False)
            i += 2 if TAG64.get(n, "") is not None else 3

    def rows(self, c, first, get):
        """columns of a list: which list isn't known, so it's fine if one of the program's lists takes them all"""
        a = c["args"][first:]; pairs = []
        while a and not (a[0].get("value") == -1):
            if len(a) < 2 or a[0].get("value") is None:
                self.say("ASK", c, "a column's number isn't in the text"); return
            pairs.append((a[0]["value"], a[1])); a = a[2:]
        stores = self.stores.get(c["file"].rsplit("/", 1)[0], []); best = None
        for s in stores:
            if any(k >= len(s) for k, _ in pairs):
                continue
            keep, self.said = self.said, []; n = self.count["checked"]
            for k, x in pairs:
                self.one(c, "column %d" % k, s[k], x, get)
            mine, self.said = [x for x in self.said if x[0] != "ASK"], keep; self.count["checked"] = n
            if best is None or len(mine) < len(best):
                best = mine
        self.count["checked"] += len(pairs)
        if best is None:
            self.say("ASK", c, "no list with these columns: %s" % ", ".join("%d: %s" % (k, (x.get("to") or x)["type"] if get else x["type"]) for k, x in pairs))
        else:
            self.said += best

    def emit(self, c):
        a = c["args"]; names = a[1].get("texts") or []
        if not names:
            self.say("ASK", c, "the signal's name isn't in the text"); return
        for n in names:
            kinds = self.signal.get(n.split("::")[0].replace("_", "-"))
            if not kinds:
                self.say("ASK", c, "signal \"%s\" isn't in the table; it gets %s" % (n, ", ".join(x["type"] for x in a[2:]))); continue
            best = None
            for (ret, params), who in kinds.items():
                rest = a[2:]; keep, self.said = self.said, []
                if len(rest) < len(params):
                    self.say("WRONG", c, "signal \"%s\" of %s takes %d arguments, and gets %d" % (n, who[0], len(params), len(rest)))
                for t, x in zip(params, rest):
                    self.one(c, "signal \"%s\" of %s" % (n, who[0]), t, x, False)
                if ret not in ("void", "?") and len(rest) > len(params):
                    self.one(c, "the answer of signal \"%s\" of %s" % (n, who[0]), ret, rest[len(params)], True)
                mine, self.said = self.said, keep
                if best is None or len(mine) < len(best):
                    best = mine
            self.said += best

    def curl(self, c, info):
        a = c["args"]; o = a[1].get("value") if len(a) > 2 else None
        if o is None:
            self.say("ASK", c, "the option isn't in the text"); return
        if info:
            self.one(c, "information %#x" % o, {0x300000: "gdouble", 0x600000: "gint64"}.get(o & 0xf00000, "gint"), a[2], True)
        else:
            self.one(c, "option %d" % o, "gint64" if o // 10000 == 3 else "gint", a[2], False)

    def printed(self, c):
        """a function of the program's own like printf() that doesn't say so to the compiler (G_GNUC_PRINTF): -Wformat never looks at it"""
        at = c["named"]
        for f in c["args"][at - 1]["texts"]:
            want = []
            for m in re.finditer(r"%(?:%|[-+ #0']*(\*|\d+)?(?:\.(\*|\d+)?)?(hh|h|ll|l|j|z|t|L|q)?([a-zA-Z]))", f):
                want += ["gint"] * ((m[1] == "*") + (m[2] == "*"))
                if m[4]:
                    want.append("gdouble" if m[4] in "aAeEfFgG" else "gint64" if m[3] in ("ll", "j", "q") else "gpointer" if m[4] in "spn" else "gint")
            rest = c["args"][at:]
            if len(rest) < len(want):
                self.say("WRONG", c, "\"%s\" takes %d arguments, and gets %d" % (f, len(want), len(rest)))
            for t, x in zip(want, rest):
                self.one(c, "\"%s\"" % f, t, x, False)
                if passed(x) == W and (t == "gpointer") != (x["kind"] == "pointer"):
                    self.say("WRONG", c, "\"%s\": %s where %s belongs" % (f, x["type"], "text" if t == "gpointer" else "a number"))

    def call(self, c):
        n = c["call"]
        if n in SETS and SETS[n] is not None: self.named(c, SETS[n], self.prop, False)
        elif n == "g_object_get": self.named(c, 1, self.prop, True)
        elif n in STYLE: self.named(c, 1, self.style, True)
        elif n == "gtk_style_context_get": self.named(c, 2, {}, True, css=True)
        elif n in CHILD_SET: self.named(c, 2, self.child, False)
        elif n in CHILD_GET: self.named(c, 2, self.child, True)
        elif n in VNEW: self.variant(c, VNEW[n], False)
        elif n in VGET: self.variant(c, VGET[n], True)
        elif n in TRIPLES: self.typed(c, TRIPLES[n], False, True)
        elif n in TRIPLES_GET: self.typed(c, TRIPLES_GET[n], True, True)
        elif n in PAIRS: self.typed(c, PAIRS[n], False, False)
        elif n in TAGS: self.tags(c, TAGS[n])
        elif n in ("gtk_list_store_set", "gtk_tree_store_set"): self.rows(c, 2, False)
        elif n == "gtk_list_store_insert_with_values": self.rows(c, 3, False)
        elif n == "gtk_tree_store_insert_with_values": self.rows(c, 4, False)
        elif n == "gtk_tree_model_get": self.rows(c, 2, True)
        elif n == "g_signal_emit_by_name": self.emit(c)
        elif n in ("curl_easy_setopt", "curl_easy_getinfo"): self.curl(c, n.endswith("info"))
        elif not c["format"] and not n.endswith("scanf") and not n.startswith("g_str") and 0 < c["named"] < len(c["args"]) + 1 and "%" in "".join(c["args"][c["named"] - 1].get("texts") or []): self.printed(c)
        else: return n
        return None


def variant(f):
    """the fundamental types that a GVariant format takes, or None"""
    out, i = [], 0

    def skip(j):  # over one type
        while f[j] in "am":
            j += 1
        if f[j] in "({":
            e = {"(": ")", "{": "}"}[f[j]]; j += 1
            while f[j] != e:
                j = skip(j)
        return j + 1
    try:
        while i < len(f):
            k = f[i]
            if k in "(){}": i += 1; continue
            if k in "@&^":
                i += 1
                if k == "^":
                    while f[i] in "a&": i += 1
                    i += 1
                else: i = skip(i)
                out.append("gpointer"); continue
            if k == "a": i = skip(i); out.append("gpointer"); continue
            if k == "m":
                if f[i + 1] in "sogavr*?&@^": i += 1; continue
                return None
            t = {"b": "gboolean", "y": "guchar", "n": "gint16", "q": "guint16", "i": "gint", "u": "guint", "h": "gint", "x": "gint64", "t": "guint64", "d": "gdouble"}.get(k, "gpointer" if k in "sogv*?r" else None)
            if t is None: return None
            out.append(t); i += 1
        return out
    except IndexError:
        return None


def main():
    argv, own, everything, base, files = sys.argv[1:], "", False, "", []
    while argv:
        a = argv.pop(0)
        if a == "--own": own = argv.pop(0)
        elif a == "--base": base = argv.pop(0)
        elif a == "--all": everything = True
        else: files.append(a)
    if len(files) < 2:
        sys.exit(__doc__)
    ch = Checker(files[0], base, everything); calls, seen = [], set()
    for f in files[1:]:
        for l in open(f):
            if l not in seen:
                seen.add(l); calls.append(json.loads(l))
    for c in calls:
        ch.own(c)
    other = collections.Counter(); eight = []
    for c in calls:
        if not c["file"].startswith(base + own):
            continue
        n = ch.call(c)
        if n and not n.startswith("g_param_spec_"):
            other[n + ("" if c["format"] else " (no format)")] += 1
    said = sorted(set(ch.said), key=lambda s: ("WRONG SIZE MAYBE ASK".split().index(s[0]), s[1], s[2]))
    for what, f, line, inside, call, text in said:
        if what != "ASK" or everything:
            print("%s  %s:%d  %s(): %s: %s" % (what, f, line, inside, call, text))
    k = collections.Counter(s[0] for s in said)
    print("%d arguments compared; %d passed wrongly, %d variables of another size, %d that depend on which object it is, %d that can't be told%s" % (ch.count["checked"], k["WRONG"], k["SIZE"], k["MAYBE"], k["ASK"], "" if everything else " (--all)"))
    if everything:
        print("not looked at: " + ", ".join("%s %d" % x for x in other.most_common()))
    return 1 if k["WRONG"] or k["SIZE"] else 0


if __name__ == "__main__":
    sys.exit(main())
