#!/usr/bin/env python3
"""core/remote.c on this computer (Linux): frames from a script with stand-ins for all around it, then with the real http.c and jelly.c
against a stand-in server (plain and TLS), and against a real Jellyfin if one is given.

    [JELLY=http://127.0.0.1:18397 JELLY_USER=tester JELLY_PASSWORD=...] python3 tests/remote_test.py

The real server has to be one made for testing."""
import base64
import hashlib
import json
import os
import re
import queue
import random
import shutil
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CC = os.environ.get("CC", "cc")
TMP = tempfile.mkdtemp(prefix="remote_test_")
BR = os.path.join(HERE, "third_party", "bearssl")
fails = 0


def check(what, got, want=True):
    global fails
    ok = got == want
    print(("ok    " if ok else "FAIL  ") + what + ("" if ok else "\n      got  %r\n      want %r" % (got, want)), flush=True)
    fails += not ok


# ---- building ----
def bearssl():
    out = os.path.join(TMP, "br")
    os.makedirs(out)
    from concurrent.futures import ThreadPoolExecutor
    files = [os.path.join(r, f) for r, _, fs in os.walk(os.path.join(BR, "src")) for f in fs if f.endswith(".c")]
    with ThreadPoolExecutor(8) as pool:
        list(pool.map(lambda f: subprocess.check_call([CC, "-O2", "-w", "-I", BR + "/inc", "-I", BR + "/src", "-c", f, "-o", os.path.join(out, os.path.basename(f)[:-2] + ".o")]), files))
    lib = os.path.join(TMP, "br.a")
    subprocess.check_call(["ar", "rcs", lib] + [os.path.join(out, f) for f in os.listdir(out)])
    return lib


LIB = bearssl()
SAN = ["-g", "-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I", BR + "/inc", '-DAPP_VERSION="test"']


def build(name, extra, files):
    exe = os.path.join(TMP, name)
    subprocess.check_call([CC, "-Wall", "-Wextra", *SAN, *extra, "-o", exe] + [os.path.join(HERE, f) for f in files] + [LIB, "-lpthread"])
    return exe


FUZZ = build("fuzz", ["-DFUZZ"], ["tests/remote_test.c", "core/util.c", "core/json.c"])
LIVE = build("live", [], ["tests/remote_test.c"] + ["core/" + f for f in ("remote.c", "util.c", "json.c", "http.c", "jelly.c")] + ["tools/host_os.c"])


# ---- frames ----
def frame(payload, op=1, fin=True, long=None):
    if isinstance(payload, str): payload = payload.encode()
    n = len(payload)
    head = bytes([(0x80 if fin else 0) | op])
    if long == 8 or n > 65535: head += bytes([127]) + struct.pack(">Q", n)
    elif long == 2 or n > 125: head += bytes([126]) + struct.pack(">H", n)
    else: head += bytes([n])
    return head + payload


def msg(kind, data=None):
    d = {"MessageType": kind, "MessageId": "0" * 32}
    if data is not None: d["Data"] = data
    return json.dumps(d)


def general(name, **args): return msg("GeneralCommand", {"Name": name, "ControllingUserId": "1" * 32, "Arguments": args})


def fuzz(inputs):
    """what each input made the module do"""
    data = b"".join(b"feed %d %d\n%s" % (len(d), i, d) for i, d in enumerate(inputs))
    r = subprocess.run([FUZZ], input=data, capture_output=True, timeout=300)
    if r.returncode or r.stderr: sys.exit("FAIL  the program stopped (%d):\n%s" % (r.returncode, r.stderr.decode(errors="replace")[:4000]))
    out, one = [], {"cmd": [], "sent": []}
    lines = r.stdout.decode("utf-8", errors="replace").split("\n")
    for l in lines:
        if l.startswith("cmd "): one["cmd"].append(l[4:])
        elif l.startswith("sent "): one["sent"].append((int(l.split()[1]), bytes.fromhex(l.split(" ")[2])))
        elif l.startswith("used "): one["used"] = int(l[5:])
        elif l == "end": out.append(one); one = {"cmd": [], "sent": []}
    check("no memory left over, all frames masked", ("live 0" in lines, "BADFRAME" in lines), (True, False))
    return out


def cmds(*messages): return fuzz([b"".join(frame(m) for m in messages)])[0]["cmd"]


