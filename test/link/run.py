"""A stand-in Muse. Runs the device's connection code against it, once per scenario, all side by side.

Needs the Muse Gadget SDK (for the server side of the encryption) and Python's cryptography package:
  <ESP-IDF python> test/link/run.py build-host/link/link <muse-gadget-sdk folder>
"""
import asyncio
import base64
import json
import os
import random
import struct
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, sys.argv[2] + "/linux/src")
from musegadget.noise import (ApplicationResponse, BodyChunk, NoiseFrameDecoder, NoiseXXResponder,  # noqa: E402
                              ServiceFrame, encode_noise_frames)
from musegadget.noise.envelope import Reset, ServiceType, decode_service_frame, decode_service_request  # noqa: E402
from musegadget.noise.transport import encode_response_envelope  # noqa: E402


class Muse:
    def __init__(self, opt):
        self.opt, self.problems, self.refreshes, self.pongs, self.refused = opt, [], 0, 0, 0
        self.tries = self.pings = self.resets = self.beats = self.wakes = 0
        self.up = False
        self.valid = "access-2" if opt.get("expired") else "access-1"

    def check(self, ok, what):
        if not ok:
            self.problems.append(what)

    async def api(self, r, w):
        head = (await r.readuntil(b"\r\n\r\n")).decode()
        low = head.lower()
        n = int(low.split("content-length: ")[1].split("\r\n")[0])
        body = await r.readexactly(n)
        status, out = 404, {}
        self.check("x-api-version: 1.0.0" in low, "api version")
        if head.startswith("GET /fetch_vms "):
            status = 200 if f"Bearer {self.valid}\r\n" in head and not self.opt.get("never_valid") else 401
            if status == 200:
                status = self.opt.get("vms_status", 200)
                out = self.opt.get("vms", {"vm_list": [{"vm_id": "other", "vm_auth_token": "no"},
                                                       {"vm_id": "vm1&x", "vm_auth_token": "vmtok", "default": True}]})
        elif head.startswith("POST /device_token/refresh "):
            self.refreshes += 1
            self.check("Bearer hatch_refresh:refresh-1\r\n" in head, "refresh header")
            self.check(json.loads(body) == {"device_id": "gadget-f70518", "sdk_token": "mgst_test"}, "refresh body")
            status = self.opt.get("refresh_status", 200)
            out = {"access_token": "access-2", "refresh_token": "refresh-2"}
        elif head.startswith("POST /vm/wake "):
            self.wakes += 1
            self.check(f"Bearer {self.valid}\r\n" in head and json.loads(body) == {"vm_id": "vm1&x"}, "wake request")
            status = self.opt.get("wake_status", 403)
        data = json.dumps(out).encode()
        if self.opt.get("cut"):
            w.write(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % len(data) + data[:-5])
        else:
            w.write(b"HTTP/1.1 %d X\r\nContent-Length: %d\r\n\r\n" % (status, len(data)) + data)
        await w.drain()
        w.close()

    def ws(self, payload, op=2):
        n = len(payload)
        self.w.write(bytes([0x80 | op]) + (bytes([n]) if n < 126 else b"\x7e" + struct.pack(">H", n) if n < 65536
                                           else b"\x7f" + struct.pack(">Q", n)) + payload)

    async def recv(self):
        while True:
            a, b = await self.r.readexactly(2)
            self.check(a & 0x80 and b & 0x80, "frames must be final and masked")
            n = b & 127
            if n == 126:
                n = struct.unpack(">H", await self.r.readexactly(2))[0]
            elif n == 127:
                n = struct.unpack(">Q", await self.r.readexactly(8))[0]
            mask = await self.r.readexactly(4)
            data = bytes(c ^ mask[i & 3] for i, c in enumerate(await self.r.readexactly(n)))
            if a & 15 == 9:
                self.pings += 1
                if not self.opt.get("deaf") or self.tries > 1:
                    self.ws(data, 10)
                continue
            if a & 15 == 10:
                self.check(data == b"hi", "pong")
                self.pongs += 1
                continue
            return data

    async def frame(self):
        while True:
            whole = self.decoder.decode(self.rx.decrypt_with_ad(b"", await self.recv()))
            if whole is not None:
                q = decode_service_request(whole)
                return q.service, decode_service_frame(q.payload)

    def send(self, frame):
        for part in encode_noise_frames(encode_response_envelope(frame)):
            self.ws(self.tx.encrypt_with_ad(b"", part))

    def respond(self, stream, status=200, body=b"", end=False):
        self.send(ServiceFrame.response(stream, ApplicationResponse(status=status, body=body, end_body=end)))

    def control(self, *messages):
        data = b"".join(struct.pack("<I", len(m)) + m for m in (json.dumps(x).encode() if x else b"" for x in messages))
        cut = random.randrange(len(data))
        for part in (data[:cut], data[cut:]):
            self.send(ServiceFrame.body_chunk(1, BodyChunk(data=part)))

    def events(self, *items):
        self.raw(b"".join(json.dumps({"type": "event", "event": e, "payload": p}).encode() + b"\n" for e, p in items))

    def raw(self, data):
        cuts = sorted(random.randrange(len(data)) for _ in range(3))
        for a, b in zip([0, *cuts], [*cuts, len(data)]):
            self.send(ServiceFrame.body_chunk(2, BodyChunk(data=data[a:b])))

    async def session(self, r, w):
        self.r, self.w = r, w
        try:
            await self.talk()
            await w.drain()
            if self.opt.get("drop") != "end" and self.up:
                while True:
                    await self.frame()  # refused commands and pongs
                    self.refused += 1
        except (asyncio.IncompleteReadError, ConnectionError):
            pass
        finally:
            w.close()

    async def talk(self):
        opt = self.opt
        head = (await self.r.readuntil(b"\r\n\r\n")).decode()
        self.check(head.startswith("GET /v1/noise?vm_id=vm1%26x HTTP/1.1\r\n"), "address")
        self.check("Authorization: Bearer vmtok\r\n" in head, "vm token")
        self.tries += 1
        if status := opt.get("ws_status") or ((self.tries <= opt.get("asleep", 0) or opt.get("needs_wake") and not self.wakes) and 502):
            self.w.write(b"HTTP/1.1 %d No\r\nContent-Length: 0\r\n\r\n" % status)
            return
        self.up = True
        self.w.write(b"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n\r\n")
        noise = NoiseXXResponder()
        noise.initialize()
        two = noise.read_message1_and_write_message2(await self.recv())
        if opt.get("bad_handshake"):
            two = two[:-1] + bytes([two[-1] ^ 1])
        self.ws(b"hi", 9)
        self.ws(two)
        noise.read_message3(await self.recv())
        self.tx, self.rx = noise.split()
        self.decoder = NoiseFrameDecoder()

        service, f = await self.frame()
        self.check((service, f.stream_id, f.kind, f.value.path, f.value.end_body) ==
                   (ServiceType.SERVICE_GADGET, 1, "request", "/api/gadget/control", False), "control request")
        self.respond(1, opt.get("control_status", 200))
        service, f = await self.frame()
        size = struct.unpack("<I", f.value.data[:4])[0]
        reg = json.loads(f.value.data[4:])
        self.check(size == len(f.value.data) - 4 and reg["method"] == "link.register", "register")
        self.check(reg["params"]["node_id"] == "gadget-f70518" and set(reg["params"]["commands_v2"]) == {"device.health", "device.guide"} and reg["params"]["display_name"] == "MuseGadget-F70518", "register params")
        if opt.get("unpaired"):
            return self.control({"type": "evt", "event": "link.unpaired"})
        self.control(None, {"type": "res", "id": reg["id"], "ok": not opt.get("reject"), "result": {"status": "registered"}},
                     {"method": "link.invoke", "id": "inv-1", "command": "system.run"}, {"method": "link.invoke", "id": "inv-2", "command": "device.health"},
                     {"method": "link.invoke", "id": "inv-3", "command": "device.guide"})

        service, f = await self.frame()
        while f.kind == "body_chunk":  # these may come before or after the chat is opened
            self.told(f)
            service, f = await self.frame()
        self.check((service, f.stream_id, f.value.path, f.value.body, f.value.end_body) ==
                   (ServiceType.SERVICE_DAEMON, 2, "/chat/subscribe", b"{}", True), "subscribe")
        self.check({h.key.lower() for h in f.value.headers} >= {"x-request-id", "x-app-id", "content-type", "accept"}, "headers")
        self.respond(2, opt.get("subscribe_status", 200))
        self.raw(b'{"type":"heartbeat"}\n')

        for stream in range(3, 3 + opt.get("answers", 1)):
            if await self.question(stream):
                return
            if opt.get("notice"):  # after the answer is settled, and before the next question
                await asyncio.sleep(4.5 / 4)
                self.raw(b'{"type":"event","event":"message.assistant","payload":{"message_id":"n%d","content":"A NOTICE"}}\n' % stream)

    def told(self, f):
        m = json.loads(f.value.data[4:])
        self.check(f.stream_id == 1, "control stream")
        if m["method"] == "link.heartbeat":
            self.beats += 1
            return
        self.check(m["method"] == "link.result" and m["ok"] is (m["id"] != "inv-1"), "command answer")
        if m["id"] == "inv-2":
            self.check(m["payload"] == {"battery_percent": 82, "battery_mv": 3900, "charging": False, "usb_power": True}, "health")
        if m["id"] == "inv-3":
            self.check(m["payload"]["format"] == "markdown" and 0 < len(m["payload"]["guide"].encode()) <= 2048, "guide")
        self.refused += 1

    async def question(self, stream):
        opt = self.opt
        while True:
            service, f = await self.frame()
            if f.kind == "request":
                break
            self.told(f)
        self.check((service, f.stream_id, f.value.path) == (ServiceType.SERVICE_DAEMON, stream, "/chat/stream"), "chat")
        body = f.value.body
        end = f.value.end_body
        if opt.get("too_long"):
            self.respond(stream, 413, b"no", True)
            return True
        while not end:
            service, f = await self.frame()
            if f.kind == "reset":
                self.resets += 1
                return True
            self.check((service, f.stream_id, f.kind) == (ServiceType.SERVICE_DAEMON, stream, "body_chunk"), "chat part")
            self.check(len(f.value.data) <= 8192 + 8, "part size")
            body, end = body + f.value.data, f.value.end_body
        body = json.loads(body)
        if size := int(opt.get("env", {}).get("AUDIO", 0)):
            sound = base64.b64decode(body["items"][0].pop("data_base64"), validate=True)
            self.check(sound == bytes((i * 31 >> 3) & 255 for i in range(size)), "sound")
            self.check(body == {"node_id": "gadget-f70518", "message": "", "output_modality": "text",
                                "items": [{"type": "file", "mime_type": "audio/wav", "filename": "voice_note.wav"}]}, "voice body")
        else:
            self.check(body == {"node_id": "gadget-f70518", "message": "x" * int(opt.get("env", {}).get("LETTERS", 0)) or "Hello?", "output_modality": "text"}, "chat body")
        me, it = "u%d" % stream, "a%d" % stream
        mine = {"message_id": it, "reply_to_message_id": me, "session_id": "s1"}
        other = {"message_id": "zz", "reply_to_message_id": "u9", "session_id": "s1"}
        # The answer may start before the message is confirmed, mixed with someone else's.
        self.events(("message.user", {"message_id": me, "content": "[Voice note]"}),
                    ("agent.status", {"status": "running", "session_id": "s1"}), ("delta.message_start", mine),
                    ("delta.message_start", other), ("delta.text_append", {**other, "text": "WRONG"}))
        if opt.get("no_ack"):
            return True
        ack = json.dumps({"result": {"message_id": me, "session_id": "s1"}}).encode()
        self.respond(stream, opt.get("chat_status", 200), ack[:9])
        self.send(ServiceFrame.body_chunk(stream, BodyChunk(data=ack[9:], end_body=True)))
        if opt.get("chat_status"):
            return True
        if opt.get("reset"):
            self.send(ServiceFrame.reset(2, Reset()))
            return True
        if opt.get("silent"):
            return True
        self.ws(b"hi", 9)
        self.events(("message.user", {"message_id": me, "content": "What was said\n[file:audio/wav voice_note.wav]"}))
        for word in opt.get("words", ["Hello ", "inkpad", " — it’s Muse."]):
            self.events(("delta.text_append", {**mine, "text": word}))
        if opt.get("drop"):
            return True
        self.raw(json.dumps({"type": "event", "event": "noise", "payload": {"x": "y" * opt.get("noise", 10)}}).encode() + b"\n")
        self.events(("delta.message_done", other), ("delta.message_done", mine), ("agent.status", {"status": "idle", "session_id": "s1"}))


