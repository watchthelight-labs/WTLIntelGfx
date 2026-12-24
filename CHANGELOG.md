# Changelog

Versions are the kext's `CFBundleVersion`. "Booted" means the version ran on the test laptop (Legion 5 15IAX10, Arrow Lake iGPU `8086:7D67`); "built" means it compiled and has not been run. Prereleases with a binary: v0.0.27, v0.0.35, v0.0.36, v0.0.38, v0.0.45, v0.0.46 and v0.0.47.

## Unreleased

- A log line with a `*` width or precision next to `%pe` or `%pV` no longer reads the wrong argument (`xg_fmt`), and
  the kext refuses to unload once a stage has started, where it only refused after one had passed. Not run on hardware.
- A PCI scan that runs out of memory fails with ENOMEM and can be repeated; it used to answer 0 and stay incomplete.
  Not run on hardware.
- An iGPU outside the stolen-memory ID lists is logged as that, not as "older than gen11". Not run on hardware.
- vkprobe, vkcoh, vkhost and vkdraw stop with an error when the driver fails a call. vkcoh said OK when it could not
  allocate from any memory type. Checked on the host against a stand-in driver, vkhost only read.
- `tools/igfx/igfx_timeline.py` (host only, not run on hardware): reads a kernel log, dmesg, unified-log export or ioreg
  dump of a boot with XeGfx and lists the stages from match to first flip with the time of each, the gap to the stage
  before, the log line that proves it and the first stage that is missing or failed. `--compare A B` shows two boots
  side by side and names the first difference. Each pattern names the shim, kext or i915 function that prints the line,
  and `tools/igfx/test_igfx_timeline.py` fails when that text is gone from the source. A console log has no line for
  some stages (GT wake without `xegfx.gtawake`, BAR and first submission outside the ioreg dictionaries); the tool
  says "not shown by this input" instead of calling them missing. On the 182 public logs that name XeGfx it
  finds a stage line in 87 and finishes all of them in 1.3 s. The accelerator stage is proved only by lines printed after
  a successful start, never by a probe or a refusal. It reads UTF-16 logs.
- Stage 3 and up now refuse an iGPU whose GuC image is not linked into the kext (negative result, log line,
  `xegfx-refused` property); `xegfx.allow_unlisted=1` goes on anyway (issue 33). Only the Meteor Lake and Arrow Lake
  IDs have a linked image, so testers on Raptor Lake (A788, A78B) and Alder Lake must now set `xegfx.allow_unlisted=1`
  to run stage 3 and up. Not run on hardware.
- `bus_dma_tag_create` returns ENXIO for a device tag while VT-d is active; `xegfx.allow_iommu=1` overrides. Not run
  on hardware.
- `XG_THREAD_ABORTSAFE` is 2 as in XNU, checked at compile time. Not run on hardware.
- Kernel vmap enters every page of a mapping built from several physical ranges before it is used (PR 46, thanks
  guish207423-ux), a failed wire now fails the mapping, and the stage 1 self test maps 3 + 1 + 5 pages and checks each
  is entered. A mapping of one range is not touched: xnu wires it as a whole. Not run on hardware.
- `idr_preload` no longer allocates while pinned (new overlay `xkpi/src/lkpi/linux_idr.c`; the idea was reported by
  rodgod-rr/XeGfx-intel-drivers). Not run on hardware.
- `critical_exit_KBI` drops the count after the unlock, which stops a self-deadlock when an interrupt arrives between
  the two. Not run on hardware.
- DMA loads accept `BUS_SPACE_UNRESTRICTED` segment counts and refuse an unmapped kernel address; PCI config accessors
  check offset and alignment. Not run on hardware.
- `xg_i915_reserve_bootfb` no longer leaks a pci_dev reference; `xg_map_mmap` checks permissions outside the RCU
  section and drops its object reference after the lookup lock is released. Not run on hardware.
- Probe leak of retained devices fixed (PR 47, thanks guish207423-ux). Not run on hardware.
- `debug.xegfx_env` switches match whole tokens only; a trace started by `debug.xegfx_trace` is no longer cleared by a
  stage; a repeated stage write no longer runs its start code twice. Not run on hardware.
- `cv_signal` and `cv_broadcast` always wake, `cv_waiters` is no longer counted, and `taskqueue_free` waits for a
  just-started worker and runs queued tasks first. Not run on hardware.
