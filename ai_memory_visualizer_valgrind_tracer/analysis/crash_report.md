# Crash Report — `crash_example`

## 1. Summary

| Item | Value |
|---|---|
| Program | `programs/crash_example.c` |
| Symptom | process killed by signal 11 (`SIGSEGV`), shell exit status 139 (128 + 11) |
| Faulting line | `crash_example.c:32` — `nums[0] = 42;` |
| Faulting access | **write** of 4 bytes (`int`) to address **`0x0`** |
| Root cause | the `NULL` return value of `allocate_numbers(0)` is used without being checked |
| UB category | **null pointer dereference** (C standard: undefined behaviour; CERT C **EXP34-C**: "Do not dereference null pointers") |
| Memory regions | pointer variable `nums` is on the **stack** (`main` frame); the address it holds (`0x0`) is **neither stack nor heap**; no heap block is involved |

## 2. Description of the crash

```
$ ./crash_example
crash_example: deterministic NULL dereference (segmentation fault)
  requesting n=0
Segmentation fault
$ echo $?
139
```

The third `printf` (line 34) never runs: the process is terminated at
line 32.

## 3. Evidence

### 3.1 Valgrind

```
Invalid write of size 4
   at 0x10928A: main (crash_example.c:32)
 Address 0x0 is not stack'd, malloc'd or (recently) free'd

Process terminating with default action of signal 11 (SIGSEGV)
 Access not within mapped region at address 0x0
   at 0x10928A: main (crash_example.c:32)
```

- `Invalid write of size 4`: the program **stores** one `int` (4 bytes).
- `Address 0x0`: the target address is `NULL`.
- `not stack'd, malloc'd or (recently) free'd`: the address does not belong
  to any stack frame, any heap block, or any recently freed block. So this
  is **not** a use-after-free or a heap overflow.
- `Access not within mapped region`: no memory page is mapped at `0x0`, so
  the CPU cannot complete the access.

### 3.2 gdb

```
Program received signal SIGSEGV, Segmentation fault.
0x000055555555528a in main () at crash_example.c:32
32          nums[0] = 42;
(gdb) print nums
$1 = (int *) 0x0
(gdb) x/i $pc
=> 0x55555555528a <main+85>:   movl   $0x2a,(%rax)
(gdb) info registers rax
rax            0x0
```

Disassembly of line 32:

```
mov    -0x8(%rbp),%rax     ; load nums (stack, main frame, rbp-8) into rax
movl   $0x2a,(%rax)        ; store 42 (0x2a) at address rax = 0  -> fault
```

The faulting instruction is the store of `42` through `rax`, and `rax` is `0`.

## 4. Root cause analysis — full causal chain

| Step | Line | What happens | Memory state |
|---|---|---|---|
| 1 | 24 | `int *nums = NULL;` | stack (`main`): `nums = 0x0` |
| 2 | 25 | `int n = 0;` | stack (`main`): `n = 0` |
| 3 | 30 | `allocate_numbers(0)` is called | new stack frame: `n = 0`, `arr = NULL`, `i = 0` |
| 4 | 9–10 | `if (n <= 0) return NULL;` is true | function returns **before** `malloc`; no heap block is created |
| 5 | 30 | return value stored: `nums = NULL` | `allocate_numbers` frame is popped; `nums` is still `0x0` |
| 6 | 30→32 | **no check** of `nums` | the error signal (`NULL`) is silently ignored ← **root cause** |
| 7 | 32 | `nums[0] = 42` means `*(nums + 0) = 42`, a write to address `0x0` | the CPU tries to write 4 bytes at address 0 |
| 8 | — | page 0 is not mapped; the MMU raises a page fault | kernel finds no valid mapping |
| 9 | — | kernel sends `SIGSEGV` to the process | default action: terminate (exit 139) |

**Root cause:** not "a bad pointer" in general, but a specific contract
violation. `allocate_numbers` documents failure by returning `NULL`
(both for `n <= 0` and for `malloc` failure), and `main` uses the result
without testing it. The segmentation fault (steps 8–9) is only the
**observable effect**; the defect is at step 6.

## 5. Why the memory access is invalid

1. **Language level:** `NULL` is guaranteed not to point to any object.
   Dereferencing it, for reading or writing, is undefined behaviour.
