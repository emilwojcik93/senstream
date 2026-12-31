#!/usr/bin/env python3
"""core/subs.c on this computer, with ASan and UBSan. draw.c and os.c are stand-ins (tests/subs_test.c) in which every letter is half as
wide as it is high.

    python3 tests/subs_test.py"""
import os
import random
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CC = os.environ.get("CC", "cc")
TMP = tempfile.mkdtemp(prefix="subs_test_")
fails = 0
started = time.time()


def build(name, extra):
    exe = os.path.join(TMP, name)
    subprocess.check_call([CC, "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", *extra, "-o", exe]
                          + [os.path.join(HERE, f) for f in ("core/subs.c", "core/util.c", "tests/subs_test.c")] + ["-lpthread"])
    return exe


PLAIN, SCALED = build("plain", ["-DNO_TEXT_SCALED"]), build("scaled", [])


def check(what, got, want):
    global fails
    ok = got == want
    print(("ok    " if ok else "FAIL  ") + what + ("" if ok else "\n      got  %r\n      want %r" % (got, want)))
    fails += not ok


def run(script, exe=PLAIN):
    r = subprocess.run([exe], input=b"".join(script), capture_output=True, timeout=55)
    if r.returncode or r.stderr:
        sys.exit("FAIL  the program stopped (%d):\n%s" % (r.returncode, r.stderr.decode(errors="replace")[:4000]))
    return r.stdout.decode("utf-8").split("\n")[:-1]


def load(data):
    if isinstance(data, str): data = data.encode()
    return b"load %d\n%s" % (len(data), data)


def look(size=1, colour=0, edge=0, back=0, place=0, delay=0): return b"look %d %d %d %d %d %d\n" % (size, colour, edge, back, place, delay)


FILM, ROOM = (0, 296, 768, 432), (0, 0, 768, 1024)


def draw(ms, film=FILM, room=ROOM, lift=0): return b"draw %d %s %d\n" % (ms, " ".join(str(v) for v in (*film, *room)).encode(), lift)


def blocks(lines):
    """the output of each draw, as a list"""
    out, one = [], []
    for l in lines:
        if l == "end": out.append(one); one = []
        elif l.startswith(("box ", "text ")): one.append(l)
    return out


def texts(block): return [l.split(" ", 5)[5] for l in block if l.startswith("text ")]


def shown(data, times, exe=PLAIN, **kw):
    """the lines of text at each of the times"""
    out = run([look(**kw), load(data)] + [draw(t) for t in times], exe)
    return int(out[0].split()[1]), [texts(b) for b in blocks(out)]


