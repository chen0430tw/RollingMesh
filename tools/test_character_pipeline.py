"""Tests of the character pipeline's scheduler and argument checks. No Blender needed."""
import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent / "character_pipeline"))
import pipeline as pl


class PipelineTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.root = Path(self.dir.name)
        self.source = self.root / "m.glb"
        self.source.write_bytes(b"glTF")
        self.blender = self.root / "blender.exe"
        self.blender.write_bytes(b"")
        (self.root / "refs").mkdir()
        for f in ("vcdata.ms", "pesbones.json"):
            (self.root / "refs" / f).write_text("x")
        self.sa = self.root / "ref.dff"
        self.sa.write_bytes(b"x")

    def tearDown(self):
        self.dir.cleanup()

    def make(self, force=False):
        args = SimpleNamespace(out=self.root / "out", blender=self.blender, refs=self.root / "refs", force=force,
                               sa_reference=self.sa, jobs=2)
        p = pl.Pipeline(args, dict(name="Mira", display="Mira", source=self.source, triangles={}))
        p.work.mkdir(parents=True, exist_ok=True)
        return p

    def run_quiet(self, p):
        with contextlib.redirect_stdout(io.StringIO()):
            return p.run()

    def chain(self, ran, fail=None, text="ok", force=False):
        p = self.make(force)

        def step(name):
            def run(log):
                ran.append(name)
                if name == fail:
                    raise pl.Failed("broken")
                (p.work / name).write_text(name)
                return text
            return run
        p.add("a", step("a"), makes=[p.work / "a"])
        p.add("b", step("b"), needs=["a"], makes=[p.work / "b"], check=lambda t: [] if t == "ok" else ["bad"])
        p.add("c", step("c"), needs=["b"], makes=[p.work / "c"])
        p.add("d", step("d"), makes=[p.work / "d"])
        return p

    def test_order_and_skipping(self):
        ran = []
        self.assertEqual(self.run_quiet(self.chain(ran)), {})
        self.assertLess(ran.index("a"), ran.index("b"))
        self.assertLess(ran.index("b"), ran.index("c"))
        again = []
        self.run_quiet(self.chain(again))
        self.assertEqual(again, [])
        (self.root / "out/_work/b").unlink()
        self.run_quiet(self.chain(again))
        self.assertEqual(again, ["b"])
        self.source.write_bytes(b"glTF changed")
        again.clear()
        self.run_quiet(self.chain(again))
        self.assertEqual(sorted(again), ["a", "b", "c", "d"])

    def test_failure_stops_only_what_depends_on_it(self):
        ran = []
        failed = self.run_quiet(self.chain(ran, fail="a"))
        self.assertEqual(set(failed), {"a", "b", "c"})
        self.assertEqual(sorted(ran), ["a", "d"])

    def test_failed_check_is_retried(self):
        ran = []
        self.assertIn("b", self.run_quiet(self.chain(ran, text="wrong")))
        self.assertNotIn("c", ran)
        ran.clear()
        self.assertEqual(self.run_quiet(self.chain(ran)), {})
        self.assertEqual(ran, ["b", "c"])

    def test_progress_lines(self):
        p = self.chain([], fail="b")
        p.args.progress = True
        with contextlib.redirect_stdout(io.StringIO()) as out:
            p.run()
        lines = [x for x in out.getvalue().splitlines() if x.startswith("@")]
        self.assertEqual(lines[0], "@plan 4")
        self.assertEqual(sorted(lines[1:]), ["@done a", "@done d", "@fail b", "@fail c", "@start a", "@start b", "@start d"])

    def test_corrected_marks_keep_the_meshes(self):
        p = self.make()
        p.plan([*pl.GENERIC, pl.MARKS])
        p.done = {n: "" for n in p.stages}
        before = {n: p.key(s) for n, s in p.stages.items()}
        p.profile["marks"] = {"mouth": 1.47}
        changed = {n for n, s in p.stages.items() if p.key(s) != before[n]}
        self.assertEqual(changed, {"detect", "pack_sa", "pack_vc", "pack_pes"})
        p.profile["triangles"] = {"sa": 5}
        self.assertNotEqual(p.key(p.stages["mesh_sa"]), before["mesh_sa"])

    def test_pointed_chin_reaches_every_3d_format(self):
        p = self.make()
        p.plan(pl.GENERIC + pl.DETAILED)
        self.assertNotIn("look", p.stages)
        p = self.make()
        p.profile["jaw"] = .5
        p.plan(pl.GENERIC + pl.DETAILED)
        for t in ("sa", "vc", "pes", "mmd", "vrc"):
            self.assertIn("look", p.stages[t].needs)
        self.assertNotIn("look", p.stages["l2d_split"].needs)  # Live2D shapes its own chin
        self.assertFalse(any(m.name == "look.png" for m in p.stages["look"].makes))
        old = p.work / "look_sa.npz"
        old.write_bytes(b"x")
        p = self.make()
        p.args.plan = True
        p.plan(["sa"])
        self.assertTrue(old.exists())  # only listing the steps deletes nothing
        p = self.make()
        p.plan(["sa"])
        self.assertFalse(old.exists())
        self.assertEqual(set(p.stages), {"mesh_sa", "sa", "check_sa", "pack_sa"})

    def test_only_marks(self):
        p = self.make()
        p.plan([pl.MARKS])
        self.assertEqual(set(p.stages), {"mesh_mmd", "face_photo", "detect"})

    def test_every_need_exists(self):
        p = self.make()
        p.plan(pl.GENERIC + pl.DETAILED)
        for s in p.stages.values():
            for n in s.needs:
                self.assertIn(n, p.stages)
            for u in s.uses:
                self.assertTrue((pl.HERE / u).is_file(), u)

    def test_checks_notice_bad_numbers(self):
        good = "sample 1.00 this 0.99\nframes equal bind: 1.0e-07\nbind skinning error 2.0e-07"
        self.assertEqual(pl.check_dff(good), [])
        self.assertTrue(pl.check_dff(good.replace("0.99", "0.40")))
        with self.assertRaises(pl.Failed):
            pl.check_dff("nothing")

    def test_files_carry_the_characters_name(self):
        p = self.make()
        p.plan(pl.GENERIC + pl.DETAILED)
        made = [str(m) for s in p.stages.values() for m in s.makes]
        self.assertFalse([m for m in made if "alice" in m.lower()])
        self.assertTrue(any(m.endswith("Mira.pmx") for m in made))

    def test_texts_leave_no_placeholder(self):
        p = self.make()
        (p.work / "vrc").mkdir()
        (p.work / "l2d").mkdir()
        body = dict(tris=1, bones=2)
        full = dict(kinds=["hairs", "coat", "skirt"], has=["tailL", "coatL", "skirt"])
        bare = dict(kinds=[], has=["face"])
        for part in (full, bare):
            facts = dict(faces=1, height=1.5, vrc_pc=body, vrc_quest=body, meshes=3, params=4, textures=1, **part)
            for f in ("mmd_facts.json", "vrc/facts.json", "l2d/facts.json"):
                (p.work / f).write_text(json.dumps(facts))
            for t in pl.DETAILED:
                p.text(f"{t}.md", self.root / "t.md", **getattr(p, "about_" + t)())
                text = (self.root / "t.md").read_text(encoding="utf8")
                self.assertNotRegex(text, r"\{[a-z_]+\}")
                self.assertIn("Mira", text)
                self.assertEqual("裙子" in text, part is full)

    def refuse(self, *argv):
        base = ["pipeline.py", "--blender", str(self.blender), "--refs", str(self.root / "refs"),
                "--sa-reference", str(self.sa), "--out", str(self.root / "o"), "--plan"]
        with mock.patch.object(sys, "argv", base + list(argv)), contextlib.redirect_stdout(io.StringIO()) as out:
            try:
                pl.main()
            except pl.Failed as e:
                return str(e)
        return out.getvalue()

    def test_arguments(self):
        s = ["--source", str(self.source)]
        self.assertIn("--name", self.refuse(*s))
        self.assertIn("英文字母", self.refuse(*s, "--name", "../x"))
        for target in ("mmd", "vrchat", "live2d"):
            self.assertIn("detect", self.refuse(*s, "--name", "Mira", "--targets", target))
        self.assertNotIn("detect", self.refuse(*s, "--name", "Mira", "--targets", "sa,vc,pes"))
        self.assertIn("没有这个目标", self.refuse(*s, "--name", "Mira", "--targets", "xyz"))
        self.assertIn("mesh_pes", self.refuse(*s, "--name", "Mira"))
        f = self.root / "p.json"
        f.write_text(json.dumps(dict(name="A", source=str(self.source), detail="alice")), encoding="utf8")
        self.assertIn("mesh_mmd", self.refuse("--profile", str(f)))
        self.assertIn("不能换", self.refuse("--profile", str(f), *s))
        (self.root / "refs/pesbones.json").unlink()
        self.assertIn("pesbones.json", self.refuse(*s, "--name", "Mira"))


if __name__ == "__main__":
    unittest.main()
