"""A made-up update server for run-update.ps1: update-server.py <port> <folder>

Answers like the real one, from files read anew for each request: check.txt, SIGNED.TXT,
notes.txt and package.zip. If the file "cut" is there, a package ends half way. Each
request is added to requests.log. It listens on this computer only; the QEMU guest reaches
it as 10.0.2.2.
"""
import http.server
import pathlib
import sys

FOLDER = pathlib.Path(sys.argv[2])
FILES = {"check": "check.txt", "signed": "SIGNED.TXT", "notes": "notes.txt", "get": "package.zip"}


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        with open(FOLDER / "requests.log", "a") as log:
            log.write(f"{self.path} | {self.headers.get('User-Agent')}\n")
        parts = self.path.split("?")[0].split("/")
        name = FILES.get(parts[2]) if len(parts) > 2 and parts[1] == "v9update" else None
        if not name or not (FOLDER / name).exists():
            self.send_error(404)
            return
        data = (FOLDER / name).read_bytes()
        self.send_response(200)
        self.send_header("Content-Type", "application/zip" if parts[2] == "get" else "text/plain")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        if parts[2] == "get" and (FOLDER / "cut").exists():
            data = data[: len(data) // 2]
        self.wfile.write(data)

    def log_message(self, *args):
        pass


http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1])), Handler).serve_forever()
