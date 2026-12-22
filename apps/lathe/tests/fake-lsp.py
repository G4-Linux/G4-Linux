#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A small language server for the tests: it marks every "TODO", completes words it has seen,
defines a name where "def NAME" is, asks for the configuration as real ones do, and sends its
messages in awkward pieces. Positions count UTF-16 units, as the protocol says."""
import json, re, sys, time

docs, i, o = {}, sys.stdin.buffer, sys.stdout.buffer
units = lambda s: len(s.encode("utf-16-le")) // 2

def send(m, pieces=False):
    b = json.dumps({"jsonrpc": "2.0", **m}, ensure_ascii=False).encode()
    b = b"Content-Length: %d\r\nContent-Type: application/vscode-jsonrpc; charset=utf-8\r\n\r\n" % len(b) + b
    for k in range(0, len(b), 7 if pieces else len(b)):
        o.write(b[k:k + (7 if pieces else len(b))]); o.flush()

def marks(uri):
    out = []
    for n, l in enumerate(docs[uri][1].split("\n")):
        for m in re.finditer("TODO", l):
            a = units(l[:m.start()])
            out.append({"range": {"start": {"line": n, "character": a}, "end": {"line": n, "character": a + 4}}, "severity": 2, "message": "to do “é”"})
    send({"method": "textDocument/publishDiagnostics", "params": {"uri": uri, "version": docs[uri][0], "diagnostics": out}}, True)

while True:
    n = 0
    while (h := i.readline().strip()):
        if h.lower().startswith(b"content-length:"):
            n = int(h.split(b":")[1])
    if not n:
        break
    m = json.loads(i.read(n)); p = m.get("params") or {}; k = m.get("method"); d = p.get("textDocument", {}); uri = d.get("uri")
    if k == "initialize":
        send({"id": m["id"], "result": {"capabilities": {"textDocumentSync": 1, "completionProvider": {"triggerCharacters": ["."]}, "definitionProvider": True}}})
        send({"id": "cfg", "method": "workspace/configuration", "params": {"items": [{}, {}]}})
    elif k == "textDocument/didOpen":
        docs[uri] = (d["version"], d["text"]); marks(uri)
    elif k == "textDocument/didChange":
        docs[uri] = (d["version"], p["contentChanges"][0]["text"]); marks(uri)
    elif k == "textDocument/completion":
        words = sorted(set(re.findall(r"\w{4,}", docs[uri][1])))
        send({"id": m["id"], "result": {"isIncomplete": False, "items": [{"label": w, "detail": "word"} for w in words] + [{"filterText": "helpless"}, {"label": 5}, 7]}})
    elif k == "textDocument/definition":
        at, l = p["position"], docs[uri][1].split("\n")[p["position"]["line"]]
        byte = len(l.encode("utf-16-le")[:at["character"] * 2].decode("utf-16-le"))
        w = re.match(r"\w*", l[byte:]).group(0) if byte < len(l) else ""
        w = re.search(r"\w*$", l[:byte]).group(0) + w
        r = None
        for n, x in enumerate(docs[uri][1].split("\n")):
            if (f := re.search(r"def (%s)\b" % re.escape(w), x)):
                r = [{"uri": uri, "range": {"start": {"line": n, "character": units(x[:f.start(1)])}, "end": {"line": n, "character": 99}}}]
        send({"id": m["id"], "result": r})
    elif "id" in m and k:
        send({"id": m["id"], "error": {"code": -32601, "message": "no"}})
