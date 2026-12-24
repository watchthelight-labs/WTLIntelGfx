# VM shim design (xg_vm)

`shim/src/fbsd/xg_vm.c` gives drm-kmod, TTM, i915 GEM and LinuxKPI the FreeBSD VM they expect: `struct vm_page`, VM objects with radix tries of pages, a direct map, `pmap_qenter`, `pmap_mapdev_attr`, `kmem_alloc_contig` and the device pager. `shim/src/xnu/xg_vm.cpp` holds the IOKit half behind the C header `shim/include/xg_vm_xnu.h`. Stages 1 to 7 have run on it (0.0.48, on the Legion and on testers' machines); the changelog names the later changes that have not run on hardware.

## Pages

Consumers use FreeBSD's own `struct vm_page` (from `vm/vm_page.h`) and touch its fields directly through macros: `phys_addr`, `object`, `pindex`, `ref_count`, `busy_lock`, `flags`, `oflags`, `valid`, `dirty`, `md.pat_mode`. So the shim keeps real `struct vm_page` records and does not wrap them.

Every page the shim hands out belongs to a **run**: one IOKit allocation (an `IOBufferMemoryDescriptor`, physically contiguous, `kIOMemoryMapperNone`), or a registered fictitious range, with its `struct vm_page` array. Callers of `vm_page_alloc_noobj_contig` walk `m + i`, so the array has to follow physical order. Runs sit in a pctrie keyed by the physical address of their first page, and `PHYS_TO_VM_PAGE(pa)` is a less-or-equal lookup on it. A run is freed when its last page is freed.

Run kinds:

| kind | made by | CPU access |
|---|---|---|
| pages | `vm_page_alloc_noobj*`, object pages (`vm_page_grab*`) | DMAP (`PHYS_TO_DMAP`) |
| kmem | `kmem_alloc_contig` | the IOBMD's own kernel mapping, with the requested cache mode |
| fictitious | `vm_phys_fictitious_reg_range` (GTT aperture) | none; mapped on demand |
| user | `vm_fault_quick_hold_pages`: one run per wired page of a process | none; mapped on demand |

Physical limits: `low`, `high`, `alignment` and `boundary` are checked after the allocation. `high` and `alignment` become the IOBMD physical mask; a block that misses the other limits is released and the call fails.

Busy locking, wiring (`ref_count` with `VPRC_OBJREF`) and fake pages follow `vm_page.c`. There are no page queues and no page daemon: nothing is paged out, `vm_page_unwire` on the last wiring of an object page leaves it in its object, and the last reference frees it. `vm_page_reclaim_contig` reports ENOMEM and `vm_wait` sleeps one tick, so callers retry the way they do on FreeBSD.

The IOBMD per allocation is simple and costs a kernel map entry and an OSObject per page for single-page allocations. A chunked page pool (2 MB IOBMDs split into pages) is the planned change once GEM objects get large.

## Direct map

LinuxKPI's `page_address`, `kmap`, the scatterlist code and `memremap` reach RAM through `PHYS_TO_DMAP`. XNU gives kexts no direct map of RAM, so the shim's `machine/vmparam.h` turns the DMAP macros into lookups: `PHYS_TO_DMAP(pa)` returns the kernel address of the IOKit allocation backing the shim's page run, or, for a page the shim did not allocate, a one-page IOKit mapping made on first use and kept until the restart (nothing removes it, also not when the user run or the fictitious range it belongs to goes away, so the number grows with the distinct pages touched); `DMAP_TO_PHYS` goes through `pmap_kextract`, which finds both kinds in the kernel-address trie; `VIRT_IN_DMAP` is true for exactly those addresses. `kva_layout.dmap_low/high` are 0. Only public IOKit calls are used. `linux_free_kmem` sends page addresses to `kmem_free` (they lie in the kernel map range on XNU), which frees them as pages.

`kva_layout` is read by consumers before they call into the shim, so it must be set first. A kext constructor in `xg_vm.c` runs `xg_vm_init()`, and the kext start should call it as well (it is idempotent).

A page run's kernel mapping is write-back. `pmap_page_set_memattr` records the attribute in `md.pat_mode`, which later mappings use, and writes the page's lines back when it moves to WC or UC, as FreeBSD does when it changes the DMAP. Writes through `kmap` of a WC page still go through the write-back alias. That matches FreeBSD only up to the cache flushes drm does anyway; if it shows up as corruption, `kmap` needs a WC mapping per page.

## Kernel VA

- `kmem_alloc_contig` / `kmem_free`: a kmem run, returned through the IOBMD's kernel address.
- `xg_vm_vmap_pa` / `xg_vm_vunmap`: what LinuxKPI's `vmap()` uses (`xkpi/src/lkpi/linux_page.c`). The pages go to an address IOKit picks, neighbours joined into one range, and a list finds the mapping again for `vunmap()`. It does not go through `kva_alloc` and `pmap_qenter`, because the overlay below fails on Tahoe: i915's first `vmap` panicked there (N-221).
- `pmap_mapdev_attr` / `pmap_unmapdev`: `IOMemoryDescriptor::withAddressRanges` over the physical range plus `createMappingInTask(kernel_task, kIOMapAnywhere | cache)`.
- Every kernel mapping of physical ranges (`vmap`, the overlay in `pmap_qenter`) is wired and unwired right after `createMappingInTask`. IOKit enters only the first page of each physical segment, and a page first touched under a spinlock cannot be faulted in (issue #26), so the wire enters all of them in thread context without reading them (device memory). If the wire fails, the mapping fails. The stage 1 self test maps nine pages from three ranges (3 + 1 + 5) and asks `pmap_find_phys` for every page before anything touches them; the overlay in `pmap_qenter` has no self test of its own.
- `kva_alloc` reserves VA by mapping a pageable `IOBufferMemoryDescriptor` (`IOGuardPageMemoryDescriptor` is not in the kext KPI sets). `pmap_qenter(va, pages, n)` maps each group of pages with the same `pat_mode` over it with `kIOMapOverwrite`, which replaces the reservation's entries in place (fixed address, `vmf_overwrite` in `IOMemoryDescriptor::memoryReferenceMap`). `pmap_qremove` overwrites the range with a fresh mapping of the reservation's own backing (`kIOMapUnique`). `kva_free` releases the reservation, which unmaps the whole range. Overwrite mappings do not unmap when released (`doUnmap` skips them), so their IOKit objects can be dropped once their range is overwritten. Unlike FreeBSD, an empty slot reads as a zero page instead of faulting, so a stray access through a removed mapping is not caught. This path may block and must not run under a spin mutex.
- `pmap_kextract`: DMAP arithmetic, then the shim's own ranges (a pctrie keyed by kernel address), then IOKit (`withAddressRange` + `prepare` + `getPhysicalSegment`), which may block.

On hardware (N-221, Tahoe): IOKit refuses the overwrite mapping over a `kva_alloc` reservation, and `pmap_qenter` panics when that happens. `kva_alloc`, `pmap_qenter` and `pmap_qremove` are still there for a caller that needs them; `vmap()` is not one any more.

## Objects

`vm_pager_allocate` makes swap (shmem), phys and SG objects. Swap objects have no backing store, so a missing page is zero filled (`vm_page_grab_valid`). `cdev_pager_allocate` / `cdev_pager_lookup` keep device objects in a list by handle, under an sx lock that also covers the constructor and the final release, so a lookup never revives an object at refcount zero. `vm_object_deallocate` runs the pager destructor and frees the pages; wired pages lose the object reference and are freed by their last unwire. Object page tries are FreeBSD's `vm_radix`, and the pctrie code is FreeBSD's `kern/subr_pctrie.c` compiled in place (only its SMR lock-free lookups are cut out; nothing in the GPU stack uses them).

## User memory (X5)

**GEM objects in a process.** XNU has no kext API for a lazily faulted device pager, so a mapping is made whole. The `'N' 0x40` and `0x41` ioctls on the DRM node map and unmap (`xkpi/src/i915/xg_i915_map.c`, described in `HOW-IT-WORKS.md`): the object's pages are pinned and `xg_vm_x_map_user` maps them into the calling task with an `IOMemoryDescriptor`. The pin and an object reference last until the mapping goes away, and closing the node removes its mappings.

**User pages in the driver.** `vm_fault_quick_hold_pages` serves userptr and `get_user_pages`. `xg_vm_x_hold_user` wires the range of the calling process with `IOMemoryDescriptor::withAddressRange` and `prepare()` and returns the physical pages. Each page gets a one-page user run, so `PHYS_TO_VM_PAGE` finds it and the wire counts work. The last `vm_page_unwire` of a page frees its run, and the last run of a hold completes the wiring. A page that is held twice is wired again on its run. A page the shim itself allocated is refused, and userspace sees EFAULT.

What does not exist fails cleanly instead of panicking, because userspace can reach it:

- `vm_mmap_object` (DRM mmap through the cdev pager) returns ENODEV, `vm_map_find` (legacy `I915_GEM_MMAP`) returns `KERN_NO_SPACE`.
- `pmap_extract_and_hold` returns NULL; nothing in the GPU stack uses single-page lookups.
- `pmap_page_is_mapped` is false and `pmap_remove_all` does nothing: nothing can revoke a user mapping, which is why it holds its pin.

## Known limits

- A thread sleeping on the busy lock of a page that gets freed wakes up on freed memory if its run is destroyed at the same time. FreeBSD avoids this with a permanent page array; here it relies on callers holding a reference, as FreeBSD's comments already require.
- `pmap_invalidate_cache` runs `wbinvd` on the current CPU only (`mp_rendezvous` is not in the SDK). drm reaches it only on CPUs without clflush.
- `copyin_nofault` / `copyout_nofault` copy with XNU's faulting copyin unless the thread is in a critical section, where they return EFAULT.
- `uma_zcache_create` is not implemented: cache zones need `uma_zalloc` to call the import function, which `xg_mem.c` zones do not do. Only LinuxKPI's `dma_pool` uses it.
- `vm_free_count` reports half of RAM minus what the shim holds; XNU's free count is not in the KPI.