- `vmap()` now returns NULL for an array of pages with mixed memory attributes; before it mapped them all with the
  first page's attribute, so i915 can see ENOMEM where it ran before. Not run on hardware.
- Docs corrected: xg_dma, xg_pci, xg_misc, xg_fd, xg_sched, xg_vm. Added host tests in `shim/tests/` (`bash
  shim/tests/run.sh`, LF line endings, runs on Linux, macOS and Git Bash).
- The GuC message handlers check what the firmware sends. A deregister-done message for a context that was not
  waiting for one is refused with `-EPROTO` and no longer changes the submission count, and the engine lookup returns
  nothing for a class or instance outside its table. Both changes are from Linux (a36b5f39809d and 8f8c07d1eeaa, MIT).
  Not run on hardware.
- The arrays that `xg_map_ranges` builds for a GEM mapping come from `kvcalloc`, not `kcalloc`, so a large mapping
  no longer needs contiguous memory. Mountainatic/ArrowWhatever reported such failures after a long uptime.
  If that allocation itself fails, the mapping still returns `-ENOMEM`. Not run on hardware.
- NMIntelFB sets `IOFBDependentID` and `IOFBDependentIndex` before `IOFramebuffer::start`. IOGraphics looks up the
  shared controller in `start`; with the property set afterwards the controller stayed null until the first open, and
  a power change queued at boot could fault on it (NullMoth's nvidia-macos-driver issue 555 shows the panic on other
  laptops). Not run on hardware: check that the kernel log of a boot with NMIntelFB shows the panel published and no
  panic in `IOFramebuffer::powerStateWillChangeTo`.
- NMIntelFB takes its boot guard count back when `IOFramebuffer::start` fails. The count is written before the start
  so that a hang cannot lose it, but a start that returns false has not hung, and after two such starts in a row the
  guard switched the driver off with nothing left to clear it. A boot that hangs still counts. Not run on hardware,
  and a failing `IOFramebuffer::start` cannot be forced: after a normal boot `nvram nmintelfb-starts` has to read 0
  (WindowServer cleared it), and if a start ever fails the log shows "boot guard: start declined, count back to".
- XeGfxIntelFB does the same: a start whose `IONDRVFramebuffer::start` returns false takes back its `xeintelfb-starts`
  count. Before, two such starts left a count of 2, which `probe` reads as two failed boots: it declined at the next
  probe, and for good if the Mac was reset before the 120 s clear ran. Not run on hardware: after a normal boot
  `nvram xeintelfb-starts` reads 0 once the kext has been up for 120 s, and the log shows "boot guard: start declined,
  count back to" if a start ever fails.
- The plists of the framebuffer kexts declare the libraries they import: XeGfxIntelFB `com.apple.kpi.mach`
  (thread_call and clock functions) and NMIntelFB `com.apple.kpi.unsupported` (IODTNVRAM); its virtual-panel build also
  `com.apple.kpi.bsd` (sysctl). Before, the import check failed for all three. XeGfxIntelFB no longer asks for `OSBundleRequired` Root: it is installed into the auxiliary
  collection, where the key does nothing, and it could put the kext in a collection without IONDRVSupport. Built, not
  run on hardware.
- NMIntelFB clears its boot guard with a zero count, as XeGfxIntelFB does, and both write NVRAM to disk.
  `removeProperty` does not reach NVRAM, so the count of one start per good boot stayed, and the second good boot
  turned the driver off on the third. Built, not run on hardware.
- XeGfxIntelFB: when the frame counter did not move, every timing was compared with zero and the slowest one won, so a
  panel with a 165 Hz and a 60 Hz timing was reported at 60 Hz. The preferred timing is used now. NMIntelFB logs the
  frame period it uses, not a fixed 60 Hz. Built, not run on hardware.
- XeGfxAccel: the matching dictionary of the DRM client and of the two NVRM lookups is released after
  `waitForMatchingService`, which leaked one per call while the service was missing. The Intel build no longer maps
  BAR0 of the Intel GPU to read the NVIDIA temperature register every 250 ms and publish it as `Temperature(C)`. The
  swap copy and the content probe stay inside the source buffer and, on Intel, the scan-out aperture. The boot
  framebuffer aperture is mapped once under a lock, and the GPU address lock is created once, in `start`. Built, not
  run on hardware.
- NMIntelFB maps the scan-out surface under one lock, so two NVAccel threads can no longer map it twice and leak one
  mapping. The lock exists before the framebuffer is published. Built, not run on hardware.
