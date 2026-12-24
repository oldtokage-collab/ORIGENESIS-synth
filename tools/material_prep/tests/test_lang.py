"""The four languages: nothing missing, the choice is remembered, nothing is lost or cut when it changes.

Run: python -m unittest discover -s tests   (from tools/material_prep)
"""
import contextlib
import io
import json
import os
import re
import shutil
import string
import sys
import tempfile
import time
import tkinter as tk
import unittest
from tkinter import font, ttk
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.path.dirname(HERE)
sys.path.insert(0, TOOL)
sys.path.insert(0, HERE)

import make_testset  # noqa: E402
from matprep import APP_NAME, audio, cli, gui, i18n, planner, report, settings  # noqa: E402

LONG_ROOT = "A collection folder name that is much too long to be kept as it is in ORIGENESIS"
# Texts that are rightly the same as the English ones.
SAME_AS_EN = {"ok", "col_rate", "col_ch", "col_bits"}


def source(*names):
    text = ""
    for n in names:
        with open(os.path.join(TOOL, "matprep", n), encoding="utf-8") as f:
            text += f.read()
    return text


def fields(text):
    return sorted(name for _, name, _, _ in string.Formatter().parse(text) if name is not None)


class TextTest(unittest.TestCase):
    def test_same_keys_everywhere(self):
        self.assertEqual(list(i18n.LANGS), ["en", "ja", "zh-Hans", "zh-Hant"])
        self.assertEqual(list(i18n.LANGS.values()), ["English", "日本語", "简体中文", "繁體中文"])
        self.assertEqual(set(i18n.S), set(i18n.LANGS))
        self.assertEqual(set(gui.FONTS), set(i18n.LANGS))
        for lang in i18n.LANGS:
            self.assertEqual(set(i18n.S[lang]) ^ set(i18n.S["en"]), set(), lang)

    def test_same_fields_and_not_empty(self):
        for lang, texts in i18n.S.items():
            for key, text in texts.items():
                with self.subTest(lang=lang, key=key):
                    self.assertTrue(text.strip())
                    self.assertEqual(fields(text), fields(i18n.S["en"][key]))
                    if lang != "en" and key not in SAME_AS_EN:
                        self.assertNotEqual(text, i18n.S["en"][key], "not translated")

    def test_chinese_is_the_right_chinese(self):
        for key in i18n.S["en"]:
            hans, hant = i18n.S["zh-Hans"][key], i18n.S["zh-Hant"][key]
            with self.subTest(key=key):
                self.assertNotRegex(hans + hant, "[\u3041-\u30ff]")  # no kana left
                hans.encode("gb2312")  # fails on a traditional character
                hant.encode("big5")  # fails on a simplified character
                # words of the mainland that a simple character conversion would leave behind
                self.assertNotRegex(hant, "文件|導出|字節|採樣|默認|音頻|圖像|擴展名|支持|保存|打開|跳過|覆蓋|字符")

    def test_every_key_in_the_code_exists(self):
        en = i18n.S["en"]
        code = source("gui.py", "cli.py", "report.py")
        used = set(re.findall(r'\btr\([\w.]+, "(\w+)"', code)) | set(re.findall(r'"(conf_\w+|col_\w+)"', code))
        used -= {"st_", "ch_", "p_", "seg_"}  # the rest of these keys is a code from the planner, below
        self.assertGreater(len(used), 40)
        plan_code = source("planner.py", "outdir.py")
        for c in re.findall(r'_add\([\w.]+, "(\w+)"\)', plan_code):
            used.add("ch_" + c)
        for c in re.findall(r'_note\(plan, "(\w+)"', plan_code) + re.findall(r'return \("(\w+)", \{', source("rules.py")):
            used.add("p_" + c)
        used |= {"st_" + s for s in ("ok", "changed", "converted", "skipped", "error", "exists")}
        used |= {"seg_" + s for s in ("root", "folder", "file")}
        self.assertEqual(used - set(en), set())

    def test_every_line_of_the_table_is_translated(self):
        with tempfile.TemporaryDirectory() as d:
            src = os.path.join(d, "Pack")
            make_testset.build(src)
            plan = planner.build_plan(src, "Tables")
            codes = {c for i in plan.items for c in i.changes}
            for i in plan.items:
                for lang in i18n.LANGS:
                    self.assertIn("st_" + i.status, i18n.S[lang])
                    if i.reason:
                        self.assertIn(i.reason if i.reason.startswith("a_") else "r_" + i.reason, i18n.S[lang])
                        self.assertNotIn("{", report.reason_text(lang, i))
            for c in codes:
                self.assertIn("ch_" + c, i18n.S["en"])
        self.assertTrue(audio)

    def test_one_name(self):
        self.assertEqual(APP_NAME, "ORIGENESIS Material Prep")
        old = "素材" + "ととのえ"
        for folder, dirs, files in os.walk(TOOL):
            dirs[:] = [d for d in dirs if d not in ("build", "dist", "__pycache__")]
            for n in files:
                if n.endswith((".py", ".md", ".ps1")):
                    with open(os.path.join(folder, n), encoding="utf-8") as f:
                        self.assertNotIn(old, f.read(), n)


