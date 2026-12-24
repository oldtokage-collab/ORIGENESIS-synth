"""Takes every picture of the user's manual again, with one command.

    python docs/manual/shoot.py                 all of them, in Japanese
    python docs/manual/shoot.py --lang en       en | ja | zh-Hans | zh-Hant | all, or some: en,zh-Hans
    python docs/manual/shoot.py --only web      ui | card | drawn | web
    python docs/manual/shoot.py --name play     only names with "play" in them; play,web_pc: one of these
    python docs/manual/shoot.py --list          the pictures and what may change them

Needs a Release build (targets og_uishot, og_sim, og_web, og_factory) and a Python
with Playwright and its WebKit (tools/.venv-playwright). The pictures go to
docs/manual/images/<language>/, under the same names in every language. The words
drawn into the manual's own figures are in figure_text.json. Everything runs on a scratch copy of the factory data.

What must never be in a picture is checked for the web pages (IP address, PIN,
user and computer name); the PIN stays in this program's memory. The device's
own WEB page is only taken while it is OFF, as it shows address and PIN when ON.
"""
import argparse
import concurrent.futures
import getpass
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

sys.stdout.reconfigure(encoding="utf-8")

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
# The languages, in the order of the device's list (SET > LANGUAGE), and their web locale.
LANGS = {"en": "en-US", "ja": "ja-JP", "zh-Hans": "zh-CN", "zh-Hant": "zh-TW"}
FIGURE_TEXT = HERE / "figure_text.json"
TABS = ["PLAY", "A", "B", "C", "MOD", "PERF", "FX", "IMG", "SMP", "PATCH", "SET"]


def tab(name):
    """Keys from PLAY to a tab, the short way round."""
    i = TABS.index(name)
    return ["tab"] * i if i <= 5 or name == "PATCH" else ["shift+tab"] * (len(TABS) - i)


def press(key, n):
    return [key] * n


def hold(*keys):
    return ["down:" + k for k in keys]


TO_LANG = "to-lang"  # stands for the keys from English down to the language of the pictures
CHORD = hold("a", "d", "g")  # C E G
SOUND = ["midi:90:60:100", "midi:90:64:90", "midi:90:67:80"]  # the same chord, on any tab
LYRIC = list("sing") + ["space"] + list("with") + ["space"] + list("me")
STEP_ON = ["5"] + tab("PERF")  # ARP on; a preset sets PATTERN to STEP itself
STEP_PAGE = ["esc", "c", "enter"]
RANDOM = tab("PATCH") + ["7"] + press("x", 3) + ["enter"]

