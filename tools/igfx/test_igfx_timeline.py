#!/usr/bin/env python3
# <wtl> project: xegfx | author: watchthelight </wtl>
"""Tests of igfx_timeline.py. Run: python3 tools/igfx/test_igfx_timeline.py

The pattern table must stay true to the source: every pattern names the file and function that print the line, and the
test fails when the text it looks for is no longer in that function. The patterns for lines i915 prints (kind "up") are
checked against the drm-kmod and FreeBSD trees when XG_UPSTREAM_SRC points at a folder that holds them under the paths
of the table (drivers/gpu/drm/..., sys/compat/...); without it those checks are skipped.
The fixtures in testdata/timeline are public log lines, shortened, or synthetic ones (they say so in their first line)."""
import contextlib
import io
import os
import re
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
FIX = os.path.join(HERE, "testdata", "timeline")
sys.path.insert(0, HERE)
import igfx_timeline as T  # noqa: E402


def fixture(name):
    with open(os.path.join(FIX, name), encoding="utf-8") as f:
        return f.read()


def strip_code(text):
    """text with comments blanked, strings kept: positions stay the same"""
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == '"' or c == "'":
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == "\\" else 1
            out.append(text[i:j + 1])
            i = j + 1
        elif text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r"[^\n]", " ", text[i:j]))
            i = j
        else:
            out.append(c)
            i += 1
    return "".join(out)


def function_bodies(text, name):
    """every body of a function called name: the text from its opening brace to the closing one"""
    code = strip_code(text)
    bodies = []
    pat = re.compile(r"^[ \t]*[A-Za-z_][^;{}\n]*?\b" + re.escape(name) + r"\s*\([^;{}]*\)[^;{}]*\{", re.M)
    for m in pat.finditer(code):
        start = m.end() - 1
        depth, i, n = 0, start, len(code)
        while i < n:
            c = code[i]
            if c == '"' or c == "'":
                i += 1
                while i < n and code[i] != c:
                    i += 2 if code[i] == "\\" else 1
            elif c == "{":
                depth += 1
            elif c == "}":
                depth -= 1
                if depth == 0:
                    break
            i += 1
        bodies.append(code[start:i + 1])
    # a function whose return type sits on the line above: the name starts the line
    pat2 = re.compile(r"^" + re.escape(name) + r"\s*\([^;{}]*\)\s*\{", re.M)
    for m in pat2.finditer(code):
        start = m.end() - 1
        depth, i, n = 0, start, len(code)
        while i < n:
            c = code[i]
            if c == '"' or c == "'":
                i += 1
                while i < n and code[i] != c:
                    i += 2 if code[i] == "\\" else 1
            elif c == "{":
                depth += 1
            elif c == "}":
                depth -= 1
                if depth == 0:
                    break
            i += 1
        bodies.append(code[start:i + 1])
    return bodies


def source_path(file_field):
    """(path in this repository or in XG_UPSTREAM_SRC, or None)"""
    if file_field.startswith(("drm-kmod", "FreeBSD")):
        up = os.environ.get("XG_UPSTREAM_SRC")
        return os.path.join(up, file_field.split()[-1]) if up else None
    return os.path.join(ROOT, file_field)


# regex words that are not in the printing function because something else adds them: the device name drmn0 and the
# "[drm]" tag, the driver name i915 (a %s), and the tag a logging macro puts in front of the message (TAGS says where each macro lives)
TAGS = {"XeGfxIntelFB": "kexts/XeGfxIntelFB/intelfb.cpp", "NMIntelFB": "kexts/NMIntelFB/intelfb.cpp",
        "NMXAccel": "kexts/XeGfxAccel/accel/nvrm-accel.cpp"}
RUNTIME_WORDS = {"drmn", "vgapci", "drm", "i915"} | set(TAGS)


def regex_words(rx):
    """the words of 4 letters or more that a pattern needs to see in the log"""
    plain = re.sub(r"\\.", " ", rx)
    plain = re.sub(r"\[[^\]]*\]", " ", plain)
    return [w for w in re.findall(r"[A-Za-z][A-Za-z0-9_-]{3,}", plain) if w not in RUNTIME_WORDS]


