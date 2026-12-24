"""Naming rules of ORIGENESIS material files (mirrors app/material_path.cpp).

Everything here is pure string logic, so it is easy to test.
"""
import re
import unicodedata

# A material path ("Samples/Drums/kick.wav") must stay below this many UTF-8
# bytes (engine: kWaveSourceMax = 128 including the terminating NUL).
MAX_REL_BYTES = 127
MAX_SEGMENT_BYTES = 127
# Folders below Samples / Tapes / Tables that ORIGENESIS opens.
MAX_DEPTH = 4
# Images: the Web editor handles Images/<folder>/<file> only, so one level.
IMAGE_MAX_DEPTH = 1
# Bytes kept free for the file name when the folder-name budget is computed.
FILE_RESERVE = 32
MIN_FOLDER_BYTES = 12
MAX_FOLDER_BYTES = 48

TOPS = ("Samples", "Tapes", "Tables", "Images")
AUDIO_TOPS = ("Samples", "Tapes", "Tables")

_INVALID = set('/\\:?*"<>|')
_RESERVED = {"CON", "PRN", "AUX", "NUL"} | {"COM%d" % i for i in range(1, 10)} | {"LPT%d" % i for i in range(1, 10)}


def ub(s):
    """UTF-8 byte length."""
    return len(s.encode("utf-8", "replace"))


def is_reserved(name):
    base = name.split(".", 1)[0].rstrip(" ")
    return base.upper() in _RESERVED


def sanitize_text(s):
    """Replace what ORIGENESIS refuses in a name segment.

    Returns (new, changed). The result is never empty and is NFC normalized
    (macOS file names are NFD: a Japanese dakuten would cost extra bytes).
    """
    n = unicodedata.normalize("NFC", s)
    out = []
    for ch in n:
        o = ord(ch)
        if o < 0x20 or o == 0x7F or ch in _INVALID or 0xD800 <= o <= 0xDFFF:
            out.append("_")
        else:
            out.append(ch)
    t = "".join(out).lstrip(". ").rstrip(". ")
    if not t:
        t = "_"
    if is_reserved(t):
        t = "_" + t
    return t, t != n


def truncate_bytes(s, n):
    """The longest prefix of `s` that fits `n` UTF-8 bytes (never cuts a character)."""
    if n <= 0:
        return ""
    out = []
    total = 0
    for ch in s:
        c = len(ch.encode("utf-8", "replace"))
        if total + c > n:
            break
        out.append(ch)
        total += c
    return "".join(out)


_TAIL = re.compile(r"[_\- ](?:[A-Ga-g][#b]?-?[0-9]|[0-9]{2,3})$")


def split_tape_tail(stem):
    """Tapes: a file name ends with its note ("flute_C4", "MK2Flute-043").

    ORIGENESIS groups a tape set by that note, so shortening must keep it.
    Returns (head, tail).
    """
    m = _TAIL.search(stem)
    if m:
        return stem[: m.start()], stem[m.start():]
    return stem, ""


MARKER = "~"
# A series number at the end of a name: "Vol 12", "Vol.12", "_03", "(12)", "第12巻".
_SERIES = re.compile(r"(?:[^\W\d_]{1,5}[ ._\-]{0,2})?\d+(?:[ ._\-]?[^\W\d_]{0,2})?[)\]]?$")
_DIGITS = re.compile(r"\d+")


def _tail_chars(s, n):
    """The longest suffix of `s` within `n` UTF-8 bytes."""
    out = []
    total = 0
    for ch in reversed(s):
        c = len(ch.encode("utf-8", "replace"))
        if total + c > n:
            break
        out.append(ch)
        total += c
    return "".join(reversed(out))