# What may change a picture after this draft: "logo", "text" (translated words in it). Used by --list and by the notes in the books.
# (name, keys, may change)
GROUPS = [
    # (patch number, extra arguments of og_uishot, writes files, shots)
    (1, [], False, [
        ("play", CHORD + ["wait:300"], ""),
        ("help", ["fn+h", "wait:300"], "text"),
        ("play_stereo", CHORD + ["wait:300", "4"], ""),
        ("play_spectrum", CHORD + ["wait:300", "4", "4"], ""),
        ("play_arp", ["5"] + CHORD + ["wait:900"], ""),
        ("play_loop", ["fn+q", "wait:100"] + hold("a") + ["wait:1500"], ""),
        ("play_unsaved", tab("A") + ["4", "c", "wait:900", "shift+tab", "0", "wait:200"], "text"),
        ("quit", ["down:esc", "wait:1700"], "text"),
    ]),
    (1, [], False, [
        ("grand", tab("A") + ["midi:90:60:100", "midi:90:64:80", "midi:90:67:110", "wait:400"], "text"),
        ("grand_knob", tab("A") + ["midi:90:48:110", "5"] + press("c", 4) + ["wait:150"], "text"),
        ("grand_random", tab("A") + press("x", 3) + ["enter"] + press("x", 40) + press("f", 4) + ["wait:200"], ""),
        ("step_pattern", STEP_ON + ["4"] + press("c", 5) + ["wait:900"], "text"),
        ("step_preset", STEP_ON + STEP_PAGE + press("x", 8) + ["c", "enter", "wait:300"], "text"),
        ("step_play", STEP_ON + STEP_PAGE + press("x", 8) + ["c", "enter", "wait:200"] + press("shift+tab", 5)
         + CHORD + ["wait:1100"], ""),
    ]),
    (33, [], False, [
        ("lyrics", tab("A"), ""),
        ("lyrics_english", tab("A") + ["4", "tab"] + LYRIC + ["wait:200"], "text"),
        ("lyrics_reading", tab("A") + ["4", "tab"] + LYRIC + ["enter", "wait:200"], "text"),
        ("lyrics_done", tab("A") + ["4", "tab"] + LYRIC + ["enter", "enter", "wait:200"], ""),
    ]),
    (44, [], False, [
        ("pad", CHORD + ["down:alt", "down:shift", "down:f", "wait:60", "up:f", "down:c", "wait:60", "up:c",
                         "up:shift", "up:alt", "wait:300"], ""),
    ]),
    (62, [], False, [("play_spectrogram", ["4", "4", "4"] + hold("a", "g") + ["wait:6500"], "")]),
    (55, [], False, [("play_overlay", hold("a", "l") + ["wait:400", "shift+4"], "")]),
    (1, [], False, [
        ("patch_list", tab("PATCH") + ["wait:300"], "text"),
        ("patch_random", tab("PATCH") + ["7"] + press("x", 3), "text"),
        ("web_off", tab("SET") + press("x", 7) + ["5"], "text"),
    ]),
    (1, [], True, [
        ("save_name", RANDOM + ["wait:2500", "esc", "c", "enter", "8"] + press("del", 24) + list("my") + ["space"] + list("sound")
         + ["enter", "wait:100"], "text"),
    ]),
    (1, ["--lang", "en"], False, [("language", tab("SET") + press("x", 4) + ["enter", TO_LANG], "")]),
    (4, [], True, [
        ("card_screen", tab("PATCH") + ["esc", "c", "c", "enter", "wait:100", "sleep:1500", "4", "wait:100",
                                        "sleep:2500", "wait:200"], "text"),
    ]),
    # ---- Reference: a channel's pages, and one patch per mode ----
    (42, [], False, [
        ("ch_source", tab("A") + CHORD + ["wait:500"], ""),
        ("ch_slot", tab("A") + ["x", "c"] + CHORD + ["wait:500"], ""),
        ("ch_amp", tab("A") + press("x", 3) + ["c"], ""),
        ("ch_patch", tab("A") + press("x", 3) + ["c"] + press("x", 40) + ["f", "f", "wait:200"], "text"),
        ("ch_split", tab("A") + press("x", 3) + ["6"], ""),
        ("ch_off", tab("C"), ""),
        ("ch_random", tab("A") + press("x", 3) + ["enter"] + press("x", 19), ""),
        ("mod_env", tab("MOD") + SOUND + ["wait:600"], ""),
        ("fx_pads", tab("FX") + SOUND + ["wait:400"], ""),
        ("fx_unit", tab("FX") + press("c", 2) + ["enter"], ""),
        ("fx_limit", tab("FX") + press("c", 3) + ["x", "enter"] + SOUND + ["wait:600"], ""),
    ]),
    (56, [], False, [("mode_fm", tab("A") + ["4"] + SOUND + ["wait:300"], ""),
                     ("mode_fm_op", tab("A") + ["6", "enter"] + SOUND + ["wait:300"], "")]),
    (43, [], False, [("mode_wavetable", tab("A") + ["5"] + SOUND + ["wait:500"], ""),
                     ("mod_lfo", tab("MOD") + ["esc", "c", "enter"] + SOUND + ["wait:300"], ""),
                     ("mod_matrix", tab("MOD") + ["esc", "c", "c", "enter"], "")]),
    (9, [], False, [("mode_additive", tab("A") + ["6"] + SOUND + ["wait:500"], "")]),
    (57, [], False, [("mode_vector", tab("A") + ["4"] + SOUND + ["wait:500"], ""),
                     ("mode_vector_path", tab("A") + ["7"], "")]),
    (15, [], False, [("mode_west", tab("A") + ["4"] + SOUND + ["wait:80"], "")]),
    (45, [], False, [("mode_modal", tab("A") + ["4"] + SOUND + ["wait:400"], "")]),
    (34, [], False, [("mode_vocoder", tab("A") + ["5"] + SOUND + ["wait:500"], "")]),
    (14, [], False, [("mode_sampler", tab("B") + ["5"] + SOUND + ["wait:300"], ""),
                     ("sampler_zones", tab("B") + ["4", "wait:300"], "text"),
                     ("picker", tab("B") + ["4", "4", "wait:1500"], "text")]),
    (31, [], False, [("mode_tape", tab("A") + ["6"] + SOUND + ["wait:500"], ""),
                     ("tape_sets", tab("A") + ["4", "wait:500"], "text"),
                     ("tape_list", tab("A") + ["4", "4", "wait:500"], "text")]),
    (63, [], False, [("mode_granular", tab("A") + ["5"] + SOUND + ["wait:900"], "")]),
    (62, [], False, [("mode_image", tab("A") + ["6"] + SOUND + ["wait:1500"], ""),
                     ("img_list", tab("IMG") + ["wait:300"], "text"),
                     ("img_basic", tab("IMG") + ["enter", "wait:300"], "text"),
                     ("img_curve", tab("IMG") + ["enter", "5", "wait:300"], "text"),
                     ("img_crop", tab("IMG") + ["enter", "esc"] + press("c", 4) + ["enter", "wait:300"], "text"),
                     ("img_detail", tab("IMG") + ["enter", "esc"] + press("c", 2) + ["enter", "wait:300"], "text"),
                     ("img_fx", tab("IMG") + ["enter", "esc"] + press("c", 3) + ["enter", "wait:300"], "text"),
                     ("img_files", tab("IMG") + ["5", "wait:900"], "text")]),
    # ---- SLOT types ----
    (4, [], False, [("slot_filter", tab("A") + press("x", 2) + ["5"] + SOUND + ["wait:300"], ""),
                    ("slot_shaper", tab("A") + ["x", "6"] + SOUND + ["wait:300"], "")]),
    (6, [], False, [("slot_comb", tab("A") + ["x", "5"] + SOUND + ["wait:300"], "")]),
    (36, [], False, [("slot_formant", tab("A") + ["x", "5"] + SOUND + ["wait:300"], "")]),
    (48, [], False, [("slot_ring", tab("A") + ["x", "6"] + SOUND + ["wait:300"], "")]),
    (51, [], False, [("slot_image", tab("A") + ["x", "5"] + SOUND + ["wait:700"], "")]),
    (50, [], False, [("slot_curve", tab("A") + ["x", "6"] + SOUND + ["wait:300"], "")]),
    # ---- PERF, SMP, PATCH, SET ----
    (1, [], False, [
        ("perf_arp", ["5"] + tab("PERF") + SOUND + ["wait:900"], ""),
        ("perf_glitch", tab("PERF") + ["esc", "c", "c", "enter", "wait:200"], ""),
        ("perf_key", tab("PERF") + ["esc"] + press("c", 3) + ["enter", "wait:200"], "text"),
        ("perf_tape", tab("PERF") + ["esc"] + press("c", 4) + ["enter", "wait:200"], "text"),
        ("perf_loop", ["fn+q", "wait:100"] + hold("a") + ["wait:1800", "up:a", "fn+q", "wait:600"] + tab("PERF")
         + ["esc"] + press("c", 5) + ["enter", "wait:200"], "text"),
        ("smp_rec", tab("SMP") + ["x", "enter", "wait:300"], "text"),
        ("smp_edit", tab("SMP") + ["enter", "x", "x", "8", "wait:1200"], "text"),
        ("smp_table", tab("SMP") + ["enter", "x", "x", "8", "wait:1200", "esc", "x", "enter", "wait:1500"], "text"),
        ("smp_missing", tab("SMP") + press("x", 4) + ["enter", "wait:300"], "text"),
        ("patch_menu", tab("PATCH") + ["7"], "text"),
        ("patch_search", tab("PATCH") + list("tape") + ["wait:300"], "text"),
        ("waves", tab("PATCH") + ["esc"] + press("c", 3) + ["enter", "6", "6", "6", "c", "6", "wait:200"], "text"),
        ("set_midi", tab("SET") + ["enter"], "text"),
        ("set_keyboard", tab("SET") + ["x", "enter"], "text"),
        ("set_pad", tab("SET") + press("x", 2) + ["enter"], "text"),
        ("set_audio", tab("SET") + press("x", 3) + ["enter"], "text"),
        ("set_display", tab("SET") + press("x", 5) + ["enter"], "text"),
        ("set_camera", tab("SET") + press("x", 6) + ["enter"], "text"),
        ("set_info", tab("SET") + press("x", 7) + ["enter"], "logo, text"),
        ("set_reset", tab("SET") + press("x", 7) + ["8", "wait:200"], "text"),
        ("set_ble", tab("SET") + ["8", "wait:200"], "text"),
    ]),
    (1, [], False, [
        ("smp_files", tab("SMP") + ["enter", "x", "x", "wait:900", "sleep:2500", "wait:300"], "text"),
    ]),
]
CARD = ("card", "Cards/04_velvet_tine_ep.png", "logo")  # the file "card_screen" exports
DRAWN = [("play_map", ""), ("keys", ""), ("keys_edit", ""), ("flow", "")]
WEB = [("web_login", "logo, text"), ("web_pc", "logo, text"), ("web_phone", "logo, text")]
# Parts of the PC page, large: (name, patch number, tab, page width, element, its columns from .. to in %)
WEB_PARTS = [
    ("web_top", "04", "panel", 1440, ".topbar", 0, 62),
    ("web_channel", "04", "panel", 1440, "#panelChannels > *:first-child", 0, 41.5),
    ("web_slots", "04", "panel", 1440, "#panelChannels > *:first-child", 42, 100),
    ("web_split", "55", "panel", 1440, "#panelSplitCard", 0, 55.7),
    ("web_mod", "44", "panel", 1440, "#panelModCard", 0, 100),
    ("web_perf", "04", "panel", 1440, "#panelPerfCard", 0, 100),
    ("web_fx", "04", "panel", 1440, "#panelFxCard", 0, 100),
    ("web_waves", "38", "waves", 1100, "#viewWaves", 0, 100),
    ("web_env", "42", "env", 1100, "#viewEnv", 0, 100),
    ("web_paint", "62", "paint", 1100, "#viewPaint", 0, 100),
    ("web_files", "01", "files", 1100, "#viewFiles", 0, 100),
    ("web_patches", "04", "patches", 1440, "#viewPatches", 0, 100),
]
WEB += [(w[0], "logo, text" if w[0] == "web_top" else "text") for w in WEB_PARTS]


