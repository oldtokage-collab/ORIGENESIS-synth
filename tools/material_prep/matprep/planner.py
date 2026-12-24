"""Plan (what changes) and export (write the copy) of a material collection.

The source folder is only ever read.
"""
import os
import shutil
import unicodedata
from dataclasses import dataclass, field

from . import audio, rules

AUDIO_EXT = {".wav", ".aif", ".aiff", ".aifc"}
IMAGE_EXT = {".png", ".jpg", ".jpeg", ".bmp"}
# Formats people have in their collections that are not read yet (skipped, with a reason).
KNOWN_AUDIO_EXT = {".mp3", ".flac", ".ogg", ".oga", ".opus", ".m4a", ".aac", ".wma", ".mp2", ".ape", ".wv", ".mid", ".midi"}
_IMG_MAGIC = {".png": b"\x89PNG", ".jpg": b"\xff\xd8", ".jpeg": b"\xff\xd8", ".bmp": b"BM"}


def lp(path):
    """An absolute path that also works beyond 260 characters on Windows."""
    p = os.path.abspath(path)
    if os.name == "nt" and not p.startswith("\\\\?\\"):
        p = "\\\\?\\UNC\\" + p[2:] if p.startswith("\\\\") else "\\\\?\\" + p
    return p


@dataclass
class Item:
    src_rel: str  # relative to the material folder, '/' separated
    src_abs: str
    kind: str = ""  # Samples / Tapes / Tables / Images, "" when skipped before sorting
    status: str = "ok"  # ok, changed, converted, skipped, error
    dst_rel: str = ""  # "Samples/Drums/kick.wav"
    changes: list = field(default_factory=list)  # codes: chars shortened numbered flattened converted rerouted ext
    reason: str = ""  # i18n key suffix: outside, unsupported_audio, ...
    reason_args: dict = field(default_factory=dict)
    info: object = None
    size: int = 0
    convert: bool = False
    base_changes: list = field(default_factory=list)  # changes known before names are assigned
    eff: tuple = ()  # (top, original folder names after merging): the keys of folder edits


@dataclass
class Plan:
    items: list
    structured: bool
    kind: str
    entries: list = field(default_factory=list)  # (item, top, dirs, filename) of the files that are written
    root_name: str = ""  # name of the chosen folder (not structured input only)
    root_over: str = ""  # the name the user chose for it ("" = automatic)
    root_auto: str = ""  # the automatic (recommended) name
    root_cap: int = 0  # bytes the root folder name may take
    root_changed: bool = False  # the automatic name differs from the folder's own name
    folder_over: dict = field(default_factory=dict)  # (top, original folder tuple) -> new name
    file_over: dict = field(default_factory=dict)  # src_rel -> new file name without extension
    problems: list = field(default_factory=list)  # (code, args) found while assigning names
    out_mode: str = ""  # "" = names are the plan's own; "rename" / "merge" = adjusted to an output folder


def _add(lst, code):
    if code not in lst:
        lst.append(code)


def scan_files(root):
    """All non-hidden files below `root`, as (parts tuple, absolute path), sorted."""
    base = lp(root)
    found = []
    for dirpath, dirnames, filenames in os.walk(base):
        dirnames[:] = sorted(d for d in dirnames if not d.startswith("."))
        rel = os.path.relpath(dirpath, base)
        parts = () if rel == "." else tuple(rel.split(os.sep))
        for fn in sorted(filenames):
            if fn.startswith("."):
                continue
            found.append((parts + (fn,), os.path.join(dirpath, fn)))
    found.sort(key=lambda t: [p.casefold() for p in t[0]])
    return found


