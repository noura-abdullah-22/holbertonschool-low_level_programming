# Memory Maps — Stack, Heap, Aliasing and Lifetimes

Programs analysed (from `programs/`):

| Program | Status in this task | Main memory topic |
|---|---|---|
| `stack_example.c` | mandatory | stack frames created and destroyed by recursion |
| `aliasing_example.c` | mandatory | two pointers to one heap block, use-after-free |
| `heap_example.c` | optional (included) | nested heap ownership, partial free |

Environment: Ubuntu, `gcc 13.3.0`, flags from the Makefile
(`-Wall -Wextra -Werror -pedantic -std=gnu89 -g`), x86-64.

> Addresses below come from one real run. They change on every run
> (ASLR), so the analysis relies on **differences between addresses**
> and on **which addresses are equal**, never on absolute values.

## Conventions

- **STACK** = automatic storage. A variable lives only while the function
  call that declared it is active. Its storage is reclaimed when that call
  returns (the stack pointer moves back up; nothing is "erased").
- **HEAP** = dynamic storage. A block lives from `malloc` until `free`,
  independent of any function call. Exactly one owner must call `free`.
- **STATIC / read-only** = string literals such as `"Alice"` and `"enter"`.
  They live for the whole program and are never freed.
- On x86-64 Linux the stack grows **toward lower addresses**: a deeper call
  has a smaller address.

---

## 1. `stack_example.c` — recursion and stack frames

### 1.1 Build and run

```
$ make stack_example
$ ./stack_example
stack_example: recursion and stack frames
[enter] depth=0
  &local_int=0x7ffd8c221224  p_local=0x7ffd8c221224  local_int=100
  local_buf=0x7ffd8c221230  local_buf[0]=A
  &marker=0x7ffd8c221274  marker=0
[enter] depth=1
  &local_int=0x7ffd8c2211f4  p_local=0x7ffd8c2211f4  local_int=101
  local_buf=0x7ffd8c221200  local_buf[0]=B
  &marker=0x7ffd8c221244  marker=10
[enter] depth=2
  ... marker at 0x7ffd8c221214 ...
[enter] depth=3
  ... marker at 0x7ffd8c2211e4 ...
[exit] depth=3   (same addresses as [enter] depth=3)
[exit] depth=2   (same addresses as [enter] depth=2)
[exit] depth=1   (same addresses as [enter] depth=1)
[exit] depth=0   (same addresses as [enter] depth=0)
```

### 1.2 What lives where

| Object | Region | Lifetime |
|---|---|---|
| `marker` (in `walk_stack`) | stack, `walk_stack` frame | one per recursion level; lives until that `walk_stack` call returns |
| `depth`, `max_depth` (params) | stack / registers, `walk_stack` frame | same as `marker` |
| `local_int`, `local_buf[16]`, `p_local` | stack, `dump_frame` frame | only during one `dump_frame` call |
| `label` (param) | stack, `dump_frame` frame | during the call; it **points to** a string literal |
| `"enter"`, `"exit"` | read-only data | whole program |

There is **no heap memory** in this program.

### 1.3 Frame size measured from the output

`&marker` at consecutive depths:

| depth | `&marker` | difference from previous |
|---|---|---|
| 0 | `0x...274` | — |
| 1 | `0x...244` | `-0x30` (48 bytes) |
| 2 | `0x...214` | `-0x30` |
| 3 | `0x...1e4` | `-0x30` |

Each recursive level of `walk_stack` uses exactly **48 bytes** of stack:
8 bytes return address + 8 bytes saved frame pointer + 32 bytes of locals
(`sub $0x20,%rsp` in the disassembly of `walk_stack`). The address goes
**down** with each level, which confirms the stack grows downward.

Inside one level, `dump_frame`'s `local_int` sits `0x50` (80) bytes below
that level's `marker`: the `dump_frame` frame is pushed **below** the
`walk_stack` frame that called it.

### 1.4 Step-by-step memory map

Higher addresses at the top. `X` = frame currently active.

**Step A — `main` calls `walk_stack(0, 3)` (line 35)**

```
STACK
+-------------------------------+
| main frame                    |
+-------------------------------+
| walk_stack(depth=0)           |  marker = 0   @ ...274
+-------------------------------+  <- X
```

**Step B — depth 0 calls `dump_frame("enter", 0)` (line 22)**

```
+-------------------------------+
| main                          |
| walk_stack(0)  marker=0       |  @ ...274
| dump_frame(0)                 |  <- X
|   local_int = 100   @ ...224  |
|   local_buf = "A"   @ ...230  |
|   p_local = ...224            |  p_local is an alias of &local_int
+-------------------------------+
```