def wanted(name, a):
    return any(part in name for part in a.name.split(","))


class Data:
    """A scratch copy of the factory data."""

    def __init__(self, root):
        self.root = Path(root)

    def copy(self, tag):
        d = self.root / tag
        d.mkdir()
        shutil.copytree(REPO / "patches" / "factory", d / "Patches")
        # The list shows the version a patch was made with: here always this one.
        version = (REPO / "VERSION").read_text(encoding="utf-8").strip()
        for f in (d / "Patches").glob("*.json"):
            text = f.read_text(encoding="utf-8")
            f.write_text(re.sub(r'("app_version": *")[^"]*', rf"\g<1>{version}", text, count=1), encoding="utf-8", newline="\n")
        shutil.copytree(REPO / "lang", d / "Lang")
        for sub in ("Samples", "Tapes", "Images", "Tables"):
            shutil.copytree(REPO / "assets" / sub.lower(), d / sub)
        return d


def exe(build, *names):
    for n in names:
        p = build / n
        for q in (p, p.with_suffix(".exe")):
            if q.exists():
                return q
    raise SystemExit(f"not built: {names[0]} in {build}")


def shoot_group(i, group, a, data):
    patch, extra, writes, shots = group
    todo = [s for s in shots if wanted(s[0], a)]
    want_card = writes and any(s[0] == "card_screen" for s in shots) and wanted(CARD[0], a)
    if want_card and not todo:
        todo = [s for s in shots if s[0] == "card_screen"]
    if not todo:
        return []
    own = data.copy(f"ui{i}_{a.lang}")
    out = data.root / f"out{i}_{a.lang}"
    cmd = [str(exe(a.build, "tools/og_uishot")), "--fonts", str(REPO / "assets" / "fonts"), "--out", str(out),
           "--data", str(own), "--patch", str(patch), "--cpu", "24", "--battery", "82", "--volume", "speaker:-6",
           "--disk-free", "8192"]  # MB; else the computer's own free space shows
    cmd += ["--lang", a.lang] if "--lang" not in extra else []
    down = press("x", list(LANGS).index(a.lang))
    keys = lambda ks: ",".join(k for key in ks for k in (down if key == TO_LANG else [key]))
    cmd += extra + [f"{n}={keys(k)}" for n, k, _ in todo]
    r = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=240)
    if r.returncode:
        raise RuntimeError(f"og_uishot failed: {r.stderr[-600:]}")
    done = []
    for n, _, _ in todo:
        shutil.copyfile(out / f"{n}_3x.png", a.out / f"{n}.png")
        done.append(n)
    if want_card:
        shutil.copyfile(own / CARD[1], a.out / f"{CARD[0]}.png")
        done.append(CARD[0])
    return done


