"""Writing into an output folder that already holds files.

Nothing that is already there is ever replaced. Names are compared without regard to upper /
lower case and to NFC / NFD (a name that differs only in that way counts as the same name).

A *pack* is the first folder below Samples / Tapes / Tables / Images (`Samples/<pack>/...`).
If the output already has a folder of that name, the caller chooses once:

  "rename": the new pack gets another name (`<pack>_2`, ...), so it lands next to the old one;
  "merge":  the new files are added into the old pack. A file that is already there with the same
            content is not written again; one with the same name but other content gets a number.

Files that sit directly in Samples / Tapes / ... (no pack folder) are always treated like the
merge case. Both modes leave every existing file untouched.
"""
import os
import tempfile
import unicodedata

from . import audio, planner, rules

WRITTEN = ("ok", "changed", "converted")


def key(name):
    """Two names are the same name when their keys are equal."""
    return unicodedata.normalize("NFC", unicodedata.normalize("NFC", name).casefold())


class _Dirs:
    """Directory listings of the output folder (cached): {key: real name}."""

    def __init__(self, out):
        self.base = planner.lp(out)
        self.cache = {}

    def path(self, parts):
        return os.path.join(self.base, *parts)

    def listing(self, parts):
        parts = tuple(parts)
        if parts not in self.cache:
            found = {}
            try:
                for e in os.scandir(self.path(parts)):
                    found.setdefault(key(e.name), e.name)
            except OSError:
                pass
            self.cache[parts] = found
        return self.cache[parts]

    def resolve(self, parts):
        """The path with the spelling that exists in the output: (real parts, all of it exists)."""
        real = []
        for i, seg in enumerate(parts):
            name = self.listing(real).get(key(seg))
            if name is None:
                return real + list(parts[i:]), False
            real.append(name)
        return real, True


def _items(plan):
    return [i for i in plan.items if i.status in WRITTEN]


def conflicts(plan, out):
    """Packs of the plan that the output already has: sorted [(top, pack name)]."""
    if plan.out_mode:
        planner._replan(plan)  # judge the plan's own names, not a previous adjustment
    d = _Dirs(out)
    found = {}
    for it in _items(plan):
        parts = it.dst_rel.split("/")
        if len(parts) >= 3 and (parts[0], key(parts[1])) not in found:
            _, exists = d.resolve(parts[:2])
            found[(parts[0], key(parts[1]))] = (parts[0], parts[1]) if exists else None
    return sorted(v for v in found.values() if v)


def _same_content(it, path):
    """True when the file at `path` holds exactly what we would write for `it`."""
    def equal(a, b):
        if os.path.getsize(a) != os.path.getsize(b):
            return False
        with open(a, "rb") as fa, open(b, "rb") as fb:
            while True:
                x, y = fa.read(1 << 20), fb.read(1 << 20)
                if x != y:
                    return False
                if not x:
                    return True
    try:
        if not os.path.isfile(path):
            return False
        if not it.convert:
            return equal(it.src_abs, path)
        fd, tmp = tempfile.mkstemp(suffix=".wav")
        os.close(fd)
        try:
            audio.aiff_to_wav(it.src_abs, tmp, it.info)
            return equal(tmp, path)
        finally:
            os.unlink(tmp)
    except (OSError, audio.AudioError):
        return False


def _numbered(it, parts, names, planned, folder_path):
    """Looks for `name_2`, `name_3` ... : returns (name, True) when such a file already exists with
    the same content (nothing to write), (name, False) for the first free name, or (None, False)."""
    fname = parts[-1]
    stem, ext = os.path.splitext(fname)
    head, tail = rules.split_tape_tail(stem) if parts[0] == "Tapes" else (stem, "")
    avail = min(rules.MAX_SEGMENT_BYTES, rules.MAX_REL_BYTES - sum(rules.ub(p) + 1 for p in parts[:-1]))
    n = 1
    while True:
        n += 1
        cand, _ = rules.fit_name(head, tail, "_%d" % n, ext, avail)
        if cand is None:
            return None, False
        k = key(cand)
        if k in names:
            if _same_content(it, os.path.join(folder_path, names[k])):
                return names[k], True  # an earlier run already put exactly this file there
        elif k not in planned:
            return cand, False


def apply(plan, out, mode):
    """Adjusts the plan's names to the output folder (mode "rename" or "merge").

    Returns the number of packs that were renamed or merged. Safe to call again.
    """
    if plan.out_mode:
        planner._replan(plan)  # back to the plan's own names
    plan.out_mode = mode
    d = _Dirs(out)
    items = _items(plan)
    packs = {}  # (top, key) -> items
    for it in items:
        parts = it.dst_rel.split("/")
        if len(parts) >= 3:
            packs.setdefault((parts[0], key(parts[1])), []).append(it)
    conf = []
    for (top, k), its in sorted(packs.items()):
        real, exists = d.resolve(its[0].dst_rel.split("/")[:2])
        if exists:
            conf.append((top, k, its, real))

    def mark(it):
        planner._add(it.changes, "pack_renamed")
        if it.status == "ok":
            it.status = "changed"

    for top, k, its, real in conf:
        as_file = not os.path.isdir(d.path(real))  # a file in the way cannot be merged into
        if mode == "rename" or as_file:
            old = its[0].dst_rel.split("/")[1]
            slack = rules.MAX_REL_BYTES - max(rules.ub(i.dst_rel) for i in its)
            taken = set(d.listing([real[0]]).keys()) | {kk for (t, kk) in packs if t == top}
            n, new = 1, None
            while True:
                n += 1
                cand, _ = rules.fit_name(old, "", "_%d" % n, "", min(rules.MAX_SEGMENT_BYTES, rules.ub(old) + slack))
                if cand is None:
                    break
                if key(cand) not in taken:
                    new = cand
                    break
            for it in its:
                if new is None:
                    it.status, it.reason, it.reason_args = "skipped", "path_too_long", {}
                    continue
                parts = it.dst_rel.split("/")
                parts[1] = new
                it.dst_rel = "/".join(parts)
                mark(it)
            if new is not None:
                taken.add(key(new))
    # Use the spelling that is already in the output for every folder that exists there.
    planned = {}
    for it in _items(plan):
        parts = it.dst_rel.split("/")
        real, _ = d.resolve(parts[:-1])
        it.dst_rel = "/".join(real + [parts[-1]])
        planned.setdefault(tuple(key(p) for p in real), set()).add(key(parts[-1]))
    for it in _items(plan):
        parts = it.dst_rel.split("/")
        folder = parts[:-1]
        names = d.listing(folder)
        have = names.get(key(parts[-1]))
        if have is None:
            continue
        if _same_content(it, d.path(folder + [have])):
            it.status = "exists"
            it.dst_rel = "/".join(folder + [have])
            continue
        new, same = _numbered(it, parts, names, planned[tuple(key(p) for p in folder)], d.path(folder))
        if new is None:
            it.status, it.reason, it.reason_args = "skipped", "path_too_long", {}
            continue
        it.dst_rel = "/".join(folder + [new])
        if same:
            it.status = "exists"
            continue
        planned[tuple(key(p) for p in folder)].add(key(new))
        planner._add(it.changes, "exists_numbered")
        if it.status == "ok":
            it.status = "changed"
    return len(conf)