- XeGfxAGDC: the 2560x1600 165 Hz timing of one laptop is given only when the PCI subsystem is 17AA:3E38; other
  machines decline the K5 link and scaler queries instead of getting the wrong panel. It checks every
  IONDRVFramebuffer for an Intel parent, not just the first one in the registry. It does not start on an OS whose
  `AppleGraphicsDeviceControl` has a size other than 0x110, and logs why. Built, not run on hardware.
- `igfx_check.py` fails a panel when the trace recorded none of the planned registers; before, an empty diff counted
  as a match. A planned register the trace never wrote is still named but does not fail the panel.
- The installers (`tools/install.sh` and the two package installers) keep a copy of each kext they replace and put it
  back when the build or any command fails. They stop while a XeGfx kext is loaded unless `XEGFX_FORCE=1`.
  `install.sh` installs NMIntelFB only with `XEGFX_NMINTELFB=1` and lists the framebuffer kexts it installed.
  `build_xegfx.sh` creates `out/` first, and `link.sh` stops when the GuC firmware is missing unless `XEGFX_NO_FW=1`.
  The package installers name the right uninstall switch (`XEINTELFB_MODE`, `XEACCEL_MODE`). Host tests only, not run
  on a Mac.
- `xgprobe` stops retrying EAGAIN after 100 tries and checks the engine count against the length of the reply. A host
  test (`tools/tests/test_xgprobe.sh`) covers the two functions `io()` and `engines_fit()`. The tool itself was not
  built or run on a Mac, because it needs libdrm headers.
- README says which folders were written for XeGfx, which are NullMoth's driver changed for Intel, and which come from
  other projects.
- Metal plugin: presents run on a serial queue named `nvmtl.present`, not inline when a command buffer retires.
  `-[CAMetalDrawable present]` takes the layer lock that `nextDrawable` holds, and the Metal HUD waits inside
  `nextDrawable` for a command buffer queued behind the presenting one, so the two deadlocked. A present can now
  run after the completion handler. `NVMTL_PRESENT_INLINE=1` brings the old loop back. Port of NullMoth's 3e8efa30.
  Not compiled.
- Metal plugin: the trace ID of a command buffer or encoder is taken under a private lock, not `@synchronized` on the
  app's object. An app that holds that lock while it waits for the scheduled handler no longer hangs against the
  Metal HUD. Port of NullMoth's be6875d9. Not compiled.
- Metal plugin: shader cache entries end in a 16 byte footer (length and hash) and are written to a temporary file,
  flushed, then renamed. A file that fails the check is removed and translated again, so an entry written by an
  older build is translated once more after the update. Nothing is written once the Vulkan backend is down in the
  process. Port of NullMoth's ed74be03. Not compiled.
- Translator: a panic in any of the wrapper's 19 exported functions returns the failure value and a message in
  the error buffer, and no longer aborts the host process. Hand port of the guard in NullMoth's f9e3dd03.
  The crate was not compiled here, because its dependencies cannot be fetched.
- Userland patches: `.gitattributes` keeps the four patches as LF, so a checkout with `core.autocrlf=true` no longer
  breaks `git apply` and `patch`, and the 14 lines of binary clangd cache files at the start of `libdrm-xegfx.patch`
  are gone. `userland/tests/check_patches.sh` checks both. Host tests only, not run on a Mac.
- libdrm-xegfx: a stand-in for a descriptor number the kernel hands out again is replaced, not kept, so the table no
  longer grows and an old entry no longer answers for a new pipe. A sync stand-in remembers the node of its DRM file
  and skips `SYNCOBJ_DESTROY` when the number now names another file. Unknown ioctls on a dma-buf stand-in answer
  ENOTTY before the argument is read, and a NULL argument for the two sync_file requests gives EFAULT. The IOKit
  service is opened with `MACH_PORT_NULL`, not `kIOMainPortDefault` (macOS 12 and later, but libdrm is built for
  11.0). Host test `xegfx_efd_test`, not run on a Mac.
- `userland/build_mesa.sh` builds for macOS 14.4 as BUILD.md says. With the old default of 11.0 the futex code called
  `os_sync_wait_on_address`, which is NULL before 14.4. `userland/tests/check_build_scripts.sh` checks both scripts.
  Not run on a Mac.