# ---- drawn pictures (from HTML, with the synth's own fonts) ----------------

STYLE = """
@font-face{font-family:M;src:url(%(mono)s)} @font-face{font-family:J;src:url(%(cjk)s)}
*{box-sizing:border-box;margin:0} body{background:#14151b;color:#e8e8ee;font-family:M,J,sans-serif}
"""

# PLAY, on the 320 x 170 screen: number, box, side its number stands on.
PLAY_BOXES = [
    (1, (3, 2, 118, 13), "top"), (2, (129, 2, 34, 13), "top"), (3, (164, 2, 88, 13), "top"),
    (4, (254, 2, 28, 13), "top"), (5, (287, 2, 31, 13), "top"),
    (6, (8, 21, 176, 98), "left"), (7, (10, 120, 72, 10), "left"),
    (8, (190, 21, 123, 33), "right"), (9, (190, 55, 50, 10), "right"), (10, (190, 67, 123, 28), "right"),
    (11, (190, 97, 26, 26), "bottom"), (12, (217, 97, 98, 26), "right"), (13, (22, 136, 278, 34), "bottom"),
]


def play_map_html(shot):
    s, m = 3, 46
    out = [f'<div id="pic" style="position:relative;width:{320*s+2*m}px;height:{170*s+2*m}px">',
           f'<img src="{shot.as_uri()}" style="position:absolute;left:{m}px;top:{m}px;width:{320*s}px">']
    for n, (x, y, w, h), side in PLAY_BOXES:
        X, Y, W, H = m + x * s, m + y * s, w * s, h * s
        cx, cy = X + W / 2, Y + H / 2
        if side == "bottom" and n == 11:
            line, bx, by = (cx, Y + H, 1, 0), cx, Y + H + 13  # its number stands under the box
        elif side == "top":
            line, bx, by = (cx, 30, 2, Y - 30), cx, 17
        elif side == "bottom":
            line, bx, by = (cx, Y + H, 2, 0), cx, m + 170 * s + 24
        elif side == "left":
            line, bx, by = (30, cy, X - 30, 2), 18, cy
        else:
            line, bx, by = (X + W, cy, m + 320 * s + 16 - X - W, 2), 2 * m + 320 * s - 18, cy
        out.append(f'<i style="position:absolute;left:{X}px;top:{Y}px;width:{W}px;height:{H}px;'
                   'border:2px solid #3fd0ff;border-radius:6px"></i>')
        out.append(f'<i style="position:absolute;left:{line[0]}px;top:{line[1]}px;width:{line[2]}px;'
                   f'height:{line[3]}px;background:#3fd0ff"></i>')
        out.append(f'<b style="position:absolute;left:{bx-13}px;top:{by-13}px;width:26px;height:26px;'
                   'border-radius:13px;background:#3fd0ff;color:#071018;text-align:center;'
                   f'font:bold 15px/26px M">{n}</b>')
    return "".join(out) + "</div>"


