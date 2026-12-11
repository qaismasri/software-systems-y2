# Assignment 3: smalloc and sfree

** This submission is part of assignment 3: ELEC50014 Software Systems for Anay Gupta and Qais Masri**

Our own `malloc` and `free` for ELEC50014. Memory comes from the OS with `mmap` and is managed with free lists.

**Core features:**
- best-fit allocation with splitting
- free lists kept in address order, with neighbouring free blocks merged on `sfree`
- three size-class zones (TINY 1 MB, SMALL 3 MB, MEDIUM 6 MB)

**Extensions** (all three from Section 6):
1. a slab allocator for TINY
2. thread safety, using several arenas
3. debugging tools: catching double and invalid frees, write-after-free detection, a leak report and a heap checker

## Building and running

Linux only (we used WSL).

```
SRC="allocator.c freelist.c slab.c"

gcc -Wall -Wextra -pthread -DMEM_SIZE=1024 -I. $SRC tests/test.c -o basic
gcc -Wall -Wextra -pthread -DMEM_SIZE=1024 -DSINGLE_HEAP -DFIRST_FIT -DNO_MERGE -I. $SRC tests/test.c -o basic_v1
gcc -Wall -Wextra -pthread -I. $SRC tests/allocation_stress_test.c -o stress
gcc -Wall -Wextra -pthread -I. $SRC tests/arena_stress_test.c -o stress_zones
gcc -Wall -Wextra -pthread -I. $SRC tests/debug_test.c -o debug_test
gcc -O2 -pthread -I. $SRC tests/thread_test.c -o thread_test
gcc -O2 -pthread -I. $SRC tests/bench.c -o bench
```

| Test | What it does |
|---|---|
| `tests/test.c` | the spec's basic test (1 KB heap) |
| `tests/allocation_stress_test.c` | the spec's stress test, unchanged |
| `tests/arena_stress_test.c` | the same stress test, plus fragmentation for each zone (asked for in Section 5) |
| `tests/debug_test.c` | deliberately bad frees; checks they're caught and the heap survives |
| `tests/thread_test.c` | several threads allocating and freeing at once (`./thread_test 8 500000` runs 8 threads, 500k operations each) |
| `tests/bench.c` | timings, and the memory used by small blocks |

`-DMEM_SIZE=1024` does the same as setting `MEM_SIZE` to 1024 in `allocator.h`, as the spec asks. At 1 KB the TINY zone is too small for a slab page, so TINY uses a normal free list instead.

**Earlier versions.** The flags rebuild each version from the spec out of the same code:

| Version | Flags |
|---|---|
| Version 1 (Section 2) | `-DSINGLE_HEAP -DFIRST_FIT -DNO_MERGE` |
| Version 2, best-fit only | `-DSINGLE_HEAP -DNO_MERGE` |
| Version 2, best-fit and merge | `-DSINGLE_HEAP` |
| Zones (Section 5) | none |

The double-free check and the heap checker rely on the list being in address order, so use them with the default build, not with `-DNO_MERGE`.

**Build flags:**

| Flag | Default | Effect |
|---|---|---|
| `-DMEM_SIZE=n` | 10 MB | total heap size |
| `-DSINGLE_HEAP` | off | one free list over the whole heap instead of three zones (Sections 2–4) |
| `-DFIRST_FIT` | off | first-fit instead of best-fit |
| `-DNO_MERGE` | off | no merging, and freed blocks go on the head of the list instead of in address order (Version 1) |
| `-DNO_SLAB` | off | TINY uses a free list like the other zones |
| `-DPOISON` | off | write-after-free detection (slow, debug only) |
| `-DN_ARENAS=n` | 8 | how many arenas threads are spread over |

## Files

| File | Contents |
|---|---|
| `allocator.c/.h` | `smalloc`, `sfree`, merging, zones, arenas, stats and debug functions |
| `freelist.c/.h` | the block header and all free-list operations |
| `slab.c/.h` | the slab allocator used for TINY |

`allocator.c` decides what to do, while `freelist.c` and `slab.c` handle the data structures. The allocator never walks a list itself.

## Design

**Header.** Every block in a free-list zone starts with a 16-byte header:

```c
typedef struct __common_header_t {
    int size;
    struct __common_header_t *next;
} common_header_t;
```

- `size` is the usable bytes after the header.
- `next` links free blocks together, and is `NULL` while the block is allocated.
- On 64-bit the header is 16 bytes because of padding. The spare bytes are left unused, as the spec says.

**smalloc** picks a zone by size (header included), takes the best-fit block and splits it if there's room. If that zone is full it tries the next bigger one, and returns `NULL` only once MEDIUM has failed too.

**sfree** finds the zone from the address, inserts the block in address order and merges it with both neighbours. Because the list is sorted, a block's neighbours in memory are also its neighbours in the list, so merging is cheap.