def build_plan(root, kind="Samples"):
    """Reads `root` and decides, per file, where it goes and under what name."""
    files = scan_files(root)
    top_dirs = {}
    base = lp(root)
    try:
        for e in os.scandir(base):
            if e.is_dir() and e.name.casefold() in {t.casefold() for t in rules.TOPS}:
                top_dirs[e.name] = next(t for t in rules.TOPS if t.casefold() == e.name.casefold())
    except OSError:
        pass
    structured = bool(top_dirs)
    root_name = os.path.basename(os.path.normpath(os.path.abspath(root))) or \
        os.path.splitdrive(os.path.abspath(root))[0].rstrip(":\\/") or "Material"

    items = []
    entries = []  # (item, top, dirs(list), filename)
    for parts, absp in files:
        it = Item("/".join(parts), absp)
        try:
            it.size = os.path.getsize(absp)
        except OSError:
            pass
        name = parts[-1]
        ext = os.path.splitext(name)[1].lower()
        items.append(it)
        is_audio = ext in AUDIO_EXT
        is_image = ext in IMAGE_EXT
        top = None
        dirs = list(parts[:-1])
        if structured:
            t = top_dirs.get(parts[0]) if len(parts) > 1 else None
            if t is None:
                it.status, it.reason = "skipped", "outside"
                continue
            dirs = dirs[1:]
            if is_image and t != "Images":
                top = "Images"
                _add(it.changes, "rerouted")
            elif is_audio and t == "Images":
                it.status, it.reason = "skipped", "audio_in_images"
                continue
            else:
                top = t
        else:
            top = "Images" if is_image else kind
            dirs = [root_name] + dirs  # the chosen folder itself is the first level
        if not (is_audio or is_image):
            it.status = "skipped"
            if ext in KNOWN_AUDIO_EXT:
                it.reason, it.reason_args = "unsupported_audio", {"ext": ext}
            else:
                it.reason = "not_material"
            continue
        if is_image:
            try:
                with open(absp, "rb") as f:
                    if not f.read(4).startswith(_IMG_MAGIC[ext]):
                        raise ValueError
            except (OSError, ValueError):
                it.status, it.reason = "skipped", "bad_image"
                continue
            it.kind = "Images"
        else:
            try:
                it.info = audio.read_info(absp)
            except audio.AudioError as e:
                it.status, it.reason, it.reason_args = "skipped", "a_" + e.code, dict(e.args_)
                continue
            except OSError as e:
                it.status, it.reason, it.reason_args = "skipped", "error", {"msg": str(e)}
                continue
            it.kind = top
            if it.info.container == "aiff" and top == "Tables":
                it.convert = True
                _add(it.changes, "converted")
        it.base_changes = list(it.changes)
        entries.append((it, top, dirs, name))

    plan = Plan(items, structured, kind, entries, "" if structured else root_name)
    _replan(plan)
    return plan


def _replan(plan):
    """(Re)assigns every name from the plan's entries and edits."""
    for it, _, _, _ in plan.entries:
        it.changes = list(it.base_changes)
        it.status, it.reason, it.reason_args, it.dst_rel = "ok", "", {}, ""
    plan.problems = []
    plan.out_mode = ""
    _assign_names(plan.entries, plan)
    for it, _, _, _ in plan.entries:
        if it.status == "skipped":
            continue
        if plan.structured:
            orig_after_top = it.src_rel.split("/", 1)[1] if "/" in it.src_rel else it.src_rel
        else:
            orig_after_top = plan.root_name + "/" + it.src_rel
        new_after_top = it.dst_rel.split("/", 1)[1]
        if it.convert:
            it.status = "converted"
        elif new_after_top != orig_after_top or it.changes:
            it.status = "changed"
        else:
            it.status = "ok"


def _note(plan, code, **args):
    plan.problems.append((code, args))


def _root_text(plan, top, tup):
    """The folder name to start from: the user's root name replaces the chosen folder's name."""
    raw = tup[-1]
    if plan.structured or not plan.root_over or len(tup) != 1:
        return raw
    if top != "Images":
        return plan.root_over
    if raw == plan.root_name:
        return plan.root_over
    if raw.startswith(plan.root_name + "_"):
        return plan.root_over + raw[len(plan.root_name):]
    return raw