# The device's keys: 11 columns and 4 rows without any shift, ESC and TAB beside the
# screen's lower corners. 46 keys.
KEY_ROWS = [
    "1 2 3 4 5 6 7 8 9 0 DEL".split(),
    "sym Q W E R T Y U I O P".split(),
    "shift A S D F G H J K L Enter".split(),
    "fn ctrl alt Z X C V B N M Space".split(),
]
KEY_FACE = {"Enter": "↵OK", "Space": "⎵"}  # as printed on the device


class MissingText(Exception):
    pass


class Text:
    """The figures' words in one language."""

    def __init__(self, lang):
        self.words = json.loads(FIGURE_TEXT.read_text(encoding="utf-8"))[lang]

    def __call__(self, key, *args):
        word = self.words.get(key)
        if not word:
            raise MissingText(key)
        return word.format(*args)


def play_keys(t):
    do, re_, mi, fa, so, la, si = t("notes").split()
    return {
        **{k: ("white", n) for k, n in zip("ASDFGHJKL", [do, re_, mi, fa, so, la, si, do, re_])},
        **{k: ("black", n + "#") for k, n in zip("WETYUOP", [do, re_, fa, so, la, do, re_])},
        **{k: ("on", n) for k, n in {
            "1": t("mute", "A"), "2": t("mute", "B"), "3": t("mute", "C"), "4": t("view"), "5": "ARP", "6": "LATCH",
            "7": "HOLD", "8": "GLITCH", "9": t("patch_prev"), "0": t("patch_next"), "DEL": t("all_off"),
            "Z": t("bend_down"), "X": t("bend_up"), "C": t("porta"), "V": t("transpose_down"),
            "B": t("transpose_up"), "N": t("octave_down"), "M": t("octave_up"), "Space": t("sustain"),
            "ESC": t("quit"), "TAB": t("next_tab")}.items()},
    }


def edit_keys(t):
    return {
        **{k: ("main", n) for k, n in {
            "F": t("up"), "X": t("down"), "Z": t("left"), "C": t("right"),
            **{str(i + 3): t("button", i) for i in range(1, 6)},
            "Enter": t("enter"), "ESC": t("back"), "TAB": t("next_tab")}.items()},
        **{k: ("on", n) for k, n in {
            "1": t("mute", "A"), "2": t("mute", "B"), "3": t("mute", "C"), "DEL": t("default"), "shift": t("coarse"),
            "ctrl": t("keys"), "Space": t("listen")}.items()},
    }


KEY_LOOK = {  # background, letters, ring
    "white": ("#f2efe9", "#15161c", "#f2efe9"), "black": ("#05060a", "#ff8f9b", "#ff4d5e"),
    "on": ("#303442", "#dfe2ee", "#303442"), "main": ("#0d3a4a", "#d8f6ff", "#3fd0ff"),
    "": ("#1f2129", "#767a8c", "#1f2129"),
}