# one line per pattern (stage, role, anchor) that the pattern has to match
SAMPLES = {
    ("match", "proof", "iGPU 8086:%04x stolen base"):
        "xegfx: iGPU 8086:7d67 stolen base 0x0 size 0 MiB (unused: i915 reads GGC/LMEMBAR on this IP)",
    ("match", "proof", "newbus %*s%s state %d driver %s pci"):
        "xegfx: newbus       vgapci0 state 30 driver vgapci pci 8086:7d67 class 030000",
    ("match", "fail", "refused: no GuC firmware"):
        "2026-11-11 19:21:03.100 Df kernel[0:27e3] (XeGfx) XeGfx: stage 3 refused: no GuC firmware for iGPU 8086:1234 in this build",
    ("bar", "proof", "bar%d-size"): '      "XeGfxProbe" = {"plane-surf-1-a"=0,"bar2-size"=268435456,"bar0-size"=16777216}',
    ("bar", "proof", "bar%d-base"): "bar0-base           = 0x7f000000 (size 0x01000000)",
    ("bar", "proof", "boot surface GGTT"):
        "2026-10-24 11:36:21.760 Df kernel[0:28f7] (XeGfx) XeGfx: boot surface GGTT 0xff000000 + 16384000 reserved: -28",
    ("bar", "proof", "stage 4 boot framebuffer move"):
        "2026-11-11 19:21:11.277 Df kernel[0:27e3] (XeGfx) XeGfx: stage 4 boot framebuffer move: status 0, surf 0xff000000 -> 0x0, "
        "size 0xfa0000, pages 4000",
    ("bar", "fail", "stage 4 boot framebuffer move"):
        "XeGfx: stage 4 boot framebuffer move: status -81, surf 0xff000000 -> 0x0, size 0xfa0000, pages 4000",
    ("gt_wake", "proof", "gtawake %d held on %d GTs"): "xegfx: gtawake 2 held on 1 GTs",
    ("gt_wake", "proof", "gtawake-gts"): '      "XeGfxGt" = {"wedged"=0,"gts"=1,"gtawake-gts"=1,"engines"=3}',
    ("fw_load", "proof", "successfully loaded firmware image"): "drmn0: successfully loaded firmware image 'i915/mtl_guc_70.bin'",
    ("fw_load", "proof", "%s firmware %s version"): "drmn0: [drm] GT0: GuC firmware i915/mtl_guc_70.bin version 70.53.0",
    ("fw_load", "fail", "could not load firmware image"): "xegfx: could not load firmware image i915/mtl_guc_70.bin, error 2",
    ("fw_load", "fail", "Failed to load %s firmware"): "drmn0: [drm] *ERROR* GT0: Failed to load GuC firmware i915/mtl_guc_70.bin -ENOEXEC",
    ("fw_load", "fail", "fetch failed"): "drmn0: [drm] GT0: GuC firmware i915/mtl_guc_70.bin: fetch failed -ENOENT",
    ("fw_load", "fail", "GuC initialization failed"): "drmn0: [drm] *ERROR* GT0: GuC initialization failed -EIO",
    ("guc_ready", "proof", "submission %s"): "drmn0: [drm] GT0: GUC: submission enabled",
    ("guc_ready", "proof", "guc-submission"): '      "XeGfxGt" = {"wedged"=0,"guc-submission"=1,"engines"=3}',
    ("guc_ready", "fail", "declaring it wedged"): "drmn0: [drm] *ERROR* Failed to initialize GPU, declaring it wedged!",
    ("guc_ready", "fail", "wedged"): '      "XeGfxGt" = {"wedged"=1,"guc-submission"=0}',
    ("context", "proof", "Initialized %s %d.%d.%d for %s on minor %d"): "<6>[drm] Initialized i915 1.6.0 for drmn0 on minor 0",
    ("context", "proof", "engines"): '      "XeGfxGt" = {"wedged"=0,"engines"=3}',
    ("submit", "proof", "done"): '      "XeGfxExec" = {"result"=1,"engines"=3,"done"=3}',
    ("submit", "proof", "ok"): '      "XeGfxStore" = {"ccs0-got"=1483145732,"ok"=3,"result"=1}',
    ("display", "proof", "boot guard: start %u"):
        "2026-10-24 11:40:05.567 Df kernel[0:8c3] (XeGfxIntelFB) XeGfxIntelFB: boot guard: start 1 without WindowServer so far (off after 2)",
    ("display", "proof", "boot guard: start %u#2"):
        "2026-10-24 11:48:44.099 Df kernel[0:8d1] (NMIntelFB) NMIntelFB: boot guard: start 1 without WindowServer so far (off after 2)",
    ("display", "proof", "refresh measured"):
        "2026-11-30 18:29:07.576 Df kernel[0:7d5] (XeGfxIntelFB) XeGfxIntelFB: refresh measured 120.03 Hz, reported 120.03 Hz",
    ("display", "fail", "boot guard tripped"):
        "XeGfxIntelFB: boot guard tripped (two starts without WindowServer): declining",
    ("accel", "proof", "Intel accelerator over XeGfx"):
        "2026-10-24 11:36:29.473 Df kernel[0:29d1] (XeGfxAccel) NMXAccel: Intel accelerator over XeGfx: watching for NMIntelFB "
        "(head 4); register with sysctl debug.nvaccelfb=1",
    ("accel", "proof", "scanout-backed display pipe ENABLED"):
        "Df kernel[0:2f] (XeGfxAccel) NMXAccel: sysctl debug.nvaccelfb=3: scanout-backed display pipe ENABLED, re-delivering the mode change",
    ("accel", "proof", "IOGraphicsAccelerator2::start -> %d"):
        "2026-11-30 18:30:01.000 Df kernel[0:9a] (XeGfxAccel) NMXAccel: IOGraphicsAccelerator2::start -> 1",
    ("accel", "fail", "NVRM never claimed"):
        "NMXAccel: NVRM never claimed 8086:7d67 in 30 s - NOT starting the accelerator on a GPU with no RM",
    ("accel", "fail", "boot-arg nvaccel=1 absent"): "NMXAccel: boot-arg nvaccel=1 absent: NOT starting",
    ("accel", "fail", "NMXGPU has not claimed"):
        "NMXAccel: NMXGPU has not claimed 8086:7d67 yet - not starting now; offered again when it does",
    ("accel", "fail", "is not an %s display device we support"):
        "NMXAccel: 8086:1234 class 06.00 is not an AMD/Intel display device we support - not claiming",
    ("flip", "proof", "iop: K6 transaction"):
        "2026-10-24 09:32:25.628 Df kernel[0:36f1] (XeGfxAccel) NMXAccel: iop: K6 transaction #0 (head 4 #0) on the panel: 2560x1600 "
        "pitch 10240 from the IOSurface's memory",
    (None, "fail", "stalled for"): "panic: XeGfx: stage 4 stalled for 180 s at progress 1551",
}