class CommandLineTest(unittest.TestCase):
    def test_language(self):
        def run(*extra):
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                self.assertEqual(cli.main(["no such folder", "out", *extra]), 2)
            return out.getvalue().strip()

        with tempfile.TemporaryDirectory() as d, \
                mock.patch.dict(os.environ, MATPREP_SETTINGS=os.path.join(d, "settings.json")):
            settings.save(lang="ja")  # the window's choice does not change the command line
            self.assertEqual(run(), i18n.S["en"]["need_input"])
            for lang in i18n.LANGS:
                self.assertEqual(run("--lang", lang), i18n.S[lang]["need_input"])


def clean(tmp):
    shutil.rmtree(planner.lp(tmp.name), ignore_errors=True)  # paths beyond 260 characters
    tmp.cleanup()


def widgets(w):
    yield w
    for c in w.winfo_children():
        if not isinstance(c, tk.Toplevel):
            yield from widgets(c)


def layout_problems(top):
    """Widgets of a window that are cut, outside their parent, or on top of each other."""
    bad = []

    def box(w):
        return w.winfo_rootx(), w.winfo_rooty(), w.winfo_rootx() + w.winfo_width(), w.winfo_rooty() + w.winfo_height()

    def name(w):
        try:
            return "%s %r" % (w, str(w.cget("text"))[:40])
        except tk.TclError:
            return str(w)

    for w in widgets(top):
        if not w.winfo_ismapped():
            continue
        if isinstance(w, (ttk.Label, ttk.Button, ttk.Checkbutton, ttk.Radiobutton)):
            if w.winfo_reqwidth() > w.winfo_width() or w.winfo_reqheight() > w.winfo_height():
                bad.append("cut: " + name(w))
        kids = [c for c in w.winfo_children() if not isinstance(c, tk.Toplevel) and c.winfo_ismapped()]
        a = box(w)
        for i, c in enumerate(kids):
            b = box(c)
            if b[0] < a[0] or b[1] < a[1] or b[2] > a[2] or b[3] > a[3]:
                bad.append("outside: " + name(c))
            for o in kids[i + 1:]:
                d = box(o)
                if b[0] < d[2] and d[0] < b[2] and b[1] < d[3] and d[1] < b[3]:
                    bad.append("overlap: %s / %s" % (name(c), name(o)))
    return bad