`p_local` and `&local_int` print the **same address**: `p_local` is an
alias of a stack variable in the **same** frame, so it is valid for exactly
as long as `local_int` is.

**Step C — `dump_frame` returns (end of line 22)**

The `dump_frame(0)` frame is popped. `local_int`, `local_buf` and `p_local`
**no longer exist**. Their bytes are still physically in memory below the
stack pointer, but they are unowned and will be overwritten by the next call.

**Step D — recursion to the deepest point (line 26, three times)**

```
+----------------------------------+
| main                             |
| walk_stack(0)  marker=0   ...274 |
| walk_stack(1)  marker=10  ...244 |
| walk_stack(2)  marker=20  ...214 |
| walk_stack(3)  marker=30  ...1e4 |  <- X  (depth == max_depth: no more calls)
+----------------------------------+
```

Four `walk_stack` frames are alive at the same time. Each has its **own**
`marker`; they are four different variables that share a name.

**Step E — unwinding: `[exit]` lines (line 28) in order 3, 2, 1, 0**

When `walk_stack(3)` returns, its frame is popped and `walk_stack(2)` is
active again. Its `marker` (20) was never touched by the deeper calls,
because deeper calls only use addresses **below** it.

**Why `[exit]` shows the same addresses as `[enter]`:** the second
`dump_frame` call at a given depth is a **new** call, with a **new** frame.
It lands at the same address because the caller's stack pointer is the same
at line 22 and line 28. `local_int` shows `100 + depth` again because line 5
**re-initialises** it, not because the old value survived.

**Step F — `walk_stack(0)` returns to `main`, then `main` returns 0.**
All frames created by this program are gone.

### 1.5 Lifetime rule demonstrated

It would be a bug to return `p_local` or `local_buf` from `dump_frame`: the
caller would receive the address of a frame that has already been popped
(a dangling stack pointer). The program does not do this; it only uses those
addresses while the frame is alive.

---

## 2. `aliasing_example.c` — aliasing and use-after-free

### 2.1 Build note (real observation)

With `gcc 13` the Makefile **refuses to build** this program:

```
$ make aliasing_example
aliasing_example.c:42:36: error: pointer 'b' used after 'free' [-Werror=use-after-free]
aliasing_example.c:44:6:  error: pointer 'b' used after 'free' [-Werror=use-after-free]
aliasing_example.c:45:34: error: pointer 'b' used after 'free' [-Werror=use-after-free]
```

GCC 12+ includes `-Wuse-after-free` in `-Wall`, and `-Werror` turns it into
an error. The compiler already proves the bug statically: it knows `b`
has the same value as `a`, and `a` was passed to `free` at line 38.
To observe the runtime behaviour for this analysis it was built without
`-Werror`:

```
$ gcc -Wall -Wextra -pedantic -std=gnu89 -g -o aliasing_example aliasing_example.c
$ ./aliasing_example
aliasing_example: aliasing and use-after-free (Valgrind should report it)
  a=0x55f89fd252b0 b=0x55f89fd252b0 a[2]=22 b[2]=22
  after free(a): b=0x55f89fd252b0 (dangling)
  reading b[2]=-2060047082
  wrote b[3]=1234
```

Note that line 40 (printing the **value** of `b`) is not flagged: reading the
pointer itself is fine; only **dereferencing** it (lines 42, 44, 45) is
use-after-free.

### 2.2 What lives where

| Object | Region | Lifetime |
|---|---|---|
| `a`, `b`, `n` | stack, `main` frame | whole `main` call |
| `i`, `arr`, `n` (in `make_numbers`) | stack, `make_numbers` frame | only during `make_numbers` |
| 20-byte block (5 × `int`) | heap | from `malloc` (line 12) to `free(a)` (line 38) |

### 2.3 Step-by-step memory map

**Step 1 — line 30, inside `make_numbers(5)`, after line 17**

```
STACK                                  HEAP
main:          a = NULL                 +------------------------+
               b = NULL                 | 0x...2b0  (20 bytes)   |
               n = 5                    | [0]=0 [1]=11 [2]=22    |
make_numbers:  n = 5, i = 5             | [3]=33 [4]=44          |
               arr = 0x...2b0 --------> +------------------------+
```

Owner of the block: `arr` (local to `make_numbers`).

**Step 2 — `make_numbers` returns, `a = make_numbers(n)` (line 30)**