def srt(*cues):
    def t(ms): return "%02d:%02d:%02d,%03d" % (ms // 3600000, ms // 60000 % 60, ms // 1000 % 60, ms % 1000)
    return "".join("%d\n%s --> %s\n%s\n\n" % (i + 1, t(a), t(b), s) for i, (a, b, s) in enumerate(cues))


def one(text, **kw):
    """the rows of one cue that is seen at 1 s"""
    return shown(srt((0, 2000, text)), [1000], **kw)[1][0]


# ---- reading ----
two = srt((1000, 2500, "Hello there."), (3000, 4000, "Second\nline two"))
check("SRT: count, start in, end out", shown(two, [999, 1000, 2499, 2500, 3000, 3999, 4000]),
      (2, [[], ["Hello there."], ["Hello there."], [], ["Second", "line two"], ["Second", "line two"], []]))
check("CRLF, and lone CR", (shown(two.replace("\n", "\r\n"), [1000, 3000]), shown(two.replace("\n", "\r"), [1000, 3000])),
      ((2, [["Hello there."], ["Second", "line two"]]),) * 2)
check("byte order mark", shown(b"\xef\xbb\xbf" + "1\n00:00:01,000 --> 00:00:02,000\nŽluťoučký\n".encode(), [1500]), (1, [["Žluťoučký"]]))
vtt = """WEBVTT - title
Kind: captions

NOTE this is
not a cue 00:00

STYLE
::cue { color: red }

REGION
id:x

intro
00:01.000 --> 00:02.000 align:start position:10%
<v Anna>Hi <00:01.500><c.yellow>you</c>

00:00:03.000 --> 00:00:04.000
NOTE that this is said
"""
check("WebVTT: blocks, identifier, settings, hour-less times, tags", shown(vtt, [1000, 3000]), (2, [["Hi you"], ["NOTE that this is said"]]))
check("cues without end, with end before or at start are dropped",
      shown("1\n00:00:01,000 -->\nno end\n\n2\n00:00:05,000 --> 00:00:04,000\nbackwards\n\n3\n00:00:01,000 --> 00:00:01,000\nnothing\n\n4\n00:00:01,000 --> 00:00:02,000\nkept\n", [1500, 4500]),
      (1, [["kept"], []]))
check("no empty line between cues; a cue of digits stays", shown("1\n00:00:01,000 --> 00:00:02,000\nA\n2\n00:00:03,000 --> 00:00:04,000\n1984\n", [1000, 3000]), (2, [["A"], ["1984"]]))
late = "1\n10:00:01,500 --> 10:00:02,000\nten\n\n2\n123:00:00,000 --> 123:00:01,000\nmany\n"
check("above 10 hours", shown(late, [36001499, 36001500, 442800000]), (2, [[], ["ten"], ["many"]]))
check("cues out of order", shown(srt((5000, 6000, "b"), (1000, 2000, "a"), (9000, 9500, "c")), [1000, 5000, 9000]), (3, [["a"], ["b"], ["c"]]))
check("overlapping: the earlier one is the lower", shown(srt((0, 10000, "long"), (1000, 2000, "one"), (1500, 3000, "two")), [500, 1200, 1700, 2500, 5000])[1],
      [["long"], ["one", "long"], ["two", "one", "long"], ["two", "long"], ["long"]])
check("one very long cue under many short ones", shown(srt((0, 100000, "sign"), *[(i * 100, i * 100 + 50, str(i)) for i in range(1, 500)]), [49920, 49960])[1],
      [["499", "sign"], ["sign"]])
check("more than four at once: the latest four", shown(srt(*[(i, 9000, "c%d" % i) for i in range(6)]), [100])[1], [["c5", "c4", "c3", "c2"]])

# ---- the text ----
check("tags", one("<i>It</i> <b>is</b> <u>so</u>, a < b > c <3"), ["It is so, a < b > c <3"])
check("codes", one("{\\i1}slanted{\\i0} {\\pos(1,2)}{y:i}"), ["slanted {y:i}"])
check("\\N, \\n, \\h", one("one\\Ntwo\\nthree\\hfour"), ["one", "two", "three four"])
check("entities", one("&amp; &lt;x&gt; &quot;q&apos; a&nbsp;b&lrm;c &#65;&#x17E; &bogus; & &#; &#1114112;z"), ["& <x> \"q' a bc Až &bogus; & &#; z"])
check("blanks collapse, empty lines go", one("  a   b\t c  \n<i></i>\nd "), ["a b c", "d"])
check("notes become #", one("♪ la ♫"), ["# la #"])
check("a cue of tags only is dropped", shown(srt((0, 2000, "<i> </i>")), [1000]), (0, [[]]))

# ---- encodings ----
high = bytes(range(0x80, 0x100))
want = [bytes([b]).decode("cp1250", errors="ignore") for b in high]
got = []
for i in range(0, 128, 16):
    raw = b" ".join(bytes([b]) for b in high[i:i + 16])
    got.append("".join(one_line for one_line in shown(b"1\n00:00:00,000 --> 00:00:02,000\n" + raw + b"\n", [1000], size=0)[1][0]).replace(" ", ""))
check("all of Windows-1250", "".join(got), "".join("" if c in ("\xa0", "\xad") else c for c in want))
accented = "Příliš žluťoučký kůň. Úžasný"
check("a 1250 file, even where bytes look like UTF-8", " ".join(shown(srt((0, 2000, accented)).encode("cp1250"), [1000])[1][0]), accented)
check("a stray byte in a UTF-8 file", one("") or shown("1\n00:00:00,000 --> 00:00:02,000\nžába kůň ".encode() + b"\x9a\n", [1000])[1][0], ["žába kůň š"])

# ---- wrapping (normal: 13 a letter; 768 wide leaves 730, 56 letters) ----
words = " ".join(["abcd"] * 14)                        # 69 letters
rows = one(words)
check("two lines of about equal length", [len(r) for r in rows], [34, 34])
words = "a " * 10 + "b" * 50
check("a word that fits is not cut", one(words), [("a " * 10).strip(), "b" * 50])
check("a word wider than the place is cut", one("x" * 130), ["x" * 56, "x" * 56, "x" * 18])
check("the file's lines stay", one("- yes\n- no"), ["- yes", "- no"])
check("more than 4 lines are joined", one("1\n2\n3\n4\n5"), ["1 2 3 4 5"])
rows = one(" ".join(["word"] * 80))
check("at most 4 lines, then ...", (len(rows), rows[-1][-1], max(len(r) for r in rows) <= 56), (4, "…", True))
rows = one("aaaa&nbsp;" * 6 + "tail " + "b" * 40)
check("no break at &nbsp;", rows[0], " ".join(["aaaa"] * 6) + " tail")

# ---- places ----
def positions(out): return [tuple(l.split()[1:4]) for l in out if l.startswith("text ")]


def at(text="abcd", film=FILM, lift=0, room=ROOM, exe=PLAIN, **kw):
    return run([look(**kw), load(srt((0, 2000, text))), draw(1000, film, room, lift)], exe)[1:-2]


# normal: px 26, step 33, "abcd" 52 wide
check("foot of the film", at(), ["text 26 358 709 ffffff abcd"])
check("above the controls", at(lift=400), ["text 26 358 617 ffffff abcd"])
check("under the film", at(place=1), ["text 26 358 760 ffffff abcd"])
check("under the film without room: in it", at(place=1, film=(0, 0, 768, 1000)), ["text 26 358 %d ffffff abcd" % (1000 - 12 - 33 + 26)])
check("at the top", at(place=2), ["text 26 358 334 ffffff abcd"])
check("no picture: the room is the film", at(film=(0, 0, 0, 0)), ["text 26 358 %d ffffff abcd" % (1024 - 12 - 33 + 26)])
for tag in ("{\\an8}", "{\\an7}", "{\\a6}"):
    check("top by " + tag, at(tag + "abcd"), ["text 26 358 334 ffffff abcd"])
check("{\\an2} stays at the foot", at("{\\an2}abcd"), ["text 26 358 709 ffffff abcd"])
for setting, top in (("line:0%", True), ("line:20%,start", True), ("line:0", True), ("line:21%", False), ("line:90%", False), ("line:-1", False)):
    out = run([look(), load("WEBVTT\n\n00:01.000 --> 00:02.000 %s\nabcd\n" % setting), draw(1000)])
    check("VTT " + setting, positions(out), [("26", "358", "334" if top else "709")])

# ---- looks ----
check("boxes, see-through and dark", (at(back=1)[0], at(back=2)[0]), ("box 352 683 64 33 000000 45", "box 352 683 64 33 000000 80"))
check("outline: 8 in black, then the letters", (len(at(edge=1)), at(edge=1)[0], at(edge=1)[-1]), (9, "text 26 356 707 000000 abcd", "text 26 358 709 ffffff abcd"))
check("shadow", at(edge=2), ["text 26 360 711 000000 abcd", "text 26 358 709 ffffff abcd"])
check("sizes without scaled letters", [at(size=s)[0].split()[1] for s in range(4)], ["20", "26", "40", "40"])
check("sizes with scaled letters", [at(size=s, exe=SCALED)[0].split()[1] for s in range(4)], ["20", "26", "32", "48"])
check("scaled: width and place", at(size=3, exe=SCALED), ["text 48 336 %d ffffff abcd" % (728 - 12 - 62 + 48)])
check("colours of the look", [at(colour=c)[0].split()[4] for c in range(10)],
      ["ffffff", "c8c8c8", "ffff00", "f5e08c", "40e040", "40e8f0", "5090ff", "f060e0", "ff4040", "ffa030"])
for tag, rgb in (('<font color="#12aB9f">', "12ab9f"), ("<font color=yellow>", "ffff00"), ('<font face="x" color="Red">', "ff0000"), ('<font color="nonsense">', "ffffff")):
    check("colour of " + tag, at(tag + "abcd</font>")[0].split()[4], rgb)
check("the look's colour wins when it is not white", at('<font color="#123456">abcd', colour=2)[0].split()[4], "ffff00")
check("silly values in the look", at(size=99, colour=-5, edge=7, back=9)[-1].split()[1::3], ["40", "ffffff"])


def quads(text, cues=1, exe=PLAIN, **kw):
    out = run([look(**kw), load(srt(*[(0, 2000, text)] * cues)), b"quads\n", draw(1000), b"quads\n"], exe)
    return int([l for l in out if l.startswith("quads")][-1].split()[1]), blocks(out)[0]


n, b = quads("abcdefgh klmnopqr stuvwxyz ABCDEFGH IJKLMNOP QRSTUVWX YZ012345 6789 " * 2, edge=1, back=2)
check("outline thins to 4 when 8 are too many", (n <= 866, len(texts(b)) // len(set(texts(b)))), (True, 5))
worst = 0
for size in range(4):
    for text in ("i." * 300, "x " * 300, "abc " * 150):
        worst = max(worst, quads(text, 4, SCALED, size=size, edge=1, back=2)[0], quads(text, 4, PLAIN, size=size, edge=1, back=2)[0])
check("never more than 866 quads (worst %d)" % worst, 0 < worst <= 866, True)
check("at most 8 rows at once", len(texts(quads("a\nb\nc", 4, size=1)[1])), 6)

# ---- change and delay ----
two = srt((1000, 2000, "a"), (3000, 4000, "b"))
ch = lambda t: b"change %d\n" % t
out = run([look(), ch(0), load(two), ch(0), ch(1000), ch(1001), draw(1000), ch(1000), ch(1999), ch(2000), draw(2000), ch(2500), ch(3000), draw(3000),
           look(size=2), ch(3000), draw(3000), ch(3000), look(size=2, delay=100), ch(3050), ch(3100), load(two), ch(3100), draw(3100), b"clear\n", ch(3100),
           draw(3100), ch(3100)])
check("change", [l.split()[1] for l in out if l.startswith("change")], "0 0 1 1 0 0 1 0 1 1 0 1 0 1 1 0".split())
check("seeking back", shown(two, [3500, 1500, 3500, 0])[1], [["b"], ["a"], ["b"], []])
check("delay later", shown(two, [1000, 1499, 1500, 2499, 2500], delay=500)[1], [[], [], ["a"], ["a"], []])
check("delay earlier", shown(two, [0, 499, 500, 1499, 1500], delay=-500)[1], [[], [], ["a"], ["a"], []])
check("delay earlier than the first cue", shown(two, [0], delay=-1500)[1], [["a"]])

# ---- much, and nonsense ----
big = srt(*[(i * 2000, i * 2000 + 1500, "line number %d of a long film, with some more words to it %s" % (i, "x" * 70)) for i in range(6000)])
t0 = time.time()
n, seen = shown(big, [0, 5999 * 2000], size=0)
check("6000 cues, %d kB" % (len(big) // 1024), (n, seen[1][0].startswith("line number 5999")), (6000, True))
out = run([look(), load(big)] + [ch(t) for t in range(0, 600000, 16)])
check("37500 calls of change", sum(l == "change 1" for l in out) > 0, True)

rng = random.Random(1)
bits = [b"00:00:01,000", b" --> ", b"00:00:02,500", b"\n", b"\r\n", b"\n\n", b"WEBVTT", b"NOTE", b"<font color=", b"<", b">", b"{\\an8}", b"{\\", b"}",
        b"&#x", b"&amp;", b"&", b";", b"\\N", b"\xc5", b"\xbc", b"\xef\xbb\xbf", b"\xf4\x90\x80\x80", b"\x00", b"a" * 700, b"word ", b"line:", b"%", b":", b",",
        b"99999999999", b"1\n"]
good = vtt.encode() + big[:600].encode()


def nonsense(i):
    kind = i % 4
    if kind == 0: return bytes(rng.getrandbits(8) for _ in range(rng.randrange(200)))
    if kind == 1: return b"".join(rng.choice(bits) for _ in range(rng.randrange(40)))
    if kind == 2: return good[:rng.randrange(len(good))]
    d = bytearray(b"1\n00:00:00,000 --> 00:00:09,000\n" + b"".join(rng.choice(bits) for _ in range(rng.randrange(20))))
    for _ in range(rng.randrange(6)): d[rng.randrange(len(d))] = rng.getrandbits(8)
    return bytes(d[:rng.randrange(1, len(d) + 1)])


for exe in (PLAIN, SCALED):
    script = [b"quiet 1\n"]
    for i in range(10000):
        script += [look(rng.randrange(4), rng.randrange(10), rng.randrange(3), rng.randrange(3), rng.randrange(3), rng.choice((0, -999999, 999999))) if i % 7 == 0 else b"",
                   load(nonsense(i)), draw(rng.choice((0, 1000, 1500, 4000, 4000000000)), rng.choice((FILM, (0, 0, 0, 0), (0, 0, 40, 30))))]
    out = run(script, exe)
    check("10000 random and cut-off files (%s letters), no memory left" % ("scaled" if exe == SCALED else "plain"),
          (sum(l.startswith("load ") for l in out), out[-1]), (10000, "live 0"))
check("loading and clearing while another thread draws", run([look(edge=1), b"threads\n"])[-2:], ["threads done", "live 0"])

for f in os.listdir(TMP): os.remove(os.path.join(TMP, f))
os.rmdir(TMP)
print("%s in %.1f s" % ("all passed" if not fails else "%d FAILED" % fails, time.time() - started))
sys.exit(1 if fails else 0)