2. **System level (why it crashes reliably on Linux):** the lowest pages of
   every process's address space are never mapped. The kernel setting
   `vm.mmap_min_addr` forbids mapping them (65536 on default Ubuntu, 4096 in
   the analysis environment). Any access to address `0x0` therefore hits an
   unmapped page, the MMU raises a fault, and the kernel delivers `SIGSEGV`.
3. **Why it is deterministic:** `n` is the constant `0`, so the
   `n <= 0` branch is taken on **every** run, `nums` is **always** `NULL`,
   and the write **always** targets the same unmapped page. Unlike the
   use-after-free in `aliasing_example` (which silently returns garbage),
   this bug cannot "work by luck".

Note that `free(nums)` on line 36 would be harmless even with `nums == NULL`
(`free(NULL)` is defined to do nothing). It is never reached anyway.

## 6. Critique of the AI's explanation

The platform's AI assistant was given the code and asked for possible
causes and possible fixes.

### 6.1 Correct

| AI statement | Verdict |
|---|---|
| `allocate_numbers(0)` returns `NULL` immediately and `nums[0] = 42` dereferences it | **Correct**, matches Valgrind and gdb |
| No heap block is allocated because the function returns before `malloc` | **Correct for program data** (the only heap block in the process is glibc's 4096-byte `stdout` buffer, unrelated to the crash) |
| `nums` is a stack variable in `main` that gets `NULL` | **Correct** (gdb: `nums` is at `rbp-8` in `main`'s frame) |
| Fix: check whether `allocate_numbers` returned `NULL` before writing | **Correct**: this is the real fix |

### 6.2 Speculative or irrelevant: "Assuming allocation always succeeds"

Listed by the AI as a possible cause. In this program `malloc` is **never
called** (step 4), so allocation success or failure plays no role in this
crash. It is a general robustness concern, not a cause of the observed
fault. Listing it as a cause mixes a hypothetical scenario with the actual,
deterministic one.

### 6.3 Incorrect as a fix: "Make sure the caller only requests a positive size"

This hides the symptom for `n = 0` but does **not** remove the root cause.
With `n > 0`, `allocate_numbers` can **still** return `NULL` when `malloc`
fails, and `main` would still dereference it without checking. The defect
is the **unchecked return value** (step 6), not the value of `n`. Only the
`NULL` check fixes the root cause; a positive `n` is at most an additional
precondition.

### 6.4 Missing: the mechanism and the category

- The AI says the crash comes from "using a null pointer" but never explains
  **why** that produces `SIGSEGV`: address `0x0` lies in a page that is never
  mapped (`mmap_min_addr`), so the MMU faults and the kernel sends the
  signal (section 5).
- It does not state that the access is a **write** of 4 bytes, which is
  what Valgrind and the `movl $0x2a,(%rax)` instruction show.
- It does not name the category precisely: **null pointer dereference,
  undefined behaviour (CERT EXP34-C)**.

### 6.5 Inconsistent "AI critique" section in the AI's answer

The AI ended with: *"A superficial AI answer might say 'the crash is
caused by malloc failure', but that is incomplete here."* Yet its own
list of causes includes "Assuming allocation always succeeds", which is the
same `malloc`-failure idea it had just called incomplete (section 6.2).

## 7. Suggested fix (optional — not applied, the code was not modified)

```c
nums = allocate_numbers(n);
if (nums == NULL)
{
    fprintf(stderr, "allocate_numbers failed (n=%d)\n", n);
    return (1);
}

nums[0] = 42;
```

Every pointer returned by a function that can return `NULL` must be tested
**before the first dereference**. This covers both failure paths of
`allocate_numbers` (`n <= 0` and `malloc` failure).

## 8. AI usage log

| Step | Tool | Used for | Accepted as-is? |
|---|---|---|---|
| Causes and fixes | Holberton platform AI assistant | initial hypothesis of causes and fixes | Partially: core diagnosis kept; 1 speculative cause and 1 incomplete fix rejected (6.2, 6.3); mechanism and category added (6.4) |
| Structuring this report | LLM assistant (Claude) | first draft of the causal-chain table | No: verified with Valgrind, gdb (`print nums`, `x/i $pc`) and `objdump -d` |