# lines that look close and must prove nothing
DECOYS = [
    ("match", "xegfx: iGPU 8086:7d67 is older than gen11, stolen memory not probed"),
    ("match", "xegfx: iGPU 8086:b082 is not in the gen11 to Arrow Lake ID lists, stolen memory not probed"),
    ("guc_ready", "drmn0: [drm] GT0: GUC: submission disabled"),
    ("guc_ready", '      "XeGfxGt" = {"wedged"=0,"guc-submission"=0}'),
    ("context", '      "XeGfxGt" = {"wedged"=0,"engines"=0}'),
    ("submit", '      "XeGfxExec" = {"result"=-62,"engines"=3,"done"=0}'),
    ("flip", "NMXAccel: iop: K6 plane 0: surface yes id 0x2 2560x1600 row 10240"),
    ("flip", "NMXAccel: iop: mapped source surface 0x2 (16384000 bytes) into slot 0"),
    ("accel", "NMXAccel: NVRM never claimed 8086:7d67 in 30 s - NOT starting the accelerator on a GPU with no RM"),
    ("accel", "NMXAccel: boot-arg nvaccel=1 absent: NOT starting"),
    ("accel", "NMXAccel: sysctl debug.nvaccelfb=1 but no NVAccel is running"),
    # the lines of the XeGfxAccel build (NMX_ACCEL) that come before anything started, or when it declined
    ("accel", "NMXAccel: probe(pci0) score 0"),
    ("accel", "NMXAccel: AMD/Intel display device 8086:7d67 class 03.00 - claiming"),
    ("accel", "NMXAccel: NMXGPU has not claimed 8086:7d67 yet - not starting now; offered again when it does"),
    ("accel", "NMXAccel: 8086:1234 class 06.00 is not an AMD/Intel display device we support - not claiming"),
    ("accel", "NMXAccel: NMXGPU drives 8086:7d67 - starting"),
    ("accel", "NMXAccel: start(pci0): calling IOGraphicsAccelerator2::start - the family's own bring-up"),
    ("accel", "NMXAccel: IOGraphicsAccelerator2::start -> 0"),
    ("accel", "NMXAccel: surface marks: ready for surface 3, which was not pending"),
    ("bar", "XeGfx: stage 4 boot framebuffer move: status -81, surf 0x0"),
    ("gt_wake", '      "XeGfxGt" = {"wedged"=0,"gtawake-gts"=0}'),
    ("display", "XeGfxIntelFB: boot guard cleared: still up 120 s after start"),
]