def keys_html(use, t):
    w, h, gap = 84, 62, 7

    def key(k):
        look, sub = use.get(k, ("", ""))
        bg, fg, ring = KEY_LOOK[look]
        size = 21 if len(k) == 1 or k == "Space" else 16
        return (f'<div style="width:{w}px;height:{h}px;border-radius:9px;background:{bg};color:{fg};'
                f'box-shadow:inset 0 0 0 2px {ring};text-align:center;padding-top:8px;font:bold {size}px/25px M,J">'
                f'{KEY_FACE.get(k, k)}<div class="fit" style="font:13px/18px M,J;white-space:nowrap">{sub or "&nbsp;"}</div></div>')

    row = f'<div style="display:flex;gap:{gap}px;margin-bottom:{gap}px;align-items:flex-end">'
    out = [f'<div id="pic" style="width:{11 * w + 10 * gap + 36}px;padding:18px 18px 11px">', row, key("ESC"),
           '<div style="flex:1;margin:0 60px;height:104px;border:2px solid #4a4e60;border-radius:10px;color:#767a8c;'
           f'text-align:center;font:15px/100px M,J">{t("screen")}</div>', key("TAB"), "</div>"]
    for keys in KEY_ROWS:
        out += [row, *map(key, keys), "</div>"]
    return "".join(out) + "</div>"


def flow_html(t):
    """The way of the sound: three layers, the mixer, FX, LIMIT; MOD above."""
    box = lambda t, sub, c: (f'<div style="border:2px solid {c};border-radius:9px;background:#1b1d26;color:#e6e8f0;padding:7px 0 6px;'
                             f'width:112px;text-align:center;font:bold 16px/20px M,J">{t}<div style="font:12px/16px M,J;color:#a9adbd">'
                             f'{sub}</div></div>')
    arrow = '<div style="color:#767a8c;font:18px/20px M">→</div>'
    out = ['<div id="pic" style="width:max-content;padding:16px;display:grid;grid-template-columns:1fr auto auto;gap:12px;align-items:center">',
           '<div style="grid-column:1/4;border:2px dashed #a56cff;border-radius:9px;color:#cdb0ff;text-align:center;font:bold 15px/30px M,J">'
           f'MOD　{t("flow_mod")}</div><div>']
    for ch, c in (("A", "#ff4d5e"), ("B", "#3ddc84"), ("C", "#4d7dff")):
        out.append(f'<div style="display:flex;gap:7px;align-items:center;margin:5px 0"><div style="width:26px;font:bold 20px M;color:{c}">{ch}</div>'
                   + arrow.join((box("SOURCE", t("flow_source"), c), box("SLOT 1", t("flow_slot"), c),
                                box("SLOT 2", t("flow_slot"), c), box("AMP", t("flow_amp"), c)))
                   + "</div>")
    out += ['</div>', arrow, '<div style="display:flex;gap:7px;align-items:center">' + box("FX", t("flow_fx"), "#35d0ba") + arrow
            + box("LIMIT", t("flow_limit"), "#35d0ba") + "</div></div>"]
    return "".join(out)


def draw(p, a, tmp):
    fonts = sorted((REPO / "assets" / "fonts").rglob("*.*"))
    pick = lambda pat: next(f for f in fonts if re.search(pat, f.name) and f.suffix in (".ttf", ".otf")).as_uri()
    style = STYLE % {"mono": pick("JetBrains"), "cjk": pick({"zh-Hans": "Noto.*SC", "zh-Hant": "Noto.*TC"}.get(a.lang, "Noto.*JP"))}
    t = Text(a.lang)
    done = []
    b = p.webkit.launch()
    for name, _ in DRAWN:
        if not wanted(name, a):
            continue
        if name == "play_map" and not (a.out / "play.png").exists():
            a.skipped.append(f"{name} (take the picture play first)")
            continue
        try:
            body = (play_map_html(a.out / "play.png") if name == "play_map" else flow_html(t) if name == "flow"
                    else keys_html(play_keys(t) if name == "keys" else edit_keys(t), t))
        except MissingText as e:
            a.skipped.append(f"{name} (no {a.lang} word for \"{e}\" in {FIGURE_TEXT.name})")
            continue
        f = tmp / f"{name}_{a.lang}.html"
        f.write_text(f'<!DOCTYPE html><html lang="{a.lang}"><meta charset="utf-8"><style>{style}</style>{body}', encoding="utf-8")
        pg = b.new_page(viewport={"width": 1100, "height": 700})
        pg.goto(f.as_uri())
        pg.evaluate("document.fonts.ready")
        pg.wait_for_timeout(200)
        wide = pg.evaluate("[...document.querySelectorAll('.fit')].filter(e => e.scrollWidth > e.clientWidth)"
                           ".map(e => e.textContent)")
        if wide:
            a.skipped.append(f"{name} (too long for a key: {', '.join(wide)})")
            pg.close()
            continue
        pg.locator("#pic").screenshot(path=str(a.out / f"{name}.png"))
        pg.close()
        done.append(name)
    b.close()
    return done


