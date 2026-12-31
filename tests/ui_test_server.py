#!/usr/bin/env python3
"""server.py's Jellyfin with more in it, for the screens' tests: a second film library of 200 in six genres, with ratings, favourites and a
collection, one film with three sounds, four subtitles (two of text, two of pictures), chapters and a cast, a third series, and home videos.

    python tests/ui_test_server.py python tests/ui_test.py       or jelly_test.py; without a command it keeps running"""
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import urllib.request

import server
from server import ffmpeg, picture

MORE = os.path.join(server.KEEP, "more")
GENRES = ["Action", "Comedy", "Documentary", "Drama", "Family", "Thriller"]
FIRST = ["Amber", "Bright", "Cold", "Distant", "Empty", "Frozen", "Golden", "Hidden", "Iron", "Jagged", "Kind", "Last", "Midnight", "Northern", "Old", "Pale", "Quiet", "Red", "Silent", "Tall", "Under", "Violet", "Winter", "Young", "Zero", "Zürich"]
THEN = ["Harbor", "Road", "Signal", "Garden", "Letter", "Bridge", "Island", "Station"]
FILMS = 200
SPECIAL = "Aurora Station (2019)"
CAST = [("Anna Berg", "Captain"), ("Zoë Müller", "Engineer"), ("Sam Okafor", "Radio operator")]
KIND = "2b"


