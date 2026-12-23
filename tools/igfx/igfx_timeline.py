#!/usr/bin/env python3
# <wtl> project: xegfx | author: watchthelight </wtl>
"""Read the log of one boot with XeGfx and say how far the GPU got: which start-up stages the log proves, the line
that proves each, the time of each and the gap to the one before, and the first stage that is missing.

  igfx_timeline.py LOG                  one boot
  igfx_timeline.py --compare A B        two boots side by side, naming the first difference
  igfx_timeline.py --table              the stage patterns with the source file and function each one comes from

LOG is a kernel log or dmesg text: the raw console lines ("xegfx: ..."), a macOS "log show" dump, the text of
debug.xegfx_log, or an ioreg dump (the XeGfx* registry dictionaries prove the stages that print nothing).
Stamps are read when a line has one: "[   12.345]" (seconds), or "2026-10-24 11:36:21.660".

A stage is "seen" when a line proves it, "failed" when a line shows it was tried and failed, "implied" when a
later stage is seen and this one printed nothing (it cannot have been skipped), "unchecked" when only another kind of
input could show it (GT wake prints only with xegfx.gtawake set; the BAR and the first submission are in the ioreg
dictionaries), and "missing" otherwise. Exit status: 0 every stage reached, 1 a stage is missing or failed, 2 the
input is not a XeGfx log.
A log with no XeGfx line is refused on purpose: a Linux i915 dmesg has the same GuC lines and proves nothing here.

Every pattern names the file and function of this repository (or of drm-kmod / FreeBSD for lines i915 prints) that
prints it; tools/igfx/test_igfx_timeline.py fails when a pattern no longer occurs in its source.
Python 3.9, standard library only."""
import argparse
import datetime
import json
import re
import sys

# stage id, label
STAGES = [
    ("match", "match"),
    ("bar", "BAR"),
    ("gt_wake", "GT wake"),
    ("fw_load", "GuC/HuC load"),
    ("guc_ready", "GuC ready"),
    ("context", "context"),
    ("submit", "first submission"),
    ("display", "display takeover"),
    ("accel", "accelerator"),
    ("flip", "first flip"),
]
IDS = [s[0] for s in STAGES]
LABEL = dict(STAGES)

