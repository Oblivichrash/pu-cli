import base64
import json
import math
import os
import socket
import struct
import sys
import time

HOST, PORT = sys.argv[1], int(sys.argv[2])
KEY = "dGhlIHNhbXBsZSBub25jZQ=="
DUMP = {"input_audio_buffer.committed", "conversation.item.added", "conversation.item.done",
        "response.done", "response.output_item.added", "response.content_part.added",
        "response.content_part.done", "response.output_text.done", "response.output_audio.done"}


def ws_connect():
    s = socket.create_connection((HOST, PORT), timeout=10)
    req = (f"GET /v1/realtime HTTP/1.1\r\nHost: {HOST}:{PORT}\r\n"
           "Upgrade: websocket\r\nConnection: Upgrade\r\n"
           f"Sec-WebSocket-Key: {KEY}\r\nSec-WebSocket-Version: 13\r\n\r\n")
    s.sendall(req.encode())
    buf = b""
    while b"\r\n\r\n" not in buf:
        buf += s.recv(4096)
    head, _, rest = buf.partition(b"\r\n\r\n")
    assert b"101" in head.split(b"\r\n")[0], head
    return s, rest


def ws_recv(s, timeout=2.0):
    s.settimeout(timeout)
    try:
        h = s.recv(2)
        if len(h) < 2:
            return None
        fin_op, ln = h[0], h[1]
        opcode = fin_op & 0x0F
        ln &= 0x7F
        if ln == 126:
            ln = struct.unpack(">H", s.recv(2))[0]
        elif ln == 127:
            ln = struct.unpack(">Q", s.recv(8))[0]
        payload = b""
        while len(payload) < ln:
            chunk = s.recv(min(65536, ln - len(payload)))
            if not chunk:
                break
            payload += chunk
        return opcode, payload
    except socket.timeout:
        return ("timeout", b"")


def ws_send(s, text):
    payload = text.encode()
    mask = os.urandom(4)
    header = bytes([0x81])
    n = len(payload)
    if n < 126:
        header += bytes([0x80 | n])
    elif n < 65536:
        header += bytes([0x80 | 126]) + struct.pack(">H", n)
    else:
        header += bytes([0x80 | 127]) + struct.pack(">Q", n)
    masked = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
    s.sendall(header + mask + masked)


def main():
    s, rest = ws_connect()

    def pump(seconds, label):
        t0 = time.time()
        while time.time() - t0 < seconds:
            got = ws_recv(s, 1.0)
            if got is None:
                return False
            op, payload = got
            if op == "timeout":
                continue
            if op == 1:
                try:
                    ev = json.loads(payload)
                    etype = ev.get("type", "?")
                    if etype in DUMP:
                        print(f"===== {etype}:")
                        print(json.dumps(ev, ensure_ascii=False)[:1800])
                except Exception:
                    pass
        return True

    pump(3, "connect")
    ws_send(s, json.dumps({"type": "session.update",
                           "session": {"output_modalities": ["text", "audio"]}}))
    pump(2, "update")
    pcm = b"".join(struct.pack("<h", int(2000 * math.sin(2 * math.pi * 300 * i / 16000)))
                   for i in range(16000))
    ws_send(s, json.dumps({"type": "input_audio_buffer.append",
                           "audio": base64.b64encode(pcm).decode()}))
    pump(1, "append")
    ws_send(s, json.dumps({"type": "input_audio_buffer.commit"}))
    ws_send(s, json.dumps({"type": "response.create"}))
    pump(45, "response")
    s.close()


main()
