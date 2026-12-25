#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Published AEAD test vectors to one line each:  ALG KEY IV AAD PT CT TAG RESULT WHERE  (hex, "-" for empty, PT "*" where the file gives none
# and "?" for RFC 8439 A.5, whose text the test knows by its beginning; RESULT valid or invalid)
# for scripts/tests/nettle-vectors.c. The files aren't kept here; these are the ones it was made for (SHA-256):
#   https://raw.githubusercontent.com/C2SP/wycheproof/main/testvectors_v1/aes_gcm_test.json             985e5ecc172e181e...  (Apache 2.0)
#   https://raw.githubusercontent.com/C2SP/wycheproof/main/testvectors_v1/chacha20_poly1305_test.json    fe61d25f90e1bde4...
#   https://www.rfc-editor.org/rfc/rfc8439.txt                                                            25bef70fbf7a07ff...
#   https://csrc.nist.gov/CSRC/media/Projects/Cryptographic-Algorithm-Validation-Program/documents/mac/gcmtestvectors.zip
#                                                     f9fc479e134cde29...  unpacked: gcmEncryptExtIV*.rsp and gcmDecrypt*.rsp
#   python3 -I scripts/tests/nettle-vectors.py aes_gcm_test.json chacha20_poly1305_test.json rfc8439.txt gcm*.rsp > vectors.txt
import json, re, sys
def h(x): return x if x else "-"
out = []
def wyche(f, alg):
    j = json.load(open(f))
    for g in j["testGroups"]:
        for t in g["tests"]:
            out.append((alg, t["key"], t["iv"], t["aad"], t["msg"], t["ct"], t["tag"], "valid" if t["result"] != "invalid" else "invalid", "wycheproof-%d%s" % (t["tcId"], "-" + "-".join(t["flags"]) if t["flags"] else "")))
def dump(lines, label):
    i = next(k for k, l in enumerate(lines) if l.strip().rstrip(":") == label); b = ""; want = 0
    for l in lines[i + 1:]:
        m = re.match(r"^\s*(\d{3})  ((?:[0-9a-f]{2} ){0,15}[0-9a-f]{2})(?:  |$)", l)
        if m:
            assert int(m.group(1)) == want, (label, l); b += m.group(2).replace(" ", ""); want += 16; continue
        if b and not l.strip(): break
        if b: break
    assert b, label; return b
def colon(lines, label):
    i = next(k for k, l in enumerate(lines) if l.strip() == label); return "".join(x.strip().strip(":").replace(":", "") for x in lines[i + 1:i + 2])
def rfc(f):
    L = open(f).read().split("\n"); a = L.index("2.8.2.  Example and Test Vector for AEAD_CHACHA20_POLY1305"); s = L[a:a + 120]
    pt, aad, key, iv, fixed, ct = dump(s, "Plaintext"), dump(s, "AAD"), dump(s, "Key"), dump(s, "IV"), dump(s, "32-bit fixed-common part"), dump(s, "Ciphertext")
    tag = colon(s, "Tag:"); assert len(tag) == 32 and bytes.fromhex(pt).startswith(b"Ladies and Gentlemen"), tag
    out.append(("chacha", key, fixed + iv, aad, pt, ct, tag, "valid", "rfc8439-2.8.2"))
    a = L.index("A.5.  ChaCha20-Poly1305 AEAD Decryption"); s = L[a:a + 200]
    key, ct, nonce, aad, tag = dump(s, "The ChaCha20 Key"), dump(s, "Ciphertext"), dump(s, "The nonce"), dump(s, "The AAD"), dump(s, "Received Tag")
    out.append(("chacha", key, nonce, aad, "?", ct, tag, "valid", "rfc8439-A.5"))   # plaintext checked by its beginning, in the test
def nist(f):
    rec = {}; kind = "enc" if "Encrypt" in f else "dec"; n = 0
    for l in open(f):
        l = l.strip()
        if l.startswith("Count = "): rec = {}
        elif " = " in l and not l.startswith("["): k, v = l.split(" = ", 1); rec[k] = v
        elif l.endswith("=") and not l.startswith("["): rec[l[:-1].strip()] = ""
        elif l == "FAIL": rec["FAIL"] = 1
        if rec and ("PT" in rec or "FAIL" in rec) and "Tag" in rec and "CT" in rec:
            out.append(("gcm", rec["Key"], rec["IV"], rec.get("AAD", ""), "*" if rec.get("FAIL") else rec["PT"], rec["CT"], rec["Tag"], "invalid" if rec.get("FAIL") else "valid", "nist-%s-%s-%d" % (kind, f.split("/")[-1].split(".")[0][-3:], n))); rec = {}; n += 1
args = sys.argv[1:]; wyche(args[0], "gcm"); wyche(args[1], "chacha"); rfc(args[2])
for f in args[3:]: nist(f)
for r in out: print(" ".join(h(x) for x in r))
print("%d vectors" % len(out), file=sys.stderr)