# kinds: "log" a console line, "reg" a line of an ioreg dump (a dictionary XeGfx published), "up" a line of the
# i915 driver (drm-kmod) or the FreeBSD LinuxKPI that the shim runs: its source is not in this repository.
# role: "proof" the stage is reached, "fail" the stage was tried and failed (its line is shown, it does not prove the stage)
# (stage, role, kind, regex, file, function, anchor): anchor is a piece of the print statement or key in the source
UP_I915 = "drm-kmod c16de0f drivers/gpu/drm/i915/"
UP_LKPI = "FreeBSD main sys/compat/linuxkpi/common/src/"
PATTERNS = [
    ("match", "proof", "log", r"xegfx: iGPU 8086:([0-9a-f]{4}) stolen base", "shim/src/fbsd/xg_dma.c", "xg_dma_stolen_init",
     "iGPU 8086:%04x stolen base"),
    ("match", "proof", "log", r"xegfx: newbus .*\bvgapci\d+ .*pci 8086:([0-9a-f]{4}) class 03", "shim/src/fbsd/xg_pci.c",
     "xg_newbus_dump_one", "newbus %*s%s state %d driver %s pci"),
    ("match", "fail", "log", r"XeGfx: stage \d+ refused: (.*)", "shim/src/xnu/xg_kext.cpp", "xg_fw_gate", "refused: no GuC firmware"),
    ("bar", "proof", "reg", r'"XeGfxProbe" = \{[^}]*"bar0-size"=([1-9]\d*)', "shim/src/xnu/xg_kext.cpp", "xg_probe", "bar%d-size"),
    ("bar", "proof", "log", r"^bar0-base\s*=\s*0x[0-9a-f]+ \(size 0x([0-9a-f]+)\)", "shim/src/xnu/xg_kext.cpp", "xg_probe", "bar%d-base"),
    ("bar", "proof", "log", r"XeGfx: boot surface GGTT 0x[0-9a-f]+ \+ \d+ reserved: -?\d+", "shim/src/xnu/xg_kext.cpp", "xg_run_stage",
     "boot surface GGTT"),
    ("bar", "proof", "log", r"XeGfx: stage 4 boot framebuffer move: status 0\b", "shim/src/xnu/xg_kext.cpp", "xg_fbmove_stage4",
     "stage 4 boot framebuffer move"),
    ("bar", "fail", "log", r"XeGfx: stage 4 boot framebuffer move: status -8[01]\b", "shim/src/xnu/xg_kext.cpp", "xg_fbmove_stage4",
     "stage 4 boot framebuffer move"),
    ("gt_wake", "proof", "log", r"xegfx: gtawake (\d) held on (\d+) GTs", "xkpi/src/i915/xg_i915_exec.c", "xg_i915_gtawake",
     "gtawake %d held on %d GTs"),
    ("gt_wake", "proof", "reg", r'"XeGfxGt" = \{[^}]*"gtawake-gts"=([1-9]\d*)', "shim/src/xnu/xg_kext.cpp", "xg_gt_check",
     "gtawake-gts"),
    ("fw_load", "proof", "up", r"drmn\d+: successfully loaded firmware image '(\S*guc\S*)'", UP_LKPI + "linux_firmware.c",
     "_linuxkpi_request_firmware", "successfully loaded firmware image"),
    ("fw_load", "proof", "up", r"GT(\d+): GuC firmware (\S+) version (\S+)", UP_I915 + "gt/uc/intel_uc.c", "print_fw_ver",
     "%s firmware %s version"),
    ("fw_load", "fail", "log", r"xegfx: could not load firmware image (\S+), error (-?\d+)", "shim/src/fbsd/xg_misc.c",
     "firmware_get_flags", "could not load firmware image"),
    ("fw_load", "fail", "up", r"Failed to load (GuC|HuC|GSC) firmware", UP_I915 + "gt/uc/intel_uc_fw.c",
     "intel_uc_fw_mark_load_failed", "Failed to load %s firmware"),
    ("fw_load", "fail", "up", r"GT\d+: (?:GuC|HuC) firmware \S+: fetch failed", UP_I915 + "gt/uc/intel_uc_fw.c",
     "intel_uc_fw_fetch", "fetch failed"),
    ("fw_load", "fail", "up", r"GT\d+: GuC initialization failed", UP_I915 + "gt/uc/intel_uc.c", "__uc_init_hw",
     "GuC initialization failed"),
    ("guc_ready", "proof", "up", r"GT(\d+): GUC: submission enabled", UP_I915 + "gt/uc/intel_uc.c", "__uc_init_hw",
     "submission %s"),
    ("guc_ready", "proof", "reg", r'"XeGfxGt" = \{[^}]*"guc-submission"=1\b', "shim/src/xnu/xg_kext.cpp", "xg_gt_check",
     "guc-submission"),
    ("guc_ready", "fail", "up", r"Failed to initialize GPU, declaring it wedged", UP_I915 + "i915_gem.c", "i915_gem_init",
     "declaring it wedged"),
    ("guc_ready", "fail", "reg", r'"XeGfxGt" = \{[^}]*"wedged"=[1-9]', "shim/src/xnu/xg_kext.cpp", "xg_gt_check", "wedged"),
    ("context", "proof", "up", r"\[drm\] Initialized i915 \S+ for drmn\d+ on minor (\d+)", UP_I915.replace("i915/", "") + "drm_drv.c",
     "drm_dev_register", "Initialized %s %d.%d.%d for %s on minor %d"),
    ("context", "proof", "reg", r'"XeGfxGt" = \{[^}]*"engines"=([1-9]\d*)', "shim/src/xnu/xg_kext.cpp", "xg_gt_check", "engines"),
    ("submit", "proof", "reg", r'"XeGfxExec" = \{[^}]*"done"=([1-9]\d*)', "shim/src/xnu/xg_kext.cpp", "xg_exec_check", "done"),
    ("submit", "proof", "reg", r'"XeGfxStore" = \{[^}]*"ok"=([1-9]\d*)', "shim/src/xnu/xg_kext.cpp", "xg_store_check", "ok"),
    ("display", "proof", "log", r"XeGfxIntelFB: boot guard: start (\d+)", "kexts/XeGfxIntelFB/intelfb.cpp", "xifbGuardCount",
     "boot guard: start %u"),
    ("display", "proof", "log", r"NMIntelFB: boot guard: start (\d+)", "kexts/NMIntelFB/intelfb.cpp", "nmifbGuardCount",
     "boot guard: start %u"),
    ("display", "proof", "log", r"XeGfxIntelFB: refresh measured ([\d.]+) Hz", "kexts/XeGfxIntelFB/intelfb.cpp", "start",
     "refresh measured"),
    ("display", "fail", "log", r"XeGfxIntelFB: boot guard tripped", "kexts/XeGfxIntelFB/intelfb.cpp", "probe", "boot guard tripped"),
    ("accel", "proof", "log", r"NMXAccel: Intel accelerator over XeGfx: watching for NMIntelFB", "kexts/XeGfxAccel/accel/nvrm-accel.cpp",
     "start", "Intel accelerator over XeGfx"),
    ("accel", "proof", "log", r"NMXAccel: sysctl debug\.nvaccelfb=\d+: scanout-backed display pipe ENABLED",
     "kexts/XeGfxAccel/accel/nvrm-accel.cpp", "triggerFromSysctl", "scanout-backed display pipe ENABLED"),
    ("accel", "proof", "log", r"NMXAccel: IOGraphicsAccelerator2::start -> 1\b", "kexts/XeGfxAccel/accel/nvrm-accel.cpp",
     "start", "IOGraphicsAccelerator2::start -> %d"),
    ("accel", "fail", "log", r"NMXAccel: NVRM never claimed", "kexts/XeGfxAccel/accel/nvrm-accel.cpp", "start", "NVRM never claimed"),
    ("accel", "fail", "log", r"NMXAccel: NMXGPU has not claimed", "kexts/XeGfxAccel/accel/nvrm-accel.cpp", "start",
     "NMXGPU has not claimed"),
    ("accel", "fail", "log", r"NMXAccel: \S+ class \S+ is not an AMD/Intel display device we support", "kexts/XeGfxAccel/accel/nvrm-accel.cpp",
     "probe", "is not an %s display device we support"),
    ("accel", "fail", "log", r"NMXAccel: boot-arg nvaccel=1 absent", "kexts/XeGfxAccel/accel/nvrm-accel.cpp", "start",
     "boot-arg nvaccel=1 absent"),
    ("flip", "proof", "log", r"NMXAccel: iop: K6 transaction #(\d+) \(head (\d+) #\d+\) on the panel",
     "kexts/XeGfxAccel/accel/nvrm-accel.cpp", "performTransaction", "iop: K6 transaction"),
    (None, "fail", "log", r"XeGfx: stage (\d+) stalled for \d+ s", "shim/src/xnu/xg_kext.cpp", "xg_wdog_fire", "stalled for"),
]
RUN_START = re.compile(PATTERNS[0][3])
RX = [(p[0], p[1], p[2], re.compile(p[3])) for p in PATTERNS]
# any of these marks a log as one of ours; a Linux i915 dmesg has none
XEGFX = re.compile(r"xegfx|XeGfx", re.I)
# a Linux i915 line inside a mixed file: its GuC lines say nothing about XeGfx
LINUX_I915 = re.compile(r"\bi915 [0-9a-f]{4}:[0-9a-f]{2}:[0-9a-f]{2}\.\d:")
STAMP_SEC = re.compile(r"^\[\s*(\d+\.\d+)\]")
STAMP_ISO = re.compile(r"^(\d{4})-(\d\d)-(\d\d)[ T](\d\d):(\d\d):(\d\d)(?:\.(\d+))?")
# lines of the kexts that run after the shim; they reach the unified log, not the shim's own console ring
KEXT_LINE = re.compile(r"XeGfxIntelFB|NMIntelFB|NMXAccel")
ERROR = re.compile(r"\*ERROR\*")
HUC = re.compile(r"GT(\d+): HuC: (authenticated[^\n]*|[^\n]*failed[^\n]*)")
HUC_FW = re.compile(r"GT(\d+): HuC firmware (\S+) version (\S+)")


