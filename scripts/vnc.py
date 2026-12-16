"""Screenshot and input for a guest through its VNC server.

  vnc.py PORT shot FILE.png
  vnc.py PORT keys Return Down Alt+F4 text:hello wait:500
  vnc.py PORT click X Y
"""
import socket
import struct
import sys
import time

from PIL import Image

KEYS = {"Return": 0xFF0D, "Escape": 0xFF1B, "Tab": 0xFF09, "Space": 0x20,
        "Left": 0xFF51, "Up": 0xFF52, "Right": 0xFF53, "Down": 0xFF54,
        "Alt": 0xFFE9, "Control": 0xFFE3, "Shift": 0xFFE1, "Delete": 0xFFFF,
        "Home": 0xFF50, "End": 0xFF57, "Backspace": 0xFF08}
KEYS.update({f"F{n}": 0xFFBD + n for n in range(1, 13)})


class Vnc:
    def __init__(self, port):
        self.s = socket.create_connection(("127.0.0.1", port), timeout=20)
        self.take(12)
        self.s.sendall(b"RFB 003.008\n")
        if 1 not in self.take(self.take(1)[0]):
            raise SystemExit("the VNC server wants a password")
        self.s.sendall(b"\x01")
        self.take(4)
        self.s.sendall(b"\x01")
        self.width, self.height = struct.unpack(">HH", self.take(4))
        self.take(16)
        self.take(struct.unpack(">I", self.take(4))[0])
        # 32-bit BGRX, raw rectangles only
        self.s.sendall(b"\x00\0\0\0" + struct.pack(
            ">BBBBHHHBBBxxx", 32, 24, 0, 1, 255, 255, 255, 16, 8, 0))
        self.s.sendall(struct.pack(">BxHi", 2, 1, 0))

    def take(self, count):
        data = bytearray()
        while len(data) < count:
            part = self.s.recv(count - len(data))
            if not part:
                raise EOFError
            data += part
        return bytes(data)

    def shot(self, path):
        image = Image.new("RGB", (self.width, self.height))
        self.s.sendall(struct.pack(">BBHHHH", 3, 0, 0, 0, self.width, self.height))
        left = self.width * self.height
        while left > 0:
            kind = self.take(1)[0]
            if kind == 0:
                for _ in range(struct.unpack(">xH", self.take(3))[0]):
                    x, y, w, h, encoding = struct.unpack(">HHHHi", self.take(12))
                    if encoding:
                        raise SystemExit(f"unexpected encoding {encoding}")
                    if w and h:
                        data = self.take(w * h * 4)
                        image.paste(Image.frombytes("RGB", (w, h), data, "raw", "BGRX"), (x, y))
                    left -= w * h
            elif kind == 1:
                self.take(3)
                self.take(struct.unpack(">H", self.take(2))[0] * 6)
            elif kind == 3:
                self.take(3)
                self.take(struct.unpack(">I", self.take(4))[0])
        image.save(path)

    def key(self, code, down):
        self.s.sendall(struct.pack(">BBHI", 4, down, 0, code))
        time.sleep(0.04)

    def press(self, text):
        codes = [KEYS.get(part) or ord(part) for part in text.split("+")]
        for code in codes:
            self.key(code, 1)
        for code in reversed(codes):
            self.key(code, 0)
        time.sleep(0.1)

    def click(self, x, y):
        for buttons in (0, 1, 0):
            self.s.sendall(struct.pack(">BBHH", 5, buttons, x, y))
            time.sleep(0.12)


def main():
    vnc = Vnc(int(sys.argv[1]))
    action, rest = sys.argv[2], sys.argv[3:]
    if action == "shot":
        vnc.shot(rest[0])
    elif action == "click":
        vnc.click(int(rest[0]), int(rest[1]))
    elif action == "keys":
        for item in rest:
            if item.startswith("text:"):
                for letter in item[5:]:
                    vnc.press(letter)
            elif item.startswith("wait:"):
                time.sleep(int(item[5:]) / 1000)
            else:
                vnc.press(item)
    time.sleep(0.3)


main()