**Where we differ from the spec:**
- The spec's struct says `struct common_header *next`, which isn't a type that exists. We point it at the struct's own name.
- The spec draws the header as 8 bytes. On 64-bit it's 16, because of padding. We always use `sizeof`.
- The free-list functions take the list head as a parameter, so one set of functions serves every zone.
- Each zone is `mmap`'d the first time it's used. The spec says "when its free list is empty", but a full zone also has an empty list. Mapping again at that point would lose track of the old memory, and the heap would grow past `MEM_SIZE`.
- If the remainder after a split would be too small to hold a header, the whole block is handed out, so its size can be a few bytes more than `byte_count`.
- Requests over `MEM_SIZE` are refused straight away.

## Results

The stress test seeds its random sizes from the clock, so we give ranges over three runs. Timings were taken on an 8-thread laptop under WSL.

### Fit and merge (Sections 3 and 4)

Built with `-DSINGLE_HEAP` and the other flags above, running the unchanged `allocation_stress_test.c`:

| | Case 1: first-fit, no merge | Case 2: best-fit, no merge | Case 3: best-fit, merge |
|---|---|---|---|
| Flags | `-DSINGLE_HEAP -DFIRST_FIT -DNO_MERGE` | `-DSINGLE_HEAP -DNO_MERGE` | `-DSINGLE_HEAP` |
| Successful requests | 21.2–21.6% | 74.5–77.0% | **100%** |
| Requests before first failure | 817–947 | 2408–3327 | no failure |
| BTF | 1.3–1.4 × | 3.7–4.9 × | - |
| Free list length (final) | ~7500 | ~2600–3000 | ~85 |
| Fragmentation, 1 − L/F (final) | 0.9996 | 0.996 | 0.23–0.46 |

- Without merging, about a quarter of the memory was still free at the first failure, but it was split into thousands of small pieces and none of them could fit a ~30 KB request.
- Best-fit lasts 3–4× longer than first-fit, because it saves the big blocks for big requests.
- With merging, freed blocks join back up with their neighbours and the list stays under about 100 blocks. First-fit also reached 100% once merging was on.

Where a freed block goes in the list matters more than we expected. When we first added `-DNO_MERGE` it still inserted in address order, and first-fit with no merging succeeded on about 50% of requests instead of 21%. Address order makes first-fit use the low end of the heap first, which leaves big blocks free at the top. Inserting at the head, as in Version 1, puts the most recently freed (often small) blocks first, so first-fit keeps splitting them.

Our best-fit, no-merge numbers are better than the spec's Figure 6 (22.6% success, BTF 2.31), though the pattern is the same. Most likely it comes down to details the spec leaves open, such as when to split a block.

**Case 4 (the tipping point).** We raised `LIVE`, the number of blocks held at once. This is the one place we edited a copy of the stress test rather than the original:

```
sed 's/^#define LIVE .*/#define LIVE 600/' tests/allocation_stress_test.c > live_test.c
gcc -pthread -DSINGLE_HEAP -I. $SRC live_test.c -o case4
```

- up to 560: no failures
- 600: the first failures appear, at 95–96% utilisation
- 640 and above: it fails early, at 100% utilisation

The average request is 16 KB, so 580–600 live blocks is about 9.1–9.4 MB of the 10 MB heap. So at this point the heap has actually run out of space, and fragmentation isn't the cause.

### Size-class zones (Section 5)

Three zones (default build, three runs) compared with the single heap:

| | Single heap | Three zones |
|---|---|---|
| (i) Successful requests | 100% | 74.5–75.4% |
| (ii) Requests to first failure | no failure | 406–438 |
| (ii) Bytes allocated to first failure | - | 6.36–6.39 MB |
| (iii) Free memory at first failure | - | 3.61–3.64 MB |
| (iii) Request size at first failure | - | 12–30 KB |
| (iii) Utilisation at first failure | - | 0.64 |
| (iv) BTF | - | 0.64 × |
| (v) Free list length, final / max | ~85 | 370–383 / 378–384 |
| Fragmentation, overall (final) | 0.29–0.46 | 0.37–0.38 |
| Fragmentation, overall (max) | | 0.575 |

Fragmentation for each zone at the end of a run: TINY 0.996, SMALL 0.03–0.04, MEDIUM 0.87–0.94. The free list length for the zones counts each slab page with free slots as one block. That's 252 of the ~375. With `-DNO_SLAB` the length is 116–126, and the other numbers are the same. TINY's fragmentation figure doesn't mean much for a slab (see Extension 1).