def proofs(line):
    return [p[0] for p in T.PATTERNS if p[1] == "proof" and re.search(p[3], line)]


def run_cli(*argv):
    out, err = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        try:
            rc = T.main(list(argv))
        except SystemExit as e:
            rc = e.code
    return rc, out.getvalue(), err.getvalue()


class TableTest(unittest.TestCase):
    def keys(self):
        """(stage, role, anchor) of each pattern; a second pattern with the same key gets #2, #3 ..."""
        seen, out = {}, []
        for p in T.PATTERNS:
            k = (p[0], p[1], p[6])
            seen[k] = seen.get(k, 0) + 1
            out.append((p, (k[0], k[1], k[2] if seen[k] == 1 else "%s#%d" % (k[2], seen[k]))))
        return out

    def test_every_pattern_has_a_sample(self):
        self.assertEqual(set(k for p, k in self.keys()), set(SAMPLES), "SAMPLES and PATTERNS differ")

    def test_log_tags_come_from_a_macro_in_the_file(self):
        for tag, f in TAGS.items():
            with open(os.path.join(ROOT, f), encoding="utf-8", errors="replace") as fh:
                self.assertIn('"%s: ' % tag, fh.read(), tag)

    def test_samples_match_their_pattern(self):
        for (stage, role, kind, rx, f, fn, anchor), key in self.keys():
            line = SAMPLES[key]
            self.assertTrue(re.search(rx, line), "%s %s: %r does not match %r" % (stage, role, rx, line))

    def test_decoys_prove_nothing(self):
        for stage, line in DECOYS:
            self.assertNotIn(stage, proofs(line), "decoy proves %s: %s" % (stage, line))

    def test_every_stage_has_a_proof_pattern(self):
        for sid in T.IDS:
            self.assertTrue([p for p in T.PATTERNS if p[0] == sid and p[1] == "proof"], sid)

    def test_pattern_occurs_in_its_source(self):
        checked = 0
        for stage, role, kind, rx, f, fn, anchor in T.PATTERNS:
            path = source_path(f)
            if path is None or not os.path.exists(path):
                if kind != "up":
                    self.fail("%s: source file %s is missing" % (anchor, f))
                continue
            with open(path, encoding="utf-8", errors="replace") as fh:
                text = fh.read()
            bodies = function_bodies(text, fn)
            self.assertTrue(bodies, "%s: no function %s() in %s" % (anchor, fn, f))
            hit = [b for b in bodies if anchor in b]
            self.assertTrue(hit, "%s: %s() in %s no longer holds %r" % (stage, fn, f, anchor))
            for w in regex_words(rx):
                generic = re.sub(r"\d+", "%d", w)  # bar0-size is built from "bar%d-size"
                self.assertTrue(any(w in b or generic in b for b in hit), "%s: %s() in %s no longer holds the word %r of %r"
                                % (stage, fn, f, w, rx))
            checked += 1
        self.assertGreater(checked, 20)

    def test_checker_notices_a_change(self):
        # negative control: the same check on a source whose message changed must fail
        text = "static int\nxg_probe(void)\n{\n\tprintf(\"xegfx: iGPU 8086:%04x stolen base\\n\", 1);\n}\n"
        self.assertTrue([b for b in function_bodies(text, "xg_probe") if "stolen base" in b])
        changed = text.replace("stolen base", "stolen start")
        self.assertFalse([b for b in function_bodies(changed, "xg_probe") if "stolen base" in b])
        self.assertFalse([b for b in function_bodies(text, "xg_other") if "stolen base" in b])
        comment_only = "static int\nxg_probe(void)\n{\n\t/* stolen base */\n}\n"
        self.assertFalse([b for b in function_bodies(comment_only, "xg_probe") if "stolen base" in b])


