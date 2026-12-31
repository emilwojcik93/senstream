#!/usr/bin/env python3
"""Write spappstore.json, the list that Homebrew reads (its docs/repositories.md), for one .vbf file. Python standard library only.
  python3 ci/index.py FILE.vbf --url ADDRESS --summary TEXT [--conf app.conf]... [--name N] [--id 0x..] [--version V] [--code N]
  python3 ci/index.py --repo-name NAME          no .vbf: write a list without apps, or keep the list that is there
A later --conf replaces values of an earlier one. The options replace values of the --conf files."""
import argparse
import hashlib
import json
import os
import re
import sys

OLD_KEYS, KEEP = ("version", "versionCode", "url", "size", "sha256", "ihu"), 3      # what an older version keeps, and how many


def read_conf(path):
    with open(path, encoding="utf-8") as f:
        return {k: v.strip() for k, v in re.findall(r"(?m)^[ \t]*(\w+)[ \t]*=([^;\r\n]*)", f.read())}


def add(index, entry):
    """puts the entry in the list; the one that it replaces becomes the newest of the older versions"""
    pid, code = int(entry["id"], 0), entry["versionCode"]
    old = next((a for a in index["apps"] if int(str(a["id"]), 0) == pid), {})
    if old.get("versionCode", 0) > code: sys.exit("the list has a higher version of this app: %s" % old.get("version"))
    before = ([{k: old[k] for k in OLD_KEYS if k in old}] if old else []) + old.get("versions", [])
    kept = [v for v in before if v.get("versionCode", 0) < code and v["url"] != entry["url"]][:KEEP]
    if kept: entry["versions"] = kept
    index["apps"] = [a for a in index["apps"] if a is not old] + [entry]


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("vbf", nargs="?")
    p.add_argument("--conf", action="append", default=[])
    for o in ("url", "name", "id", "version", "code", "summary", "page", "changes", "repo-name"): p.add_argument("--" + o)
    p.add_argument("--author", default="emilwojcik93")
    p.add_argument("--ihu", default="3.0", help="for example 3.0,3.2")
    p.add_argument("--index", default="spappstore.json")
    o = p.parse_args(argv)
    conf = {}
    for f in o.conf: conf.update(read_conf(f))
    name = o.name or conf.get("ApplicationName")
    index = {"format": 1, "name": o.repo_name or name, "discoverable": False, "apps": []}
    if os.path.exists(o.index):
        with open(o.index, encoding="utf-8") as f: index = json.load(f)
    if o.vbf:
        pid, version, code = o.id or conf.get("PackageID"), o.version or conf.get("VersionName"), o.code or conf.get("Version")
        if not all((name, pid, version, code, o.url, o.summary)): p.error("a .vbf needs a name, an id, a version, a number, --url and --summary")
        if not o.url.startswith("https://"): p.error("--url must start with https://")
        with open(o.vbf, "rb") as f: data = f.read()
        if data[:4].lower() != b"vbf_": p.error("%s is not a VBF file" % o.vbf)
        for what, text, limit in (("name", name, 63), ("version", version, 23), ("summary", o.summary, 199), ("author", o.author, 47)):
            if len(text.encode()) > limit: p.error("the %s is longer than %d bytes" % (what, limit))
        entry = {"id": "0x%08X" % int(pid, 0), "name": name, "version": version, "versionCode": int(code, 0), "summary": o.summary, "author": o.author,
                 "url": o.url, "size": len(data), "sha256": hashlib.sha256(data).hexdigest(), "ihu": o.ihu.split(",")}
        here = os.path.dirname(os.path.abspath(o.index))
        for key, file, default in (("page", o.page, "README.md"), ("changes", o.changes, "CHANGELOG.md")):
            if file or os.path.exists(os.path.join(here, default)): entry[key] = file or default
        add(index, entry)
    elif not index["name"]: p.error("a new list needs --repo-name")
    with open(o.index, "w", encoding="utf-8", newline="\n") as f: f.write(json.dumps(index, indent=2, ensure_ascii=False) + "\n")


if __name__ == "__main__":
    main()