def stamp(line):
    """seconds of the line's own stamp, or None"""
    m = STAMP_SEC.match(line)
    if m:
        return float(m.group(1))
    m = STAMP_ISO.match(line)
    if m:
        y, mo, d, h, mi, s = [int(x) for x in m.groups()[:6]]
        frac = float("0." + m.group(7)) if m.group(7) else 0.0
        try:
            return (datetime.datetime(y, mo, d, h, mi, s) - datetime.datetime(1970, 1, 1)).total_seconds() + frac
        except ValueError:  # 2026-02-30: not a date, so not a stamp
            return None
    return None


def clip(line, n=150):
    line = line.strip()
    return line if len(line) <= n else line[:n - 3] + "..."


def read_runs(text):
    """[(first_line_no, [(no, line)])]: a new run starts at the iGPU line once a run has got past the firmware load"""
    runs = []
    cur = []
    start = 1
    reached = False
    for no, line in enumerate(text.splitlines(), 1):
        # only the line the shim prints once at start-up opens a run: the newbus dump comes again later in a boot
        is_match = RUN_START.search(line) is not None
        if is_match and reached and cur:
            runs.append((start, cur))
            cur, start, reached = [], no, False
        if not cur:
            start = no
        cur.append((no, line))
        if not reached and not LINUX_I915.search(line):
            for st, role, kind, rx in RX:
                if st in ("fw_load", "guc_ready") and role == "proof" and rx.search(line):
                    reached = True
                    break
    if cur:
        runs.append((start, cur))
    return runs


