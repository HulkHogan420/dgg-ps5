"""A made-up secure site for forward_test: /safe forwards to a secure page, /unsafe to an unsecured one.
Usage: forward_server.py <empty folder>. Puts its certificate there as ca-bundle.crt, then its two port numbers in "ports"."""
import http.server, os, ssl, subprocess, sys, threading

folder = sys.argv[1]
at = lambda name: os.path.join(folder, name)
subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2", "-subj", "/CN=localhost",
                "-addext", "subjectAltName=DNS:localhost", "-keyout", at("key"), "-out", at("ca-bundle.crt")], check=True, capture_output=True)


class Page(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        to = {"/safe": f"https://localhost:{secure.server_port}/page", "/unsafe": f"http://localhost:{plain.server_port}/page"}.get(self.path)
        self.send_response(302 if to else 200)
        if to: self.send_header("Location", to)
        self.send_header("Content-Length", "0" if to else "5")
        self.end_headers()
        if not to: self.wfile.write(b"hello")

    def do_POST(self):
        self.rfile.read(int(self.headers["Content-Length"]))
        self.do_GET()

    def log_message(self, *_): pass


secure = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Page)
plain = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Page)
context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
context.load_cert_chain(at("ca-bundle.crt"), at("key"))
secure.socket = context.wrap_socket(secure.socket, server_side=True)
for one in (secure, plain): threading.Thread(target=one.serve_forever, daemon=True).start()
with open(at("ports.new"), "w") as out: out.write(f"{secure.server_port} {plain.server_port}")
os.rename(at("ports.new"), at("ports"))
# Goes on until the test closes the other end, or for a minute.
threading.Timer(60, lambda: os._exit(0)).start()
sys.stdin.read()
os._exit(0)