- harness (`score.py`): `out/` is created before the JSON and licence files are written, the `shim/fbsd` links are
  made only after the arguments are parsed (so `--help` leaves nothing behind), the licence gate reads only the
  dependency files of the current run, and an SPDX expression such as `GPL-2.0 AND MIT` counts as GPL-bound.
  `harness/test_score.py` covers these. `.gitignore` lists Python caches.
- Metal plugin: `commit()` on Intel waits only until the GPU work is done, not for the completed handlers, and does
  not wait at all for a buffer that waits for an event. Before, a handler that committed again, or a buffer waiting
  for an event that a later commit signals, hung the thread. The `xe-live` blur dump unlinks its `/tmp` name first and
  opens it with `O_EXCL` and `O_NOFOLLOW`, so a link placed there cannot make WindowServer write to another file. The
  Intel Metal device name comes from a PCI device of the display class, not from the first Intel device with a model
  property. Not compiled, not run on hardware.
- Destroying a DRM syncobj handle twice no longer panics the machine. `idr_remove` panicked for an id that is not
  allocated, and `drm_syncobj_destroy` gives it the handle from the ioctl as it comes, so any process that can open a
  render node could stop the Mac. It returns NULL now, as on Linux, and the second destroy gets EINVAL. This is
  FreeBSD's fix de87d1678ddc by Emmanuel Vadot, which is newer than the tree the kext is built from. Host test
  `t_idr_remove`, not run on hardware.
- The ioctl by number that XeGfxAccel offers WindowServer checks the opener where it takes the file, not only before it
  copies the argument in. The copy can be made to sleep, and in that time the number could be closed and go to another
  process, whose buffers the call then reached. It returns EBADF now. bayernliga123's fork closed the same gap by
  holding the file from the first check on. Host test `t_remote_ioctl`, not run on hardware.
- `spin_unlock()` gives the mutex back before it lets preemption in. LinuxKPI has the two steps the other way round,
  which costs nothing on FreeBSD. On XNU the thread could be switched out between them with the lock still taken, and a
  thread that wanted it inside another spinlock then spun with preemption off. The longest spin of a boot was above 1 ms
  in 12 of 33 boots so far and 74 ms in the worst one, which this can explain. bayernliga123's fork reordered the lock
  as well. Host test `t_spin_unlock`, not run on hardware.
- An `M_NOWAIT` allocation with preemption off borrows from the next larger class of the reserve when its own is empty.
  Until now it went to `IOMalloc`, which sleeps when its zone has to grow, and XNU panics on a thread that sleeps
  there. The own class was empty 31 to 3867 times a boot in 36 of 55 boots; how many of those had preemption off is not
  known. `debug.xegfx_mem` now tells: `lent` counts the borrowed blocks, `unsafe` the calls that still reach XNU's
  allocator with preemption off, with the largest size. Borrowing is an idea of bayernliga123's fork, which returns NULL
  when nothing is left. Here such a call still tries `IOMalloc`, because i915's `active_instance()` does not see a
  failed allocation. Host test `t_nowait_lend`, not run on hardware.
- Timers no longer leak. `callout_init` allocated an XNU thread call (128 bytes) that nothing freed, and every GPU
  request sets up a watchdog timer, so each request left one behind. Callouts now wait in one sorted queue served by
  one thread call, the way FreeBSD runs them, and a timer costs no allocation. The same change repairs three faults of
  the old code: a timer moved from a long delay to a short one still fired at the later time, `callout_drain` could
  return while the timer was about to run or had armed itself again, and `callout_stop` returned 0 for a timer that was
  not armed, which `del_timer_sync` reports as an armed one. The leak was found by bayernliga123, whose fork also uses
  one queue. Host test `t_callout`, not run on hardware.
- A size chosen in an ioctl no longer panics the machine when XNU cannot serve it. `execbuffer2` with 15.8 million
  buffers or more, and a userptr of 1 TiB or more, asked for an array above 2 GiB. XNU refuses that, and the shim's
  `malloc` panicked over the refusal, although i915 tests for NULL. 2^34 timeline fences ran into a panic of XNU's own,
  for a contiguous block of 512 GiB. Any process that can open a render node could stop the Mac this way. `kvmalloc`
  hands the NULL on now and `contigmalloc` refuses anything above 2 GiB, so the ioctl returns ENOMEM. Host test
  `t_alloc_refused`, not run on hardware.
