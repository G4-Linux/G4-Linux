#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""kinds.py PROGRAM [old]: does a session stay with one kind of address, IPv4 or IPv6? A part of web-connections.sh, which builds the program (kinds.c)
and starts this in isolate.sh: it needs a network, a resolv.conf and names of its own. old: libsoup without our patch 0006, which has to change kinds.

A name says what becomes of it, NUMBER.A.AAAA.WHERE.test: A and AAAA are answered after so many milliseconds, "none" (it has none) or "lost" (never);
WHERE is ok, slow (a connection over IPv6 takes 400 ms), slow4 (over IPv4), dead (over IPv6 nothing ever answers), shut (over IPv6 it's refused)."""
import http.server, os, re, socket, socketserver, ssl, struct, subprocess, sys, threading, time
PROGRAM, OLD = sys.argv[1], sys.argv[2:] == ["old"]; bad = looked = changes = 0; count = 0; T = os.path.dirname(os.path.abspath(PROGRAM)) + "/kinds.d"
V4 = {"slow4": "198.51.100.4"}; V6 = {"slow": "2001:db8::4", "dead": "2001:db8::3", "shut": "2001:db8::2"}
def root(*a, **k): return subprocess.run(["sudo", "-n", *a], check=True, capture_output=True, text=True, **k).stdout


def ok(good, what):
    global bad, looked
    print(("   ok: " if good else "   BAD: ") + what, flush=True); bad += not good; looked += 1; return good


class Names(socketserver.BaseRequestHandler):
    def handle(s): threading.Thread(target=s.answer, args=(*s.request, s.client_address), daemon=True).start()

    def answer(s, q, sock, to):
        i, labels = 12, []
        while q[i]: labels.append(q[i + 1:i + 1 + q[i]].decode()); i += q[i] + 1
        end = i + 5; kind = struct.unpack(">H", q[i + 1:i + 3])[0]; m = re.fullmatch(r"\w+\.(\w+)\.(\w+)\.(\w+)\.test", ".".join(labels).lower()); say = m[1] if m and kind == 1 else m[2] if m and kind == 28 else "none"
        if say == "lost": return
        data = b"" if say == "none" else socket.inet_aton(V4.get(m[3], "198.51.100.1")) if kind == 1 else socket.inet_pton(socket.AF_INET6, V6.get(m[3], "2001:db8::1"))
        if say != "none": time.sleep(int(say) / 1000)
        sock.sendto(q[:2] + struct.pack(">HHHHH", 0x8180 if m else 0x8183, 1, bool(data), 0, 0) + q[12:end] + (b"\xc0\x0c" + struct.pack(">HHIH", kind, 1, 60, len(data)) + data if data else b""), to)


class Site(http.server.BaseHTTPRequestHandler):
    def do_GET(s): s.server.asked.append(s.path); s.send_response(200); s.send_header("Content-Length", "2"); s.end_headers(); s.wfile.write(b"ok")
    def log_message(s, *a): pass


class Both(http.server.ThreadingHTTPServer): address_family = socket.AF_INET6; daemon_threads = True; request_queue_size = 50


def serve(address, port, context=None):
    c = Both if ":" in address else http.server.ThreadingHTTPServer; s = c((address, port), Site); s.asked = []
    if context: s.socket = context.wrap_socket(s.socket, server_side=True)
    threading.Thread(target=s.serve_forever, daemon=True).start(); return s


def tell(line): p.stdin.write(line + "\n"); p.stdin.flush(); return p.stdout.readline().strip()
def url(how="0.0.ok", s=""): global count; count += 1; return f"http{s}://n{count}.{how}.test{':8443' if s else ''}/"
def get(*hows, command="get"):      # [(kind, milliseconds)]: each a host nobody has asked for yet, all of them at once
    r = [a.split(" ", 2) for a in tell(command + " " + " ".join(url(h) if "/" not in h else h for h in hows)).split("; ")]; return [(a[0], int(a[1])) for a in r]
def one(how="0.0.ok"): return get(how)[0]
def kinds(answers): return "".join(k for k, _ in answers)
def fresh(first): global p; p.stdin.close(); p.wait(20); p = start(); k = one({"6": "30.0.ok", "4": "0.none.ok"}[first])[0]; assert k == first, k
def start(): return subprocess.Popen([PROGRAM], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, env=dict(os.environ, G_DEBUG="fatal-criticals", GSETTINGS_BACKEND="memory"))


def steady(what, expected, answers):      # the old one has to change here, or the case shows nothing
    global changes
    got = kinds(answers); changes += got != expected; text = f"{what}: {got} in {', '.join(str(t) for _, t in answers)} ms"
    ok(got == expected, text) if not OLD else print("   " + text, flush=True)


def checks():
    global p
    fresh("6"); steady("IPv6 so far; the AAAA comes 200 ms after the A, eight hosts one after the other", "6" * 8, [one("0.200.ok") for _ in range(8)])
    steady("six more, all at once", "6" * 6, get(*["0.200.ok"] * 6)); steady("IPv6 connections take 400 ms", "6" * 4, [one("0.0.slow") for _ in range(4)]); steady("both", "6" * 2, [one("0.200.slow") for _ in range(2)])
    fresh("4"); steady("IPv4 so far; hosts with both, the AAAA first", "4" * 4, [one("30.0.ok") for _ in range(4)]); steady("IPv4 connections take 400 ms", "4" * 3, [one("0.0.slow4") for _ in range(3)])
    host = url("0.200.ok"); fresh("6"); steady("one host, six connections", "6" * 6, [get(host)[0] for _ in range(6)])

    fresh("6"); a = [one("0.none.ok") for _ in range(4)]; b = one("30.none.ok")
    ok(kinds(a) == "4444" and max(t for _, t in a) < 120, f"IPv6 so far, hosts with IPv4 alone: {[t for _, t in a]} ms"); print(f"   (its A 30 ms later: {b[1]} ms)"); steady("and a host with both after them", "6", [one("0.200.ok")])
    fresh("4"); a = [one("none.0.ok") for _ in range(4)]; ok(kinds(a) == "6666" and max(t for _, t in a) < 120, f"IPv4 so far, hosts with IPv6 alone: {[t for _, t in a]} ms"); steady("and a host with both after them", "4", [one("30.0.ok")])
    if OLD: [print(f"   {what}: IPv{k} after {t} ms") for what, how in (("the answer to the AAAA is lost", "0.lost.ok"), ("IPv6 refused", "30.0.shut"), ("nothing gets through over IPv6", "30.0.dead")) for k, t in (one(how), one(how))]; return

    fresh("6"); a = one("0.lost.ok"); ok(a[0] == "4" and 1800 < a[1] < 2600, f"IPv6 so far, the answer to one AAAA is lost: IPv4 after {a[1]} ms"); a = [one("0.200.ok") for _ in range(3)]; ok(kinds(a) == "666", f"the other hosts stay with IPv6: {kinds(a)}")
    a = one("0.lost.ok"); ok(a[0] == "4", "another lost one, later"); a = [one("0.200.ok") for _ in range(2)]; ok(kinds(a) == "66", f"and the others still stay: {kinds(a)}")
    fresh("6"); a = [one("0.0.dead") for _ in range(6)]; ok(kinds(a) == "444444" and all(1800 < t < 2600 for _, t in a[:2]) and max(t for _, t in a[2:]) < 200, f"IPv6 so far, and then nothing gets through over it: IPv4 after {[t for _, t in a]} ms"); a = [one("30.0.ok") for _ in range(3)]; ok(kinds(a) == "444", f"it stays with that: {kinds(a)}")
    p.stdin.close(); p.wait(20); p = start(); a = [one("0.0.dead") for _ in range(4)]; ok(kinds(a) == "4444" and a[0][1] < 1000 and max(t for _, t in a[1:]) < 200, f"IPv6 dead from the start: IPv4 after {[t for _, t in a]} ms")
    fresh("6"); a = one("0.0.shut"); ok(a[0] == "4" and a[1] < 200, f"IPv6 so far, one host refuses it: IPv4 after {a[1]} ms, without waiting"); ok(one("0.200.ok")[0] == "6", "the next host stays with IPv6")
    host = url("0.0.dead"); a = []
    for _ in range(4): a += get(host); one("0.200.ok")
    ok(kinds(a) == "4444" and max(t for _, t in a[2:]) < 200, f"one host is dead over IPv6, others aren't: IPv4 for that one after {[t for _, t in a]} ms"); ok(one("0.200.ok")[0] == "6", "and still IPv6 for the others")

    fresh("4"); tell("sleep 60"); ok(one("30.0.ok")[0] == "6", "after a sleep any kind will do again"); fresh("4"); tell("idle 590"); k = one("30.0.ok")[0]; tell("idle 590"); k += one("30.0.ok")[0]; ok(k == "44", f"nothing for almost ten minutes, twice: the same kind ({k})"); tell("idle 610"); ok(one("30.0.ok")[0] == "6", "nothing for more than ten minutes: any kind"); fresh("4"); root("ip", "addr", "add", "203.0.113.9/24", "dev", "lo"); root("ip", "route", "add", "192.0.2.0/24", "dev", "lo"); time.sleep(.5); tell("turn"); ok(one("30.0.ok")[0] == "6", "and after a change of the network")
    fresh("6"); a = get("http://198.51.100.1/", "http://127.0.0.1/", "http://localhost/"); ok(kinds(a)[:2] == "44" and kinds(a)[2] in "46" and one("0.200.ok")[0] == "6", f"addresses in figures and localhost: as they are ({kinds(a)}), and they change nothing")
    fresh("6"); t = int(tell(f"stop {url('0.lost.ok')} 500").split()[1]); ok(400 < t < 700, f"given up while the IPv4 address is held back: over after {t} ms"); ok(one()[0] == "6", "and the session goes on")
    a = get("0.200.ok", command="sync"); ok(a[0][0] == "6", "a message that blocks: the same kind")

    fresh("6"); tell("proxy http://n0.0.0.ok.test:3128"); proxy.asked.clear(); proxy6.asked.clear(); there = url("none.none.ok"); a = get(there); ok(a[0][0] == "p" and there in proxy.asked + proxy6.asked, f"over a proxy, to a host whose name only that knows: {a[0][1]} ms"); tell("proxy direct"); ok(one()[0] in "46", "without it again")
    ok(tell(f"ca {T}/ca.pem") == "ok", "certificates are looked at"); a = tell("get https://right.0.0.ok.test:8443/"); ok(a[0] in "46", f"over TLS, with a certificate for that name: {a}"); a = tell("get https://wrong.0.0.ok.test:8443/"); ok(a[0] == "-", f"and for another name: {a}")


os.makedirs(T, exist_ok=True); p = None
if any(l.split()[1] != "lo" for l in subprocess.run(["ip", "-o", "addr"], capture_output=True, text=True).stdout.splitlines()): sys.exit("only in isolate.sh")
subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2", "-subj", "/CN=test", "-addext", "basicConstraints=critical,CA:TRUE", "-keyout", T + "/ca.key", "-out", T + "/ca.pem"], check=True, capture_output=True); open(T + "/ext", "w").write("subjectAltName=DNS:right.0.0.ok.test\n")
subprocess.run(["openssl", "req", "-newkey", "rsa:2048", "-nodes", "-subj", "/CN=right", "-keyout", T + "/k.pem", "-out", T + "/r.pem"], check=True, capture_output=True); subprocess.run(["openssl", "x509", "-req", "-in", T + "/r.pem", "-CA", T + "/ca.pem", "-CAkey", T + "/ca.key", "-CAcreateserial", "-days", "2", "-extfile", T + "/ext", "-out", T + "/c.pem"], check=True, capture_output=True)
root("sysctl", "-w", "net.ipv4.ip_unprivileged_port_start=0", "net.ipv6.conf.all.disable_ipv6=0", "net.ipv6.conf.lo.disable_ipv6=0"); open(T + "/resolv.conf", "w").write("nameserver 127.0.0.1\noptions timeout:5 attempts:2\n"); root("cp", "--remove-destination", T + "/resolv.conf", "/etc/resolv.conf"); root("sed", "-i", "s/^hosts:.*/hosts: files dns/", "/etc/nsswitch.conf")
for a in ("198.51.100.1/32", "198.51.100.4/32", "2001:db8::1/128", "2001:db8::2/128", "2001:db8::3/128", "2001:db8::4/128"): root("ip", "addr", "add", a, "dev", "lo", *(["nodad"] if ":" in a else []))
root("tc", "qdisc", "add", "dev", "lo", "root", "handle", "1:", "prio", "priomap", *"0" * 16); root("tc", "qdisc", "add", "dev", "lo", "parent", "1:2", "netem", "loss", "100%"); root("tc", "qdisc", "add", "dev", "lo", "parent", "1:3", "netem", "delay", "200ms")
for a, to in (("2001:db8::4/128", "1:3"), ("2001:db8::3/128", "1:2")): root("tc", "filter", "add", "dev", "lo", "parent", "1:", "protocol", "ipv6", "prio", "1", "u32", "match", "ip6", "dst", a, "flowid", to)
root("tc", "filter", "add", "dev", "lo", "parent", "1:", "protocol", "ip", "prio", "2", "u32", "match", "ip", "dst", "198.51.100.4/32", "flowid", "1:3")
names = socketserver.ThreadingUDPServer(("127.0.0.1", 53), Names); names.daemon_threads = True; threading.Thread(target=names.serve_forever, daemon=True).start()
tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); tls.load_cert_chain(T + "/c.pem", T + "/k.pem")
for a in ("198.51.100.1", "198.51.100.4", "2001:db8::1", "2001:db8::4", "127.0.0.1", "::1"): serve(a, 80)
for a in ("198.51.100.1", "2001:db8::1"): serve(a, 8443, tls)
proxy, proxy6 = serve("198.51.100.1", 3128), serve("2001:db8::1", 3128)
p = start(); checks(); p.stdin.close(); ok(p.wait(20) == 0, "the program ends as it should")
if OLD: ok(changes >= 5, f"without the patch the kind changes in {changes} of the cases")
print("%d looked at, %d bad" % (looked, bad)); sys.exit(bad > 0)
