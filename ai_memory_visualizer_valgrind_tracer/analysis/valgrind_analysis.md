# Valgrind Analysis — From Diagnostics to Memory Misuse

## 0. Method

Command used for every program:

```
valgrind --leak-check=full --show-leak-kinds=all --track-origins=yes -s ./<program>
```

| Flag | Why |
|---|---|
| `--leak-check=full` | list every leaked block with the stack trace of its allocation |
| `--show-leak-kinds=all` | also show "still reachable" / "possibly lost", not only definite leaks |
| `--track-origins=yes` | if an uninitialised value is used, show where it came from |
| `-s` | print the full error list in the summary |

Environment: Ubuntu, gcc 13.3.0, Valgrind 3.22.0, glibc 2.39, x86-64.
Programs built with `-g` so Valgrind can print file names and line numbers.
`aliasing_example` was built without `-Werror` because gcc 13 refuses to
compile it (see `memory_maps.md`, section 2.1).

### Summary of findings

| Program | Errors | Leaks | Uninitialised reads |
|---|---|---|---|
| `stack_example` | 0 | 0 | 0 |
| `heap_example` | 1 (leak) | 6 bytes definitely lost | 0 |
| `aliasing_example` | 3 (2 invalid reads, 1 invalid write) | 0 | 0 |

---

## 1. `heap_example` — leak due to lost ownership

### 1.1 Valgrind output

```
heap_example: allocations and a deliberate leak
  alice=0x4a7f080 name=0x4a7f0d0 age=30
  bob=0x4a7f120 name=0x4a7f170 age=41

HEAP SUMMARY:
    in use at exit: 6 bytes in 1 blocks
  total heap usage: 5 allocs, 4 frees, 4,138 bytes allocated

6 bytes in 1 blocks are definitely lost in loss record 1 of 1
   at 0x4846828: malloc (vgpreload_memcheck-amd64-linux.so)
   by 0x109211: person_new (heap_example.c:21)
   by 0x1092FA: main (heap_example.c:51)

LEAK SUMMARY:
   definitely lost: 6 bytes in 1 blocks
   indirectly lost: 0 bytes in 0 blocks
     possibly lost: 0 bytes in 0 blocks
   still reachable: 0 bytes in 0 blocks

ERROR SUMMARY: 1 errors from 1 contexts
```

### 1.2 Accounting for every allocation

| # | Line | Object | Size | Freed by | Status at exit |
|---|---|---|---|---|---|
| 1 | 14 (via 51) | `Person` alice | 16 | line 69 (`person_free_partial`) | freed |
| 2 | 21 (via 51) | `"Alice\0"` buffer | 6 | **nobody** | **leaked** |
| 3 | 14 (via 52) | `Person` bob | 16 | line 67 | freed |
| 4 | 21 (via 52) | `"Bob\0"` buffer | 4 | line 66 | freed |
| 5 | 49 (`printf`) | `stdout` buffer (inside glibc) | 4096 | glibc at exit | freed |

Check: 16 + 6 + 16 + 4 + 4096 = **4,138 bytes** and 5 allocs, exactly the
numbers in `total heap usage`. 4 frees = blocks 1, 3, 4 and 5.

`Person` is 16 bytes, not 12: `char *name` (8) + `int age` (4) + 4 bytes of
padding so the struct size is a multiple of 8 (pointer alignment).

### 1.3 Classification

- **Type:** memory leak, category **definitely lost**.
- **Object:** the 6-byte heap buffer holding `"Alice\0"`, allocated at
  `heap_example.c:21` during the call `person_new("Alice", 30)` at line 51.
- **Misuse:** leak due to **lost ownership**.

### 1.4 Causal chain

1. Line 21: `p->name = malloc(len + 1)` creates the 6-byte block. Its **only**
   pointer is stored in the field `name` **inside** the `Person` block.
   Ownership: `Person` alice owns `"Alice\0"`; `main` owns `Person` alice.
2. Line 69: `person_free_partial(alice)` calls `free(p)` on the `Person`
   only. It never calls `free(p->name)`.
3. Freeing the `Person` destroys the only place where the address of the
   6-byte block was stored. From this point no live pointer, on the stack, in
   registers or in any allocated block, contains that address.
4. At exit, Memcheck scans the roots (stack, registers, globals) and every
   **still-allocated** block. Freed blocks are **not** scanned. It finds no
   pointer to the 6-byte block, so it is **definitely lost**.