def _assign_names(entries, plan=None):
    if plan is None:
        plan = Plan([e[0] for e in entries], True, "Samples", entries)
    # 1. Effective folders: more than the allowed depth are merged into the last one.
    eff = {}
    for it, top, dirs, name in entries:
        limit = rules.IMAGE_MAX_DEPTH if top == "Images" else rules.MAX_DEPTH
        d = list(dirs)
        if len(d) > limit:
            d = d[: limit - 1] + ["_".join(d[limit - 1:])]
            _add(it.changes, "flattened")
        eff[id(it)] = tuple(d)
        it.eff = (top, tuple(d))

    # 2. Folder names per top: one mapping for every file that shares a folder.
    dir_map = {}  # (top, orig effective tuple) -> new tuple
    flags = {}  # (top, orig effective tuple) -> change codes of the folder names on its path
    per_top = {}
    for top in {e[1] for e in entries}:
        tuples = set()
        for it, t, _, _ in entries:
            if t != top:
                continue
            tup = eff[id(it)]
            for k in range(1, len(tup) + 1):
                tuples.add(tup[:k])
        depth = max((len(t) for t in tuples), default=1)
        per_top[top] = (tuples, rules.folder_cap(top, depth))
    if not plan.structured and plan.root_name:
        audio_caps = [c for t, (_, c) in per_top.items() if t != "Images"]
        caps = audio_caps or [c for _, c in per_top.values()]
        plan.root_cap = min(caps) if caps else rules.MAX_FOLDER_BYTES
        seg, ch = rules.sanitize_text(plan.root_name)
        plan.root_auto, short = rules.fit_name(seg, "", "", "", plan.root_cap)
        plan.root_changed = bool(ch or short)
    for top, (tuples, cap) in per_top.items():
        taken = {}  # new parent tuple -> {casefold: True}
        order = sorted(tuples, key=lambda t: (len(t), (top, t) in plan.folder_over, [s.casefold() for s in t]))
        for tup in order:
            parent_new = dir_map[(top, tup[:-1])] if len(tup) > 1 else ()
            pflags = list(flags[(top, tup[:-1])]) if len(tup) > 1 else []
            reg = taken.setdefault(parent_new, {})
            ov = plan.folder_over.get((top, tup))
            if ov is not None:
                bad = rules.name_problem(ov, cap)
                if bad:
                    _note(plan, bad[0], **bad[1])
                if bad or ov.casefold() in reg:
                    if not bad:
                        _note(plan, "clash", name=ov)
                    ov = None
            if ov is not None:
                cand = ov
                _add(pflags, "renamed")
            else:
                seg, ch = rules.sanitize_text(_root_text(plan, top, tup))
                if ch:
                    _add(pflags, "chars")
                n = 1
                cand, short = rules.fit_name(seg, "", "", "", cap)
                if short:
                    _add(pflags, "shortened")
                while cand.casefold() in reg:
                    n += 1
                    cand, _ = rules.fit_name(seg, "", "_%d" % n, "", cap)
                    _add(pflags, "numbered")
                    if short:
                        _add(pflags, "collided")
            reg[cand.casefold()] = True
            dir_map[(top, tup)] = parent_new + (cand,)
            flags[(top, tup)] = pflags

    # 3. File names, per final folder.
    used = {}

    def order_key(e):
        # A file whose name is fine as it is gets its name before the others
        # (so "Hit.wav" is not the one that gets "_2" when "Hit .wav" cleans up to it);
        # a name typed by the user comes last, so that a clash is found, not hidden.
        it = e[0]
        if it.src_rel in plan.file_over:
            return 2
        st, ex = os.path.splitext(e[3])
        return 0 if (rules.sanitize_text(st) == (st, False) and ex == ex.lower() and rules.ub(e[3]) <= rules.MAX_REL_BYTES // 2) else 1

    for it, top, dirs, name in sorted(entries, key=order_key):
        tup = eff[id(it)]
        new_dirs = dir_map[(top, tup)] if tup else ()
        if tup:
            for c in flags[(top, tup)]:
                _add(it.changes, c)
        stem, ext = os.path.splitext(name)
        ext_l = ext.lower()
        if ext_l == ".aifc":
            ext_l = ".aif"
        if it.convert:
            ext_l = ".wav"
        if ext_l != ext:
            _add(it.changes, "ext")
        avail = rules.MAX_REL_BYTES - len(top) - 1 - sum(rules.ub(d) + 1 for d in new_dirs)
        avail = min(avail, rules.MAX_SEGMENT_BYTES)
        reg = used.setdefault((top, new_dirs), {})
        ov = plan.file_over.get(it.src_rel)
        if ov is not None:
            bad = rules.name_problem(ov, avail - rules.ub(ext_l))
            if bad:
                _note(plan, "path" if bad[0] == "too_long" else bad[0], **bad[1])
            elif (ov + ext_l).casefold() in reg:
                _note(plan, "clash", name=ov + ext_l)
            else:
                reg[(ov + ext_l).casefold()] = True
                it.dst_rel = "/".join((top,) + new_dirs + (ov + ext_l,))
                it.kind = top
                _add(it.changes, "renamed")
                continue
        stem_s, ch = rules.sanitize_text(stem)
        if ch:
            _add(it.changes, "chars")
        head, tail = rules.split_tape_tail(stem_s) if top == "Tapes" else (stem_s, "")
        cand, short = rules.fit_name(head, tail, "", ext_l, avail)
        n = 1
        while cand is not None and cand.casefold() in reg:
            n += 1
            cand, _ = rules.fit_name(head, tail, "_%d" % n, ext_l, avail)
            _add(it.changes, "numbered")
            if short:
                _add(it.changes, "collided")
        if cand is None:
            it.status, it.reason = "skipped", "path_too_long"
            it.changes = []
            continue
        if short:
            _add(it.changes, "shortened")
        reg[cand.casefold()] = True
        it.dst_rel = "/".join((top,) + new_dirs + (cand,))
        it.kind = top


# ---- edits made on the preview screen ------------------------------------------------------

def _try(plan, mutate, undo):
    """Applies an edit; when the names do not work out, takes it back and returns (code, args)."""
    before = sum(1 for i in plan.items if i.reason == "path_too_long")
    mutate()
    _replan(plan)
    bad = plan.problems[0] if plan.problems else None
    if bad is None and sum(1 for i in plan.items if i.reason == "path_too_long") > before:
        bad = ("path", {})
    if bad:
        undo()
        _replan(plan)
    return bad


def set_root(plan, name):
    """Use `name` for the chosen folder. Returns None, or (code, args) of what is wrong."""
    name = unicodedata.normalize("NFC", name)
    if plan.structured or not plan.root_name:
        return ("empty", {})
    bad = rules.name_problem(name, plan.root_cap)
    if bad:
        return bad
    if name == plan.root_auto:
        name = ""  # the automatic name needs no edit
    old = plan.root_over

    def mutate():
        plan.root_over = name

    def undo():
        plan.root_over = old

    return _try(plan, mutate, undo)


def set_folder(plan, key, name):
    """Rename one folder (key = item.eff[:k]); every file inside follows."""
    name = unicodedata.normalize("NFC", name)
    old = plan.folder_over.get(key)

    def mutate():
        plan.folder_over[key] = name

    def undo():
        if old is None:
            plan.folder_over.pop(key, None)
        else:
            plan.folder_over[key] = old

    return _try(plan, mutate, undo)


def set_file(plan, item, stem):
    """Rename one file (name without extension)."""
    stem = unicodedata.normalize("NFC", stem)
    old = plan.file_over.get(item.src_rel)

    def mutate():
        plan.file_over[item.src_rel] = stem

    def undo():
        if old is None:
            plan.file_over.pop(item.src_rel, None)
        else:
            plan.file_over[item.src_rel] = old

    return _try(plan, mutate, undo)


def segments(plan, item):
    """What the edit window shows for one file: [(kind, key, text, max_bytes)], kind = root/folder/file."""
    if item.status == "skipped" or not item.dst_rel:
        return []
    parts = item.dst_rel.split("/")
    top, dirs, fname = parts[0], parts[1:-1], parts[-1]
    _, cap = _caps(plan, item)
    out = []
    for k, d in enumerate(dirs):
        key = (item.eff[0], item.eff[1][: k + 1])
        if k == 0 and not plan.structured and top != "Images":
            out.append(("root", None, d, plan.root_cap))
        else:
            out.append(("folder", key, d, cap))
    ext = os.path.splitext(fname)[1]
    stem = fname[: len(fname) - len(ext)]
    prefix = sum(rules.ub(p) + 1 for p in parts[:-1])
    out.append(("file", item, stem, min(rules.MAX_SEGMENT_BYTES, rules.MAX_REL_BYTES - prefix) - rules.ub(ext)))
    return out


def _caps(plan, item):
    tuples = {e[0].eff[1] for e in plan.entries if e[1] == item.eff[0]}
    depth = max((len(t) for t in tuples), default=1)
    return item.eff[0], rules.folder_cap(item.eff[0], depth)


def unwritten(plan):
    """Files that will not be (or were not) written because of a problem: skipped or failed."""
    return sum(1 for i in plan.items if i.status in ("skipped", "error"))


def already_there(plan):
    """Files not written because the output already holds the same file."""
    return sum(1 for i in plan.items if i.status == "exists")


def check_output(root, out):
    """None when `out` can be written to, else an i18n key.

    The output folder may already hold files (they are never overwritten, see outdir.py).
    """
    a = os.path.normcase(os.path.realpath(root))
    b = os.path.normcase(os.path.realpath(out))
    if a == b or b.startswith(a + os.sep) or a.startswith(b + os.sep):
        return "out_inside"
    if os.path.exists(out) and not os.path.isdir(out):
        return "out_is_file"
    return None


def _publish(tmp, final):
    """Gives the finished temporary file its real name, without ever replacing a file."""
    try:
        os.link(tmp, final)  # fails when `final` exists
    except FileExistsError:
        raise
    except OSError:  # no hard links on this file system
        if os.path.exists(final):
            raise FileExistsError(final)
        os.rename(tmp, final)  # fails on Windows when `final` exists
        return
    os.unlink(tmp)


def export(plan, out, progress=None):
    """Writes the copies. Sets status 'error' on files that fail; returns the number written.

    Every file is written under a temporary hidden name and renamed when complete, so a failure
    never leaves a broken file under a real name, and an existing file is never replaced.
    """
    base = lp(out)
    todo = [i for i in plan.items if i.status in ("ok", "changed", "converted")]
    written = 0
    for n, it in enumerate(todo, 1):
        if progress:
            progress(n, len(todo))
        dst = os.path.join(base, *it.dst_rel.split("/"))
        tmp = os.path.join(os.path.dirname(dst), ".matprep-%d-%d.tmp" % (os.getpid(), n))
        try:
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            if it.convert:
                audio.aiff_to_wav(it.src_abs, tmp, it.info)
            else:
                shutil.copyfile(it.src_abs, tmp)
                try:
                    shutil.copystat(it.src_abs, tmp)
                except OSError:
                    pass
            _publish(tmp, dst)
            written += 1
        except FileExistsError:
            it.status, it.reason, it.reason_args = "error", "appeared", {}
        except (OSError, audio.AudioError) as e:
            it.status, it.reason, it.reason_args = "error", "error", {"msg": str(e)}
        finally:
            try:
                if os.path.lexists(tmp):
                    os.unlink(tmp)
            except OSError:
                pass
    return written


def pack_label(plan, root):
    """The pack's name for file names such as the CSV: the output folder name of the material folder."""
    if not plan.structured:
        return plan.root_over or plan.root_auto or plan.root_name
    return os.path.basename(os.path.normpath(os.path.abspath(root))) or "Material"