def table_problems(app):
    bad = []
    cell = font.nametofont("TkDefaultFont", app.root)
    head = font.nametofont("TkHeadingFont", app.root)
    for c in range(7):
        width = app.tree.column(c, "width")
        if head.measure(app.tree.heading(c, "text")) + 8 > width:
            bad.append("heading %d" % c)
        if c in gui.NAME_COLUMNS and width < int(gui.NAME_WIDTH * app.px):
            bad.append("name column %d only %d px wide" % (c, width))
        if c in gui.TEXT_COLUMNS:
            for i in app.tree.get_children():
                t = str(app.tree.item(i, "values")[c])
                if cell.measure(t) + 8 > width:
                    bad.append("cell %d %r" % (c, t))
    if int(ttk.Style(app.root).lookup("Treeview", "rowheight")) < cell.metrics("linespace"):
        bad.append("rows lower than the letters")
    if app.tree.winfo_height() < 100:
        bad.append("table only %d px high" % app.tree.winfo_height())
    return bad


class WindowCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.material = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        cls.addClassCleanup(clean, cls.material)
        cls.src = os.path.join(cls.material.name, LONG_ROOT)
        make_testset.build(cls.src)

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        self.addCleanup(clean, self.tmp)
        env = mock.patch.dict(os.environ, MATPREP_SETTINGS=os.path.join(self.tmp.name, "s", "settings.json"))
        env.start()
        self.addCleanup(env.stop)
        self.root = None

    def open(self, scaling=None):
        try:
            self.root = tk.Tk()
        except tk.TclError as e:
            self.skipTest("no display: %s" % e)
        self.addCleanup(self.close)
        if scaling:
            self.root.tk.call("tk", "scaling", scaling)
        app = gui.App(self.root)
        self.root.geometry("+4000+4000")  # out of sight of whoever uses the computer
        self.root.update()
        return app

    def close(self):
        if self.root:
            for job in self.root.tk.splitlist(self.root.tk.call("after", "info")):
                self.root.after_cancel(job)
            self.root.destroy()
            self.root = None

    def choose(self, app, lang):
        app.v_lang.set(i18n.LANGS[lang])
        app.cb_lang.event_generate("<<ComboboxSelected>>")
        self.root.update()
        self.assertEqual(app.lang, lang)

    def wait(self, app):
        end = time.time() + 30
        while app.busy and time.time() < end:
            self.root.update()
            time.sleep(0.01)
        self.assertFalse(app.busy)
        self.root.update()

    def preview(self, app):
        app.v_in.set(self.src)
        app.v_out.set(os.path.join(self.tmp.name, "out"))
        app._preview()
        self.wait(app)
        self.assertTrue(app.plan.items)


