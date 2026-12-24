"""Command line: material_prep.py INPUT OUTPUT [--kind Samples] [--dry-run] [--lang ja]"""
import argparse
import os
import sys

from . import outdir, planner, report
from .i18n import DEFAULT_LANG, LANGS, tr


def main(argv):
    ap = argparse.ArgumentParser(prog="material_prep", description="Prepare a material collection for ORIGENESIS.")
    ap.add_argument("input", help="material folder (never modified)")
    ap.add_argument("output", help="output folder (may already hold files; they are never replaced)")
    ap.add_argument("--kind", default="Samples", choices=["Samples", "Tapes", "Tables"],
                    help="where audio files go when the folder has no Samples/Tapes/Tables/Images folders")
    ap.add_argument("--lang", default=DEFAULT_LANG, choices=list(LANGS),
                    help="language of the messages and the list (default: %(default)s)")
    ap.add_argument("--root-name", default=None, metavar="NAME",
                    help="name of the top folder in the output (default: the material folder's name, shortened if needed)")
    ap.add_argument("--on-conflict", choices=["rename", "merge", "abort"], default=None,
                    help="when the output already has a pack of the same name: write under another name, "
                         "add only what is missing, or stop (asked for when it happens; no default)")
    ap.add_argument("--csv", action="store_true", help="also save the list as material_prep_report_<pack>.csv in the output")
    ap.add_argument("--dry-run", action="store_true", help="only list what would change")
    args = ap.parse_args(argv)
    for stream in (sys.stdout, sys.stderr):  # a console may not hold every character
        if stream is not None and hasattr(stream, "reconfigure"):
            stream.reconfigure(errors="replace")
    lang = args.lang
    if not os.path.isdir(args.input):
        print(tr(lang, "need_input"))
        return 2
    plan = planner.build_plan(args.input, args.kind)
    if args.root_name is not None:
        bad = planner.set_root(plan, args.root_name)
        if bad:
            print(tr(lang, "root_bad", why=report.problem_text(lang, bad)) + tr(lang, "cli_max", max=plan.root_cap))
            return 2
    elif plan.root_changed:
        print(tr(lang, "cli_root", orig=plan.root_name, new=plan.root_auto, max=plan.root_cap))
    bad = planner.check_output(args.input, args.output)
    if bad:
        print(tr(lang, bad))
        return 2
    mode = args.on_conflict or "merge"
    found = outdir.conflicts(plan, args.output) if os.path.isdir(args.output) else []
    if found and args.on_conflict is None and not args.dry_run:
        print(tr(lang, "cli_conflict", names=", ".join("%s/%s" % c for c in found)))
        return 2
    if found and mode == "abort" and not args.dry_run:
        print(tr(lang, "cli_aborted"))
        return 2
    if os.path.isdir(args.output):
        outdir.apply(plan, args.output, "merge" if mode == "abort" else mode)
    for row in report.rows(lang, plan):
        print(" | ".join(str(x) for x in (row[0], row[2], "->", row[3], row[4], row[5]) if x != ""))
    print(report.summary_text(lang, plan))
    if args.dry_run:
        return 0
    os.makedirs(args.output, exist_ok=True)
    n = planner.export(plan, args.output)
    csv_path = report.save_csv(args.output, lang, plan, planner.pack_label(plan, args.input)) if args.csv else None
    print(tr(lang, "done_csv", n=n, csv=csv_path) if csv_path else tr(lang, "done", n=n))
    for note in (report.already_there_text(lang, plan), report.not_written_text(lang, plan, csv_path)):
        if note:
            print(note)
    print(tr(lang, "where_to"))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