# ---- web editor ------------------------------------------------------------

def assert_private(pg, pin):
    """The page shows no address, PIN, user or computer name."""
    text = pg.evaluate("document.body.innerText + ' ' + Array.from(document.querySelectorAll('input'))"
                       ".map(i => i.value).join(' ')")
    bad = [w for w in (getpass.getuser(), socket.gethostname()) if w and re.search(rf"\b{re.escape(w)}\b", text, re.I)]
    if re.search(r"\b\d{1,3}(\.\d{1,3}){3}\b", text):
        bad.append("an IP address")
    if pin in re.sub(r"\s", "", text):
        bad.append("the PIN")
    if bad:  # never says which name or number
        raise RuntimeError(f"a web page shows something private ({len(bad)} kind(s)): picture not taken")


def web(p, a, data):
    todo = [n for n, _ in WEB if wanted(n, a)]
    if not todo:
        return []
    own = data.copy(f"web_{a.lang}")
    port = 8910  # the device's own port, shown at the foot of the page
    with socket.socket() as s:
        try:
            s.bind(("127.0.0.1", port))
        except OSError:
            s.bind(("127.0.0.1", 0))
            port = s.getsockname()[1]
    (own / "settings.json").write_text(
        json.dumps({"format": 4, "language": a.lang, "web": {"enabled": True, "port": port}}), encoding="utf-8")
    proc = subprocess.Popen([str(exe(a.build, "platform/og_sim")), "--data", str(own), "--lang", a.lang, "--no-audio"],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding="utf-8",
                            errors="replace")
    pins = []

    def read():  # the PIN is kept here only, never printed
        for line in proc.stdout:
            m = re.search(r"PIN[^0-9]*([0-9]{3})\s*([0-9]{3})", line)
            if m:
                pins.append(m.group(1) + m.group(2))

    threading.Thread(target=read, daemon=True).start()
    try:
        end = time.time() + 20
        while not pins:
            if proc.poll() is not None or time.time() > end:
                raise RuntimeError("og_sim's web server did not start")
            time.sleep(0.1)
        time.sleep(0.4)
        base = f"http://127.0.0.1:{port}"
        head = {"Content-Type": "application/json", "X-OG-Web": "1"}
        done = []
        b = p.webkit.launch()

        def post(ctx, path, body):
            r = ctx.request.post(base + path, data=json.dumps(body), headers=head)
            if not r.ok:
                raise RuntimeError(f"{path}: {r.status}")

        def page(login, **kw):
            ctx = b.new_context(locale=LANGS[a.lang], **kw)
            ctx.add_init_script(f"localStorage.setItem('og_web_lang', '{a.lang}')")
            if login:
                post(ctx, "/api/auth/login", {"pin": pins[0]})
            pg = ctx.new_page()

            def hello(route):  # the simulator's name -> the name a device without a host name shows
                r = route.fetch()
                route.fulfill(response=r, json=dict(r.json(), device="Cardputer Zero"))

            def files(route):  # the computer's free space -> about what the device has
                r = route.fetch()
                try:
                    body = r.json()
                except ValueError:
                    return route.fulfill(response=r)
                if isinstance(body, dict) and "freeBytes" in body:
                    body["freeBytes"] = 8 << 30
                    return route.fulfill(response=r, json=body)
                route.fulfill(response=r)

            pg.route("**/api/hello*", hello)
            pg.route("**/api/files*", files)
            pg.goto(base + "/")
            pg.wait_for_timeout(1500)
            return ctx, pg

        def snap(pg, name):
            assert_private(pg, pins[0])
            pg.screenshot(path=str(a.out / f"{name}.png"))
            done.append(name)

        if "web_login" in todo:
            ctx, pg = page(False, viewport={"width": 900, "height": 560})
            snap(pg, "web_login")
            ctx.close()
        if "web_pc" in todo:
            ctx, pg = page(True, viewport={"width": 1440, "height": 900})
            for k in "adg":  # as a person does, on the computer's keyboard
                pg.keyboard.down(k)
            pg.wait_for_timeout(700)
            snap(pg, "web_pc")
            for k in "adg":
                pg.keyboard.up(k)
            ctx.close()
        parts = [w for w in WEB_PARTS if w[0] in todo]
        if parts:
            ctx, pg = page(True, viewport={"width": 1440, "height": 900}, device_scale_factor=2)
            patches = ctx.request.get(base + "/api/patches", headers=head).json()["patches"]
            loaded = None
            for name, no, view, width, cut, left, right in parts:
                pg.set_viewport_size({"width": width, "height": 900})
                if no != loaded:
                    p1 = next(x for x in patches if re.match(rf"(.*/)?{no}_", x["file"]))
                    post(ctx, "/api/patches/load", {"index": p1["index"], "file": p1["file"], "force": True})
                    pg.wait_for_timeout(900)
                    loaded = no
                pg.click(f'#pcNav [data-tab="{view}"]')
                pg.wait_for_timeout(700)
                if name == "web_waves":  # no factory patch draws its own waves
                    pg.select_option("#waveBuiltinSel", "vocal")
                    pg.click("#waveBuiltinApply")
                    pg.wait_for_timeout(700)
                if name == "web_files":
                    pg.get_by_text("epiano_c3.wav").first.wait_for(timeout=15000)
                    pg.wait_for_timeout(500)
                el = pg.locator(cut).first
                el.scroll_into_view_if_needed()
                pg.wait_for_timeout(200)
                assert_private(pg, pins[0])
                b1 = el.bounding_box()
                pg.screenshot(path=str(a.out / f"{name}.png"), clip={
                    "x": b1["x"] + b1["width"] * left / 100, "y": b1["y"],
                    "width": b1["width"] * (right - left) / 100, "height": min(b1["height"], 900 - b1["y"])})
                done.append(name)
            ctx.close()
        if "web_phone" in todo:
            phone = dict(p.devices["iPhone 15"], device_scale_factor=2)
            ctx, pg = page(True, **phone)
            pg.click("#phoneKeysBtn")
            pg.wait_for_timeout(400)
            box = pg.locator('#pckBoard [data-note="60"]').bounding_box()
            pg.mouse.move(box["x"] + box["width"] / 2, box["y"] + box["height"] * 0.85)
            pg.mouse.down()
            pg.wait_for_timeout(600)
            snap(pg, "web_phone")
            pg.mouse.up()
            ctx.close()
        b.close()
        return done
    finally:
        proc.terminate()
        proc.wait(10)


