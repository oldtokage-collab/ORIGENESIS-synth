#!/usr/bin/env python3
"""Checks the Store listing (app-builder.json) with the Store's own script.

  python store/check_listing.py <store_meta_policy.py> [<pool/main>]
      [--maintainer "Name <address>"]

store_meta_policy.py is in CardputerZero/packages (.github/scripts); with its
pool/main the title and the share code are also checked to be free. The
listing is laid out in a temporary folder the way `czdev publish` does it
(meta.json, the icon and screenshots/ by their file names). Exit code 1 when
the Store would turn it down.
"""
import argparse
import importlib.util
import json
import shutil
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("policy")
    ap.add_argument("pool", nargs="?", default="-")
    ap.add_argument("--maintainer")
    a = ap.parse_args()
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf-8")

    spec = importlib.util.spec_from_file_location("store_meta_policy", a.policy)
    policy = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(policy)

    raw = json.loads((ROOT / "app-builder.json").read_text(encoding="utf-8"))
    store = raw["store"]
    meta = {"title": raw["app_name"], **store}
    meta["icon"] = Path(store["icon"]).name
    meta["screenshots"] = ["screenshots/" + Path(s).name for s in store["screenshots"]]

    with tempfile.TemporaryDirectory() as tmp:
        pkg_dir = Path(tmp) / raw["package_name"]
        (pkg_dir / "screenshots").mkdir(parents=True)
        shutil.copy(ROOT / store["icon"], pkg_dir / meta["icon"])
        for s in store["screenshots"]:
            shutil.copy(ROOT / s, pkg_dir / "screenshots")
        (pkg_dir / "meta.json").write_text(json.dumps(meta, ensure_ascii=False), encoding="utf-8")
        errors, warnings = policy.check_meta(raw["package_name"], pkg_dir, a.pool)

    if a.maintainer:
        errors += policy.check_maintainer(a.maintainer)
    # The Store checks only the English summary's length; the others are shown
    # in the same place.
    for lang, loc in store.get("locales", {}).items():
        n = len(loc.get("summary", ""))
        print(f"summary {lang}: {n} characters")
        if n > 80:
            errors.append(f"{lang}: the summary has {n} characters")
    print(f"summary en: {len(store['summary'])} characters")
    others = len(list(Path(a.pool).glob("*/meta.json"))) if a.pool != "-" else 0
    print(f"compared with {others} published apps")
    for w in warnings:
        print("warning:", w)
    for e in errors:
        print("ERROR:", e)
    print("FAILED" if errors else "OK")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
