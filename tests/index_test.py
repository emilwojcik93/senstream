#!/usr/bin/env python3
"""Test of ci/index.py: python3 tests/index_test.py"""
import hashlib
import json
import os
import sys
import tempfile

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "ci"))
import index  # noqa: E402

with tempfile.TemporaryDirectory() as tmp:
    out, vbf = os.path.join(tmp, "spappstore.json"), os.path.join(tmp, "a.vbf")
    conf, films = os.path.join(tmp, "app.conf"), os.path.join(tmp, "films.conf")

    def read():
        with open(out, encoding="utf-8") as f: return json.load(f)

    def write(path, text):
        with open(path, "w") as f: f.write(text)

    index.main(["--repo-name", "Test", "--index", out])
    assert read() == {"format": 1, "name": "Test", "discoverable": False, "apps": []}
    write(conf, "PackageID = 0x000000F3 ; comment\nApplicationName = A\nVersion = 1\nVersionName = 0.1\n")
    write(os.path.join(tmp, "README.md"), "# A\n")

    def release(n):
        write(films, "Version = %d\nVersionName = 0.%d ; comment\n" % (n, n))
        write(vbf, "vbf_version = 2.6; %d" % n)
        index.main([vbf, "--conf", conf, "--conf", films, "--url", "https://example.org/a_%d.vbf" % n, "--summary", "S", "--index", out])
        return read()["apps"]

    for n in range(1, 6): apps = release(n)
    a, = apps
    assert (a["id"], a["version"], a["versionCode"], a["ihu"], a["page"]) == ("0x000000F3", "0.5", 5, ["3.0"], "README.md") and "changes" not in a
    with open(vbf, "rb") as f: data = f.read()
    assert (a["size"], a["sha256"]) == (len(data), hashlib.sha256(data).hexdigest())
    assert [v["version"] for v in a["versions"]] == ["0.4", "0.3", "0.2"]
    assert release(5)[0]["versions"] == a["versions"]          # the same version again: no second entry
    try:
        release(4)
    except SystemExit:
        pass
    else:
        raise AssertionError("a lower number must be refused")
print("ok")