def _pick_tail(s, n):
    """The part of `s` that must survive shortening: its series number, else its last word."""
    m = _SERIES.search(s)
    if m and m.start() > 0 and ub(s[m.start():]) <= n // 2:
        return s[m.start():]
    cut = max(s.rfind(c) for c in " _-.")
    word = s[cut + 1:] if cut >= 0 else ""
    if word and 4 <= ub(word) <= n // 3 and len(word) < len(s):  # a tiny last word ("is") says nothing
        return word
    t = _tail_chars(s, max(1, n // 4))
    i = min((t.find(c) for c in " _-." if c in t), default=-1)
    if 0 <= i < len(t) - 3 and s[len(s) - len(t) - 1:len(s) - len(t)] not in (" ", "_", "-", "."):
        t = t[i + 1:]  # start the kept end at a word, not in the middle of one
    return t


def shorten_middle(s, n):
    """`s` within `n` UTF-8 bytes, cutting out the middle: "Super Long Drum Collection Vol 12"
    becomes "Super Long~Vol 12". Start and end are kept (so is a series number at the end);
    numbers inside the removed part are put back when there is room ("Kit~03~Vol 12").
    """
    if ub(s) <= n:
        return s
    if n < 8:
        return truncate_bytes(s, n).rstrip(". ")
    tail = _pick_tail(s, n)
    rest = s[: len(s) - len(tail)]
    best = None
    for k in (2, 1, 0):
        # Head budget first for the shortest marker, then check which numbers were cut off.
        marker = MARKER
        for _ in range(2):
            hb = n - ub(tail) - ub(marker)
            if hb < 3:
                break
            head = truncate_bytes(rest, hb)
            if len(head) < len(rest) and head[-1:].isdigit() and rest[len(head)].isdigit():
                head = head.rstrip("0123456789") or head  # do not cut a number in two
            head = head.rstrip(" ._-")
            nums = _DIGITS.findall(rest[len(head):])[:k]
            marker = MARKER + (MARKER.join(nums) + MARKER if nums else "")
        else:
            if ub(head) + ub(marker) + ub(tail) <= n:
                best = head + marker + tail
                break
            continue
        continue
    if best is None:
        head = truncate_bytes(rest, max(1, n - ub(tail) - 1)).rstrip(" ._-")
        best = head + MARKER + tail
    if ub(best) > n:
        best = truncate_bytes(best, n).rstrip(". ")
    return best


def name_problem(name, max_bytes):
    """Why a typed name cannot be used: None, or (code, args) with code in
    empty / chars / edge / reserved / too_long."""
    if not name:
        return ("empty", {})
    bad = sorted({c for c in name if ord(c) < 0x20 or ord(c) == 0x7F or c in _INVALID or 0xD800 <= ord(c) <= 0xDFFF})
    if bad:
        return ("chars", {"chars": " ".join(c if ord(c) >= 0x20 else "?" for c in bad)})
    if name[0] == "." or name[-1] in ". ":
        return ("edge", {})
    if is_reserved(name):
        return ("reserved", {})
    if ub(name) > max_bytes:
        return ("too_long", {"n": ub(name), "max": max_bytes})
    return None


MARKER = "~"
# A series number at the end of a name: "Vol 12", "Vol.12", "_03", "(12)", "12b".
_SERIES = re.compile(r"(?:[^\W\d_]{1,5}[ ._\-]{0,2})?\d+(?:[ ._\-]?[^\W\d_]{0,2})?[)\]]?$")
_DIGITS = re.compile(r"\d+")


def _tail_chars(s, n):
    """The longest suffix of `s` within `n` UTF-8 bytes."""
    out = []
    total = 0
    for ch in reversed(s):
        c = len(ch.encode("utf-8", "replace"))
        if total + c > n:
            break
        out.append(ch)
        total += c
    return "".join(reversed(out))


def _pick_tail(s, n):
    """The part of `s` that must survive shortening: its series number, else its last word."""
    m = _SERIES.search(s)
    if m and m.start() > 0 and ub(s[m.start():]) <= n // 2:
        return s[m.start():]
    cut = max(s.rfind(c) for c in " _-.")
    word = s[cut + 1:] if cut >= 0 else ""
    if word and 4 <= ub(word) <= n // 3 and len(word) < len(s):  # a tiny last word ("is") says nothing
        return word
    t = _tail_chars(s, max(1, n // 4))
    i = min((t.find(c) for c in " _-." if c in t), default=-1)
    if 0 <= i < len(t) - 3 and s[len(s) - len(t) - 1:len(s) - len(t)] not in (" ", "_", "-", "."):
        t = t[i + 1:]  # start the kept end at a word, not in the middle of one
    return t


def _cut_head(rest, budget):
    head = truncate_bytes(rest, budget)
    if len(head) < len(rest) and head[-1:].isdigit() and rest[len(head)].isdigit():
        head = head.rstrip("0123456789") or head  # do not cut a number in two
    return head.rstrip(" ._-")


def shorten_middle(s, n):
    """`s` within `n` UTF-8 bytes, cutting out the middle: "Super Long Drum Collection Vol 12"
    becomes "Super Long~Vol 12". Start and end are kept (so is a series number at the end);
    numbers inside the removed part are put back when there is room ("Kit~03~Vol 12").
    """
    if ub(s) <= n:
        return s
    if n < 8:
        return truncate_bytes(s, n).rstrip(". ")
    tail = _pick_tail(s, n)
    rest = s[: len(s) - len(tail)]
    for k in (2, 1, 0):
        head = _cut_head(rest, n - ub(tail) - ub(MARKER))
        nums = _DIGITS.findall(rest[len(head):])[:k]
        if nums:
            marker = MARKER + MARKER.join(nums) + MARKER
            head = _cut_head(rest, n - ub(tail) - ub(marker))
            # Only the numbers that are really gone are kept as numbers.
            nums = [x for x in nums if x in _DIGITS.findall(rest[len(head):])]
            marker = MARKER + MARKER.join(nums) + MARKER if nums else MARKER
        else:
            marker = MARKER
        if len(head) >= 3 or (k == 0 and head):
            out = head + marker + tail
            if ub(out) <= n:
                return out
    return truncate_bytes(s, n).rstrip(". ")


def name_problem(name, max_bytes):
    """Why a typed name cannot be used: None, or (code, args) with code in
    empty / chars / edge / reserved / too_long."""
    if not name:
        return ("empty", {})
    bad = sorted({c for c in name if ord(c) < 0x20 or ord(c) == 0x7F or c in _INVALID or 0xD800 <= ord(c) <= 0xDFFF})
    if bad:
        return ("chars", {"chars": " ".join(c if ord(c) >= 0x20 else "?" for c in bad)})
    if name[0] == "." or name[-1] in ". ":
        return ("edge", {})
    if is_reserved(name):
        return ("reserved", {})
    if ub(name) > max_bytes:
        return ("too_long", {"n": ub(name), "max": max_bytes})
    return None


def fit_name(head, tail, suffix, ext, max_bytes):
    """head + suffix + tail + ext within max_bytes, shortening only head (from its middle).

    Returns (name, shortened) or (None, False) when nothing sensible fits.
    """
    fixed = suffix + tail + ext
    room = max_bytes - ub(fixed)
    if ub(head) <= room:
        return head + fixed, False
    if room < 1:
        return None, False
    h = shorten_middle(head, room)
    if not h:
        h = "_"
        if ub(h) > room:
            return None, False
    return h + fixed, True


def valid_segment(name, max_bytes=MAX_SEGMENT_BYTES):
    """Same decision as validPathSegment() of the engine (for tests and checks)."""
    if not name or ub(name) > max_bytes:
        return False
    if name[0] == "." or name[-1] in ". ":
        return False
    for ch in name:
        o = ord(ch)
        if o < 0x20 or o == 0x7F or ch in _INVALID or 0xD800 <= o <= 0xDFFF:
            return False
    return not is_reserved(name)


def folder_cap(top, max_depth_used):
    """Bytes one folder name may take, so that a file name keeps FILE_RESERVE bytes."""
    d = max(1, max_depth_used)
    cap = (MAX_REL_BYTES - len(top) - 1 - FILE_RESERVE) // d - 1
    return max(MIN_FOLDER_BYTES, min(MAX_FOLDER_BYTES, cap))