print("---- frames and messages, with stand-ins")
A, B = "0123456789abcdef0123456789abcdef", "f" * 32
check("Play", cmds(msg("Play", {"ItemIds": [A, "%s-%s-%s-%s-%s" % (B[:8], B[8:12], B[12:16], B[16:20], B[20:])], "PlayCommand": "PlayNow", "StartPositionTicks": 123456789000,
                                "AudioStreamIndex": 2, "SubtitleStreamIndex": -1})), ["1 0 2 2 -1 12345678 %s,%s|" % (A, B)])
many = ["%032x" % i for i in range(40)]
check("Play: StartIndex, at most 20, tracks not given", cmds(msg("Play", {"ItemIds": many, "PlayCommand": "PlayNow", "StartIndex": 5})), ["1 0 20 -2 -2 0 %s|" % ",".join(many[5:25])])
check("Play: PlayNext, PlayLast, no ids, ids that are none, StartIndex past the end",
      cmds(msg("Play", {"ItemIds": [A], "PlayCommand": "PlayNext"}), msg("Play", {"ItemIds": [A], "PlayCommand": "PlayLast"}), msg("Play", {"ItemIds": [], "PlayCommand": "PlayNow"}),
           msg("Play", {"ItemIds": ["../../etc", "a" * 31, "g" * 32, "a" * 33, 5], "PlayCommand": "PlayNow"}), msg("Play", {"ItemIds": [A], "PlayCommand": "PlayNow", "StartIndex": 9})), [])
states = [msg("Playstate", {"Command": c}) for c in ("Pause", "Unpause", "PlayPause", "Stop", "NextTrack", "PreviousTrack")] + [msg("Playstate", {"Command": "Seek", "SeekPositionTicks": 36000000000})]
check("Playstate", [c.split()[0] + " " + c.split()[5] for c in cmds(*states)], ["2 0", "3 0", "4 0", "5 0", "7 0", "8 0", "6 3600000"])
check("Seek without a place, Rewind", cmds(msg("Playstate", {"Command": "Seek"}), msg("Playstate", {"Command": "Rewind"})), [])
check("tracks", cmds(general("SetAudioStreamIndex", Index="3"), general("SetSubtitleStreamIndex", Index="-1"), general("SetAudioStreamIndex", Index="-1"), general("SetSubtitleStreamIndex")),
      ["9 3 0 -2 -2 0 |", "10 -1 0 -2 -2 0 |"])
check("SendString, also empty", cmds(general("SendString", String='Žluťoučký "x"\n\t\U0001F600'), general("SendString", String=""), general("SendString")),
      ['11 0 0 -2 -2 0 |Žluťoučký "x"  \U0001F600', "11 0 0 -2 -2 0 |"])
long_text = cmds(general("SendString", String="ž" * 300))[0].split("|")[1]
check("a long text is cut between letters", (long_text == "ž" * len(long_text), 90 < len(long_text) < 100), (True, True))
check("DisplayMessage", cmds(general("DisplayMessage", Header="Head", Text="Body", TimeoutMs="5000"), general("DisplayMessage", Header="Only")),
      ["12 0 0 -2 -2 0 |Body", "12 0 0 -2 -2 0 |Only"])
check("other messages do nothing", cmds(msg("LibraryChanged", {"ItemsAdded": [A]}), msg("KeepAlive"), "not json", "[1]", general("VolumeUp")), [])

m = general("SendString", String="in pieces").encode()
r = fuzz([frame(m[:5], fin=False) + frame("hi", op=9) + frame(m[5:9], op=0, fin=False) + frame("", op=10) + frame(m[9:], op=0)])[0]
check("fragments with a ping between them", (r["cmd"], r["sent"]), (["11 0 0 -2 -2 0 |in pieces"], [(0x8A, b"hi")]))
r = fuzz([frame(msg("ForceKeepAlive", 60)) + frame(struct.pack(">H", 1000), op=8) + frame(general("SendString", String="late"))])[0]
check("ForceKeepAlive is answered at once; close is answered and ends it", (r["sent"], r["cmd"]),
      ([(0x81, b'{"MessageType":"KeepAlive"}'), (0x88, struct.pack(">H", 1000))], []))
