# **Tin32b security**

`Tin32b` replaces implicit global authority with explicit kernel capabilities while preserving defense in depth with **Triesta** `pledge` profiles and memory protections.

## **Capability confinement (`slots_[4] == 0`)**

- Every process spawned via `tin_proc_spawn(exe_h, opts, &out_proc)` receives an explicit inherit array (`opts->inherit_`, max `TIN_SLOT_MAX = 32` slots); unlisted slots stay as `TIN_HANDLE_INVALID` (`0`).
- **Rootless sandboxing** -> omitting slot `4` (`slots_[4] == 0`) leaves a child with zero ambient filesystem root. Only explicit directory, file, block subview, or channel handles provided by its launcher are reachable.
- **Directory confinement** -> all VFS lookups (`tin_fs_open`, `mkdir`, `unlink`, `rename`, `link`, `symlink`, `readlink`) resolve strictly beneath the supplied `dir` handle...
  - `..` cannot escape above `dir`.
  - Symlinks escaping outside the confined `dir` subtree are rejected (`-err_acces` / `-err_perm`).
  - Mount boundaries cannot be crossed without `TIN_RIGHT_CROSS_MOUNT` (omitted from unprivileged scoped handles).
- **Attenuation** -> `tin_handle_dup` and `tin_proc_spawn` inherit entries can only narrow `TIN_RIGHT_*` bits (`(new & old) == new`).
- **Handle passing (`<triesta/chan.h>`)** -> sending a handle through a channel transfers only the held object reference and rights if `TIN_RIGHT_TRANSFER` is set; direct or transitive channel peer loops (sending an endpoint into its own peer queue) are rejected to prevent reference cycles.

## **Native profiles n' coexistence with `posix.ini`**

- Under `allow_unprivileged=0` in `/System/Configuration/posix.ini`, POSIX-only syscalls (`fork`, `execve`, `socket`, `sigaction`, `fcntl`, etc.) are blocked unless authorized by `[omission_zone]` or root.
- *Pure `Tin32b` static-PIE binaries do not require `[omission_zone]` entries*, even when `allow_unprivileged=0` is enforced.
- Programs may (or will `¯\_(ツ)_/¯`) embed a `.note.triesta.profile` ELF note via `TIN_PROFILE(mask)` (`TIN_PROFILE_STDIO`..`TIN_PROFILE_CONFIG`) and drpo privileges further via `tin_sandbox_apply(mask)`.
- Profile calculation on `tin_proc_spawn` is *intersection-only*...
  `effective = parent_profile & elf_note_profile & spawn_opts.profile_` (and any `[omission_zone]` rule when present). Notes and child options can only restrict authority, never expand it.

---

## 3. Block Subviews, Sealed SHM & `W^X` Policy

- **Partition/Extent LBA Windows** -> `tin_blk_subview(blk_h, start_lba, sect_cnt, rights, &sub_h)` creates a capability handle permanently confined to `[start_lba, start_lba + sect_cnt)`. Out-of-bounds reads, writes, or larger child subviews fail with `-err_inval`. Raw device access requires root or explicit block capability inheritance.
- **`W^X` Memory Invariant**...
  - `TIN_PROT_WRITE | TIN_PROT_EXEC` is always rejected (`-err_inval`).
  - `tin_mem_protect` permits `RW -> RX` transitions *only* on private anonymous mappings (`TIN_MEM_PRIVATE`); `RX -> RW` transitions are permanently forbidden (`-err_perm`).
  - Shared memory (`TIN_MEM_SHARED`) is strictly non-executable (`-err_perm` if `TIN_PROT_EXEC` is requested) and respects `TIN_RIGHT_MAP_R` / `TIN_RIGHT_MAP_W`.
  - The mapped sysinfo page (`tin_sys_info()`) is permanently read-only and non-executable across every `task_vm`.
- **Sealable SHM (`tin_shm_seal`)**...
  - Fails with `-err_busy` if any writable mapping (`TIN_PROT_WRITE`) of the SHM object is currently active anywhere.
  - Once sealed, subsequent writable maps or read-only-2-writable protection transitions fail permanently (`-err_perm`), even when handles are transferred across IPC channels.