def analyse(lines):
    """lines: [(no, text)] of one boot. Returns a dict with the stage records and the extra facts."""
    st = {}
    fails = []
    errors = []
    huc = []
    huc_fw = []
    detail = {}
    nx = 0
    last_no = lines[-1][0] if lines else 0
    for no, line in lines:
        if XEGFX.search(line):
            nx += 1
        up = LINUX_I915.search(line) is not None
        t = stamp(line)
        for stage, role, kind, rx in RX:
            if up and kind == "up":
                continue
            m = rx.search(line)
            if not m:
                continue
            if role == "fail":
                fails.append({"stage": stage, "no": no, "line": clip(line)})
                continue
            rec = st.get(stage)
            if rec is None or (t is not None and rec["t"] is not None and t < rec["t"]):
                st[stage] = {"no": no, "line": clip(line), "t": t, "kind": kind}
            if stage == "match" and "dev" not in detail:
                detail["dev"] = m.group(1)
            if stage == "fw_load" and kind == "up" and m.re.pattern.startswith("GT") and "guc" not in detail:
                detail["guc"] = "%s %s" % (m.group(2), m.group(3))
            if stage == "guc_ready" and kind == "up":
                detail.setdefault("gts", [])
                if m.group(1) not in detail["gts"]:
                    detail["gts"].append(m.group(1))
        if not up:
            if ERROR.search(line):
                errors.append({"no": no, "line": clip(line)})
            hm = HUC.search(line)
            if hm:
                huc.append(clip(line))
            hf = HUC_FW.search(line)
            if hf and "huc" not in detail:
                detail["huc"] = "%s %s" % (hf.group(2), hf.group(3))
    has_reg = any(r["kind"] == "reg" for r in st.values())
    return {"kext_lines": any(KEXT_LINE.search(l) for _, l in lines), "stages": st, "fails": fails, "errors": errors, "huc": huc, "detail": detail, "xegfx_lines": nx,
            "has_reg": has_reg, "last_line": last_no}


# stages whose line is not in an ordinary console log: GT wake prints only with xegfx.gtawake set; the BAR and the first
# submission are published in the XeGfxProbe and XeGfxExec dictionaries, so an input without an ioreg dump cannot tell
SILENT_ALWAYS = ("gt_wake",)
SILENT_NEEDS_REG = ("bar", "submit")


def states(res, input_has_reg):
    """stage id -> 'seen' | 'implied' | 'unchecked' | 'missing' | 'failed'"""
    st = res["stages"]
    failed = set(f["stage"] for f in res["fails"])
    out = {}
    deepest = -1
    for i, sid in enumerate(IDS):
        if sid in st:
            deepest = i
    for i, sid in enumerate(IDS):
        if sid in st:
            out[sid] = "seen"
        elif sid in failed:
            out[sid] = "failed"
        elif i < deepest:
            out[sid] = "implied"
        elif sid in SILENT_ALWAYS or (sid in SILENT_NEEDS_REG and not input_has_reg):
            out[sid] = "unchecked"
        else:
            out[sid] = "missing"
    return out


def first_missing(state):
    for sid in IDS:
        if state[sid] in ("missing", "failed"):
            return sid
    return None