- Every GPU context of a process is closed when it closes the device. i915 reserves the id when a context is made and
  stores the context at its first use, and FreeBSD's `xa_for_each` ended at an id that was only reserved. The used
  contexts behind it stayed open for good, with their memory and a pointer to the freed file, and a GPU hang in one of
  them would have written through that pointer. The loop passes over reserved entries now, as on Linux. FreeBSD's own
  tree still has the fault. Host test `t_xa_for_each`, not run on hardware.
- `callout_drain` takes a timer off the queue that another thread armed while the drain slept. Before, it returned with
  the timer still queued, and its owner could free it. With preemption off a drain waits without a sleep: i915's fence
  with a timeout cancels its timer inside an RCU section, and XNU panics on a thread that sleeps there. Host test
  `t_callout`, not run on hardware.
- A mapping or a descriptor that the ioctl by number makes while another thread closes the process's last node goes with
  the node. Before, both stayed: the mapping kept its pages, and a later process with the same pid could look up the
  descriptor's file. Host tests `t_remote_ioctl` and `t_fd_table`, not run on hardware.
- The lock words of the `M_NOWAIT` reserve, of the table of contiguous blocks and of the table of per-CPU variables are
  held with interrupts off. Before, XNU could switch their owner out while others spun with preemption off. Host tests
  `t_nowait_lend`, `t_alloc_refused` and `t_dpcpu`, not run on hardware.
- `debug.xegfx_spin` ends with the place of the longest wait for a lock, for example `longest: mtx (critical section) at
  intel_uncore.c:700`. Host test `t_spin_where`, not run on hardware.
- The number of threads that use the driver no longer panics the machine. Each one needs a FreeBSD `struct thread`, and
  the shim kept that of every thread it had ever seen, in a table of 4,096 that nothing cleared. macOS gives a process
  thousands of threads, so any process that can open a render node could stop the Mac, and a long uptime could as well.
  A thread gives its entry back now when it leaves the driver, and kernel threads and timers do the same. At most 1,024
  threads of one process and 3,072 of all processes can be in the driver at the same time; the next one gets EAGAIN, on
  which libdrm tries again. A close and the driver's own threads wait instead. A thread that leaves with a lock keeps
  its entry, and the log says so once. `sysctl debug.xegfx_threads` shows the counts. Host tests `t_td_table`,
  `t_td_threads`, `t_td_kthread`, `t_td_entry` and `t_lock_owner`, not run on hardware. `tools/xgthreads.c` is the test
  for the Mac: 5,000 threads that call the driver, then 2,000 that wait in it at once. The 5,000 need a Mac with more
  than 16 GB, and the tool says so when it got fewer.

## Unreleased (plugin, booted: N-384, 2026-11-26)

- Metal plugin: a texture barrier now refreshes the self-read snapshot. The finding is jxy333967's
  (samwu07/xegfx-thinkbook14plus-mtl issue 2), and a tester's rendering faults on a Core Ultra 5 225H went away with
  the same change. Writing 8192 to `/Library/GPUBundles/nvmtl/xe-live` turns it off for an A/B test. The test laptop
  showed no such fault before, and shows none with it: this boot proves only that it does no harm here.
- First WindowServer run on macOS 26.7.3 beta 25G416, with XeGfx 0.0.48, XeGfxAccel 0.9, XeGfxAGDC 0.1.1 and
  XeGfxIntelFB 0.10: stages 1 to 7, the Vulkan and Metal probes, then 300 s with WindowServer on the Intel GPU
  (12 accelerator clients). The plugin ran against the shader translator of NullMoth's 2.9 package.
- What the accelerated desktop is worth on this laptop at idle, 150 s each within the same half hour: composited in
  software the package averaged 93.5 C at 50.6 W with WindowServer at 70 to 220 % CPU; accelerated it averaged
  56.4 C at 17.0 W with WindowServer near 2 %. The laptop's cooler is weak, so the temperatures are high for this
  model; the power figures carry over better.

## XeGfxIntelFB 0.10 (booted: N-383, 2026-11-26)

XeGfx.kext itself is unchanged (0.0.48). This is the framebuffer kext for the built-in panel.