The zones do worse here mainly because of the test's request mix:
- Sizes are uniform up to 32 KB, so 75% of requests (94% of the bytes) are over 8 KB, and all of them go to MEDIUM's 6 MB.
- TINY and SMALL stay mostly empty, and requests only ever move up a zone, so that 3.5 MB is never used.
- The overall fragmentation figure hides this, because L is the big empty block in SMALL, which MEDIUM requests can't use.
- Zones pay off when their sizes match the workload. Real programs make far more small allocations than this test does.

## Extension 1: slab allocator for TINY

TINY is split into 4 KB pages, and each page holds equal-sized slots of 16, 32, 64, 128 or 256 bytes.
- Each slot size keeps a list of pages that still have room, and each page keeps a list of its free slots. `smalloc` just takes the first free slot: no search, no split, no header.
- `sfree` finds the page with `(ptr - start) / 4096`, and the slot size from the page.
- A page that becomes completely empty goes back to a shared pool, but one empty page is kept for each slot size. That stops a single small block being allocated and freed over and over from resetting a page each time.
- A bitmap per page records which slots are in use, so double frees are caught.

From `bench.c` (2 million operations, 256 blocks live):

| | Slab | Free list (`-DNO_SLAB`) |
|---|---|---|
| Small requests (1–240 B) | **42–46 ns** | 223–231 ns |
| Mixed requests (1 B–32 KB) | 410–416 ns | 395–407 ns |
| TINY memory per byte requested | 1.37 | 1.13 |

- Small allocations are about 5× faster.
- On memory, rounding up to the next slot size wastes more than a header does. A 17-byte request, for example, takes a 32-byte slot. More slot sizes would cut this down, which is what jemalloc does.
- The stress test results don't change, because fewer than 1% of its requests are small enough for TINY.
- The stress test reports TINY's fragmentation as about 0.996 with the slab on. That's because L is at most one 4 KB page. It doesn't mean anything for a slab, since any free slot can serve any request of its size.

## Extension 2: thread safety with several arenas

There are `N_ARENAS` (default 8) arenas. Each one is a full set of the three zones with its own mutex.
- A thread is given an arena on its first `smalloc`. The choice is stored in a `_Thread_local` variable.
- `sfree` finds the arena from the address, so a block can be freed by a different thread than the one that allocated it.
- A thread only borrows from another arena if its own is full, and only from arenas some thread has already started using. A single-threaded program therefore only ever uses one arena, with the same 10 MB as before.
- Zones are only mapped when first used, so arenas nobody uses cost nothing.

`thread_test.c` fills every block with a pattern based on its address and checks it before freeing, so any overlap between threads' blocks would show up. It also passes blocks between threads, and finishes with a heap check and a leak check. Every run had 0 corrupted blocks, 0 heap problems and 0 leaks.

Millions of operations per second (500k operations per thread):

| Threads | 1 arena | 4 arenas | 8 arenas |
|---|---|---|---|
| 1 | 2.1 | 2.0 | 2.0 |
| 2 | 1.5 | 3.0 | 2.8 |
| 4 | 0.9 | 4.8 | 4.7 |
| 8 | 0.45 | 2.4 | **5.0** |

- With one shared lock, adding threads makes it slower: the threads queue for the lock, and they all share the same lists, which grow longer.
- With one arena per thread it scales to about 2.4× by 4–8 threads, which is why the default is 8 arenas.

## Extension 3: debugging and memory safety

Before this extension, a double free made the program **hang forever**. The sorted insert found the block already in the list and set `a->next = a`.

- Bad frees: a pointer outside every zone, or one that doesn't land exactly on a block header, is an invalid free. One that lands on a free block, or a slab slot whose bit is already clear, is a double free. Either way `sfree` prints a warning and ignores it.
- Write after free (`-DPOISON`): freed memory is filled with `0xDD`, and `smalloc` warns if the pattern has changed when the block is handed out again.
- `allocator_debug_report()` lists the blocks still allocated and counts the bad frees caught.
- `allocator_check_heap()` walks every zone and checks that blocks fill it exactly, lists are sorted with no loops, no two free neighbours are left unmerged, and the slab counts match its bitmaps. The debug, thread and bench tests all call it at the end.

`debug_test.c` tries every kind of bad free, including a double free after a merge. It checks that no block is ever handed out twice, then expects 4 blocks still allocated, 3 double frees and 4 invalid frees. The report matches exactly.

On cost:
- The bad-free checks need no extra memory. Most of their work is the free-list walk that the sorted insert does anyway.
- `-DPOISON` is about 14× slower for mixed sizes, because it writes and then reads every freed byte. That's why it's off by default.

## Limitations

- Reads after free aren't caught. Writes after free are only caught when the block is handed out again.
- Writing past the end of a block isn't caught as it happens. If it reaches the next header, the heap checker will spot it afterwards.
- Memory is never returned to the OS.
- `int size` limits a block to 2 GB.