HELLO = "Hello inkpad — it’s Muse."
LONG = ["word %d " % i for i in range(1500)]
CASES = {
    "answer": ({}, {"text": HELLO, "error": "", "access": "access-1"}),
    "long answer": ({"words": LONG}, {"text": "".join(LONG).strip(), "error": ""}),
    "spoken": ({"env": {"AUDIO": "200044"}}, {"text": HELLO, "error": "", "heard": "What was said", "sent": 1}),
    "long text": ({"env": {"LETTERS": "15000"}}, {"text": HELLO, "error": "", "sent": 1}),
    "card fails": ({"env": {"AUDIO": "200044", "CARD_FAILS": "1"}}, {"text": "", "error": "SD card"}),
    "too long": ({"too_long": 1, "env": {"AUDIO": "2000044"}}, {"text": "", "error": "too long"}),
    "two questions": ({"answers": 2, "env": {"QUESTIONS": "2"}}, {"text": HELLO + "|" + HELLO, "error": "", "connections": 1, "sent": 2}),
    "notice in between": ({"notice": 1, "answers": 2, "env": {"QUESTIONS": "2", "PAUSE": "8", "SPEED": "4"}}, {"text": HELLO + "|" + HELLO, "error": "", "connections": 1}),
    "asleep at first": ({"asleep": 3, "env": {"SPEED": "10"}}, {"text": HELLO, "error": "", "phases": "34445675", "wakes": 1}),
    "asleep for long": ({"asleep": 33, "vms": {"vm_list": [{"vm_id": "vm1&x", "vm_auth_token": "vmtok", "vm_state": "SUSPENDED"}]}, "env": {"SPEED": "20"}},
                        {"text": HELLO, "error": "", "sent": 1, "wakes": 1}),
    "woken by inkpad": ({"needs_wake": 1, "wake_status": 200, "env": {"SPEED": "10"}}, {"text": HELLO, "error": "", "phases": "345675", "wakes": 1}),
    "waking fails": ({"asleep": 9, "wake_status": 500, "env": {"SPEED": "10"}}, {"text": HELLO, "error": "", "wakes": 2}),
    "awake": ({}, {"text": HELLO, "error": "", "wakes": 0}),
    "never wakes": ({"ws_status": 502, "env": {"SPEED": "20"}}, {"text": "", "error": "isn't answering", "pairAgain": False}),
    "stays connected": ({"env": {"QUESTIONS": "0", "STAY": "200", "SPEED": "20"}}, {"error": "", "connections": 1, "pings": 3}),
    "dead after a pause": ({"deaf": 1, "answers": 2, "env": {"QUESTIONS": "2", "PAUSE": "8", "SPEED": "4"}}, {"text": HELLO + "|" + HELLO, "error": "", "connections": 2, "sent": 2}),
    "enormous event": ({"noise": 400000}, {"text": HELLO, "error": ""}),
    "very large event": ({"noise": 150000}, {"text": HELLO, "error": ""}),
    "expired sign-in is renewed": ({"expired": 1}, {"text": HELLO, "error": "", "access": "access-2"}),
    "renewal refused": ({"expired": 1, "refresh_status": 401}, {"pairAgain": True, "access": "access-1", "error": "no longer accepts"}),
    "renewal fails": ({"expired": 1, "refresh_status": 500}, {"pairAgain": False, "access": "access-1", "error": "reach Muse"}),
    "renewed but still refused": ({"never_valid": 1}, {"pairAgain": True, "error": "no longer accepts"}),
    "renewal can't be saved": ({"expired": 1, "env": {"SAVE_FAILS": "1"}}, {"error": "couldn't save"}),
    "lookup cut short": ({"cut": 1}, {"pairAgain": False, "error": "reach Muse"}),
    "lookup error": ({"vms_status": 503}, {"error": "code 503"}),
    "no Muse": ({"vms": {"vm_list": []}}, {"error": "no active Muse"}),
    "odd lookup": ({"vms": {"x": 1}}, {"error": "doesn't understand"}),
    "connection refused": ({"ws_status": 403}, {"error": "code 403"}),
    "tampered handshake": ({"bad_handshake": 1}, {"error": "secure connection"}),
    "control refused": ({"control_status": 403}, {"error": "didn't accept inkpad"}),
    "registration refused": ({"reject": 1}, {"error": "didn't accept inkpad"}),
    "removed in the app": ({"unpaired": 1}, {"pairAgain": True, "error": "no longer accepts"}),
    "chat not opened": ({"subscribe_status": 500}, {"error": "didn't open the chat"}),
    "message refused": ({"chat_status": 500}, {"error": "didn't take"}),
    "never confirmed": ({"no_ack": 1, "env": {"SPEED": "20"}}, {"error": "didn't confirm"}),
    "never answered": ({"silent": 1, "env": {"SPEED": "20"}}, {"error": "answer in time"}),
    "chat reset": ({"reset": 1}, {"error": "dropped"}),
    "connection drops": ({"drop": "end"}, {"error": "dropped"}),
    "cancelled": ({"silent": 1, "env": {"CANCEL_MS": "2500"}}, {"text": ""}),
}


