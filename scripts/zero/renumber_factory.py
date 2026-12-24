#!/usr/bin/env python3
"""Brings the factory patches of a data folder to the numbers of a newer factory copy (the grand
piano became 01, 01 .. 56 became 02 .. 57, 57 Modal Tilt Bell left the set).

  renumber_factory.py DATA FACTORY [--extra DIR] [--apply]
  renumber_factory.py DATA --undo BACKUP       puts the old files back (DATA/Backup/renumber_<date>)

  DATA     the data folder (~/ORIGENESIS); FACTORY the new factory copy (it holds Patches/);
  --extra  patches that left the set (assets/patches/extra): kept under their new name.
Without --apply it only prints what it would do.

Only a file that is still the factory's own is touched: the same ID, the factory mark, and every
byte the same but the number at the head of the name. Everything else in Patches/ (patches made,
saved under another name or edited by hand) is left where it is and listed. Nothing is deleted:
the old files go to DATA/Backup/renumber_<date>/. Quit ORIGENESIS first.
"""
import argparse
import datetime
import hashlib
import json
import os
import pathlib
import re
import shutil
import sys

NAME = re.compile(rb'^(\s*"name": ")(?:\d\d )?([^"\r\n]*",?)$', re.M)


def read(p):
    """(ID, contents without the number) of a factory patch, or (None, None)."""
    try:
        raw = p.read_bytes().replace(b"\r\n", b"\n")
        meta = json.loads(raw).get("meta", {})
    except (OSError, ValueError, AttributeError):
        return None, None
    if not isinstance(meta, dict) or not meta.get("factory") or not meta.get("id"):
        return None, None
    return meta["id"], NAME.sub(rb"\1\2", raw, count=1)


def place(src, dst, mtime):
    """A copy that is on the disk under its name or not at all; the old file's time, so the
    thumbnail made for it is not older than the patch."""
    tmp = dst.with_name(dst.name + ".tmp")
    with open(tmp, "wb") as f:
        f.write(src.read_bytes())
        f.flush()
        os.fsync(f.fileno())
    os.utime(tmp, (mtime, mtime))
    os.replace(tmp, dst)


def undo(patches, backup):
    """The old files back; the new ones go into the backup, if they are still as they were placed."""
    (backup / "New").mkdir(exist_ok=True)
    for line in (backup / "renumber.txt").read_text(encoding="utf-8").splitlines():
        old, new, md5 = line.split("\t")
        p = patches / new
        if p.exists() and hashlib.md5(p.read_bytes()).hexdigest() == md5:
            shutil.move(str(p), str(backup / "New" / new))
        elif p.exists():
            print(f"  kept as it is: {new} (changed since)")
        if old and not (patches / old).exists():
            shutil.copy2(backup / "Patches" / old, patches / old)
    print("the old files are back")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("data")
    ap.add_argument("factory", nargs="?")
    ap.add_argument("--extra")
    ap.add_argument("--apply", action="store_true")
    ap.add_argument("--undo")
    a = ap.parse_args()
    data, patches = pathlib.Path(a.data), pathlib.Path(a.data) / "Patches"
    if a.undo:
        return undo(patches, pathlib.Path(a.undo))
    if not a.factory:
        ap.error("FACTORY is missing")
    new = {}
    for d in [pathlib.Path(a.factory) / "Patches"] + ([pathlib.Path(a.extra)] if a.extra else []):
        for p in sorted(d.glob("*.json")):
            i, body = read(p)
            if i:
                new[i] = (p, body)
    in_set = {p.name for p in (pathlib.Path(a.factory) / "Patches").glob("*.json")}
    if not patches.is_dir() or not in_set or not new:
        sys.exit("renumber: no Patches/ in the data folder or in the factory copy")

    moves, kept = [], []
    here = {p.name for p in patches.glob("*.json")}
    for p in sorted(patches.glob("*.json")):
        i, body = read(p)
        if i not in new or new[i][0].name == p.name:
            if i not in new:
                kept.append((p.name, "not a factory patch" if i is None else "a factory patch this factory copy does not have"))
            continue
        q, want = new[i]
        if body != want:
            kept.append((p.name, "changed since the factory: left alone, " + q.name + " is not added"))
        elif q.name in here and read(patches / q.name) != (i, want):
            kept.append((p.name, "another file has the name " + q.name))
        else:
            moves.append((p, q))
    # The new ones of the set (the grand piano): only what no older set had, never a patch that was deleted.
    had = {read(p)[0] for p in patches.glob("*.json")}
    version = data / ".factory_version"
    known = version.read_text(encoding="utf-8").splitlines() if version.exists() else []
    old_all = {m[1].name for m in moves} | here
    add = [p for i, (p, _) in new.items() if p.name in in_set and i not in had and p.name.startswith("01_") and p.name not in old_all]

    for p, q in moves:
        print(f"  {p.name} -> {q.name}")
    for p in add:
        print(f"  + {p.name}")
    for n, why in kept:
        print(f"  kept as it is: {n} ({why})")
    missing = sorted(p.name for i, (p, _) in new.items() if p.name in in_set and i not in had and p not in add)
    for n in missing:
        print(f"  not there, not added: {n} (deleted before)")
    print(f"{len(moves)} renamed, {len(add)} added, {len(kept)} kept as they are, {len(missing)} not there")
    if not a.apply:
        print("nothing was changed (--apply does it)")
        return
    if not moves and not add:
        return

    backup = data / "Backup" / ("renumber_" + datetime.datetime.now().strftime("%Y%m%d_%H%M%S"))
    (backup / "Patches").mkdir(parents=True)
    thumbs = data / "Cache" / "Thumbs"
    pics = {}
    for p, q in moves:  # every old picture first: 02's new name may be another's old one
        t = thumbs / (p.stem + ".png")
        if t.exists():
            pics[q.stem] = (t.read_bytes(), t.stat().st_mtime)
    md5 = lambda f: hashlib.md5(f.read_bytes()).hexdigest()
    note = [f"{p.name}\t{q.name}\t{md5(q)}" for p, q in moves] + [f"\t{p.name}\t{md5(p)}" for p in add]
    (backup / "renumber.txt").write_text("\n".join(note) + "\n", encoding="utf-8")
    for p, q in moves:
        place(q, patches / q.name, p.stat().st_mtime)
        shutil.move(str(p), str(backup / "Patches" / p.name))
    for p in add:
        place(p, patches / p.name, p.stat().st_mtime)
    for stem, (png, mtime) in pics.items():
        t = thumbs / (stem + ".png")
        t.write_bytes(png)
        os.utime(t, (mtime, mtime))
    if known:  # the Store build: the new names are known, so nothing comes back at the next start
        tmp = version.with_name(version.name + ".tmp")
        names = {("Patches/" + q.name) for _, q in moves} | {"Patches/" + n for n in in_set}
        tmp.write_text("\n".join(known[:1] + sorted(set(known[1:]) | names)) + "\n", encoding="utf-8", newline="\n")
        os.replace(tmp, version)
    if hasattr(os, "sync"):
        os.sync()
    print(f"done; the old files are in {backup}")


if __name__ == "__main__":
    main()
