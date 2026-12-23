#!/usr/bin/env python3
# <wtl> project: xegfx | author: watchthelight </wtl>
# Host tests for score.py: no clang, xcrun or drm-kmod tree needed. Run: python3 harness/test_score.py
import contextlib, io, os, sys, tempfile, unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import score


class Fresh(unittest.TestCase):
    """score.py with ROOT in an empty folder, as in a fresh checkout, and nothing to compile."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name
        self.saved = (score.ROOT, score.OBJ, score.sources, sys.argv)
        score.ROOT, score.OBJ, score.sources = self.root, None, lambda mod: []

    def tearDown(self):
        score.ROOT, score.OBJ, score.sources, sys.argv = self.saved
        self.tmp.cleanup()

    def run_main(self, *args):
        sys.argv = ["score.py", "--json", os.path.join(self.root, "out/score.json")] + list(args)
        with contextlib.redirect_stdout(io.StringIO()):
            return score.main()

    def test_json_without_out_dir(self):
        self.run_main("--mods", "shim")
        self.assertTrue(os.path.exists(os.path.join(self.root, "out/score.json")))

    def test_help_and_bad_arguments_leave_no_links(self):
        for args in (["--help"], ["--nonsense"]):
            with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):
                self.run_main(*args)
            self.assertFalse(os.path.lexists(os.path.join(self.root, "shim/fbsd")), args)

    def test_normal_run_makes_the_links(self):
        self.run_main("--mods", "shim")
        self.assertTrue(os.path.islink(os.path.join(self.root, "shim/fbsd/machine")))
        self.assertTrue(os.path.islink(os.path.join(self.root, "shim/fbsd/x86")))


class Gate(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name
        os.makedirs(os.path.join(self.root, "out/obj/shim"))
        self.saved = (score.ROOT, score.OBJ)
        score.ROOT, score.OBJ = self.root, os.path.join(self.root, "out/obj")

    def tearDown(self):
        score.ROOT, score.OBJ = self.saved
        self.tmp.cleanup()

    def write(self, name, text):
        path = os.path.join(self.root, name)
        with open(path, "w") as f:
            f.write(text)
        return path

    def dep(self, obj, *files):
        self.write("out/obj/shim/%s.o.d" % obj, "%s.o: %s\n" % (obj, " ".join(files)))

    def test_stale_dependency_files_are_ignored(self):
        gpl = self.write("gpl.h", "/* SPDX-License-Identifier: GPL-2.0-only */\n")
        mit = self.write("mit.h", "/* SPDX-License-Identifier: MIT */\n")
        src = self.write("kept.c", "int x;\n")
        self.dep("gone.c", gpl)        # a source that was excluded after an earlier --obj run
        self.dep("kept.c", src, mit)
        self.assertEqual(score.licence_gate([("shim", src)]), [])

    def test_headers_of_this_run_still_count(self):
        gpl = self.write("gpl.h", "/* SPDX-License-Identifier: GPL-2.0-only */\n")
        src = self.write("kept.c", "int x;\n")
        self.dep("kept.c", src, gpl)
        self.assertEqual(score.licence_gate([("shim", src)]), [os.path.normpath(gpl)])

    def test_failed_compile_leaves_no_old_dependency_file(self):
        import types
        self.dep("a.c", "/x/a.c")
        saved = score.flags, score.subprocess.run
        score.flags = lambda mod: []
        score.subprocess.run = lambda *a, **k: types.SimpleNamespace(returncode=1, stderr="a.c:1: error: boom\n")
        try:
            self.assertFalse(score.compile_one(("shim", "/x/a.c"))[2])
        finally:
            score.flags, score.subprocess.run = saved
        self.assertFalse(os.path.exists(os.path.join(self.root, "out/obj/shim/a.c.o.d")))


class Spdx(unittest.TestCase):
    def gpl(self, line):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "f.h")
            with open(path, "w") as f:
                f.write("/* SPDX-License-Identifier: %s */\n" % line)
            return score.gpl_only(path)

    def test_expressions(self):
        for expr, want in (("GPL-2.0-only", True), ("GPL-2.0+", True), ("MIT", False), ("GPL-2.0 OR MIT", False),
                           ("MIT OR GPL-2.0", False), ("GPL-2.0 WITH Linux-syscall-note", False),
                           ("(GPL-2.0 WITH Linux-syscall-note) OR BSD-3-Clause", False),
                           ("GPL-2.0 AND MIT", True), ("MIT AND GPL-2.0-only", True),
                           ("(GPL-2.0 AND MIT) OR BSD-2-Clause", False), ("GPL-2.0 OR GPL-3.0", True),
                           ("GPL-2.0 or MIT", False), ("gpl-2.0 and mit", True),
                           ("GPL-2.0 OR", True), ("(GPL-2.0", True), ("MIT OR", False)):
            self.assertEqual(self.gpl(expr), want, expr)


if __name__ == "__main__":
    unittest.main()
