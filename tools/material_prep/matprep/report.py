"""Text of a plan item, summary counts and the CSV report."""
import csv
import os

from . import planner, rules
from .i18n import tr

REPORT_BASE = "material_prep_report"


def status_text(lang, it):
    return tr(lang, "st_" + it.status)


def reason_text(lang, it):
    if not it.reason:
        return ""
    key = it.reason if it.reason.startswith("a_") else "r_" + it.reason
    try:
        return tr(lang, key, **it.reason_args)
    except (KeyError, IndexError):
        return tr(lang, key)


def changes_text(lang, it):
    return "; ".join(tr(lang, "ch_" + c) for c in it.changes)


def counts(plan):
    c = {"ok": 0, "changed": 0, "converted": 0, "skipped": 0, "error": 0, "exists": 0}
    for it in plan.items:
        c[it.status] = c.get(it.status, 0) + 1
    return c


def summary_text(lang, plan):
    c = counts(plan)
    text = tr(lang, "summary", n=len(plan.items), ok=c["ok"], changed=c["changed"], conv=c["converted"],
              skip=c["skipped"] + c["error"])
    if c["exists"]:
        text += tr(lang, "summary_same", same=c["exists"])
    return text


def rows(lang, plan):
    """One tuple per file, the same columns for the screen and the CSV."""
    out = []
    for it in plan.items:
        inf = it.info
        out.append((status_text(lang, it), it.kind, it.src_rel, it.dst_rel if it.status != "skipped" else "",
                    changes_text(lang, it), reason_text(lang, it), it.size,
                    inf.sample_rate if inf else "", inf.channels if inf else "", inf.bits if inf else ""))
    return out


def header(lang):
    return [tr(lang, k) for k in ("col_status", "col_kind", "col_source", "col_dest", "col_changes", "col_reason",
                                  "col_bytes", "col_rate", "col_ch", "col_bits")]


def write_csv(path, lang, plan):
    # UTF-8 with BOM so that Excel shows Japanese names correctly. Never replaces a file.
    with open(path, "x", newline="", encoding="utf-8-sig") as f:
        w = csv.writer(f)
        w.writerow(header(lang))
        w.writerows(rows(lang, plan))


def csv_name(pack, n=1):
    """material_prep_report_<pack>.csv (a number is added when that name is taken)."""
    safe = ""
    if pack:
        safe = rules.sanitize_text(pack)[0]
        safe = "".join("_" if c in " " else c for c in rules.shorten_middle(safe, 40)).strip("._")
    base = REPORT_BASE + ("_" + safe if safe else "")
    return base + (".csv" if n == 1 else "_%d.csv" % n)


def save_csv(out, lang, plan, pack):
    """Writes the list under a name that is not used yet; returns the path."""
    n = 1
    while True:
        path = os.path.join(out, csv_name(pack, n))
        try:
            write_csv(path, lang, plan)
            return path
        except FileExistsError:
            n += 1


def problem_text(lang, problem):
    """A name problem (code, args) from rules.name_problem / planner.set_* as a sentence."""
    code, args = problem
    return tr(lang, "p_" + code, **args)


def not_written_text(lang, plan, csv_file=None):
    """Sentence about the files that were not written ('' when there are none).

    With a CSV it points at that file; without one it points at the table on the screen.
    """
    k = planner.unwritten(plan)
    if not k:
        return ""
    if csv_file:
        return tr(lang, "not_written", k=k, csv_name=os.path.basename(csv_file))
    return tr(lang, "not_written_screen", k=k)


def already_there_text(lang, plan):
    k = planner.already_there(plan)
    return tr(lang, "already_there", k=k) if k else ""