The `make_numbers` frame is popped: `arr`, `i` and its `n` no longer exist.
The **heap block survives** because heap lifetime is not tied to the frame.
The address is copied into `a`, so **ownership moves to `a`**.

```
main:  a = 0x...2b0 -------> [0 | 11 | 22 | 33 | 44]   (alive)
       b = NULL
```

**Step 3 — `b = a;` (line 34): aliasing**

Only the **address** is copied. No new memory is allocated.

```
main:  a = 0x...2b0 ---+
                       +--> [0 | 11 | 22 | 33 | 44]   one block, two names
       b = 0x...2b0 ---+
```

Line 36 prints the same address for `a` and `b`, and `a[2] == b[2] == 22`
because they read the **same** 4 bytes (offset 8 in the block).
Ownership is still a single owner: whoever frees through **either** name
frees the block for **both** names.

**Step 4 — `free(a);` (line 38)**

The block is returned to the allocator. Its lifetime ends here.

```
main:  a = 0x...2b0 ---+
                       +--> [ freed — not owned by the program ]
       b = 0x...2b0 ---+
```

`free` does **not** change `a` or `b`: both still hold `0x...2b0`.
Both are now **dangling pointers**. Line 40 proves this: it prints the old
address unchanged.

**Step 5 — `b[2]` read (line 42): invalid read of 4 bytes**

`b[2]` is the address `0x...2b0 + 8`. That address belongs to a freed block,
so reading it is **undefined behaviour**. In the normal run it printed
`-2060047082`, not `22`: `free` itself wrote glibc's tcache bookkeeping
into the first 16 bytes of the block, overwriting the old values
(see section 4.3).

**Step 6 — `b[3] = 1234;` (line 44): invalid write of 4 bytes**

Writes into memory the program no longer owns (offset 12 in the freed
block). It can corrupt the allocator's internal data or a future allocation.
Line 45 then **reads** it back: another invalid read. It shows `1234` only
because nothing reused those bytes in between, which is luck, not
correctness.

**Step 7 — `return 0;`**

No leak (the block was freed once), but there were 3 invalid accesses
(lines 42, 44, 45).

### 2.4 Correct ownership rule for this program

- `make_numbers` allocates and **transfers** ownership to its caller.
- `main` owns the block through `a`; `b` is only a **borrowed alias**.
- After `free(a)`, **every** alias must be treated as invalid:
  set `a = NULL; b = NULL;`, or do all reads/writes through `b` **before**
  the free.

---

## 3. `heap_example.c` (optional) — nested ownership and a partial free

### 3.1 Run

```
$ ./heap_example
heap_example: allocations and a deliberate leak
  alice=0x55e3345722b0 name=0x55e3345722d0 age=30
  bob=0x55e3345722f0 name=0x55e334572310 age=41
```

### 3.2 Memory map after line 52

```
STACK (main)                HEAP
alice = 0x...2b0 ------->  Person (16 bytes) { name = 0x...2d0 --+, age = 30 }
                                                                 +--> "Alice\0" (6 bytes)
bob   = 0x...2f0 ------->  Person (16 bytes) { name = 0x...310 --+, age = 41 }
                                                                 +--> "Bob\0"   (4 bytes)
```

Four heap blocks. Each `Person` **owns** its `name` block; `main` owns the
two `Person` blocks. Each `Person` is 16 bytes: 8 for `name`, 4 for `age`,
4 bytes of padding for alignment. The `Person` and its name are 0x20
(32) bytes apart because malloc adds its own header and rounds sizes up.

The string literals `"Alice"` and `"Bob"` are in read-only data; `person_new`
**copies** them into the heap, so the `Person` does not depend on the literal.

### 3.3 Freeing

| Line | Action | Result |
|---|---|---|
| 66 | `free(bob->name)` | `"Bob"` block freed; `bob` still valid |
| 67 | `free(bob)` | `Person` bob freed. Order is correct: the inner block is freed **before** the outer one, while `bob->name` could still be read. |
| 69 | `person_free_partial(alice)` | frees only the `Person`. `alice->name` (6 bytes) is never freed. |

After line 69 the **only** pointer to `"Alice\0"` was stored **inside** the
freed `Person`, so no live pointer reaches it: it is **definitely lost**.
Valgrind confirms: `6 bytes in 1 blocks are definitely lost ... person_new
(heap_example.c:21)`.

---

## 4. AI review: where the AI explanation was wrong, and how it was corrected

### 4.1 What was asked

The platform's AI assistant was given the core of `aliasing_example.c`
and asked for a step-by-step memory map and the value printed by `b[2]`
on line 42.

### 4.2 What the AI got right

