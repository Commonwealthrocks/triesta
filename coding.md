# **TriestaOS coding standard**
Coding rules for me to follow cause I will most likely try to stray
from them. The whole goal is keeping TriestaOS readable, consistent
and modular enough so I can push to Git without shame.

## **Scope n' 3rd code**
- Applies to all 1st party **C** / **C++** code under `krnl/` and `user/`.
- Third-party ports under `pkgs/` keep upstream style; only my Triesta
  glue headers and build integration follow this file's rules!
- When refactoring symbol names across a module; I review and approve
  public APIs, structs, enums, globals and static functions per
  subsystem after file splits are done. These will happen on only very rare occasions.

## **C Standard n' types**
- Dialect; `-std=gnu17` for both kernel and userspace.
- Short fixed-width typedefs everywhere...
  - `u8`, `u16`, `u32`, `u64` / `i8`, `i16`, `i32`, `i64`
  - `usize`, `isize`
  - `bool` (from `<stdbool.h>`)
- Plain `int` is reserved for negative `-err_*` status codes; `main()`,
  and simple loop indices.
- Struct tags are `snake_case` (never `PascalCase` like `struct Task`).
- `typedef struct foo foo;` is allowed if it cleans up call sites;
  pointer typedefs (`typedef struct foo *foo_ptr;`) are banned.

## **File headers, layout n' splitting**
- Every `.c` and `.h` file starts with this exact 2-line header using
  `dd/mm/yyyy` dates...
```c
// filename.c
// last updated: 17/11/2026
```
- Header guards use `#pragma once`.
- Include order...
  1. Own matching header (`"vfs_fd.h"`)
  2. Project headers (`"krnl/..."`)
  3. System/libc headers (`<stdbool.h>`)
- No strict line-count cap per file, but overloaded monoliths (ELF
  loader, VFS, procfs, socket/TCP, stdio, stdlib, terminal) should be
  split by single responsibility into focused files; for future thy.

## **Formatting n' whitespace**
- Braces; Allman style everywhere (functions, `if`, `else`, `for`,
  `while`, `struct`, `enum`).
- Indentation: 4 spaces (match standard VSCode Allman formatting).
- Line length: no hard limit; concise one-liners are fine when clear.
- Single-statement control flow may omit braces for clean 1-line
  early returns or `goto`s (`if (err < 0) return err;`).
- Pointers attach `*` to the name, never the type (`u8 *buf`,
  `char **argv`).
- No extra space after casts or `sizeof` (`(u64)addr`,
  `sizeof(struct vfs_node)`).

## **Naming n' underscore rules**
Everything in code is `snake_case`, except `#define` constants which
use `SCREAMING_SNAKE_CASE`. Abbreviations are welcome whenever natural
(`mk_`, `rm_`, `ctx`, `buf`, `len`, `sz`, `fd`, `idx`, `ptr`, `addr`).

Underscore positions tell you what an identifier is at a glance...
- `name` (no edge underscores); local variables, function parameters,
  struct / union / enum tags and standalone functions.
- `_name` (1 leading underscore); `enum` constants (`_page_size`,
  `_task_ready`), except `-err_*` error constants (`err_noent`,
  `err_nomem`).
- `name_` (1 trailing underscore); `struct` / `union` member fields
  (`task->pid_`, `node->is_dir_`).
- `name__` (2 trailing underscores); globals, file scope statics and
  locked functions or lock-protected values (`ticks__`, `pmm_lock__`,
  `reseed_csprng__()`).
- `module__action()` (double underscore separator); module scoped
  functions when module context is needed (`vfs__open()`,
  `pmm__alloc_page()`, or `pmm__alloc_page__()` when locked). When
  unambiguous (`mk_salt()`, `rm_task()`), drop the module prefix.

Standard action & parameter prefixes...
- Creating / constructing something: `mk_` (`mk_salt()`, `mk_task()`).
- Raw memory allocation: `malloc_` (`malloc_task()`, `malloc_node()`).
- Removing / destroying objects: `rm_` (`rm_task()`, `rm_node()`).
- Raw deallocation: `mfree_` (`mfree_page()`, `mfree_buf()`).
- Fetching / reading state: `fetch_` (`fetch_uid()`, `fetch_stat()`).
- Searching / lookup / matching: `grp_` (`grp_task()`, `grp_mount()`).
- Mutating state: `set_` (`set_euid()`, `set_umask()`).
- Booleans (variables, `field_`, and predicate functions): ALWAYS start
  with `is_`, `has_`, `can_`, `should_`, `was_` (`bool is_dir_;`,
  `bool is_root_uid(u32 uid)`).
- Output pointer arguments: prefix `out_` (`usize *out_len`).
- Unused parameters: silence explicitly with `(void)param;`.

## **Errors, assertionz n' security**
- Every error returns a negative `-err_*` constant (`-err_noent`,
  `-err_nomem`, `-err_perm`, `-err_inval`) mapped 1:1 to POSIX `errno`
  values so userspace / ports stay compatible.
- `kassert(cond)` is for impossible internal kernel invariant bugs
  (triggers `panic()`); untrusted caller/syscall arguments return
  `-err_inval` or `-err_fault` -> never `panic()`.
- Cleanup uses `goto cleanup;` / `goto out;` ladders at function end.
- Every password, key, salt intermediate, or secret buffer MUST be
  wiped with `explicit_bzero` / `memzero` before freeing or returning; true opsec.
- Mark caller must hold locking expectations with a `__` suffix on the
  function or value plus a `// locked [...] ->` comment hint.

## **Comments**
- `//` ONLY. No `/* ... */` blocks and no ASCII banner dividers (I don't do them either way).
- Place comments directly above the code or inline on the same line.
- Max 70 chars per comment line; wrap onto a new `//` line cleanly.
- Write dev comments in lowercase unless naming an acronym or proper
  noun (`Linux`, `Argon2id`, `AES`, `POSIX`, `QEMU`, `TriestaOS`).
- Swearing is allowed and encouraged ;)