def nfo(path, title, i, cast=()):
    open(path, "w").write('<?xml version="1.0" encoding="utf-8"?><movie><title>%s</title><year>%d</year><premiered>%d-%02d-%02d</premiered><rating>%.1f</rating><mpaa>%s</mpaa>%s%s</movie>' % (
        title, 1980 + i % 44, 1980 + i % 44, 1 + i % 12, 1 + i % 28, 3 + i * 7 % 70 / 10, ["G", "PG", "PG-13", "R"][i % 4], "".join("<genre>%s</genre>" % g for g in (GENRES[i % 6], GENRES[(i // 6) % 6]) if g),
        "".join("<actor><name>%s</name><role>%s</role><type>Actor</type></actor>" % a for a in cast)))


def pgs(path, cues):
    """a subtitle of pictures, as on a Blu-ray: a white bar for each cue"""
    def part(t, pts, data): return b"PG" + struct.pack(">IIBH", pts * 90, 0, t, len(data)) + data
    out, w, h = b"", 200, 24
    for n, (start, end) in enumerate(cues):
        line = b"\x00" + bytes([0xC0 | w >> 8, w & 255, 1]) + b"\x00\x00"
        rle = line * h
        for pts, shown in ((start, True), (end, False)):
            comp = struct.pack(">HHBHBBBB", 1280, 720, 0x10, 2 * n + (0 if shown else 1), 0x80 if shown else 0, 0, 0, 1 if shown else 0)
            out += part(0x16, pts, comp + (struct.pack(">HBBHH", 0, 0, 0, 540, 600) if shown else b""))
            out += part(0x17, pts, struct.pack(">BBHHHH", 1, 0, 540, 600, w, h))
            if shown:
                out += part(0x14, pts, bytes([0, 0, 1, 235, 128, 128, 255]))
                out += part(0x15, pts, struct.pack(">HBB", 0, 0, 0xC0) + struct.pack(">I", len(rle) + 4)[1:] + struct.pack(">HH", w, h) + rle)
            out += part(0x80, pts, b"")
    open(path, "wb").write(out)


def special(path):
    d = tempfile.mkdtemp()
    for lang, words in (("swe", "Hej"), ("pol", "Žluťoučký kůň")):
        open(d + "/%s.srt" % lang, "w").write("".join("%d\n00:00:%02d,000 --> 00:00:%02d,000\n%s %d\n\n" % (k + 1, k * 5, k * 5 + 4, words, k + 1) for k in range(10)))
    for name in ("a", "b"): pgs(d + "/%s.sup" % name, [(1000, 3000), (6000, 8000)])
    open(d + "/chapters", "w").write(";FFMETADATA1\n" + "".join("[CHAPTER]\nTIMEBASE=1/1000\nSTART=%d\nEND=%d\ntitle=%s\n" % (s * 1000, (s + 18) * 1000, t) for s, t in zip(range(0, 90, 18), ("Arrival", "The signal", "Night watch", "Storm", "Home"))))
    tone = lambda f: ["-f", "lavfi", "-i", "sine=f=%d:d=90" % f]
    ffmpeg("-f", "lavfi", "-i", "testsrc2=s=1920x1080:r=24:d=90", *tone(400), *tone(600), *tone(800), "-i", d + "/swe.srt", "-i", d + "/pol.srt", "-i", d + "/a.sup", "-i", d + "/b.sup", "-i", d + "/chapters",
           *sum((["-map", "%d" % k] for k in range(8)), []), "-map_chapters", "8", "-c:v", "libx264", "-preset", "ultrafast", "-c:a", "aac", "-c:s:0", "srt", "-c:s:1", "srt", "-c:s:2", "copy", "-c:s:3", "copy",
           *sum((["-metadata:s:a:%d" % k, "language=" + l] for k, l in enumerate(("eng", "swe", "pol"))), []), *sum((["-metadata:s:s:%d" % k, "language=" + l] for k, l in enumerate(("swe", "pol", "eng", "ger"))), []), path)
    shutil.rmtree(d)


def names(): return ["%s %s" % (FIRST[i % len(FIRST)], THEN[i // len(FIRST)]) for i in range(FILMS - 1)]


def media():
    done = os.path.join(MORE, "done")
    if os.path.exists(done) and open(done).read() == KIND: return
    shutil.rmtree(MORE, ignore_errors=True); os.makedirs(MORE)
    ffmpeg("-f", "lavfi", "-i", "testsrc2=s=320x180:r=12:d=2", "-c:v", "libx264", "-preset", "ultrafast", MORE + "/short.mkv")
    for i, name in enumerate(names()):
        full = "%s (%d)" % (name, 1980 + i % 44); d = os.path.join(MORE, "archive", full); os.makedirs(d)
        os.link(MORE + "/short.mkv", d + "/" + full + ".mkv"); picture(d + "/poster.jpg", name, i / 17, (200, 300)); nfo(d + "/movie.nfo", name, i)
    d = os.path.join(MORE, "archive", SPECIAL); os.makedirs(d); special(d + "/" + SPECIAL + ".mkv"); picture(d + "/poster.jpg", "Aurora Station", .6, (600, 900)); picture(d + "/backdrop.jpg", "", .6, (1280, 720)); nfo(d + "/movie.nfo", "Aurora Station", 3, CAST)
    for s in (1, 2):
        d = os.path.join(MORE, "shows", "Night Ferry", "Season %02d" % s); os.makedirs(d)
        for e in range(1, 4): os.link(MORE + "/short.mkv", "%s/Night Ferry S%02dE%02d.mkv" % (d, s, e))
    picture(os.path.join(MORE, "shows", "Night Ferry", "poster.jpg"), "Night Ferry", .8, (600, 900))
    os.makedirs(MORE + "/home/Summer"); os.link(MORE + "/short.mkv", MORE + "/home/Summer/Lake.mkv"); os.link(MORE + "/short.mkv", MORE + "/home/Garden.mkv")
    os.remove(MORE + "/short.mkv")
    open(done, "w").write(KIND)


def fill(base, process):
    server.fill(base, process)

    def ask(method, path, body=None, token=""):
        q = urllib.request.Request(base + path, method=method, data=json.dumps(body).encode() if body is not None else b"" if method == "POST" else None, headers={"Content-Type": "application/json",
            "Authorization": 'MediaBrowser Client="Setup", Device="Setup", DeviceId="more", Version="1"' + (', Token="%s"' % token if token else "")})
        d = urllib.request.urlopen(q, timeout=60).read(); return json.loads(d) if d[:1] in (b"{", b"[") else None
    token = ask("POST", "/Users/AuthenticateByName", {"Username": server.USER, "Pw": server.PASSWORD})["AccessToken"]
    a = lambda method, path, body=None: ask(method, path, body, token)
    kinds = [{"Type": t, "MetadataFetchers": [], "ImageFetchers": []} for t in ("Movie", "Series", "Season", "Episode", "Video")]
    for name, kind, folder in (("Archive", "movies", "archive"), ("More%20Shows", "tvshows", "shows"), ("Home%20Videos", "homevideos", "home")):
        a("POST", "/Library/VirtualFolders?name=%s&collectionType=%s&refreshLibrary=false" % (name, kind), {"LibraryOptions": {"PathInfos": [{"Path": os.path.join(MORE, folder)}], "EnableInternetProviders": False, "TypeOptions": kinds}})
    a("POST", "/Library/Refresh")

    def idle(): return all(t["State"] == "Idle" for t in a("GET", "/ScheduledTasks") if t["Key"] == "RefreshLibrary")
    for _ in range(600):
        if a("GET", "/Items/Counts")["MovieCount"] >= len(server.MOVIES) + FILMS and a("GET", "/Items/Counts")["EpisodeCount"] >= 13 and idle(): break
        time.sleep(1)
    else: sys.exit("the second library takes too long: %s" % a("GET", "/Items/Counts"))
    films = {i["Name"]: i["Id"] for i in a("GET", "/Items?recursive=true&includeItemTypes=Movie")["Items"]}
    for name in names()[::23] + ["Aurora Station"]: a("POST", "/UserFavoriteItems/" + films[name])
    a("POST", "/UserPlayedItems/" + films[names()[1]])
    a("POST", "/Collections?name=Northern%%20Lights&ids=%s" % ",".join(films[n] for n in names()[:4]))
    time.sleep(3)


if __name__ == "__main__":
    began = time.time(); exe = server.program(); server.media(); media(); home = tempfile.mkdtemp(prefix="jellyfin-"); port, process = server.start(exe, home); code = 0
    try:
        base = "http://127.0.0.1:%d" % port; fill(base, process)
        print("Jellyfin runs at %s, after %d s. User %s, password %s" % (base, time.time() - began, server.USER, server.PASSWORD), flush=True)
        if sys.argv[1:]: code = subprocess.call(sys.argv[1:], env=dict(os.environ, JELLY=base, JELLY_USER=server.USER, JELLY_PASSWORD=server.PASSWORD))
        else: process.wait()
    except KeyboardInterrupt: code = 130 if sys.argv[1:] else 0
    finally:
        process.terminate()
        try: process.wait(20)
        except subprocess.TimeoutExpired: process.kill(); process.wait()
        shutil.rmtree(home, ignore_errors=True)
    sys.exit(code)