- The hardware cursor works with the firmware framebuffer at any GGTT base. 0.9 only took a framebuffer at
  `0xFF000000`, where the Legion's firmware puts it. 0.10 reads the base, stride and height of plane 1A, works out
  where the framebuffer ends and keeps the cursor's 64 pages above it; a framebuffer that reaches past `0xFFFA0000`,
  a tiled plane or a busy cursor plane still turns the hardware cursor off. The kernel log says which:
  `XeGfxIntelFB: hw cursor ready: 256x256 ARGB at GGTT fffa0000, firmware framebuffer ff000000-fffa0000`, or a
  "hw cursor off" line with the register values. Tested only on the Legion, where the base is the old fixed one;
  other bases are checked by reading the code, not on hardware.
- Boot guard fix. Every start of the kext counts in the NVRAM variable `xeintelfb-starts` and clears it 120 s later;
  two counted starts turn the kext off so a hanging panel driver cannot loop. Only the first clear of a boot ran, so
  a second start in the same boot stayed counted, and with one more leftover the kext stayed off for good while the
  panel ran on Apple's IONDRVFramebuffer without anything on screen saying so. Each start now arms its own clear.
  If the panel is on IONDRVFramebuffer and `nvram 7C436110-AB2A-4BBB-A880-FE41995C9F82:xeintelfb-starts` reads 2,
  delete the variable and restart.
- 0.9 (2026-10-31, not listed here before): hardware cursor on pipe A's cursor plane, 256x256 ARGB.
- Release `xeintelfb-0.10`: the kext with `install.sh` and `uninstall.sh` (they rebuild the auxiliary kernel
  collection; run them only with XeGfx not loaded).

## 0.0.48 (booted: N-372)