async def run(name, opt, want):
    m = Muse(opt)
    api, ws = await asyncio.start_server(m.api, "127.0.0.1", 0), await asyncio.start_server(m.session, "127.0.0.1", 0)
    env = {**os.environ, **opt.get("env", {}), "API_PORT": str(api.sockets[0].getsockname()[1]), "WS_PORT": str(ws.sockets[0].getsockname()[1])}
    p = await asyncio.create_subprocess_exec(sys.argv[1], env=env, stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.PIPE)
    try:
        out, err = await asyncio.wait_for(p.communicate(), 45)
    except asyncio.TimeoutError:
        p.kill()
        out, err = b"", b"did not finish"
    bad = list(m.problems)
    try:
        got = json.loads(out)
    except ValueError:
        got = {}
        bad.append("no result")
    got["pings"] = min(m.pings, 3)
    got["wakes"] = m.wakes
    for k, v in want.items():
        if (v not in got.get(k, "") or not v and got.get(k)) if k == "error" else got.get(k) != v:
            bad.append(f"{k}: {str(got.get(k))[:90]!r}")
    if got.get("saving"):
        bad.append("still marked as saving")
    if m.refreshes > 1:
        bad.append("renewed more than once")
    if name == "card fails" and m.resets != 1:
        bad.append("the request was left open")
    if want.get("text") and (not m.pongs or m.refused < 3 or not m.beats):
        bad.append(f"pongs {m.pongs}, refused commands {m.refused}")
    print(("ok    " if not bad else "FAIL  ") + name + "".join("\n      " + b for b in bad))
    if bad:
        print("      " + err.decode()[-1500:].replace("\n", "\n      "))
    return not bad


async def main():
    limit = asyncio.Semaphore(4)  # leave the computer room for other work

    async def one(name, case):
        async with limit:
            return await run(name, *case)

    results = await asyncio.gather(*(one(n, c) for n, c in CASES.items()))
    print(f"{sum(results)} of {len(results)} scenarios passed")
    sys.exit(not all(results))


asyncio.run(main())
