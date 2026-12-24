"""Run: python -m unittest discover -s tests   (from tools/material_prep)"""
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
sys.path.insert(0, HERE)

import make_testset  # noqa: E402
from matprep import audio, planner, report, rules  # noqa: E402


class RulesTest(unittest.TestCase):
    def test_sanitize(self):
        for bad in ('a:b', 'a*b', 'a?b', 'a"b', 'a<b>', 'a|b', 'a\\b', 'a/b', 'a\x01b', 'a\ud800b'):
            new, ch = rules.sanitize_text(bad)
            self.assertTrue(ch, bad)
            self.assertTrue(rules.valid_segment(new), repr(new))
        self.assertEqual(rules.sanitize_text("name. ")[0], "name")
        self.assertEqual(rules.sanitize_text(".hidden")[0], "hidden")
        self.assertEqual(rules.sanitize_text("CON")[0], "_CON")
        self.assertEqual(rules.sanitize_text("com1.v2")[0], "_com1.v2")
        self.assertEqual(rules.sanitize_text("...")[0], "_")
        self.assertEqual(rules.sanitize_text("キック")[0], "キック")

    def test_nfd_becomes_nfc(self):
        self.assertEqual(rules.sanitize_text("ガ")[0], "ガ")
        self.assertFalse(rules.sanitize_text("ガ")[1])

    def test_truncate_never_cuts_a_character(self):
        s = "あいうえお"
        for n in range(0, 17):
            t = rules.truncate_bytes(s, n)
            self.assertLessEqual(rules.ub(t), n)
            t.encode("utf-8")
        self.assertEqual(rules.truncate_bytes(s, 7), "あい")

    def test_tape_tail(self):
        self.assertEqual(rules.split_tape_tail("flute_C4"), ("flute", "_C4"))
        self.assertEqual(rules.split_tape_tail("MK2Flute-C#4"), ("MK2Flute", "-C#4"))
        self.assertEqual(rules.split_tape_tail("x_Bb-1"), ("x", "_Bb-1"))
        self.assertEqual(rules.split_tape_tail("flute_043"), ("flute", "_043"))
        self.assertEqual(rules.split_tape_tail("REC_001")[1], "_001")  # engine rejects 1; harmless to keep
        self.assertEqual(rules.split_tape_tail("plain"), ("plain", ""))

    def test_fit_name(self):
        n, s = rules.fit_name("あ" * 50, "_C4", "", ".wav", 40)
        self.assertTrue(s)
        self.assertLessEqual(rules.ub(n), 40)
        self.assertTrue(n.endswith("_C4.wav"))
        self.assertEqual(rules.fit_name("a", "", "", ".wav", 5), ("a.wav", False))
        self.assertEqual(rules.fit_name("abc", "", "", ".wav", 4)[0], None)

    def test_shorten_middle_keeps_ends_and_numbers(self):
        r = rules.shorten_middle("Super Long Drum Collection Vol 12", 20)
        self.assertEqual(r, "Super Long Dr~Vol 12")
        self.assertLessEqual(rules.ub(r), 20)
        r = rules.shorten_middle("Kit 03 Super Long Description Of Things Vol 12", 24)
        self.assertTrue(r.startswith("Kit 03") and r.endswith("Vol 12"), r)
        # a number in the cut-out part is put back
        r = rules.shorten_middle("Alpha Beta Gamma 07 Delta Epsilon Zeta Eta Theta Iota", 30)
        self.assertIn("07", r)
        self.assertLessEqual(rules.ub(r), 30)
        # never cuts a number in two, never cuts a character
        for n in range(8, 40):
            for s in ("Series Name Volume 123", "シリーズ名とても長い第123巻"):
                r = rules.shorten_middle(s, n)
                self.assertLessEqual(rules.ub(r), n)
                r.encode("utf-8")
        self.assertEqual(rules.shorten_middle("short", 20), "short")

    def test_name_problem(self):
        self.assertIsNone(rules.name_problem("Kick 01", 20))
        self.assertEqual(rules.name_problem("", 20)[0], "empty")
        self.assertEqual(rules.name_problem("a:b", 20)[0], "chars")
        self.assertEqual(rules.name_problem("ab.", 20)[0], "edge")
        self.assertEqual(rules.name_problem("CON", 20)[0], "reserved")
        self.assertEqual(rules.name_problem("あ" * 8, 20), ("too_long", {"n": 24, "max": 20}))


class AudioTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.d = self.tmp.name

    def tearDown(self):
        self.tmp.cleanup()

    def p(self, n):
        return os.path.join(self.d, n)

    def test_wav_ok(self):
        make_testset.wav16(self.p("a.wav"), 44100, 2)
        i = audio.read_info(self.p("a.wav"))
        self.assertEqual((i.sample_rate, i.channels, i.bits, i.frames), (44100, 2, 16, 2000))

    def test_wav_rejects(self):
        make_testset.wav_raw(self.p("adpcm.wav"), 2, 4)
        with self.assertRaises(audio.AudioError) as c:
            audio.read_info(self.p("adpcm.wav"))
        self.assertEqual(c.exception.code, "wav_tag")
        make_testset.wav_raw(self.p("hi.wav"), 1, 16, 384000)
        with self.assertRaises(audio.AudioError) as c:
            audio.read_info(self.p("hi.wav"))
        self.assertEqual(c.exception.code, "rate")
        make_testset.wav_raw(self.p("f64.wav"), 3, 64)
        with self.assertRaises(audio.AudioError) as c:
            audio.read_info(self.p("f64.wav"))
        self.assertEqual(c.exception.code, "bits")

    def test_aiff_convert(self):
        make_testset.aiff(self.p("a.aif"), 16, 48000, 2, 300)
        i = audio.read_info(self.p("a.aif"))
        self.assertEqual((i.sample_rate, i.channels, i.bits, i.frames), (48000, 2, 16, 300))
        audio.aiff_to_wav(self.p("a.aif"), self.p("a.wav"), i)
        j = audio.read_info(self.p("a.wav"))
        self.assertEqual((j.sample_rate, j.channels, j.bits, j.frames), (48000, 2, 16, 300))
        import wave
        with wave.open(self.p("a.wav")) as w:
            raw = w.readframes(2)
        # first sample 0, second (100*1) per make_testset: big-endian 0 and 100 -> little-endian
        self.assertEqual(raw[:4], b"\x00\x00\x64\x00")

    def test_aiff_8bit_and_comp(self):
        make_testset.aiff(self.p("e.aif"), 8)
        i = audio.read_info(self.p("e.aif"))
        audio.aiff_to_wav(self.p("e.aif"), self.p("e.wav"), i)
        self.assertEqual(audio.read_info(self.p("e.wav")).bits, 16)
        make_testset.aiff(self.p("c.aifc"), 16, aifc=b"ima4")
        with self.assertRaises(audio.AudioError) as c:
            audio.read_info(self.p("c.aifc"))
        self.assertEqual(c.exception.code, "aiff_comp")


class PlanTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.src = os.path.join(cls.tmp.name, "Pack")
        make_testset.build(cls.src)
        cls.plan = planner.build_plan(cls.src, "Samples")
        cls.by = {i.src_rel: i for i in cls.plan.items}

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_all_outputs_valid_and_unique(self):
        seen = set()
        for it in self.plan.items:
            if it.status == "skipped":
                continue
            self.assertLessEqual(rules.ub(it.dst_rel), rules.MAX_REL_BYTES, it.dst_rel)
            segs = it.dst_rel.split("/")
            for s in segs:
                self.assertTrue(rules.valid_segment(s), s)
            depth = len(segs) - 2
            self.assertLessEqual(depth, rules.IMAGE_MAX_DEPTH if segs[0] == "Images" else rules.MAX_DEPTH)
            self.assertNotIn(it.dst_rel.casefold(), seen, it.dst_rel)
            seen.add(it.dst_rel.casefold())

    def test_deep_folders_are_merged(self):
        it = self.by["L1/L2/L3/L4/L5/L6/L7/deep.wav"]
        self.assertEqual(it.dst_rel, "Samples/Pack/L1/L2/L3_L4_L5_L6_L7/deep.wav")
        self.assertIn("flattened", it.changes)
        self.assertEqual(self.by["L1/L2/L3/L4/L5/L6/deep2.wav"].dst_rel, "Samples/Pack/L1/L2/L3_L4_L5_L6/deep2.wav")

    def test_case_clash_numbered(self):
        self.assertEqual(self.by["Case/Hit.wav"].dst_rel, "Samples/Pack/Case/Hit.wav")
        got = {self.by["Case/Hit.wav"].dst_rel, self.by["Case/Hit .wav"].dst_rel}
        self.assertEqual(got, {"Samples/Pack/Case/Hit.wav", "Samples/Pack/Case/Hit_2.wav"})

    def test_case_only_clash(self):
        e = []
        for n in ("Hit.wav", "hit.WAV"):
            it = planner.Item("Case/" + n, n)
            e.append((it, "Samples", ["Case"], n))
        planner._assign_names(e)
        self.assertEqual([x[0].dst_rel for x in e], ["Samples/Case/Hit.wav", "Samples/Case/hit_2.wav"])

    def test_japanese_kept(self):
        self.assertEqual(self.by["ドラム/バスドラム/キック.wav"].dst_rel, "Samples/Pack/ドラム/バスドラム/キック.wav")
        self.assertEqual(self.by["ドラム/バスドラム/キック.wav"].status, "ok")

    def test_tape_note_kept(self):
        # Samples keeps no tail; check the tape rule with a Tapes plan.
        plan = planner.build_plan(self.src, "Tapes")
        notes = [i.dst_rel for i in plan.items if i.src_rel.startswith("Flute/")]
        self.assertEqual(len(notes), 3)
        for n, c in zip(sorted(notes), ("C3", "C4", "C5")):
            self.assertTrue(n.endswith("_%s.wav" % c), n)

    def test_formats(self):
        f = lambda n: self.by["Formats/" + n]
        self.assertEqual(f("float32.wav").status, "ok")
        self.assertEqual(f("pcm24_96k_stereo.wav").status, "ok")
        self.assertEqual(f("aiff16.aif").dst_rel, "Samples/Pack/Formats/aiff16.aif")
        self.assertEqual(f("aifc_sowt.aifc").dst_rel, "Samples/Pack/Formats/aifc_sowt.aif")
        for n, reason in (("adpcm.wav", "a_wav_tag"), ("rate_384k.wav", "a_rate"), ("rate_4k.wav", "a_rate"),
                          ("float64.wav", "a_bits"), ("aifc_ima4.aifc", "a_aiff_comp"), ("fake.wav", "a_not_audio"),
                          ("song.mp3", "unsupported_audio"), ("song.flac", "unsupported_audio"),
                          ("song.ogg", "unsupported_audio"), ("readme.txt", "not_material")):
            self.assertEqual(f(n).status, "skipped", n)
            self.assertEqual(f(n).reason, reason, n)

    def test_hidden_ignored(self):
        self.assertNotIn(".hidden/x.wav", self.by)
        self.assertNotIn("Formats/.DS_Store", self.by)

    def test_images_routed(self):
        self.assertEqual(self.by["Pics/photo.png"].dst_rel, "Images/Pack_Pics/photo.png")
        self.assertEqual(self.by["Pics/deep/er/photo2.JPG"].dst_rel, "Images/Pack_Pics_deep_er/photo2.jpg")
        self.assertEqual(self.by["Pics/broken.png"].reason, "bad_image")
        self.assertEqual(self.by["Pics/anim.gif"].reason, "not_material")

    def test_export_and_csv(self):
        out = os.path.join(self.tmp.name, "out")
        self.assertIsNone(planner.check_output(self.src, out))
        self.assertEqual(planner.check_output(self.src, os.path.join(self.src, "x")), "out_inside")
        before = sorted(planner.scan_files(self.src))
        sizes = {p: os.path.getsize(a) for p, a in before}
        n = planner.export(self.plan, out)
        self.assertEqual(n, len([i for i in self.plan.items if i.status != "skipped"]))
        for it in self.plan.items:
            if it.status != "skipped":
                self.assertTrue(os.path.isfile(os.path.join(out, *it.dst_rel.split("/"))), it.dst_rel)
        # the source is untouched
        after = sorted(planner.scan_files(self.src))
        self.assertEqual(before, after)
        self.assertEqual(sizes, {p: os.path.getsize(a) for p, a in after})
        # a folder that already holds files is a usable output
        self.assertIsNone(planner.check_output(self.src, out))
        path = report.save_csv(out, "ja", self.plan, "Pack")
        self.assertEqual(os.path.basename(path), "material_prep_report_Pack.csv")
        with open(path, "rb") as f:
            self.assertTrue(f.read(3) == b"\xef\xbb\xbf")
        self.assertEqual(os.path.basename(report.save_csv(out, "ja", self.plan, "Pack")), "material_prep_report_Pack_2.csv")

    def test_converted_tables(self):
        src = os.path.join(self.tmp.name, "tbl")
        make_testset.aiff(os.path.join(src, "w.aif"), 16)
        plan = planner.build_plan(src, "Tables")
        self.assertEqual(plan.items[0].dst_rel, "Tables/tbl/w.wav")
        self.assertEqual(plan.items[0].status, "converted")
        out = os.path.join(self.tmp.name, "tbl_out")
        planner.export(plan, out)
        self.assertEqual(audio.read_info(os.path.join(out, "Tables", "tbl", "w.wav")).frames, 1000)

    def test_root_folder_is_kept_and_counted(self):
        for it in self.plan.items:
            if it.status != "skipped":
                self.assertTrue(it.dst_rel.split("/")[1].startswith("Pack"), it.dst_rel)
        # the file directly in the chosen folder (no subfolder) is Samples/<root>/x.wav
        src = os.path.join(self.tmp.name, "Maker Pack")
        make_testset.wav16(os.path.join(src, "k.wav"))
        plan = planner.build_plan(src, "Samples")
        self.assertEqual(plan.items[0].dst_rel, "Samples/Maker Pack/k.wav")
        self.assertEqual(plan.items[0].status, "ok")

    def test_long_root_name(self):
        name = "とても長い素材集の名前" * 6
        src = os.path.join(self.tmp.name, name)
        make_testset.wav16(os.path.join(src, "a", "b", "c", "d", "e", "x" * 120 + ".wav"))
        make_testset.wav16(os.path.join(src, "k.wav"))
        plan = planner.build_plan(src, "Tapes")
        for it in plan.items:
            self.assertLessEqual(rules.ub(it.dst_rel), rules.MAX_REL_BYTES, it.dst_rel)
            segs = it.dst_rel.split("/")
            self.assertLessEqual(len(segs) - 2, rules.MAX_DEPTH)
            self.assertTrue(all(rules.valid_segment(x) for x in segs))
            self.assertEqual(segs[0], "Tapes")
        self.assertTrue(plan.items[0].dst_rel.split("/")[1] in
                        {i.dst_rel.split("/")[1] for i in plan.items})  # one root folder for all
        self.assertEqual(len({i.dst_rel.split("/")[1] for i in plan.items}), 1)

    def test_series_numbers_survive(self):
        import re
        shortened = 0
        for folder, num in (("Series/", r"Vol (\d+)/"), ("Files/", r"Vol (\d+)"), ("Files/", r"第(\d+)巻"), ("Choir/", r"Vol (\d+)_C")):
            seen = {}
            for it in self.plan.items:
                if not it.src_rel.startswith(folder) or it.status == "skipped":
                    continue
                m = re.search(num, it.src_rel)
                if not m:
                    continue
                key = (it.src_rel.rsplit("/", 1)[-1][-14:] if folder != "Series/" else it.src_rel.rsplit("/", 1)[-1], m.group(1))
                n2 = re.search(num, it.dst_rel + ("/" if folder == "Series/" else ""))
                self.assertIsNotNone(n2, it.dst_rel)  # the series number is still there
                self.assertEqual(n2.group(1), m.group(1), it.dst_rel)
                self.assertNotIn("numbered", it.changes, it.dst_rel)  # no clash had to be numbered
                self.assertNotIn("collided", it.changes, it.dst_rel)
                shortened += "shortened" in it.changes
        self.assertGreater(shortened, 20)  # the test really shortened series names
        # twelve series folders stay twelve folders
        folders = {i.dst_rel.rsplit("/", 1)[0] for i in self.plan.items if i.src_rel.startswith("Series/")}
        self.assertEqual(len(folders), 12)

    def test_series_tapes_keep_note(self):
        plan = planner.build_plan(self.src, "Tapes")
        notes = [i.dst_rel for i in plan.items if i.src_rel.startswith("Choir/")]
        self.assertEqual(len(notes), 24)
        self.assertEqual(len(set(notes)), 24)
        for d in notes:
            self.assertRegex(d, r"_C[34]\.wav$")
            self.assertRegex(d, r"Vol \d+_C[34]\.wav$")

    def test_set_root(self):
        name = "とても長い素材集の名前" * 4
        src = os.path.join(self.tmp.name, name)
        make_testset.wav16(os.path.join(src, "a", "k.wav"))
        plan = planner.build_plan(src, "Samples")
        self.assertTrue(plan.root_changed)
        self.assertLessEqual(rules.ub(plan.root_auto), plan.root_cap)
        self.assertEqual(plan.items[0].dst_rel, "Samples/%s/a/k.wav" % plan.root_auto)
        for bad, code in (("a:b", "chars"), ("", "empty"), ("あ" * (plan.root_cap // 3 + 2), "too_long")):
            self.assertEqual(planner.set_root(plan, bad)[0], code)
            self.assertEqual(plan.items[0].dst_rel, "Samples/%s/a/k.wav" % plan.root_auto)  # unchanged
        self.assertIsNone(planner.set_root(plan, "素材集 Vol 3"))
        self.assertEqual(plan.items[0].dst_rel, "Samples/素材集 Vol 3/a/k.wav")
        self.assertEqual(plan.items[0].status, "changed")

    def test_edit_folder_and_file(self):
        src = os.path.join(self.tmp.name, "ed")
        for n in ("a", "b"):
            make_testset.wav16(os.path.join(src, "Kits", n, "one.wav"))
            make_testset.wav16(os.path.join(src, "Kits", n, "two.wav"))
        plan = planner.build_plan(src, "Samples")
        by = {i.src_rel: i for i in plan.items}
        it = by["Kits/a/one.wav"]
        segs = planner.segments(plan, it)
        self.assertEqual([x[0] for x in segs], ["root", "folder", "folder", "file"])
        self.assertIsNone(planner.set_folder(plan, segs[2][1], "Alpha"))
        self.assertEqual(it.dst_rel, "Samples/ed/Kits/Alpha/one.wav")
        self.assertEqual(by["Kits/a/two.wav"].dst_rel, "Samples/ed/Kits/Alpha/two.wav")
        self.assertEqual(by["Kits/b/one.wav"].dst_rel, "Samples/ed/Kits/b/one.wav")
        # clash with a folder that keeps its name, bad characters, too long
        self.assertEqual(planner.set_folder(plan, planner.segments(plan, by["Kits/b/one.wav"])[2][1], "alpha")[0], "clash")
        self.assertEqual(planner.set_folder(plan, segs[2][1], "x/y")[0], "chars")
        self.assertEqual(planner.set_folder(plan, segs[2][1], "x" * 90)[0], "too_long")
        self.assertEqual(it.dst_rel, "Samples/ed/Kits/Alpha/one.wav")  # refused edits change nothing
        # files
        self.assertIsNone(planner.set_file(plan, it, "Kick"))
        self.assertEqual(it.dst_rel, "Samples/ed/Kits/Alpha/Kick.wav")
        self.assertEqual(planner.set_file(plan, by["Kits/a/two.wav"], "KICK")[0], "clash")
        self.assertEqual(planner.set_file(plan, by["Kits/a/two.wav"], "a|b")[0], "chars")
        self.assertEqual(planner.set_file(plan, by["Kits/a/two.wav"], "z" * 120)[0], "path")
        self.assertEqual(by["Kits/a/two.wav"].dst_rel, "Samples/ed/Kits/Alpha/two.wav")
        for i in plan.items:
            self.assertLessEqual(rules.ub(i.dst_rel), rules.MAX_REL_BYTES)

    def test_unwritten_count(self):
        n = planner.unwritten(self.plan)
        self.assertEqual(n, len([i for i in self.plan.items if i.status in ("skipped", "error")]))
        self.assertGreater(n, 0)
        self.assertIn("a.csv", report.not_written_text("en", self.plan, "x/a.csv"))
        self.assertIn("%d" % n, report.not_written_text("ja", self.plan, "x/a.csv"))
        # without a CSV the message points at the table and does not mention a CSV
        for lang in ("en", "ja"):
            t = report.not_written_text(lang, self.plan)
            self.assertNotIn("csv", t.lower())
            self.assertIn("%d" % n, t)

    def test_structured_input(self):
        src = os.path.join(self.tmp.name, "st")
        make_testset.wav16(os.path.join(src, "Samples", "a", "k.wav"))
        make_testset.blob(os.path.join(src, "Samples", "p.png"), b"\x89PNG....")
        make_testset.wav16(os.path.join(src, "stray.wav"))
        plan = planner.build_plan(src, "Tapes")
        by = {i.src_rel: i for i in plan.items}
        self.assertEqual(by["Samples/a/k.wav"].dst_rel, "Samples/a/k.wav")
        self.assertEqual(by["Samples/a/k.wav"].status, "ok")
        self.assertEqual(by["Samples/p.png"].dst_rel, "Images/p.png")
        self.assertEqual(by["stray.wav"].reason, "outside")


def _tree(root):
    """{relative path: bytes} of every real file below `root`."""
    out = {}
    root = planner.lp(root)
    for d, _, files in os.walk(root):
        for f in files:
            p = os.path.join(d, f)
            with open(p, "rb") as fh:
                out[os.path.relpath(p, root).replace(os.sep, "/")] = fh.read()
    return out


def _wavs(root, names, n=300):
    for nm in names:
        make_testset.wav16(planner.lp(os.path.join(root, *nm.split("/"))), n=n)


class OutputTest(unittest.TestCase):
    """Writing into an output folder that already has files: nothing is ever replaced."""

    def setUp(self):
        from matprep import outdir
        self.outdir = outdir
        self.tmp = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        self.out = os.path.join(self.tmp.name, "A")

    def tearDown(self):
        import shutil
        shutil.rmtree(planner.lp(self.tmp.name), ignore_errors=True)  # paths beyond 260 characters
        self.tmp.cleanup()

    def pack(self, name, files, n=300):
        src = os.path.join(self.tmp.name, "src", name)
        _wavs(src, files, n)
        return src

    def run_export(self, src, mode="merge", kind="Samples"):
        plan = planner.build_plan(src, kind)
        if os.path.isdir(self.out):
            self.outdir.apply(plan, self.out, mode)
        planner.export(plan, self.out)
        return plan

    def test_two_packs_in_a_row(self):
        self.run_export(self.pack("Pack1", ["a.wav", "sub/b.wav"]))
        before = _tree(self.out)
        self.run_export(self.pack("Pack2", ["a.wav", "c.wav"]))
        after = _tree(self.out)
        self.assertEqual(set(after) - set(before), {"Samples/Pack2/a.wav", "Samples/Pack2/c.wav"})
        for k, v in before.items():
            self.assertEqual(after[k], v)

    def test_check_output_allows_filled_folder(self):
        src = self.pack("P", ["a.wav"])
        self.run_export(src)
        self.assertIsNone(planner.check_output(src, self.out))
        self.assertEqual(planner.check_output(src, os.path.join(src, "o")), "out_inside")
        self.assertEqual(planner.check_output(src, os.path.join(src, "a.wav")), "out_inside")
        f = os.path.join(self.tmp.name, "afile")
        open(f, "wb").close()
        self.assertEqual(planner.check_output(src, f), "out_is_file")

    def test_same_pack_name_is_found_case_and_nfd_blind(self):
        self.run_export(self.pack("Drums", ["a.wav"]))
        for name in ("drums", "DRUMS"):
            src = self.pack(name, ["b.wav"])
            plan = planner.build_plan(src, "Samples")
            self.assertEqual([c[1] for c in self.outdir.conflicts(plan, self.out)], [name])
        # NFD (decomposed) spelling of the same Japanese name
        self.run_export(self.pack("ガ音", ["a.wav"]))
        src = self.pack("\u30ab\u3099音", ["b.wav"])  # NFD
        plan = planner.build_plan(src, "Samples")
        self.assertEqual(len(self.outdir.conflicts(plan, self.out)), 1)

    def test_rename_keeps_old_pack(self):
        self.run_export(self.pack("Kits", ["a.wav"]))
        before = _tree(self.out)
        plan = self.run_export(self.pack("kits", ["a.wav", "b.wav"], n=400), "rename")
        after = _tree(self.out)
        self.assertEqual({it.dst_rel for it in plan.items}, {"Samples/kits_2/a.wav", "Samples/kits_2/b.wav"})
        for k, v in before.items():
            self.assertEqual(after[k], v)
        # a third time: _3
        plan = self.run_export(self.pack("KITS", ["a.wav"]), "rename")
        self.assertEqual(plan.items[0].dst_rel, "Samples/KITS_3/a.wav")

    def test_rename_respects_length_limit(self):
        long = "P" * 60
        files = ["x" * 45 + "/" + "y" * 45 + "/" + "f" * 60 + ".wav"]
        self.run_export(self.pack(long, files))
        plan = self.run_export(self.pack(long.lower(), files), "rename")
        for it in plan.items:
            if it.status != "skipped":
                self.assertLessEqual(rules.ub(it.dst_rel), rules.MAX_REL_BYTES, it.dst_rel)
                self.assertTrue(all(rules.valid_segment(x) for x in it.dst_rel.split("/")))
                self.assertTrue(os.path.isfile(os.path.join(self.out, *it.dst_rel.split("/"))))
        self.assertEqual(len({i.dst_rel.split("/")[1] for i in plan.items if i.status != "skipped"}), 1)

    def test_merge_adds_only_missing(self):
        self.run_export(self.pack("Kits", ["same.wav", "diff.wav", "old.wav"]))
        old = _tree(self.out)
        src = os.path.join(self.tmp.name, "src2", "Kits")
        _wavs(src, ["same.wav", "new.wav"], 300)  # same.wav identical to the first one
        _wavs(src, ["diff.wav"], 500)  # other content under an existing name
        plan = self.run_export(src, "merge")
        by = {i.src_rel: i for i in plan.items}
        self.assertEqual(by["same.wav"].status, "exists")
        self.assertEqual(by["new.wav"].dst_rel, "Samples/Kits/new.wav")
        self.assertEqual(by["diff.wav"].dst_rel, "Samples/Kits/diff_2.wav")
        self.assertIn("exists_numbered", by["diff.wav"].changes)
        new = _tree(self.out)
        for k, v in old.items():
            self.assertEqual(new[k], v)  # nothing that was there changed
        self.assertEqual(set(new) - set(old), {"Samples/Kits/new.wav", "Samples/Kits/diff_2.wav"})
        self.assertEqual(planner.already_there(plan), 1)
        # doing it once more adds nothing: everything is "already there"
        plan2 = self.run_export(src, "merge")
        self.assertEqual({i.status for i in plan2.items}, {"exists"})
        self.assertEqual(_tree(self.out), new)

    def test_case_only_difference_is_the_same_name(self):
        self.run_export(self.pack("Kits", ["Kick.wav", "Sub/Snare.wav"]))
        old = _tree(self.out)
        src = os.path.join(self.tmp.name, "src3", "kits")
        _wavs(src, ["KICK.wav"], 500)  # different content, name differs only in case
        _wavs(src, ["sub/snare.wav"], 300)  # same content as Sub/Snare.wav
        plan = self.run_export(src, "merge")
        by = {i.src_rel: i for i in plan.items}
        self.assertEqual(by["KICK.wav"].dst_rel, "Samples/Kits/KICK_2.wav")
        self.assertEqual(by["sub/snare.wav"].status, "exists")
        self.assertEqual(by["sub/snare.wav"].dst_rel, "Samples/Kits/Sub/Snare.wav")  # the existing spelling
        new = _tree(self.out)
        for k, v in old.items():
            self.assertEqual(new[k], v)
        self.assertEqual(set(new) - set(old), {"Samples/Kits/KICK_2.wav"})

    def test_all_four_tops(self):
        src = os.path.join(self.tmp.name, "src4", "Mix")
        _wavs(src, ["a.wav"])
        make_testset.blob(os.path.join(src, "p.png"), b"\x89PNG" + b"\0" * 20)
        for kind in ("Samples", "Tapes", "Tables"):
            out = os.path.join(self.tmp.name, "O" + kind)
            plan = planner.build_plan(src, kind)
            planner.export(plan, out)
            before = _tree(out)
            plan = planner.build_plan(src, kind)
            self.assertEqual(len(self.outdir.conflicts(plan, out)), 2)  # the pack and its Images folder
            self.outdir.apply(plan, out, "rename")
            planner.export(plan, out)
            after = _tree(out)
            self.assertEqual(len(after), 4)
            for k, v in before.items():
                self.assertEqual(after[k], v)
            self.assertTrue(any(k.startswith(kind + "/Mix_2/") for k in after))
            self.assertTrue(any(k.startswith("Images/Mix_2/") for k in after))

    def test_loose_files_never_replaced(self):
        src = os.path.join(self.tmp.name, "st")
        _wavs(src, ["Samples/loose.wav"], 300)
        planner.export(planner.build_plan(src, "Samples"), self.out)
        src2 = os.path.join(self.tmp.name, "st2")
        _wavs(src2, ["Samples/loose.wav"], 600)
        plan = planner.build_plan(src2, "Samples")
        self.assertEqual(self.outdir.conflicts(plan, self.out), [])  # no pack folder involved
        self.outdir.apply(plan, self.out, "rename")
        planner.export(plan, self.out)
        self.assertEqual(plan.items[0].dst_rel, "Samples/loose_2.wav")
        self.assertEqual(len(_tree(self.out)), 2)

    def test_failure_leaves_no_broken_file(self):
        import shutil
        self.run_export(self.pack("Old", ["keep.wav"]))
        old = _tree(self.out)
        src = self.pack("New", ["ok1.wav", "bad.wav", "ok2.wav"])
        plan = planner.build_plan(src, "Samples")
        real = shutil.copyfile

        def flaky(a, b, *k, **kw):
            real(a, b, *k, **kw)
            if a.endswith("bad.wav"):
                with open(b, "r+b") as f:  # a half-written file
                    f.truncate(10)
                raise OSError("disk full (test)")
        shutil.copyfile = flaky
        try:
            n = planner.export(plan, self.out)
        finally:
            shutil.copyfile = real
        by = {i.src_rel: i for i in plan.items}
        self.assertEqual(n, 2)
        self.assertEqual(by["bad.wav"].status, "error")
        names = _tree(self.out)
        self.assertEqual(set(names) - set(old), {"Samples/New/ok1.wav", "Samples/New/ok2.wav"})
        self.assertFalse([k for k in names if os.path.basename(k).startswith(".")])  # no temporary file left
        for k, v in old.items():
            self.assertEqual(names[k], v)
        self.assertEqual(report.not_written_text("en", plan).split()[0], "1")

    def test_existing_file_appearing_meanwhile_is_not_replaced(self):
        src = self.pack("Race", ["a.wav"])
        plan = planner.build_plan(src, "Samples")
        target = os.path.join(self.out, "Samples", "Race", "a.wav")
        os.makedirs(os.path.dirname(target))
        with open(target, "wb") as f:  # someone else wrote it after the plan was made
            f.write(b"precious")
        planner.export(plan, self.out)
        with open(target, "rb") as f:
            self.assertEqual(f.read(), b"precious")
        self.assertEqual(plan.items[0].status, "error")
        self.assertEqual(plan.items[0].reason, "appeared")

    def test_csv_names_never_overwrite(self):
        plan = planner.build_plan(self.pack("Z", ["a.wav"]), "Samples")
        os.makedirs(self.out)
        a = report.save_csv(self.out, "en", plan, "Z")
        b = report.save_csv(self.out, "en", plan, "Z")
        c = report.save_csv(self.out, "en", plan, "Other")
        self.assertEqual(len({a, b, c}), 3)
        self.assertTrue(os.path.basename(a).startswith("material_prep_report_Z"))
        self.assertIn("Z", os.path.basename(b))

    def test_settings_remember_csv_choice(self):
        from matprep import settings
        old = os.environ.get("MATPREP_SETTINGS")
        os.environ["MATPREP_SETTINGS"] = os.path.join(self.tmp.name, "s", "settings.json")
        try:
            self.assertFalse(settings.load().get("write_csv", False))  # off by default
            settings.save(write_csv=True)
            self.assertTrue(settings.load()["write_csv"])
            settings.save(write_csv=False)
            self.assertFalse(settings.load()["write_csv"])
        finally:
            if old is None:
                del os.environ["MATPREP_SETTINGS"]
            else:
                os.environ["MATPREP_SETTINGS"] = old


if __name__ == "__main__":
    unittest.main()