### 1.5 Why "definitely" and not "indirectly" lost

Valgrind's definitions:

- **definitely lost**: no pointer to the block can be found anywhere.
- **indirectly lost**: the only pointers to the block are inside *other
  leaked blocks*.

If the `Person` alice had **also** been leaked (never freed), the report
would be: 16 bytes definitely lost (the `Person`) + 6 bytes **indirectly**
lost (the name, reachable only through the leaked `Person`).
Here the `Person` was **freed**, so it is no longer a block Valgrind tracks
as leaked or scans for pointers. Nothing points to the name: definitely lost.

### 1.6 Why the fix must respect order

The correct destructor frees the **inner** block first:

```c
free(p->name);
free(p);
```

Reversing the order (`free(p); free(p->name);`) would turn the leak into a
**use-after-free**: reading `p->name` after `p` was freed is an invalid read
of size 8 inside a freed 16-byte block.

---

## 2. `aliasing_example` — use-after-free through an alias

### 2.1 Valgrind output (3 errors)

```
Invalid read of size 4
   at 0x1092F5: main (aliasing_example.c:42)
 Address 0x4a7f088 is 8 bytes inside a block of size 20 free'd
   at 0x484988F: free
   by 0x1092D1: main (aliasing_example.c:38)
 Block was alloc'd at
   at 0x4846828: malloc
   by 0x1091E4: make_numbers (aliasing_example.c:12)
   by 0x109272: main (aliasing_example.c:30)

Invalid write of size 4
   at 0x109315: main (aliasing_example.c:44)
 Address 0x4a7f08c is 12 bytes inside a block of size 20 free'd
   (same free at line 38, same malloc at line 12)

Invalid read of size 4
   at 0x109323: main (aliasing_example.c:45)
 Address 0x4a7f08c is 12 bytes inside a block of size 20 free'd
   (same free at line 38, same malloc at line 12)

HEAP SUMMARY:
    in use at exit: 0 bytes in 0 blocks
All heap blocks were freed -- no leaks are possible
ERROR SUMMARY: 3 errors from 3 contexts
```

### 2.2 The memory object involved

One heap block of **20 bytes** (`5 * sizeof(int)`), allocated at line 12
inside `make_numbers`, returned to `main` and stored in `a` (line 30), then
**aliased** by `b = a` (line 34). `a` and `b` are two stack variables holding
the **same** address. The block's lifetime ends at line 38, `free(a)`.

### 2.3 How to read each part of a Valgrind error

| Part of the message | Meaning |
|---|---|
| `Invalid read of size 4` | the program read 4 bytes (one `int`) it was not allowed to read |
| `at ... main (aliasing_example.c:42)` | the instruction that did the access |
| `8 bytes inside a block of size 20` | the address is offset 8 from the block start, so `b[2]` (2 × 4 bytes) |
| `free'd ... (aliasing_example.c:38)` | the block's lifetime already ended there |
| `Block was alloc'd at ... :12` | where the block was born |

### 2.4 Error by error

| # | Line | Code | Valgrind type | Offset | Element | Classification |
|---|---|---|---|---|---|---|
| 1 | 42 | `printf(..., b[2])` | Invalid read, size 4 | 8 | `b[2]` | use-after-free (read through dangling alias) |
| 2 | 44 | `b[3] = 1234` | Invalid write, size 4 | 12 | `b[3]` | use-after-free (write through dangling alias) |
| 3 | 45 | `printf(..., b[3])` | Invalid read, size 4 | 12 | `b[3]` | use-after-free (read through dangling alias) |