check("lengths in 2 and in 8 bytes", fuzz([frame(general("SendString", String="a"), long=2) + frame(general("SendString", String="b"), long=8)])[0]["cmd"],
      ["11 0 0 -2 -2 0 |a", "11 0 0 -2 -2 0 |b"])
big = general("SendString", String="x" * (256 * 1024))
fit = general("SendString", String="y")
fit = fit[:-1] + " " * (256 * 1024 - len(fit)) + "}"
r = fuzz([frame(big) + frame(fit) + frame(big[:200000], fin=False) + frame(big[200000:], op=0) + frame(general("SendString", String="z"))])[0]
check("256 kB fits, more is passed over, also in pieces", r["cmd"], ["11 0 0 -2 -2 0 |y", "11 0 0 -2 -2 0 |z"])
after = frame(general("SendString", String="never"))
for what, bad in (("a masked frame", bytes([0x81, 0x80, 0, 0, 0, 0])), ("a reserved bit", bytes([0xC1, 0])), ("an unknown kind", bytes([0x83, 0])), ("a ping in pieces", bytes([0x09, 0])),
                  ("a ping of 126", frame("p" * 126, op=9)), ("17 MB", bytes([0x81, 127]) + struct.pack(">Q", 17 << 20)), ("2^63", bytes([0x81, 127, 0x80, 0, 0, 0, 0, 0, 0, 0])),
                  ("a continuation of nothing", bytes([0x80, 0])), ("a message inside another", frame("a", fin=False) + frame("b"))):
    check("ends it: " + what, fuzz([bad + after])[0]["cmd"], [])
r = fuzz([b"".join(frame(general("SendString", String=str(i))) for i in range(12))])[0]
check("a full queue keeps the latest 8", [c.split("|")[1] for c in r["cmd"]], [str(i) for i in range(4, 12)])

rng = random.Random(1)
good = [msg("Play", {"ItemIds": [A, B], "PlayCommand": "PlayNow", "StartIndex": 1, "StartPositionTicks": 5}), msg("Playstate", {"Command": "Seek", "SeekPositionTicks": 9}),
        general("SendString", String="abc \\u d800"), general("SetAudioStreamIndex", Index="1"), general("DisplayMessage", Text="t"), msg("ForceKeepAlive", 60)]
bits = ['{', '}', '[', ']', '"', ':', ',', '\\', '\\u', 'd800', 'MessageType', 'Data', 'Play', 'ItemIds', 'Arguments', 'String', 'GeneralCommand', '-', '9' * 30, 'true', ' ']


def nonsense(i):
    kind = i % 5
    if kind == 0: return bytes(rng.getrandbits(8) for _ in range(rng.randrange(300)))
    if kind == 1:                                        # whole frames with broken JSON
        return b"".join(frame("".join(rng.choice(bits) for _ in range(rng.randrange(30))), rng.choice((1, 1, 1, 0, 9)), rng.random() < .8) for _ in range(4))
    if kind == 2:                                        # a good message cut off inside its JSON
        m = rng.choice(good).encode()
        return frame(m[:rng.randrange(len(m) + 1)]) + frame(rng.choice(good))
    d = bytearray(b"".join(frame(rng.choice(good)) for _ in range(rng.randrange(1, 4))))
    for _ in range(rng.randrange(5) if kind == 3 else 0): d[rng.randrange(len(d))] = rng.getrandbits(8)
    return bytes(d[:rng.randrange(len(d) + 1)])


out = fuzz([nonsense(i) for i in range(10000)])
check("10000 random and cut-off inputs", (len(out), sum(len(o["cmd"]) for o in out) > 1000), (10000, True))


# ---- live: the helper ----
class Helper:
    def __init__(self):
        d = tempfile.mkdtemp(dir=TMP)
        self.err = open(os.path.join(d, "log"), "w+")
        self.p = subprocess.Popen([LIVE, HERE, d], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self.err, text=True, encoding="utf-8", errors="replace")
        self.q = queue.Queue()
        self.state = 0
        threading.Thread(target=lambda: [self.q.put(l.rstrip("\n")) for l in self.p.stdout], daemon=True).start()

    def say(self, *a): self.p.stdin.write(" ".join(str(v) for v in a) + "\n"); self.p.stdin.flush()

    def wait(self, want, seconds=10):
        """the next line that begins with `want`; None if none comes"""
        end = time.time() + seconds
        while True:
            try: l = self.q.get(timeout=max(0, end - time.time()))
            except queue.Empty: return None
            if l.startswith("state "): self.state = int(l[6:])
            if l.startswith(want): return l

    def stop(self):
        self.say("quit")
        self.p.wait(10)
        self.err.seek(0)
        return self.err.read()