class StampTest(unittest.TestCase):
    def test_stamps(self):
        self.assertEqual(T.stamp("[   12.345] xegfx: x"), 12.345)
        a = T.stamp("2026-10-24 11:36:21.660 Df kernel")
        b = T.stamp("2026-10-24 11:36:29.473 Df kernel")
        self.assertAlmostEqual(b - a, 7.813, places=3)
        self.assertIsNone(T.stamp("xegfx: no stamp"))
        self.assertIsNone(T.stamp("drmn0: [drm] GT0: GUC: submission enabled"))

    def test_impossible_date_is_no_stamp(self):
        self.assertIsNone(T.stamp("2026-02-30 10:00:00.000 Df kernel x"))
        self.assertIsNone(T.stamp("2026-13-01 10:00:00 x"))
        self.assertIsNone(T.stamp("2026-02-01 25:00:00 x"))


class TimelineTest(unittest.TestCase):
    def tl(self, name):
        r = T.timeline(fixture(name))
        self.assertIsNotNone(r, name)
        return r

    def test_known_good(self):
        r = self.tl("good_full.log")
        self.assertIsNone(r["first_missing"])
        self.assertEqual(r["state"]["match"], "seen")
        self.assertEqual(r["state"]["bar"], "implied")
        self.assertEqual(r["state"]["submit"], "implied")
        for sid in ("gt_wake", "fw_load", "guc_ready", "context", "display", "accel", "flip"):
            self.assertEqual(r["state"][sid], "seen", sid)
        self.assertEqual(r["detail"]["dev"], "7d67")
        self.assertEqual(r["detail"]["guc"], "i915/mtl_guc_70.bin 70.53.0")
        # the proof of each stage is the line that holds it
        self.assertIn("GUC: submission enabled", r["stages"]["guc_ready"]["line"])
        self.assertEqual(r["stages"]["flip"]["no"], 19)
        # times: the first stamped stage is 0, the gap is to the stage before
        self.assertAlmostEqual(r["stages"]["guc_ready"]["gap"], 0.380, places=3)
        self.assertAlmostEqual(r["stages"]["flip"]["gap"], 7.570, places=3)
        self.assertEqual(r["fails"], [])
        rc, out, err = run_cli(os.path.join(FIX, "good_full.log"))
        self.assertEqual(rc, 0)
        self.assertIn("every stage reached", out)

    def test_guc_load_fails(self):
        r = self.tl("bad_guc_load_fails.log")
        self.assertEqual(r["state"]["fw_load"], "failed")
        self.assertEqual(r["state"]["guc_ready"], "failed")
        # i915 registers the device anyway: a later stage being seen must not hide the failure
        self.assertEqual(r["state"]["context"], "seen")
        self.assertEqual(r["first_missing"], "fw_load")
        self.assertEqual(len(r["errors"]), 2)
        self.assertIn("could not load firmware image", r["fails"][0]["line"])
        rc, out, err = run_cli(os.path.join(FIX, "bad_guc_load_fails.log"))
        self.assertEqual(rc, 1)
        self.assertIn("first failed: 4 GuC/HuC load", out)

    def test_stops_at_stage_2(self):
        r = self.tl("bad_stops_at_stage2.ioreg")
        self.assertEqual(r["state"]["bar"], "seen")
        self.assertEqual(r["state"]["match"], "implied")
        self.assertEqual(r["state"]["gt_wake"], "unchecked")
        self.assertEqual(r["first_missing"], "fw_load")
        self.assertEqual(r["state"]["submit"], "missing")  # an ioreg dump is there and has no XeGfxExec
        rc, out, err = run_cli(os.path.join(FIX, "bad_stops_at_stage2.ioreg"))
        self.assertEqual(rc, 1)

    def test_truncated_log(self):
        r = self.tl("truncated.log")
        self.assertEqual(r["state"]["fw_load"], "seen")
        self.assertEqual(r["first_missing"], "guc_ready")
        self.assertEqual(r["state"]["submit"], "unchecked")
        # the cut line is not taken for the GuC line
        self.assertNotIn("guc", r["detail"])

    def test_linux_log_is_refused(self):
        self.assertIsNone(T.timeline(fixture("no_xegfx_linux_i915.log")))
        rc, out, err = run_cli(os.path.join(FIX, "no_xegfx_linux_i915.log"))
        self.assertEqual(rc, 2)
        self.assertIn("no XeGfx line", err)
        self.assertEqual(out, "")

    def test_linux_lines_inside_a_xegfx_log_count_for_nothing(self):
        text = "xegfx: iGPU 8086:7d67 stolen base 0x0 size 0 MiB\n" + fixture("no_xegfx_linux_i915.log")
        r = T.timeline(text)
        self.assertEqual(r["state"]["match"], "seen")
        self.assertEqual(r["state"]["fw_load"], "missing")
        self.assertEqual(r["state"]["guc_ready"], "missing")
        self.assertEqual(r["first_missing"], "fw_load")

    def test_named_but_no_stage_line(self):
        r = T.timeline("2026-10-24 11:36:13.463 Df kernel[0:24b2] KextLog: AuxKC bundle org.watchthelight.XeGfx marked as loadable\n")
        self.assertEqual(r["stages"], {})
        self.assertEqual(r["first_missing"], "match")

    def test_two_loads_in_one_log(self):
        first = fixture("good_full.log")
        second = fixture("truncated.log")
        r = T.timeline(first + second)
        self.assertEqual(r["runs"], 2)
        # the last load is the one reported: it stops after the firmware load
        self.assertEqual(r["first_missing"], "guc_ready")
        self.assertEqual(r["detail"]["dev"], "7d67")
        # the newbus dump after a load must not start a new run
        dump = fixture("good_full.log") + "xegfx: newbus       vgapci0 state 30 driver drmn pci 8086:7d67 class 030000\n"
        self.assertEqual(T.timeline(dump)["runs"], 1)

    def test_gaps_follow_the_time_order(self):
        # GT wake is printed after the firmware load but sits above it in the list: no gap may be negative on a good boot
        for name in ("good_full.log", "good_iso.log"):
            r = self.tl(name)
            for sid, rec in r["stages"].items():
                self.assertGreaterEqual(rec.get("gap") or 0.0, 0.0, "%s %s" % (name, sid))
        rc, out, err = run_cli(os.path.join(FIX, "good_full.log"))
        self.assertNotIn("stamped before", out)
        self.assertIn("listed in design order", out)

    def test_iso_stamps_and_unstamped_lines(self):
        r = self.tl("good_iso.log")
        self.assertIsNone(r["first_missing"])
        self.assertIsNone(r["stages"]["context"]["t"])
        self.assertNotIn("gap", r["stages"]["context"])
        self.assertAlmostEqual(r["stages"]["guc_ready"]["gap"], 0.380, places=3)
        self.assertAlmostEqual(r["stages"]["flip"]["gap"], 7.570, places=3)
        rc, out, err = run_cli(os.path.join(FIX, "good_iso.log"))
        self.assertEqual(rc, 0)

    def test_accel_declined_is_not_reached(self):
        base = "".join(fixture("good_full.log").splitlines(True)[:17])  # up to the display stage
        declined = base + ("[   12.230] (XeGfxAccel) NMXAccel: probe(pci0) score 0\n"
                           "[   12.231] (XeGfxAccel) NMXAccel: AMD/Intel display device 8086:7d67 class 03.00 - claiming\n"
                           "[   12.232] (XeGfxAccel) NMXAccel: NMXGPU has not claimed 8086:7d67 yet - not starting now; offered again when it does\n")
        r = T.timeline(declined)
        self.assertEqual(r["state"]["accel"], "failed")
        self.assertEqual(r["first_missing"], "accel")
        self.assertIn("has not claimed", r["fails"][0]["line"])
        # a try that did not finish proves nothing either
        tried = base + ("[   12.230] (XeGfxAccel) NMXAccel: NMXGPU drives 8086:7d67 - starting\n"
                        "[   12.231] (XeGfxAccel) NMXAccel: start(pci0): calling IOGraphicsAccelerator2::start - the family's own bring-up\n"
                        "[   12.232] (XeGfxAccel) NMXAccel: IOGraphicsAccelerator2::start -> 0\n")
        r = T.timeline(tried)
        self.assertEqual(r["state"]["accel"], "missing")
        # declined first, offered again, then started: reached
        again = declined + ("[   13.000] (XeGfxAccel) NMXAccel: NMXGPU drives 8086:7d67 - starting\n"
                            "[   13.020] (XeGfxAccel) NMXAccel: IOGraphicsAccelerator2::start -> 1\n")
        r = T.timeline(again)
        self.assertEqual(r["state"]["accel"], "seen")
        self.assertIn("start -> 1", r["stages"]["accel"]["line"])

    def test_utf16_log_is_read(self):
        import tempfile
        data = fixture("good_full.log").encode("utf-16")  # PowerShell redirect: BOM, then UTF-16 LE
        with tempfile.NamedTemporaryFile(suffix=".log", delete=False) as f:
            f.write(data)
        try:
            rc, out, err = run_cli(f.name)
            self.assertEqual(rc, 0, err)
            self.assertIn("every stage reached", out)
        finally:
            os.unlink(f.name)

    def test_stage_order_is_the_design_order(self):
        self.assertEqual(T.IDS, ["match", "bar", "gt_wake", "fw_load", "guc_ready", "context", "submit", "display", "accel", "flip"])

    def test_missing_file(self):
        rc, out, err = run_cli(os.path.join(FIX, "nothing.log"))
        self.assertEqual(rc, 2)


