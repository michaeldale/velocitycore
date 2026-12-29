"""A made-up update server for run-update.ps1 and run-report.ps1: update-server.py <port> <folder>

Answers like the real one, from files read anew for each request: check.txt, SIGNED.TXT,
notes.txt and package.zip. If the file "cut" is there, a package ends half way.

A report is kept as received.txt. The answer is answer.txt, whose first line is the HTTP
status, or a made-up success if that file is not there. If the file "silent" is there, the
report is taken and the connection closed without an answer.

Each request is added to requests.log. It listens on this computer only; the QEMU guest
reaches it as 10.0.2.2.
"""
import http.server
import pathlib
import sys

FOLDER = pathlib.Path(sys.argv[2])
FILES = {"check": "check.txt", "signed": "SIGNED.TXT", "notes": "notes.txt", "get": "package.zip"}
TAKEN = (
    "200\r\n[report]\r\nstatus=ok\r\nreport=V9X-4F7K2Q\r\nkey=66251c8b3da83e3482b00d68a7835f99\r\n"
    "files=1\r\nmessage=Report received.\r\n"
)


class Handler(http.server.BaseHTTPRequestHandler):
    def note(self):
        with open(FOLDER / "requests.log", "a") as log:
            log.write(f"{self.command} {self.path} | {self.headers.get('User-Agent')}\n")

    def answer(self, status, data, kind="text/plain"):
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()

    def do_GET(self):
        self.note()
        parts = self.path.split("?")[0].split("/")
        name = FILES.get(parts[2]) if len(parts) > 2 and parts[1] == "v9update" else None
        if not name or not (FOLDER / name).exists():
            self.send_error(404)
            return
        data = (FOLDER / name).read_bytes()
        self.answer(200, data, "application/zip" if parts[2] == "get" else "text/plain")
        if parts[2] == "get" and (FOLDER / "cut").exists():
            data = data[: len(data) // 2]
        self.wfile.write(data)

    def do_POST(self):
        self.note()
        if self.path.split("?")[0] != "/v9update/report":
            self.send_error(404)
            return
        length = int(self.headers.get("Content-Length", 0))
        (FOLDER / "received.txt").write_bytes(self.rfile.read(length))
        if (FOLDER / "silent").exists():
            self.close_connection = True
            return
        file = FOLDER / "answer.txt"
        text = file.read_bytes().decode("ascii") if file.exists() else TAKEN
        status, _, text = text.partition("\r\n")
        self.answer(int(status), text.encode("ascii"))
        self.wfile.write(text.encode("ascii"))

    def log_message(self, *args):
        pass


http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1])), Handler).serve_forever()