def clean(log, *secrets):
    bad = [l for l in log.split("\n") if "ERROR: " in l or "runtime error" in l]
    check("nothing from ASan or UBSan", bad[:3], [])
    check("no token, address, title or text in the log", [s for s in secrets if s in log], [])


# ---- live: the stand-in ----
class Stand:
    """answers as Jellyfin does, as far as the app needs; `ws` gets each upgraded connection"""
    def __init__(self, tls=False, base=""):
        self.base, self.posts, self.ws, self.bad_accept, self.upgrades = base, [], queue.Queue(), False, []
        self.s = socket.socket()
        self.s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.s.bind(("127.0.0.1", 0))
        self.s.listen(8)
        self.ctx = None
        if tls:
            subprocess.check_call(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", TMP + "/k", "-out", TMP + "/c", "-days", "2", "-subj", "/CN=127.0.0.1"],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            self.ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            self.ctx.load_cert_chain(TMP + "/c", TMP + "/k")
        self.url = "%s://127.0.0.1:%d%s" % ("https" if tls else "http", self.s.getsockname()[1], base)
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            c, _ = self.s.accept()
            threading.Thread(target=self.serve, args=(c,), daemon=True).start()

    def serve(self, c):
        try:
            if self.ctx: c = self.ctx.wrap_socket(c, server_side=True)
            f = c.makefile("rb")
            while True:
                first = f.readline().decode()
                if not first: return
                head = {}
                while True:
                    l = f.readline().decode().strip()
                    if not l: break
                    k, v = l.split(":", 1)
                    head[k.lower()] = v.strip()
                body = f.read(int(head.get("content-length", 0)))
                method, path = first.split()[:2]
                if head.get("upgrade") == "websocket":
                    self.upgrades.append((time.time(), path, head))
                    a = base64.b64encode(hashlib.sha1((head["sec-websocket-key"] + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()).decode()
                    if self.bad_accept: a = "AAAA" + a[4:]
                    # the first frame right behind the head: it must not get lost
                    c.sendall(("HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Accept: %s\r\n\r\n" % a).encode() + frame(msg("ForceKeepAlive", 4)))
                    self.ws.put(Conn(c, f))
                    return
                self.posts.append((method, path, head, body))
                if "AuthenticateByName" in path: status, reply = 200, {"AccessToken": "tok-SECRET-123", "User": {"Id": A, "Name": "NameSECRET"}}
                elif "Capabilities" in path: status, reply = 204, None
                else: status, reply = 200, {"ServerName": "s", "Id": B}
                data = b"" if reply is None else json.dumps(reply).encode()
                c.sendall(("HTTP/1.1 %d x\r\nContent-Length: %d\r\n\r\n" % (status, len(data))).encode() + data)
        except (OSError, ValueError):
            pass


class Conn:
    def __init__(self, c, f): self.c, self.f = c, f

    def send(self, data): self.c.sendall(data)

    def read(self, seconds=10):
        """(kind, payload) of the next frame; None at the end"""
        self.c.settimeout(seconds)
        h = self.f.read(2)
        if len(h) < 2: return None
        assert h[1] & 0x80, "not masked"
        n = h[1] & 127
        if n == 126: n = struct.unpack(">H", self.f.read(2))[0]
        key = self.f.read(4)
        return h[0] & 15, bytes(b ^ key[i & 3] for i, b in enumerate(self.f.read(n)))


def stand_in(tls, base):
    print("---- stand-in server, %s, base path '%s'" % ("TLS" if tls else "plain", base))
    s = Stand(tls, base)
    h = Helper()
    if tls: h.say("check", 0)
    h.say("login", s.url, "u", "p")
    check("signed in", h.wait("login "), "login 1")
    check("off: nothing is asked for", (h.wait("state 1", 1.5), len(s.upgrades)), (None, 0))
    h.say("on", 1)
    w = s.ws.get(timeout=10)
    check("connected", h.wait("state 2") is not None)
    cap = [p for p in s.posts if "Capabilities" in p[1]][-1]
    body = json.loads(cap[3])
    check("capabilities", (cap[0], cap[1], body["PlayableMediaTypes"], body["SupportsMediaControl"], "SendString" in body["SupportedCommands"], 'Token="tok-SECRET-123"' in cap[2]["authorization"]),
          ("POST", base + "/Sessions/Capabilities/Full", ["Video", "Audio"], True, True, True))
    _, path, head = s.upgrades[-1]
    check("the upgrade: path, version, authorization", (path, head["sec-websocket-version"], head["authorization"] == cap[2]["authorization"]), (base + "/socket", "13", True))
    check("KeepAlive for ForceKeepAlive", w.read(), (1, b'{"MessageType":"KeepAlive"}'))
    t = time.time()
    check("and again after half of the time (2 s)", (w.read(), 1.5 < time.time() - t < 3.2), ((1, b'{"MessageType":"KeepAlive"}'), True))
    w.send(frame("abc", op=9))
    check("pong", w.read(), (10, b"abc"))
    m = frame(general("SendString", String="TextSECRET"))
    for i in range(len(m)): w.send(m[i:i + 1])
    check("a message a byte at a time", h.wait("cmd "), "cmd 11 0 0 -2 -2 0 |TextSECRET")
    cpu = lambda: sum(int(v) for v in open("/proc/%d/stat" % h.p.pid).read().rsplit(")", 1)[1].split()[11:13]) / os.sysconf("SC_CLK_TCK")
    w.send(frame(msg("ForceKeepAlive", 60)))
    c0 = cpu()
    time.sleep(5)
    check("5 quiet seconds take under 0.3 s of processor time, ASan and the test's own loop included", cpu() - c0 < 0.3, True)
    w.read()
    t = time.time()
    h.say("on", 0)
    got = w.read(3)
    check("off: says goodbye within a second", (got, time.time() - t < 1.0), ((8, struct.pack(">H", 1000)), True))
    check("state 0", h.wait("state 0", 3) is not None)
    h.say("on", 1)
    w = s.ws.get(timeout=10)
    check("on again", h.wait("state 2") is not None)
    w.send(frame(msg("ForceKeepAlive", 60)))
    w.read()
    t = time.time()
    w.c.shutdown(socket.SHUT_RDWR)
    w2 = s.ws.get(timeout=10)
    check("lost: again after 2 s", 1.5 < time.time() - t < 4, True)
    w2.c.shutdown(socket.SHUT_RDWR)
    t = time.time()
    while h.wait("state ", 1): pass                      # the program can have seen state 2 for a moment: not the one below
    w3 = s.ws.get(timeout=15)
    check("and then after 5 s", 4.5 < time.time() - t < 7, True)
    check("state 2 once more", h.wait("state 2") is not None)
    t = time.time()
    h.say("logout")
    w3.read()                                            # its KeepAlive
    got = w3.read(3)
    check("logout: the socket ends within a second", (got is None or got[0] == 8, time.time() - t < 1.5), (True, True))
    check("and no new one is made", (h.wait("state 2", 3), s.ws.qsize()), (None, 0))
    s.bad_accept = True
    h.say("login", s.url, "u", "p")
    h.wait("login ")
    s.ws.get(timeout=10)
    check("a wrong Sec-WebSocket-Accept is not connected to", h.wait("state 2", 1.5), None)
    log = h.stop()
    clean(log, "tok-SECRET", "TextSECRET", "NameSECRET", "127.0.0.1", A)
    if tls:
        h = Helper()
        h.say("login", s.url, "u", "p")                  # the certificate is checked: its own is not trusted
        check("with the certificate check on, a self-signed one is refused", h.wait("login ", 15), "login 0")
        h.stop()


stand_in(False, "")
stand_in(False, "/jellyfin")
stand_in(True, "")

# ---- live: a real Jellyfin ----
URL = os.environ.get("JELLY")
if URL:
    print("---- a real Jellyfin")
    USER, PASSWORD = os.environ["JELLY_USER"], os.environ["JELLY_PASSWORD"]
    PHONE = 'MediaBrowser Client="Phone", Device="Phone", DeviceId="remote-test-phone", Version="1"'

    def api(path, body=None, token=None, method=None):
        r = urllib.request.Request(URL + path, None if body is None else json.dumps(body).encode(), method=method or ("GET" if body is None else "POST"),
                                   headers={"Authorization": PHONE + (', Token="%s"' % token if token else ""), "Content-Type": "application/json"})
        with urllib.request.urlopen(r, timeout=20) as a:
            d = a.read()
        return json.loads(d) if d else None

    token = api("/Users/AuthenticateByName", {"Username": USER, "Pw": PASSWORD})["AccessToken"]
    items = api("/Items?Recursive=true&IncludeItemTypes=Movie", token=token)["Items"]
    me = api("/Users/Me", token=token)["Id"]
    before = {s["Id"] for s in api("/Sessions?controllableByUserId=" + me, token=token)}      # other tests may run at the same time
    h = Helper()
    h.say("login", URL, USER, PASSWORD)
    check("signed in", h.wait("login "), "login 1")
    h.say("on", 1)
    check("connected", h.wait("state 2", 15) is not None)

    def car():
        return [s for s in api("/Sessions?controllableByUserId=" + api("/Users/Me", token=token)["Id"], token=token) if s["Client"] == "Senstream" and re.fullmatch("Senstream car [0-9A-F]{4}", s["DeviceName"]) and s["Id"] not in before and s["Id"] == mine.get("id", s["Id"])]

    mine = {}
    seen = [s for s in car() if s["SupportsRemoteControl"]][-1:]
    check("the phone sees it in 'Play on'", [(s["DeviceName"][:14], s["SupportsRemoteControl"], s["PlayableMediaTypes"]) for s in seen], [("Senstream car ", True, ["Video", "Audio"])])
    sid = mine["id"] = seen[0]["Id"]

    def command(path, body=None):
        api("/Sessions/%s/%s" % (sid, path), body, token, "POST")
        return h.wait("cmd ", 5)

    ids = [i["Id"] for i in items][:2]
    if ids:
        check("Play", command("Playing?playCommand=PlayNow&itemIds=%s&startPositionTicks=300000000&audioStreamIndex=1&subtitleStreamIndex=-1" % ",".join(ids)),
              "cmd 1 0 %d 1 -1 30000 %s|" % (len(ids), ",".join(ids)))
        check("Play from the second", command("Playing?playCommand=PlayNow&itemIds=%s&startIndex=1" % ",".join(ids)), "cmd 1 0 1 -2 -2 0 %s|" % ids[1])
    for name, what in (("Pause", 2), ("Unpause", 3), ("PlayPause", 4), ("Stop", 5), ("NextTrack", 7), ("PreviousTrack", 8)):
        check(name, command("Playing/" + name), "cmd %d 0 0 -2 -2 0 |" % what)
    check("Seek", command("Playing/Seek?seekPositionTicks=615000000"), "cmd 6 0 0 -2 -2 61500 |")
    check("SetAudioStreamIndex", command("Command", {"Name": "SetAudioStreamIndex", "Arguments": {"Index": "2"}}), "cmd 9 2 0 -2 -2 0 |")
    check("SetSubtitleStreamIndex", command("Command", {"Name": "SetSubtitleStreamIndex", "Arguments": {"Index": "-1"}}), "cmd 10 -1 0 -2 -2 0 |")
    check("SendString", command("Command", {"Name": "SendString", "Arguments": {"String": "Žluťoučký TextSECRET"}}), "cmd 11 0 0 -2 -2 0 |Žluťoučký TextSECRET")
    check("DisplayMessage", command("Message", {"Header": "H", "Text": "Hello", "TimeoutMs": 3000}), "cmd 12 0 0 -2 -2 0 |Hello")
    print("      waiting 100 s: the server drops a socket that misses KeepAlive for 60 s", flush=True)
    check("no loss in 100 s", h.wait("state 1", 100), None)
    check("and a command still comes", command("Playing/Pause"), "cmd 2 0 0 -2 -2 0 |")
    h.say("on", 0)
    h.wait("state 0")
    time.sleep(1.5)
    check("off: gone from 'Play on'", [s["SupportsRemoteControl"] for s in car()], [False] * len(car()))
    log = h.stop()
    clean(log, "TextSECRET", PASSWORD, *ids)
    print("      items used: %d" % len(ids))

shutil.rmtree(TMP)
print("all passed" if not fails else "%d FAILED" % fails)
sys.exit(1 if fails else 0)
