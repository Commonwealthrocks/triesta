# **Tin32b API rulebook**

This rulebook applies to all `krnl/tin/` / `user/libs/libtin32b/` and native **Triesta** system code alongside `coding.md`.

## **Layer naming split**

- **Kernel internals (`krnl/tin/`) n' library internals (`user/libs/libtin32b/src/*.c`)**...
  Follow `coding.md`; `module__action()` (`snake_case` with double underscore), `_enum_value`, trailing `_` on struct/union fields (`field_`), `global__` suffix on static/global symbols, Allman braces, 4-space indentation, `// filename` + `// last updated: DD/MM/YYYY` header  and trailing `// end`.
- **Public `<triesta/*.h>` API surface**...
  - Functions -> `tin_<sub>_<verb>()` (ex. `tin_fs_open`, `tin_blk_subview`, `tin_shm_seal`).
  - Types-> `tin_<name>` without `_t` suffix (ex. `tin_handle`, `tin_status`, `tin_startinfo`).
  - Struct fields -> trailing `_` (ex. `size_`, `rights_`, `slots_`).
  - Macros and constants -> `TIN_<SUB>_<NAME>`.

## **ABI stability n' validation rules**

1. **Explicit lengths**: pass `(const char *ptr, usize len)` on all string arguments across syscall boundaries; do not rely on unchecked `strlen` in user buffers.
2. **Extensible request structs**: structs passed across `SYS_TIN_*` carry `usize size_` as their first member. The kernel copies them once via `uaccess__copy_ext()` (`min(size_, sizeof(kstruct))`, zero-extending missing tail fields and rejecting `size_ > 4096`). Never re-read user structs after validation (no TOCTOU).
3. **Strict flag n' handle rejection**...
   - Unknown flag bits always fail with `-err_inval` (never masked or ignored).
   - Stale generation tags, `TIN_HANDLE_INVALID` (`0`), wrong object kinds return `-err_badf`.
   - Insufficient handle rights return `-err_perm`.
4. **No ambient global state in `libtin32b`**...
   - Functions return `tin_status` (`0` or negative `-err_*`); never set global `errno`.
   - All `libtin32b` objects compile with `-fPIC` so `libtin32b.a` links cleanly into `-Bstatic -pie` binaries without `DT_TEXTREL`.
5. **Path handling boundary**...
   - Use `<triesta/path.h>` (`tin_path_resolve`) for `C:\` `<->` `/` normalization in userspace; keep kernel syscalls strictly relative to `dir` capability handles (`/` only allowed on a root handle).
   - Legacy DOS device names (`NUL`, `CON`, `COM*`) belong strictly to the POSIX compatibility layer, not `Tin32b`.
6. **File headers n' layout**...
   - Never create Windows-reserved filenames such as `con.h` (use `console.h`).
   - Place public SDK headers under `/System/Libraries/tin32b/include/triesta/`, libraries & scripts under `/System/Libraries/tin32b/lib/`, documentation under `/System/Libraries/tin32b/docs/`, and sources under `/System/Libraries/tin32b/src/`.