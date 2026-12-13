import base64
import hashlib
import json
import socket
import struct
import sys

PORT = int(sys.argv[1])
GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"


def accept_key(key):
    return base64.b64encode(hashlib.sha1((key + GUID).encode()).digest()).decode()


def frame(opcode, payload, fin=True):
    header = bytes([(0x80 if fin else 0) | opcode])
    n = len(payload)
    if n < 126:
        header += bytes([n])
    elif n < 65536:
        header += bytes([126]) + struct.pack(">H", n)
    else:
        header += bytes([127]) + struct.pack(">Q", n)
    return header + payload


def send_event(conn, event):
    conn.sendall(frame(1, json.dumps(event).encode()))


def read_frame(conn):
    h = conn.recv(2)
    if len(h) < 2:
        return None
    fin_op, ln = h[0], h[1]
    opcode = fin_op & 0x0F
    masked = ln & 0x80
    ln &= 0x7F
    if ln == 126:
        ln = struct.unpack(">H", conn.recv(2))[0]
    elif ln == 127:
        ln = struct.unpack(">Q", conn.recv(8))[0]
    mask = conn.recv(4) if masked else None
    payload = b""
    while len(payload) < ln:
        chunk = conn.recv(min(65536, ln - len(payload)))
        if not chunk:
            break
        payload += chunk
    if mask:
        payload = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
    return opcode, payload


srv = socket.socket()
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(("127.0.0.1", PORT))
srv.listen(1)
print(f"mock realtime server on {PORT}", flush=True)
conn, _ = srv.accept()
handshake = conn.recv(4096).decode()
key_line = [l for l in handshake.split("\r\n") if l.startswith("Sec-WebSocket-Key")][0]
key = key_line.split(": ", 1)[1].strip()
conn.sendall(("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
              f"Connection: Upgrade\r\nSec-WebSocket-Accept: {accept_key(key)}\r\n\r\n").encode())
send_event(conn, {"type": "session.created", "session": {"id": "sess_mock", "model": "mock"}})

captured = []
running = True
while running:
    got = read_frame(conn)
    if got is None:
        break
    opcode, payload = got
    if opcode == 8:
        break
    if opcode != 1:
        continue
    try:
        ev = json.loads(payload)
    except Exception:
        continue
    etype = ev.get("type", "?")
    if etype == "session.update":
        tools = ev.get("session", {}).get("tools", [])
        print(f"MOCK: session.update declared {len(tools)} tools", flush=True)
        send_event(conn, {"type": "session.updated", "session": ev.get("session", {})})
    elif etype == "response.create":
        call_id = "call_mock_1"
        item = {"id": "item_mock_call", "object": "realtime.item", "type": "function_call",
                "name": "read_file", "call_id": call_id,
                "arguments": "{\"path\": \"/etc/hostname\"}", "status": "completed"}
        send_event(conn, {"type": "response.created", "response": {"id": "resp_mock_1"}})
        send_event(conn, {"type": "response.output_item.added", "output_index": 0,
                          "item": {k: item[k] for k in ("id", "type")}})
        send_event(conn, {"type": "response.output_item.done", "output_index": 0, "item": item})
        send_event(conn, {"type": "response.done", "response": {
            "id": "resp_mock_1", "status": "completed", "output": [item],
            "usage": {"output_tokens": 5}}})
    elif etype == "conversation.item.create":
        item = ev.get("item", {})
        if item.get("type") == "function_call_output":
            output = item.get("output", "")
            captured.append(output)
            print(f"CAPTURED_OUTPUT: {output}", flush=True)
            text = "The hostname has been read and is spoken now."
            send_event(conn, {"type": "response.created", "response": {"id": "resp_mock_2"}})
            send_event(conn, {"type": "response.output_item.added", "output_index": 0,
                              "item": {"id": "item_mock_msg", "type": "message",
                                       "role": "assistant", "status": "in_progress",
                                       "content": []}})
            send_event(conn, {"type": "response.output_text.delta", "delta": text})
            send_event(conn, {"type": "response.output_text.done", "text": text})
            send_event(conn, {"type": "response.done", "response": {
                "id": "resp_mock_2", "status": "completed",
                "output": [{"id": "item_mock_msg", "type": "message", "role": "assistant",
                            "content": [{"type": "output_text", "text": text}]}]}})
    elif etype == "input_audio_buffer.commit":
        send_event(conn, {"type": "input_audio_buffer.committed", "item_id": "item_mock_user"})

print(f"MOCK: captured {len(captured)} function_call_output(s)", flush=True)
conn.close()