def timeline(text):
    """None when the text holds no XeGfx line, else the analysis of the last run"""
    if not XEGFX.search(text):
        return None
    runs = read_runs(text)
    start, lines = runs[-1]
    res = analyse(lines)
    res["runs"] = len(runs)
    res["run_start"] = start
    res["input_has_reg"] = bool(re.search(r'"XeGfx(?:Probe|Gt|Exec|Store)" = \{', text))
    res["state"] = states(res, res["input_has_reg"])
    res["first_missing"] = first_missing(res["state"])
    # times: relative to the earliest stamped stage, gap to the stamped stage before it in time (the list is in design
    # order, and a correct boot prints GT wake after the firmware load)
    stamped = sorted((rec["t"], i, sid) for i, sid in enumerate(IDS) for rec in [res["stages"].get(sid)] if rec and rec["t"] is not None)
    prev = None
    for t, i, sid in stamped:
        rec = res["stages"][sid]
        rec["rel"] = t - stamped[0][0]
        rec["gap"] = None if prev is None else t - prev
        prev = t
    res["time_order_differs"] = [x[2] for x in stamped] != [sid for sid in IDS if sid in [x[2] for x in stamped]]
    return res


def fmt_t(rec, key):
    if rec is None or rec.get(key) is None:
        return "-"
    return ("%+.3f s" if key == "gap" else "%.3f s") % rec[key]


def report(name, res):
    out = []
    d = res["detail"]
    head = "%s: %s, %d XeGfx lines" % (name, "last of %d boots" % res["runs"] if res["runs"] > 1 else "one boot", res["xegfx_lines"])
    out.append(head)
    facts = []
    if "dev" in d:
        facts.append("iGPU 8086:%s" % d["dev"])
    if "guc" in d:
        facts.append("GuC %s" % d["guc"])
    if "huc" in d:
        facts.append("HuC %s" % d["huc"])
    if facts:
        out.append("  " + ", ".join(facts))
    out.append("  %-2s %-17s %-9s %10s %10s  %5s  %s" % ("#", "stage", "state", "time", "gap", "line", "proof"))
    for i, sid in enumerate(IDS, 1):
        rec = res["stages"].get(sid)
        s = res["state"][sid]
        proof = rec["line"] if rec else ""
        out.append("  %-2d %-17s %-9s %10s %10s  %5s  %s" % (i, LABEL[sid], s, fmt_t(rec, "rel"), fmt_t(rec, "gap"),
                                                           rec["no"] if rec else "-", proof))
    if res["time_order_differs"]:
        out.append("  note: the stages are listed in design order, the log prints some of them in another order (GT wake comes"
                   " after the firmware load); each gap is to the stage before it in time")
    fm = res["first_missing"]
    if fm is None:
        out.append("  every stage reached")
    else:
        if res["state"][fm] == "failed":
            out.append("  first failed: %d %s (see the failure lines)" % (IDS.index(fm) + 1, LABEL[fm]))
        else:
            out.append("  first missing: %d %s (no line up to line %d proves it)" % (IDS.index(fm) + 1, LABEL[fm], res["last_line"]))
    if fm in ("display", "accel", "flip") and not res["kext_lines"]:
        out.append("  no line of XeGfxIntelFB or XeGfxAccel in this input: it may hold only the shim's console;"
                   " the kexts log to the unified log (log show --predicate 'process == \"kernel\"')")
    unchecked = [LABEL[s] for s in IDS if res["state"][s] == "unchecked"]
    if unchecked:
        out.append("  not shown by this input, so not counted as missing: " + ", ".join(unchecked))
    if not res["stages"]:
        out.append("  no stage line at all: XeGfx is named here, but this does not look like the log of a boot")
    for f in res["fails"][:5]:
        out.append("  failure line %d%s: %s" % (f["no"], " (%s)" % LABEL[f["stage"]] if f["stage"] else "", f["line"]))
    if res["errors"]:
        out.append("  %d *ERROR* line(s), first at line %d: %s" % (len(res["errors"]), res["errors"][0]["no"], res["errors"][0]["line"]))
    if res["huc"]:
        out.append("  HuC: " + "; ".join(res["huc"][:3]))
    return "\n".join(out)