def main():
    ap = argparse.ArgumentParser(description="Takes the pictures of the manual.")
    ap.add_argument("--build", type=Path, default=REPO / "build")
    ap.add_argument("--out", type=Path, default=HERE / "images", help="gets one folder per language")
    ap.add_argument("--lang", default="ja", help="en, ja, zh-Hans, zh-Hant (some, with commas) or all; default ja")
    ap.add_argument("--only", choices=["ui", "drawn", "web"])
    ap.add_argument("--name", default="", help="only pictures with this in their name (or one of these: play,web_pc)")
    ap.add_argument("--jobs", type=int, default=4, help="how many screens at the same time")
    ap.add_argument("--list", action="store_true")
    a = ap.parse_args()
    a.build, a.out = a.build.resolve(), a.out.resolve()
    if a.list:
        for _, _, _, shots in GROUPS:
            for n, _, c in shots:
                print(f"ui     {n:18} {c}")
        for kind, items in (("ui", [(CARD[0], CARD[2])]), ("drawn", DRAWN), ("web", WEB)):
            for n, c in items:
                print(f"{kind:6} {n:18} {c}")
        return
    langs = list(LANGS) if a.lang == "all" else a.lang.split(",")
    if set(langs) - set(LANGS):
        ap.error(f"--lang: {', '.join(LANGS)} or all")
    out, failed = a.out, False
    with tempfile.TemporaryDirectory(prefix="og_manual_", ignore_cleanup_errors=True) as tmp:
        for a.lang in langs:
            a.out, a.skipped = out / a.lang, []
            a.out.mkdir(parents=True, exist_ok=True)
            t0 = time.time()
            done = shoot(a, tmp)
            print(f"{a.lang}: {len(done)} pictures in "
                  f"{a.out.relative_to(REPO) if a.out.is_relative_to(REPO) else a.out.name}"
                  f" ({time.time() - t0:.0f} s): {' '.join(done)}")
            for x in a.skipped:
                print(f"{a.lang}: NOT TAKEN: {x}")
            failed |= bool(a.skipped)
    return 1 if failed else 0


def shoot(a, tmp):
    done = []
    data = Data(tmp)
    if a.only in (None, "ui"):
        with concurrent.futures.ThreadPoolExecutor(a.jobs) as ex:
            for r in ex.map(lambda ig: shoot_group(*ig, a, data), enumerate(GROUPS)):
                done += r
    if a.only != "ui":
        from playwright.sync_api import sync_playwright
        with sync_playwright() as p:
            if a.only in (None, "drawn"):
                done += draw(p, a, Path(tmp))
            if a.only in (None, "web"):
                done += web(p, a, data)
    return done


if __name__ == "__main__":
    sys.exit(main())