class CompareTest(unittest.TestCase):
    def test_names_the_first_difference(self):
        rc, out, err = run_cli("--compare", os.path.join(FIX, "good_full.log"), os.path.join(FIX, "bad_guc_load_fails.log"))
        self.assertEqual(rc, 1)
        self.assertIn("first difference: stage GuC/HuC load: seen in A, failed in B", out)

    def test_same_log_has_no_difference(self):
        g = os.path.join(FIX, "good_full.log")
        rc, out, err = run_cli("--compare", g, g)
        self.assertEqual(rc, 0)
        self.assertIn("first difference: none", out)

    def test_difference_in_a_fact_when_the_stages_agree(self):
        a = fixture("good_full.log")
        b = a.replace("version 70.53.0", "version 70.83.0")
        ra, rb = T.timeline(a), T.timeline(b)
        text = T.compare("a", ra, "b", rb)
        self.assertIn("first difference: GuC firmware: i915/mtl_guc_70.bin 70.53.0 in A, i915/mtl_guc_70.bin 70.83.0 in B", text)

    def test_compare_with_unstamped_stages(self):
        # an ioreg dump has no stamps: a stage proved by it has no time and no gap, and compare must not stumble on that
        io_ = os.path.join(FIX, "bad_stops_at_stage2.ioreg")
        names = ["good_full.log", "good_iso.log", "truncated.log", "bad_guc_load_fails.log", "bad_stops_at_stage2.ioreg"]
        paths = [os.path.join(FIX, n) for n in names]
        for a in paths:
            for b in paths:
                rc, out, err = run_cli("--compare", a, b)
                self.assertIn(rc, (0, 1), "%s %s: %s" % (a, b, err))
                self.assertIn("first difference:", out)
        rc, out, err = run_cli("--compare", io_, io_)
        self.assertIn("first difference: none", out)
        rc, out, err = run_cli("--compare", os.path.join(FIX, "good_iso.log"), os.path.join(FIX, "good_full.log"))
        self.assertEqual(rc, 0)
        self.assertIn("first difference: none", out)

    def test_table_option(self):
        rc, out, err = run_cli("--table")
        self.assertEqual(rc, 0)
        self.assertIn("shim/src/fbsd/xg_dma.c, xg_dma_stolen_init()", out)


if __name__ == "__main__":
    unittest.main()
