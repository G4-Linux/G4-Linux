#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Help's agent where the website sends it to another address (301, 302, 303, 307, 308): it says that the
address is probably wrong, and goes nowhere with a session's secret. Two websites on this machine, over
http and over https (with a certificate of the test's own).

  help-redirects.py [TREE]      (default: this one; an older copy, to see it fail)
In the build machine; it needs openssl, and unshare for the part that needs root."""
import http.server, importlib.machinery, importlib.util, os, ssl, subprocess, sys, tempfile, threading, urllib.error

TOP = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
AGENT = TOP + "/help/g4-help-agent"
failed = 0


def check(what, right, got=""):
    global failed
    print(("ok   " if right else "FAIL ") + what + ("" if right else f": {got}"))
    failed += not right


class Website(http.server.BaseHTTPRequestHandler):
    """Its server's "say" is the code it answers with, "to" where it sends people, "heard" what came."""
    protocol_version = "HTTP/1.1"

    def answer(self):
        self.rfile.read(int(self.headers.get("Content-Length") or 0))
        self.server.heard.append((self.command, self.path, self.headers.get("Authorization")))
        body = b"{}" if self.server.say == 200 else b"Redirecting..."
        self.send_response(self.server.say)
        if self.server.say != 200:
            self.send_header("Location", self.server.to + self.path)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    do_GET = do_POST = do_DELETE = answer

    def log_message(self, *_):
        pass


def website(cert=None):
    s = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Website)
    s.say, s.to, s.heard = 200, "", []
    if cert:
        c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        c.load_cert_chain(cert)
        s.socket = c.wrap_socket(s.socket, server_side=True)
    s.at = f"http{'s' if cert else ''}://localhost:{s.server_port}"
    threading.Thread(target=s.serve_forever, daemon=True).start()
    return s


with tempfile.TemporaryDirectory() as d:
    cert = d + "/cert.pem"
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2", "-subj", "/CN=localhost",
                    "-addext", "subjectAltName=DNS:localhost", "-keyout", cert, "-out", d + "/crt"], check=True, capture_output=True)
    with open(cert, "a") as f:
        f.write(open(d + "/crt").read())
    os.environ["SSL_CERT_FILE"] = d + "/crt"
    for v in ("https_proxy", "HTTPS_PROXY", "all_proxy", "ALL_PROXY", "http_proxy"):
        os.environ.pop(v, None)
    loader = importlib.machinery.SourceFileLoader("agent", AGENT)
    sys.dont_write_bytecode = True
    agent = importlib.util.module_from_spec(importlib.util.spec_from_loader("agent", loader))
    loader.exec_module(agent)
    for kind in ("http", "https"):
        first, other = website(cert if kind == "https" else None), website()
        first.to = other.at
        os.environ["G4_HELP_BASE"] = first.at + "/api/help"
        for first.say in (301, 302, 303, 307, 308):
            other.heard.clear()
            got = []
            for method, path, secret in (("POST", "/session", None), ("GET", "/poll?id=x", "a-secret"), ("DELETE", "/session?id=x", "a-secret")):
                try:
                    agent.request(method, path, {} if method == "POST" else None, secret)
                    got.append("no error")
                except urllib.error.HTTPError as e:
                    got.append(e.code)
                except Exception as e:
                    got.append(repr(e))
            check(f"{kind}, {first.say}: an error, whatever is asked", got == [first.say] * 3, got)
            check(f"{kind}, {first.say}: the other website hears nothing", not other.heard, other.heard)
        first.say = 308
        r = subprocess.run(["unshare", "-r", sys.executable, AGENT, "start"], env=dict(os.environ, G4_HELP_DIR=d + "/" + kind),
                           capture_output=True, text=True)
        said = open(f"{d}/{kind}/state").read()
        error = next((l[6:] for l in said.splitlines() if l.startswith("error=")), "")
        check(f"{kind}: the owner reads what is wrong", r.returncode == 1 and "probably wrong" in error and error.endswith(os.environ["G4_HELP_BASE"]),
              error or r.stderr)
        print("     " + error)
        first.say = 200
        check(f"{kind}: a website that answers is still heard", agent.request("GET", "/poll?id=x", secret="a-secret") == {}
              and first.heard[-1][2] == "Bearer a-secret", first.heard[-1])
sys.exit(failed > 0)