- Stage 4 moves the boot framebuffer out of the GuC area before i915 starts (WTLIntelGfx issue #13). When the GOP's
  GGTT mapping crosses `0xFEE00000`, its entries are copied to a free range below it and PLANE_SURF follows at the
  next vblank; a surface that ends below the top (including one at GGTT 0), or starts at or above it, is left alone. A
  reclaimed target is kept clear of every enabled plane and cursor. If the move is refused and the framebuffer still
  crosses the top, stage 4 stops before i915 starts, so the GuC image is not drawn over the panel. Replaces the
  separate XgFbMove kext for stages run by XeGfx.
  Written and tested by samwu07 on a ThinkBook whose framebuffer crosses the top (PR #16). On the Legion the boot
  surface sits at `0xFF000000`, so N-372 took the "not needed" path: status 0, stages 1 to 7 and the userland checks
  pass. The result is in the kernel log line "stage 4 boot framebuffer move" and in the GPU's `xegfx-fbmove` property.
- First run on macOS 26.7.3 beta (25G416): loads and passes stages 1 to 7 unchanged.
- `tools/link.sh` takes `NO_LINKCHECK=1` to skip the checks that read the kernel collections.
- Tester result (samwu07, ThinkBook 14+ 155H `7D55`, macOS 15.8.1 24H32, the released zip): stage 4 move status 1,
  `0xfe800000` to `0x80000000`, stages reach 7, desktop up
  ([report](https://github.com/watchthelight-labs/WTLIntelGfx/pull/16#issuecomment-6847114272)). The Legion (`7D67`) takes the not-needed path.

## 0.0.47 (booted: N-355)

- The stage 2 probe and the later stages find an Intel GPU whose PCI class is 0380 (display, other) as well as 0300. A MUX in discrete mode leaves the iGPU as 0380, so the probe found nothing on those machines (I-125, reported by two testers).
- Stage 4 no longer panics on GPUs older than Meteor Lake. i915 looks up the PCH's ISA bridge there, LinuxKPI names a kobject after that driverless device, whose name is NULL, and `xg_vsnprintf` read the NULL format string. It now prints "(fmt null)" as FreeBSD's kvprintf does (I-124, Alder Lake-P tester report in #3). Meteor Lake and Arrow Lake skip that lookup, which is why our machines never hit it.

## Unreleased (plugin, booted: N-319, N-320)

- Horizontal bands across the desktop while typing or scrolling are gone (I-119). An app's render pass or IOSurface write
  on ANV could still be running when WindowServer composited the surface, so a half-drawn frame reached the screen.
  On Intel, every process except WindowServer now waits at commit for command buffers that render or write an IOSurface.
  Writing 64 to `/Library/GPUBundles/nvmtl/xe-live` turns this off live for A/B tests. N-320: no bands with it on,
  bands within seconds with it off. mtlbench under load stays at 4.6 to 5.0 ms per frame.
- WindowServer waiting for its own command buffers (N-318) and a GPU barrier at the start of each command buffer
  (N-317) did not help; the barrier is still in, `NVMTL_XE_CB_BARRIER=0` turns it off.

## 0.0.46 (booted: N-300 to N-302)

- A userptr page that is being freed is never wired again (I-121). `vm_page_unwire` dropped the last wiring before `vm_page_free` took the run out of the table, so a new hold on the same page could take the count from 0 to 1 in between and `vm_page_free` panicked with "freeing wired page". It happened at the restart that ended N-299 after 5.6 hours under load. The restart that ended N-300, with the desktop live under the same load, did not panic.

The NvGfx `xe` side of the same runs:

- XeGfxIntelFB 0.6 publishes `VRAM,totalMB` on the GPU (3/4 of RAM above 4 GB, the size ANV gives its heap), so System Information shows "VRAM (Dynamic, Max): 24576 MB" on a 32 GB machine instead of the 15 MB firmware framebuffer (N-301). `xeintelfbvram=<MB>` overrides it.
- XeGfxIntelFB 0.7 reads the panel's EDID over eDP AUX A and measures the refresh rate from the pipe's frame counter. The panel gets its real name, size and 165 Hz, macOS applies the same display override it uses on the NVIDIA GPU, and the HiDPI 1280x800 mode is offered (N-302). Scaled sizes larger than half the panel still need the pipe scaler, which is not done yet.
- XeGfxIntelFB 0.8 names the GPU by generation ("Intel Arrow Lake Xe-LPG" for 7D67), and the Metal device on Intel uses the same name (built, not booted).
- Plugin: `NVMTL_XE_UNIFIED=1` in nvrm610.conf makes the Intel device report unified memory. Off by default; N-302 runs WindowServer with it on.
- Plugin: heap textures keep their swizzle and buffers record their memory type, which fixed the flat yellow Dock symbols (I-120). N-298 ran four hours of desktop under load with it.

## 0.0.45 (booted: N-295, N-296)

N-295 (`gtawake=2`) froze 16 minutes into the Intel desktop with the same rendezvous panic, so forcewake is not the I-116 cause. N-296 ran the same build with `xegfx.nvram_trace=0` and the Intel desktop stayed up for the full hour. The trace's NVRAM writes run in SMM on this firmware, where a CPU cannot answer the rendezvous interrupt, so the trace is now the main suspect. Leave it off for desktop runs.


- `xegfx.gtawake=1` holds every GT's wakeref, `=2` also takes forcewake on all domains, so the GT never enters RC6. Off by default. It mirrors what stopped the whole-Mac freezes on another Xe port (I-116). The implementation of `xg_i915_gtawake` is in the NvGfx fork's `gpu/xkpi` overlay.
- `XeGfxGt` in the registry reports `gtawake-gts`.

## 0.0.44 (built, not booted)

- `xegfx.irqoff_check=0` turns off the interrupts-off checker and its 20 ms wakeup, to A/B it against the I-116 freeze. The checker stays on by default.

## 0.0.43 (booted: N-290)

- The interrupts-off watchdog names the CPU and the caller before macOS hits its rendezvous timeout (I-116). On N-290 the Intel desktop stayed up for the 900 s test, the first run to do so since I-116 appeared.

## 0.0.42 (booted: N-289, crashed at about 15 to 20 s with the I-116 rendezvous panic)

- Reverts the blanket rwlock spin from 0.0.40, which caused rendezvous panics (N-287, N-288).
- `xg_map_mmap` takes the lookup lock before `rcu_read_lock` instead, which fixes the sleeping-lock-in-RCU panic on WindowServer's mmap path.

## 0.0.41

- Interrupt and handler counts in `debug.xegfx_spin`, for the N-287 stall.
- XeGfxIntelFB 0.5 names the iGPU so About This Mac shows "Intel Xe Graphics".

## 0.0.40

- rwlocks spin inside critical sections, after WindowServer's mmap-offset lookup blocked under `rcu_read_lock` and panicked (N-286). Reverted in 0.0.42.

## 0.0.39

- Logs why a userptr hold fails (WindowServer execbuffer EFAULT, N-283).
- XeGfxIntelFB 0.3 clears the guard with a zero count.

## 0.0.38 and earlier

See the git history. 0.0.38 rebases syncobj wait deadlines from Darwin's CLOCK_MONOTONIC onto the shim's ktime; 0.0.37 returns `ETIME` for LinuxKPI's `ETIMEDOUT` so Mesa sees `VK_TIMEOUT`.
