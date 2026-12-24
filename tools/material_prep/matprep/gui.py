"""tkinter window: choose folders, Preview, Export."""
import os
import queue
import subprocess
import sys
import threading
import tkinter as tk
from tkinter import filedialog, font, messagebox, ttk

from . import APP_NAME, outdir, planner, report, rules, settings
from .i18n import LANG_LABEL, LANGS, known_lang, tr

# Han characters are drawn differently per language, so each language asks for its own font (if installed).
# English keeps the font of this Windows: on a Japanese one it also draws Japanese file names well.
FONTS = {"en": None, "ja": "Yu Gothic UI", "zh-Hans": "Microsoft YaHei UI", "zh-Hant": "Microsoft JhengHei UI"}
TEXT_COLUMNS = (0, 1, 4, 5)  # columns with words of the chosen language (and the kind): kept wide enough to read
NAME_COLUMNS, NAME_WIDTH = (2, 3), 210  # the names, old and new: never squeezed below this by the others
MAX_COLUMN = 640  # an error message from Windows can hold a whole path


class App:
    def __init__(self, root):
        self.root = root
        self.lang = known_lang(settings.load().get("lang"))
        self.own_font = font.nametofont("TkDefaultFont", root).actual("family")
        self._msg = None  # makes the message line in a given language
        self.plan = None
        self.q = queue.Queue()
        self.busy = False
        self.v_in = tk.StringVar()
        self.v_out = tk.StringVar()
        self.v_kind = tk.StringVar(value="Samples")
        self.v_lang = tk.StringVar(value=LANGS[self.lang])
        self.v_msg = tk.StringVar()
        self.v_root = tk.StringVar()
        self.v_csv = tk.BooleanVar(value=bool(settings.load().get("write_csv", False)))
        self.v_root_info = tk.StringVar()
        self.px = max(1.0, float(root.tk.call("tk", "scaling")) * 72 / 96)  # 1.5 when letters are drawn at 150 %
        self._build()
        self._labels()
        width = min(1320 * self.px, max(1100 * self.px, root.winfo_screenwidth() - 60))
        root.geometry("%dx%d" % (width, 600 * self.px))
        root.minsize(int(760 * self.px), int(480 * self.px))
        root.after(100, self._poll)

    def _build(self):
        r = self.root
        lang_row = ttk.Frame(r, padding=(8, 8, 8, 0))
        lang_row.pack(fill="x")
        self.cb_lang = ttk.Combobox(lang_row, textvariable=self.v_lang, values=list(LANGS.values()), state="readonly",
                                    width=12)
        self.cb_lang.pack(side="right")
        self.cb_lang.bind("<<ComboboxSelected>>", self._on_lang)
        ttk.Label(lang_row, text=LANG_LABEL).pack(side="right", padx=6)
        top = ttk.Frame(r, padding=8)
        top.pack(fill="x")
        top.columnconfigure(1, weight=1)
        self.l_in = ttk.Label(top)
        self.l_in.grid(row=0, column=0, sticky="w")
        ttk.Entry(top, textvariable=self.v_in).grid(row=0, column=1, sticky="ew", padx=6, pady=2)
        self.b_in = ttk.Button(top, command=self._pick_in)
        self.b_in.grid(row=0, column=2)
        self.l_out = ttk.Label(top)
        self.l_out.grid(row=1, column=0, sticky="w")
        ttk.Entry(top, textvariable=self.v_out).grid(row=1, column=1, sticky="ew", padx=6, pady=2)
        self.b_out = ttk.Button(top, command=self._pick_out)
        self.b_out.grid(row=1, column=2)
        opt = ttk.Frame(top)
        opt.grid(row=2, column=0, columnspan=3, sticky="w", pady=4)
        self.l_kind = ttk.Label(opt)
        self.l_kind.pack(side="left")
        ttk.Combobox(opt, textvariable=self.v_kind, values=["Samples", "Tapes", "Tables"], state="readonly",
                     width=10).pack(side="left", padx=6)
        self.c_csv = ttk.Checkbutton(opt, variable=self.v_csv, command=lambda: settings.save(write_csv=self.v_csv.get()))
        self.c_csv.pack(side="left", padx=(24, 0))
        btns = ttk.Frame(r, padding=(8, 0))
        btns.pack(fill="x")
        self.b_prev = ttk.Button(btns, command=self._preview)
        self.b_prev.pack(side="left")
        self.b_exp = ttk.Button(btns, command=self._export)
        self.b_exp.pack(side="left", padx=6)
        self.b_open = ttk.Button(btns, command=self._open_out)
        self.b_open.pack(side="left")
        self.bar = ttk.Progressbar(r, mode="determinate")
        self.bar.pack(fill="x", padx=8, pady=4)
        self.l_msg = ttk.Label(r, textvariable=self.v_msg, padding=(8, 0), justify="left")
        self.l_msg.pack(fill="x")
        self.l_where = ttk.Label(r, padding=(8, 2), foreground="#124", justify="left")
        self.l_where.pack(fill="x")
        # The top-folder name box: shown only when the chosen folder's name cannot be used as it is.
        self.root_frame = ttk.LabelFrame(r, padding=6)
        self.l_root_info = ttk.Label(self.root_frame, justify="left")
        self.l_root_info.pack(fill="x")
        row = ttk.Frame(self.root_frame)
        row.pack(fill="x", pady=(4, 0))
        self.e_root = ttk.Entry(row, textvariable=self.v_root, width=40)
        self.e_root.pack(side="left")
        self.b_root = ttk.Button(row, command=self._apply_root)
        self.b_root.pack(side="left", padx=6)
        self.l_root_left = ttk.Label(row)
        self.l_root_left.pack(side="left", padx=6)
        self.v_root.trace_add("write", lambda *_: self._root_feedback())
        self.l_edit = ttk.Label(r, padding=(8, 0), foreground="#555", justify="left")
        self.l_edit.pack(fill="x")
        for lab, margin in ((self.l_msg, 20), (self.l_where, 20), (self.l_edit, 20), (self.l_root_info, 8)):
            lab.bind("<Configure>", lambda e, m=margin: e.widget.config(wraplength=max(200, e.width - m)))
        frame = ttk.Frame(r, padding=8)
        frame.pack(fill="both", expand=True)
        self.tree_frame = frame
        self.tree = ttk.Treeview(frame, columns=list(range(7)), show="headings")
        sb = ttk.Scrollbar(frame, orient="vertical", command=self.tree.yview)
        sbx = ttk.Scrollbar(frame, orient="horizontal", command=self.tree.xview)
        self.tree.configure(yscrollcommand=sb.set, xscrollcommand=sbx.set)
        frame.columnconfigure(0, weight=1)
        frame.rowconfigure(0, weight=1)
        self.tree.grid(row=0, column=0, sticky="nsew")
        sb.grid(row=0, column=1, sticky="ns")
        sbx.grid(row=1, column=0, sticky="ew")
        for i, w in enumerate((90, 70, 260, 260, 170, 220, 70)):
            self.tree.column(i, width=int(w * self.px), anchor="w")
        self.tree.bind("<Double-1>", self._on_edit)
        self.tree.tag_configure("skipped", foreground="#a33")
        self.tree.tag_configure("error", foreground="#a33")
        self.tree.tag_configure("changed", foreground="#136")
        self.tree.tag_configure("converted", foreground="#516")

    def _fonts(self):
        family = FONTS[self.lang] or self.own_font
        if family in font.families(self.root):
            for name in ("TkDefaultFont", "TkTextFont", "TkHeadingFont"):
                font.nametofont(name, self.root).configure(family=family)
        # The table does not follow the font by itself: without this the rows cut the letters.
        line = font.nametofont("TkDefaultFont", self.root).metrics("linespace")
        ttk.Style(self.root).configure("Treeview", rowheight=line + max(4, line // 4))

    def _say(self, make):
        """Shows a message; `make(lang)` is kept so that the message can follow a change of language."""
        self._msg = make
        self.v_msg.set(make(self.lang))

    def _say_summary(self):
        self._say(lambda L: report.summary_text(L, self.plan) if self.plan.items else tr(L, "nothing"))

    def _labels(self):
        L = self.lang
        self._fonts()
        self.root.title(APP_NAME)
        self.l_in.config(text=tr(L, "input"))
        self.l_out.config(text=tr(L, "output"))
        self.l_kind.config(text=tr(L, "kind"))
        self.l_where.config(text=tr(L, "where_to"))
        self.l_edit.config(text=tr(L, "edit_hint"))
        self.c_csv.config(text=tr(L, "csv_check"))
        self.root_frame.config(text=tr(L, "root_title"))
        self.b_root.config(text=tr(L, "root_apply"))
        if self.plan:
            self._show_root()
        for b in (self.b_in, self.b_out):
            b.config(text=tr(L, "browse"))
        self.b_prev.config(text=tr(L, "preview"))
        self.b_exp.config(text=tr(L, "export"))
        self.b_open.config(text=tr(L, "open_out"))
        heads = report.header(L)
        for i in range(7):
            self.tree.heading(i, text=heads[i])
        self._retext()
        self._fit_columns()
        if self._msg:
            self._say(self._msg)

    def _on_lang(self, _e=None):
        self.lang = next(k for k, v in LANGS.items() if v == self.v_lang.get())
        settings.save(lang=self.lang)
        self.cb_lang.selection_clear()
        self._labels()

    def _pick_in(self):
        d = filedialog.askdirectory()
        if d:
            self.v_in.set(os.path.normpath(d))
            if not self.v_out.get():
                self.v_out.set(os.path.normpath(d) + "_prepared")

    def _pick_out(self):
        d = filedialog.askdirectory()
        if d:
            self.v_out.set(os.path.normpath(d))

    def _fill(self):
        self.tree.delete(*self.tree.get_children())
        if not self.plan:
            return
        for n, (it, row) in enumerate(zip(self.plan.items, report.rows(self.lang, self.plan))):
            # status, kind, source, destination, changes, reason, bytes
            self.tree.insert("", "end", iid=str(n), values=row[:7], tags=(it.status,))
        self._fit_columns()

    def _retext(self):
        """The rows in the current language, in place (the selection and the scroll position stay)."""
        if self.plan:
            for iid, row in zip(self.tree.get_children(), report.rows(self.lang, self.plan)):
                self.tree.item(iid, values=row[:7])

    def _fit_columns(self):
        """Widens columns whose words would be cut; wider ones stay as they are."""
        cell = font.nametofont("TkDefaultFont", self.root)
        head = font.nametofont("TkHeadingFont", self.root)
        rows = [self.tree.item(i, "values") for i in self.tree.get_children()]
        for c in range(7):
            need = head.measure(self.tree.heading(c, "text")) + 24
            if c in TEXT_COLUMNS:
                need = max([need] + [cell.measure(t) + 24 for t in {str(r[c]) for r in rows}])
            if c in NAME_COLUMNS:
                need = max(need, int(NAME_WIDTH * self.px))
            need = min(need, int(MAX_COLUMN * self.px))
            self.tree.column(c, minwidth=need, width=max(need, self.tree.column(c, "width")))

    # ---- top folder name ----
    def _show_root(self):
        L, plan = self.lang, self.plan
        if plan and plan.root_changed and plan.items:
            self.l_root_info.config(text=tr(L, "root_info", orig=plan.root_name, max=plan.root_cap))
            if not self.root_frame.winfo_ismapped():
                self.root_frame.pack(fill="x", padx=8, pady=2, before=self.l_edit)
            self._root_feedback()
        else:
            self.root_frame.pack_forget()

    def _root_feedback(self):
        plan = self.plan
        if not plan:
            return
        name = self.v_root.get()
        n = len(name.encode("utf-8", "replace"))
        txt = tr(self.lang, "root_left", left=plan.root_cap - n, max=plan.root_cap)
        bad = rules.name_problem(name, plan.root_cap)
        if bad:
            txt += "   " + report.problem_text(self.lang, bad)
        self.l_root_left.config(text=txt, foreground="#a33" if bad else "#124")

    def _apply_root(self):
        """True when the name in the box is in the plan (or nothing needs it)."""
        plan = self.plan
        if not plan or not plan.root_changed:
            return True
        name = self.v_root.get()
        if name == (plan.root_over or plan.root_auto):
            return True
        bad = planner.set_root(plan, name)
        if bad:
            messagebox.showwarning(APP_NAME, tr(self.lang, "root_bad", why=report.problem_text(self.lang, bad)))
            return False
        self._fill()
        self._say_summary()
        return True

    # ---- renaming one row ----
    def _on_edit(self, event):
        iid = self.tree.identify_row(event.y)
        if not iid or self.busy or not self.plan:
            return
        it = self.plan.items[int(iid)]
        segs = planner.segments(self.plan, it)
        if segs:
            EditDialog(self, it, segs)

    def _set_busy(self, b):
        self.busy = b
        st = "disabled" if b else "normal"
        for w in (self.b_prev, self.b_exp):
            w.config(state=st)

    def _preview(self):
        L = self.lang
        src = self.v_in.get().strip()
        if not os.path.isdir(src):
            messagebox.showwarning(APP_NAME, tr(L, "need_input"))
            return
        self._set_busy(True)
        self._say(lambda L: tr(L, "scanning"))
        self.bar.config(mode="indeterminate")
        self.bar.start(15)
        kind = self.v_kind.get()

        def work():
            try:
                self.q.put(("plan", planner.build_plan(src, kind)))
            except Exception as e:  # shown to the user, not swallowed
                self.q.put(("fail", str(e)))

        threading.Thread(target=work, daemon=True).start()

    def _export(self):
        L = self.lang
        if not self.plan:
            messagebox.showwarning(APP_NAME, tr(L, "no_preview"))
            return
        out = self.v_out.get().strip()
        if not out:
            messagebox.showwarning(APP_NAME, tr(L, "need_output"))
            return
        if not self._apply_root():
            return
        bad = planner.check_output(self.v_in.get().strip(), out)
        if bad:
            messagebox.showwarning(APP_NAME, tr(L, bad))
            return
        mode = "merge"
        found = outdir.conflicts(self.plan, out) if os.path.isdir(out) else []
        if found:
            mode = ConflictDialog(self, found).result
            if mode == "cancel":
                return
        self._set_busy(True)
        self.bar.config(mode="determinate", maximum=100, value=0)
        plan = self.plan
        want_csv = self.v_csv.get()
        pack = planner.pack_label(plan, self.v_in.get().strip())

        def work():
            try:
                os.makedirs(out, exist_ok=True)
                outdir.apply(plan, out, mode)
                n = planner.export(plan, out, lambda i, n: self.q.put(("prog", (i, n))))
                path = report.save_csv(out, L, plan, pack) if want_csv else None
                self.q.put(("done", (n, path)))
            except Exception as e:
                self.q.put(("fail", str(e)))

        threading.Thread(target=work, daemon=True).start()

    def _open_out(self):
        out = self.v_out.get().strip()
        if os.path.isdir(out):
            if sys.platform == "win32":
                os.startfile(out)  # noqa: S606 (a folder the user chose)
            else:
                subprocess.Popen(["xdg-open", out])

    def _done_lines(self, L, n, csv_path):
        """What the export did: one sentence, then the notes (if any)."""
        msg = tr(L, "done_csv", n=n, csv=csv_path) if csv_path else tr(L, "done", n=n)
        return [msg] + [x for x in (report.already_there_text(L, self.plan),
                                    report.not_written_text(L, self.plan, csv_path)) if x]

    def _poll(self):
        try:
            while True:
                kind, val = self.q.get_nowait()
                L = self.lang
                if kind == "plan":
                    self.bar.stop()
                    self.bar.config(mode="determinate", value=0)
                    self.plan = val
                    self.v_root.set(val.root_auto if val.root_changed else "")
                    self._show_root()
                    self._fill()
                    self._say_summary()
                    self._set_busy(False)
                elif kind == "prog":
                    i, n = val
                    self.bar.config(value=100.0 * i / max(1, n))
                    self._say(lambda L, i=i, n=n: tr(L, "exporting", i=i, n=n))
                elif kind == "done":
                    self.bar.config(value=100)
                    self._fill()
                    self._say(lambda L, v=val: "\n".join(self._done_lines(L, *v)))
                    lines = self._done_lines(L, *val)
                    if len(lines) > 1:
                        messagebox.showinfo(APP_NAME, "\n\n".join(lines))
                    self._set_busy(False)
                elif kind == "fail":
                    self.bar.stop()
                    self._set_busy(False)
                    self._say(lambda L, v=val: tr(L, "r_error", msg=v))
                    messagebox.showerror(APP_NAME, tr(L, "r_error", msg=val))
        except queue.Empty:
            pass
        self.root.after(100, self._poll)


class ConflictDialog:
    """The output already has a pack of this name: rename, merge, or cancel (asked once)."""

    def __init__(self, app, found):
        L = app.lang
        self.result = "cancel"
        self.win = tk.Toplevel(app.root)
        self.win.title(tr(L, "conf_title"))
        self.win.transient(app.root)
        self.win.grab_set()
        f = ttk.Frame(self.win, padding=12)
        f.pack(fill="both", expand=True)
        ttk.Label(f, text=tr(L, "conf_text"), wraplength=560, justify="left").pack(anchor="w")
        names = ["%s/%s" % c for c in found[:8]]
        if len(found) > 8:
            names.append(tr(L, "conf_more", k=len(found) - 8))
        ttk.Label(f, text="\n".join(names), padding=(16, 6)).pack(anchor="w")
        self.v = tk.StringVar(value="merge")
        for val, key in (("rename", "conf_rename"), ("merge", "conf_merge"), ("cancel", "conf_cancel")):
            ttk.Radiobutton(f, text=tr(L, key), value=val, variable=self.v).pack(anchor="w", pady=2)
        ttk.Button(f, text=tr(L, "ok"), command=self._ok).pack(anchor="e", pady=(10, 0))
        self.win.protocol("WM_DELETE_WINDOW", self.win.destroy)
        self.win.bind("<Return>", lambda _e: self._ok())
        app.root.wait_window(self.win)

    def _ok(self):
        self.result = self.v.get()
        self.win.destroy()


class EditDialog:
    """Rename the folders and the file of one preview row, checking each name while typing."""

    def __init__(self, app, item, segs):
        self.app, self.item, self.segs = app, item, segs
        L = app.lang
        self.win = tk.Toplevel(app.root)
        self.win.title(tr(L, "edit_title"))
        self.win.transient(app.root)
        self.win.grab_set()
        f = ttk.Frame(self.win, padding=10)
        f.pack(fill="both", expand=True)
        f.columnconfigure(1, weight=1)
        ttk.Label(f, text=item.src_rel, foreground="#555", wraplength=720, justify="left").grid(row=0, column=0, columnspan=3, sticky="w", pady=(0, 6))
        note_width = 46 * font.nametofont("TkDefaultFont", app.root).measure("0")
        self.vars, self.notes = [], []
        for i, (kind, _key, text, mx) in enumerate(segs, 1):
            ttk.Label(f, text=tr(L, "seg_" + kind)).grid(row=i, column=0, sticky="w", padx=(0, 8), pady=2)
            v = tk.StringVar(value=text)
            ttk.Entry(f, textvariable=v, width=48).grid(row=i, column=1, sticky="ew", pady=2)
            note = ttk.Label(f, width=46, anchor="w", justify="left", wraplength=note_width)
            note.grid(row=i, column=2, sticky="w", padx=8)
            v.trace_add("write", lambda *_a, i=i - 1: self._feedback(i))
            self.vars.append(v)
            self.notes.append(note)
            self._feedback(i - 1)
        b = ttk.Frame(f)
        b.grid(row=len(segs) + 1, column=0, columnspan=3, sticky="e", pady=(8, 0))
        ttk.Button(b, text=tr(L, "ok"), command=self._ok).pack(side="left", padx=4)
        ttk.Button(b, text=tr(L, "cancel"), command=self.win.destroy).pack(side="left")
        self.win.bind("<Return>", lambda _e: self._ok())
        self.win.bind("<Escape>", lambda _e: self.win.destroy())

    def _feedback(self, i):
        L = self.app.lang
        mx = self.segs[i][3]
        name = self.vars[i].get()
        bad = rules.name_problem(name, mx)
        n = len(name.encode("utf-8", "replace"))
        txt = tr(L, "root_left", left=mx - n, max=mx)
        if bad:
            txt = report.problem_text(L, bad)
        self.notes[i].config(text=txt, foreground="#a33" if bad else "#124")

    def _ok(self):
        app, L = self.app, self.app.lang
        plan = app.plan
        for (kind, key, text, _mx), v in zip(self.segs, self.vars):
            name = v.get()
            if name == text:
                continue
            if kind == "root":
                bad = planner.set_root(plan, name)
                app.v_root.set(plan.root_over or plan.root_auto)
            elif kind == "folder":
                bad = planner.set_folder(plan, key, name)
            else:
                bad = planner.set_file(plan, self.item, name)
            if bad:
                messagebox.showwarning(APP_NAME, report.problem_text(L, bad), parent=self.win)
                return
        app._fill()
        app._say_summary()
        self.win.destroy()


def icon_file():
    """The icon: packed into the .exe, in the repository's store folder when run with Python."""
    packed = getattr(sys, "_MEIPASS", None)
    here = os.path.dirname(os.path.abspath(__file__))
    return os.path.join(packed or os.path.join(here, "..", "..", "..", "store", "icon"), "origenesis.ico")


def run():
    root = tk.Tk()
    try:
        root.iconbitmap(default=os.path.normpath(icon_file()))  # default: also for the dialogs
    except tk.TclError:
        pass  # only the picture is missing: the window opens with Tk's own icon
    App(root)
    root.mainloop()