def compare(na, a, nb, b):
    out = []
    out.append("%-17s %-38s %-38s" % ("stage", "A " + na[-34:], "B " + nb[-34:]))

    def cell(res, sid):
        rec = res["stages"].get(sid)
        s = res["state"][sid]
        if rec is None:
            return s
        extra = ""
        if rec.get("gap") is not None:
            extra = " " + fmt_t(rec, "gap")
        return "%s line %d%s" % (s, rec["no"], extra)

    first = None
    for sid in IDS:
        sa, sb = a["state"][sid], b["state"][sid]
        mark = " "
        if (sa in ("missing", "failed")) != (sb in ("missing", "failed")) and first is None:
            first = ("stage %s: %s in A, %s in B" % (LABEL[sid], sa, sb))
            mark = "*"
        out.append("%s %-17s %-38s %-38s" % (mark, LABEL[sid], cell(a, sid), cell(b, sid)))
    if first is None:
        for key, what in (("dev", "iGPU id"), ("guc", "GuC firmware"), ("huc", "HuC firmware")):
            va, vb = a["detail"].get(key), b["detail"].get(key)
            if va != vb:
                first = "%s: %s in A, %s in B" % (what, va or "none", vb or "none")
                break
    if first is None and a["detail"].get("gts") != b["detail"].get("gts"):
        first = "GuC ready on GTs %s in A, %s in B" % (a["detail"].get("gts"), b["detail"].get("gts"))
    if first is None:
        fa, fb = a["fails"], b["fails"]
        if bool(fa) != bool(fb) or (fa and fb and fa[0]["line"] != fb[0]["line"]):
            first = "failure lines differ: A %s, B %s" % (fa[0]["line"] if fa else "none", fb[0]["line"] if fb else "none")
    if first is None and bool(a["errors"]) != bool(b["errors"]):
        first = "*ERROR* lines: %d in A, %d in B" % (len(a["errors"]), len(b["errors"]))
    out.append("first difference: " + (first or "none, both boots reach the same stages"))
    return "\n".join(out)


def table():
    out = ["%-9s %-5s %-4s %-62s %s" % ("stage", "role", "kind", "pattern", "source: file, function (anchor)")]
    for stage, role, kind, pat, f, fn, anchor in PATTERNS:
        out.append("%-9s %-5s %-4s %-62s %s, %s() (%s)" % (stage or "any", role, kind, pat[:62], f, fn, anchor))
    return "\n".join(out)


def load(path):
    with open(path, "rb") as f:
        raw = f.read()
    # a PowerShell redirect writes UTF-16 with a BOM; read as UTF-8 it is garbage with no XeGfx line in it
    if raw[:2] in (b"\xff\xfe", b"\xfe\xff"):
        return raw.decode("utf-16", errors="replace")
    return raw.decode("utf-8-sig", errors="replace")


def main(argv=None):
    ap = argparse.ArgumentParser(description="GPU start timeline from the log of a boot with XeGfx")
    ap.add_argument("log", nargs="*", help="kernel log or dmesg text")
    ap.add_argument("--compare", nargs=2, metavar=("A", "B"), help="two logs side by side")
    ap.add_argument("--table", action="store_true", help="print the stage patterns and their source")
    ap.add_argument("--json", action="store_true", help="machine-readable result")
    args = ap.parse_args(argv)
    if args.table:
        print(table())
        return 0
    paths = args.compare or args.log
    if not paths or (args.compare and args.log) or (not args.compare and len(args.log) != 1):
        ap.error("give one LOG, or --compare A B")
    res = []
    for p in paths:
        try:
            r = timeline(load(p))
        except OSError as e:
            print("%s: %s" % (p, e), file=sys.stderr)
            return 2
        if r is None:
            print("%s: no XeGfx line in this log (a Linux i915 log proves nothing about XeGfx)" % p, file=sys.stderr)
            return 2
        res.append(r)
    if args.json:
        print(json.dumps([{"file": p, "stages": r["stages"], "state": r["state"], "first_missing": r["first_missing"],
                           "detail": r["detail"]} for p, r in zip(paths, res)], indent=1))
    elif args.compare:
        print(compare(paths[0], res[0], paths[1], res[1]))
    else:
        print(report(paths[0], res[0]))
    return 0 if all(r["first_missing"] is None for r in res) else 1


if __name__ == "__main__":
    sys.exit(main())