class WindowTest(WindowCase):
    def test_first_start_is_english_and_the_choice_is_remembered(self):
        app = self.open()
        self.assertEqual(app.lang, "en")
        self.assertEqual(app.cb_lang.get(), "English")
        self.assertEqual(list(app.cb_lang.cget("values")), ["English", "日本語", "简体中文", "繁體中文"])
        settings.save(write_csv=True)
        for lang in ("ja", "zh-Hans", "zh-Hant", "en"):
            self.choose(app, lang)
            self.assertEqual(self.root.title(), APP_NAME)
            self.close()
            app = self.open()
            self.assertEqual(app.lang, lang)
            self.assertEqual(app.b_prev.cget("text"), i18n.S[lang]["preview"])
        self.assertTrue(settings.load()["write_csv"])  # the other choice is kept

    def test_damaged_choice_is_english(self):
        os.makedirs(os.path.dirname(settings.path()))
        for value in ("xx", 3, None, ["ja"]):
            with open(settings.path(), "w", encoding="utf-8") as f:
                json.dump({"lang": value}, f)
            self.assertEqual(self.open().lang, "en")
            self.close()

    def test_nothing_is_lost_when_the_language_changes(self):
        app = self.open()
        self.preview(app)
        it = next(i for i in app.plan.items if i.dst_rel.endswith(".wav"))
        self.assertIsNone(planner.set_file(app.plan, it, "My own name"))
        app._fill()
        app.v_root.set("Half typed")
        kids = app.tree.get_children()
        app.tree.selection_set(kids[5])
        app.tree.yview_moveto(0.5)
        self.root.update()

        def kept():
            rows = [app.tree.item(i, "values") for i in app.tree.get_children()]
            return (app.v_in.get(), app.v_out.get(), app.v_kind.get(), app.v_root.get(), id(app.plan),
                    app.tree.selection(), app.tree.yview(), [(r[1], r[2], r[3], r[6]) for r in rows])

        before = kept()
        self.assertTrue(any("My own name" in r[2] for r in before[-1]))
        seen = set()
        for lang in ("ja", "zh-Hans", "zh-Hant", "en"):
            self.choose(app, lang)
            now = kept()
            self.assertEqual(now[:6] + now[7:], before[:6] + before[7:])
            self.assertAlmostEqual(now[6][0], before[6][0], places=2)
            for i, row in zip(app.tree.get_children(), report.rows(lang, app.plan)):
                self.assertEqual([str(v) for v in app.tree.item(i, "values")], [str(v) for v in row[:7]])
            self.assertEqual(app.v_msg.get(), report.summary_text(lang, app.plan))
            seen.add(app.v_msg.get())
        self.assertEqual(len(seen), 4)

    def test_messages_follow_the_language(self):
        app = self.open()
        self.preview(app)
        app.v_csv.set(True)
        with mock.patch.object(gui.messagebox, "showinfo") as info:
            app._export()
            self.wait(app)
        self.assertEqual(info.call_args[0][0], APP_NAME)
        csv_file = next(n for n in os.listdir(app.v_out.get()) if n.endswith(".csv"))
        for lang in ("zh-Hant", "ja", "zh-Hans", "en"):
            self.choose(app, lang)
            lines = app.v_msg.get().split("\n")
            self.assertEqual(len(lines), 2)
            self.assertIn(csv_file, lines[0])
            self.assertEqual(lines[1], report.not_written_text(lang, app.plan, csv_file))
        app._say(lambda L: i18n.tr(L, "exporting", i=1, n=2))  # also while it is working
        self.choose(app, "ja")
        self.assertEqual(app.v_msg.get(), "書き出し中 1 / 2")


class LayoutTest(WindowCase):
    """Nothing cut or overlapping. One test per language and size of the letters (run them side by side with -k)."""

    def check_layout(self, scaling, lang):
        app = self.open(scaling)
        self.preview(app)
        item = next(i for i in app.plan.items if i.src_rel.startswith("L1/L2/L3"))
        found = [("Samples", "Pack %d" % i) for i in range(10)]
        self.choose(app, lang)
        app._say(lambda L: "\n".join(app._done_lines(L, 9, os.path.join(self.tmp.name, "out", "x" * 60 + ".csv"))))
        smallest = "%dx%d" % self.root.minsize()
        for size in (self.root.geometry().split("+")[0], "%dx%d" % (1100 * app.px, 600 * app.px), smallest):
            self.root.geometry(size)
            self.root.update()
            with self.subTest(lang=lang, size=size):
                self.assertEqual(layout_problems(self.root), [])
                if size != smallest:
                    self.assertEqual(table_problems(app), [])
        dlg = gui.EditDialog(app, item, planner.segments(app.plan, item))
        for text in ("", "a:b?c*", ".x", "CON", "x" * 200, "ok"):
            for v in dlg.vars:
                v.set(text)
            self.root.update()
            with self.subTest(lang=lang, dialog="edit", text=text[:8]):
                self.assertEqual(layout_problems(dlg.win), [])
        dlg.win.destroy()

        problems = []

        def look():
            win = next(w for w in self.root.winfo_children() if isinstance(w, tk.Toplevel))
            win.update()
            problems.extend(layout_problems(win))
            win.destroy()
        self.root.after(100, look)
        gui.ConflictDialog(app, found)
        with self.subTest(lang=lang, dialog="conflict"):
            self.assertEqual(problems, [])


def _layout_test(percent, lang):
    return lambda self: self.check_layout(percent / 100 * 96 / 72, lang)


for _percent in (100, 150):
    for _lang in i18n.LANGS:
        setattr(LayoutTest, "test_%d_%s" % (_percent, _lang.replace("-", "_")), _layout_test(_percent, _lang))


if __name__ == "__main__":
    unittest.main()