- `a` and `b` hold the same address after line 34 (one block, two names).
- `free(a)` does not change `a` or `b`; both become dangling.
- Line 42 is a use-after-free read and line 44 a use-after-free write,
  both undefined behaviour.

### 4.3 Error 1 — "If the freed memory hasn't been reused yet, it often appears to print 22"

**AI claim (quoted):**
> "If the freed memory hasn't been reused yet, it often appears to print
> `22`, but that is not guaranteed."

**Why it is wrong / misleading:** this assumes `free` leaves the bytes of
the block untouched until a *later* allocation reuses them. That is false
for glibc. `free` itself writes into the block: a small freed chunk goes
into the **tcache**, and glibc stores its bookkeeping **inside the freed
user data**:

| Offset in block | `int` index | Overwritten by `free` with |
|---|---|---|
| 0–7 | `b[0]`, `b[1]` | `next` pointer of the tcache list (mangled by safe-linking) |
| 8–15 | `b[2]`, `b[3]` | `key` field: a random value used to detect double free |
| 16–19 | `b[4]` | untouched |

`b[2]` is at offset 8, exactly on the `key` field. So, in a normal run,
`b[2]` is **not** "often 22": it is **never** 22, even though nothing else
was allocated in between. It prints a different random number each run.

**Evidence:**

- Real run of `./aliasing_example`: `reading b[2]=-2060047082`.
- A test program printing all 5 elements right after `free`
  (glibc 2.39), two runs:

```
after free: [0]=1504678564 [1]=5 [2]=1848357393 [3]=-792985497 [4]=44
after free: [0]=1441529439 [1]=5 [2]=354058706  [3]=520539490  [4]=44
```

`[2]` and `[3]` change every run (random key), while `[4]` still holds `44`
because `free` did not touch offsets 16–19.

**Why the AI's claim *looked* true:** under Valgrind the program prints
`reading b[2]=22`. Valgrind replaces glibc's `malloc`/`free` with its own,
which does not write a tcache key into the block. So the observed value
depends on **which allocator is running**: one more reason the value of a
use-after-free read is meaningless.

**Correction:** the value printed at line 42 is unspecified (undefined
behaviour). On this system with glibc it is the low 32 bits of the
allocator's random tcache key, not the old data.

### 4.4 Error 2 — "It corrupts freed heap memory" (incomplete)

**AI claim (quoted):**
> "It corrupts freed heap memory and is undefined behavior."

**What was missing:** *which* memory and *what* the consequence is.
`b[3]` is offset 12, the upper half of the tcache `key`. Writing `1234`
there overwrites the allocator's own metadata. The `key` is what glibc
checks to detect a double free, so this write damages the allocator's
safety check. It does not crash here only because the program ends
right after.

**Correction:** line 44 is an invalid **write of size 4** into a freed
20-byte block, 12 bytes inside it (exactly what Valgrind reports:
`Address ... is 12 bytes inside a block of size 20 free'd`), and it
overwrites glibc's tcache metadata.

### 4.5 Error 3 — "it may print 22, or something else, or crash" (imprecise)

**Why imprecise:** a crash (segmentation fault) needs an access to an
**unmapped** page. `free` of a 20-byte block does not return the page to
the operating system: the page stays mapped as part of the heap. So
reading `b[2]` here does not crash; it silently returns garbage. That
is *more* dangerous, because the bug goes unnoticed in a normal run.

### 4.6 Omissions in the AI map

| Missing in AI output | Added in this analysis |
|---|---|
| The `make_numbers` frame (`n`, `i`, `arr`) is **destroyed** on return; only the heap block survives | Section 2.3, Step 2 |
| **Ownership** transfer: `arr` → `a`, and `b` is only a borrowed alias | Sections 2.3 and 2.4 |
| The compiler already detects this bug (`-Wuse-after-free` with gcc 12+) and the Makefile build fails | Section 2.1 |
| Printing the **pointer value** of `b` (line 40) is not a memory error; only **dereferencing** it is | Section 2.1 |

---

## 5. AI usage log

| Step | Tool | What it was used for | Accepted as-is? |
|---|---|---|---|
| Memory maps (sections 1–3) | LLM assistant (Claude) | first draft of the stack/heap diagrams | No: every address, offset and lifetime claim was checked against the real program output, the disassembly (`objdump -d`) and Valgrind |
| Section 4 | Holberton platform AI assistant | memory map and predicted value of `b[2]` for `aliasing_example.c` | No: 3 claims corrected with real runs and a test program |

All conclusions in this file were verified by running the programs, not by
trusting the AI text.