**Lifetime violation (same for all 3):** `free(a)` ends the lifetime of the
block, but `free` cannot know that `b` holds the same address. `b` is not
updated (C never changes a pointer's value on `free`), so `b` becomes a
**dangling pointer**. Every dereference of `b` after line 38 accesses memory
the program no longer owns.

**What is *not* an error:** line 40 prints the **value** of `b` (the address
itself). Valgrind does not report it, because no memory is accessed through
`b` there. Only dereferencing (`b[i]`) is invalid.

### 2.5 Why there is no leak

The block was allocated once and freed once (through `a`). The bug is not a
missing `free` but accesses **after** the `free`. "No leaks are possible"
and "3 errors" are both true at the same time.

### 2.6 Valgrind changes what the program prints

Under Valgrind, line 42 printed `reading b[2]=22`. Without Valgrind it
printed a random number (`-2060047082`). Valgrind replaces glibc's allocator
and does not write glibc's tcache metadata into freed blocks, so the old
value stays visible. The printed value is therefore **not** evidence that
the read was safe. See `memory_maps.md`, section 4.3.

---

## 3. `stack_example` — clean

```
total heap usage: 1 allocs, 1 frees, 4,096 bytes allocated
ERROR SUMMARY: 0 errors from 0 contexts
```

The single allocation is glibc's `stdout` buffer (first `printf`). All
other objects are on the stack, and Memcheck checks stack accesses only for
uninitialised values, of which there are none (`local_buf[0]` and
`local_buf[1]` are written before being read, and only `local_buf[0]` is
printed).

---

## 4. Uninitialised memory

None of the three programs triggered `Conditional jump or move depends on
uninitialised value(s)` or `Use of uninitialised value`, even with
`--track-origins=yes`. Every variable that is read was written first:
`arr[i]` (loop at line 16 of `aliasing_example.c`), `p->name[i]` and
`p->age` in `heap_example.c`, `local_int` and `local_buf[0]` in
`stack_example.c`.

---

## 5. AI review: where the AI interpretation was wrong

The platform's AI assistant was given the `heap_example` code and its
Valgrind output and asked to explain the leak classification and the
5 allocations.

### 5.1 What the AI got right

- The leaked block is `alice->name`, 6 bytes (`"Alice"` + `'\0'`).
- `person_free_partial` frees only the `Person`, never `p->name`.
- Bob is not leaked: both of his blocks are freed.
- "Definitely lost" (not "indirectly") because the parent `Person` was
  freed, so the name is not reachable through a *leaked* block.

### 5.2 Error 1 — the 5th allocation "from the C runtime/startup"

**AI claim (quoted):**
> "Plus 1 more allocation from the C runtime/startup or I/O setup, which
> Valgrind often counts in total heap usage but which is unrelated to your
> leak. So the '5 allocs' is not all from your own lines of code."

**Why it is incorrect:** it is not startup and not "often". It is one
specific, deterministic allocation **caused by the program's own code**:
the first `printf` (line 49) makes glibc allocate the 4096-byte buffer
for `stdout`.

**Evidence (tested):**

| Test program | `total heap usage` |
|---|---|
| `malloc(6); free(p);` and **no** `printf` | 1 allocs, 6 bytes: no hidden startup allocation |
| only `printf("hi\n");` | 1 allocs, **4,096** bytes |
| `heap_example` | 5 allocs, **4,138** bytes = 4096 + 16 + 6 + 16 + 4 |

If the runtime allocated something at startup, the first test would show
2 allocs. It shows 1. The byte total also matches exactly only when the
4096-byte `stdout` buffer is counted.

### 5.3 Error 2 — "the pointer to `alice->name` is never freed" (wrong terminology)

**AI claim (quoted):**
> "That means the pointer to `alice->name` is never freed, and the last
> reachable pointer to that block is gone."

**Why it is imprecise:** `free` releases **blocks**, not pointers. The
pointer `alice->name` (8 bytes inside the `Person`) *was* released, together
with the `Person` block at line 69. What was never freed is the **6-byte
block that pointer referred to**. The AI also does not say **when** the
last pointer disappears: it is exactly at line 69, because the only copy of
the address lived inside the block being freed.

**Correction:** "The 6-byte block allocated at line 21 is never freed. Its
only reference was the `name` field inside `Person` alice, and that field
ceased to exist when the `Person` block was freed at line 69. This is a
leak due to lost ownership."

### 5.4 Omission — the fix order

The AI explained the leak but did not mention that the fix must free
`p->name` **before** `p`. Freeing in the wrong order would replace a leak
with a use-after-free (see section 1.6). An analysis that only says "also
free the name" is incomplete.

---

## 6. AI usage log

| Step | Tool | Used for | Accepted as-is? |
|---|---|---|---|
| Interpreting `heap_example` output | Holberton platform AI assistant | leak classification and allocation count | Partially: 2 claims corrected (5.2, 5.3), 1 omission added (5.4) |
| Structuring this document | LLM assistant (Claude) | first draft of the tables | No: every number checked against real Valgrind runs and test programs |
