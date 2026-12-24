#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# What a program says first when it opens a secure connection (its ClientHello): which ciphers it offers, in which
# order, and everything else in it that isn't different each time.
#   tls-hello.py PORT FILE         wait for one connection on 127.0.0.1, write its ClientHello to FILE as text, hang up
#   tls-hello.py --same A B        do two of them differ only in the ciphers' order? Says how that differs
import socket, struct, sys

SUITES = {0x1301: "AES-128-GCM", 0x1302: "AES-256-GCM", 0x1303: "CHACHA20", 0x1304: "AES-128-CCM", 0x1305: "AES-128-CCM8",
          0xCCA8: "ECDHE-RSA-CHACHA20", 0xCCA9: "ECDHE-ECDSA-CHACHA20", 0xCCAA: "DHE-RSA-CHACHA20",
          0xC02B: "ECDHE-ECDSA-AES128-GCM", 0xC02C: "ECDHE-ECDSA-AES256-GCM", 0xC02F: "ECDHE-RSA-AES128-GCM", 0xC030: "ECDHE-RSA-AES256-GCM"}
EXT = {0: "server_name", 5: "status_request", 10: "groups", 11: "point_formats", 13: "signature_algorithms", 16: "alpn", 21: "padding",
       22: "encrypt_then_mac", 23: "extended_master_secret", 28: "record_size_limit", 35: "session_ticket", 43: "versions",
       45: "psk_modes", 49: "post_handshake_auth", 50: "signature_algorithms_cert", 51: "key_share", 65281: "renegotiation_info"}

def text(h):
    """The ClientHello's text: a line for each part, without its random bytes and keys."""
    out, at = [], 4
    def take(n):
        nonlocal at
        b = h[at:at + n]; at += n
        if len(b) != n: raise ValueError("the ClientHello is cut short")
        return b
    out.append("version %s" % take(2).hex()); take(32)
    out.append("session_id %d bytes" % len(take(take(1)[0])))
    c = take(struct.unpack(">H", take(2))[0])
    out.append("ciphers " + " ".join(SUITES.get(x, "%04x" % x) for x in struct.unpack(">%dH" % (len(c) // 2), c)))
    out.append("compression " + take(take(1)[0]).hex())
    end = at + 2 + struct.unpack(">H", h[at:at + 2])[0]; take(2)
    while at < end:
        t, n = struct.unpack(">HH", take(4)); d = take(n)
        if t == 51:                       # which groups, and how long: not the keys
            s, i = [], 2
            while i < n: g, l = struct.unpack(">HH", d[i:i + 4]); s.append("%04x (%d bytes)" % (g, l)); i += 4 + l
            d = ", ".join(s)
        elif t == 35: d = "%d bytes" % n
        else: d = d.hex()
        out.append("%s %s" % (EXT.get(t, "extension %d" % t), d))
    return "\n".join(out) + "\n"

def catch(port, name):
    s = socket.create_server(("127.0.0.1", port)); s.settimeout(240)
    while True:
        c, _ = s.accept(); c.settimeout(60); b = b""
        try:
            while len(b) < 9 or len(b) < want:   # noqa: F821 (known from the first nine bytes)
                r = c.recv(65536)
                if not r: break
                b += r
                if len(b) >= 9: want = 9 + int.from_bytes(b[6:9], "big") + 5 * ((int.from_bytes(b[6:9], "big") + 4) // 16384)
        except OSError: pass
        c.close()
        if len(b) > 9 and b[0] == 22: break
    h, i = b"", 0                                # the records put together
    while i + 5 <= len(b) and b[i] == 22: n = int.from_bytes(b[i + 3:i + 5], "big"); h += b[i + 5:i + 5 + n]; i += 5 + n
    open(name, "w").write(text(h))

def same(a, b):
    A, B = (dict(l.rstrip("\n").partition(" ")[::2] for l in open(f)) for f in (a, b)); bad = 0
    # some programs (OpenSSL doesn't, GnuTLS does) put their extensions in another order each time: compared by name
    for k in sorted(set(A) | set(B)):
        if k == "ciphers" or A.get(k) == B.get(k): continue
        print("   differs: %s\n     %s\n     %s" % (k, A.get(k), B.get(k))); bad = 1
    x, y = A["ciphers"].split(), B["ciphers"].split()
    if sorted(x) != sorted(y): print("   ciphers added or taken away: %s" % " ".join(sorted(set(x) ^ set(y)))); bad = 1
    rest = lambda l: [c for c in l if "CHACHA20" not in c and not c.lower().startswith("cca")]
    if rest(x) != rest(y): print("   the other ciphers' order isn't the same"); bad = 1
    print("   first: %s -> %s; %d ciphers, %s" % (x[0], y[0], len(y), "FAILED" if bad else "all else the same")); return bad

if __name__ == "__main__":
    if sys.argv[1] == "--same": sys.exit(same(*sys.argv[2:4]))
    catch(int(sys.argv[1]), sys.argv[2])
