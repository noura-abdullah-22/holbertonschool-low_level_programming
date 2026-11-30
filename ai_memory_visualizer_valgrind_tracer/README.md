# AI Memory Visualizer + Valgrind Tracer

Analysis of four C programs with intentional memory bugs: stack frames, heap ownership, aliasing, use-after-free, leaks, and a NULL-dereference crash.

## Reviewer guide (where to find each evaluation point)

| Evaluation point | Where |
|---|---|
| 1. Stack vs heap, lifetimes, ownership | analysis/memory_maps.md: Conventions, sections 1.2, 1.4, 2.2, 2.4, 3.2 |
| 2. Aliasing and dangling pointers | analysis/memory_maps.md section 2.3 (steps 3-6); analysis/valgrind_analysis.md section 2.4 |
| 3. Valgrind interpretation | analysis/valgrind_analysis.md sections 1.3-1.5 (leak), 2.3-2.5 (use-after-free) |
| 4. Crash root cause | analysis/crash_report.md sections 4 (causal chain) and 5 (why the access is invalid) |
| 5. Critical use of AI | memory_maps.md section 4; valgrind_analysis.md section 5; crash_report.md section 6 |

## Key findings in one line each

- stack_example: each recursion level uses its own 48-byte frame; locals die on return; 0 Valgrind errors.
- aliasing_example: b = a makes one heap block with two names; free(a) leaves b dangling; 3 use-after-free accesses (lines 42, 44, 45).
- heap_example: person_free_partial frees the Person but not its name, so the 6-byte name block is definitely lost (leak due to lost ownership).
- crash_example: allocate_numbers(0) returns NULL, main writes to it without checking, a write to unmapped address 0x0 gives SIGSEGV every run.

## AI mistakes found and corrected

- Claimed a use-after-free read "often prints 22": false with glibc, because free writes the tcache key over b[2] and b[3].
- Attributed the 5th allocation to C startup: it is the stdout buffer created by the first printf.
- Proposed "only request a positive size" as a crash fix: does not fix the unchecked NULL return.
