# Tin32b API specification (v1.0)

`Tin32b` is the native, zero-POSIX, capability-based userspace ABI for TriestaOS (`x86_64`). POSIX compatibility (`libc.so` / `libc.a`, gated by `/System/Configuration/posix.ini`) coexists on top of shared kernel objects, while native programs (`asi.elf`, rescue utilities, installers, and sandboxed services) link solely against `libtin32b.a` and invoke `SYS_TIN_*` syscalls (`160..228`).

## **On image layout n' toolchain**
Native SDK files live under `/System/Libraries/tin32b/` (POSIX hardlinks are also exposed under `/System/Libraries/libc/` and `/System/POSIX/`)...
- `/System/Libraries/tin32b/docs/` -> architecture, rulebook and security specifications.
- `/System/Libraries/tin32b/include/triesta/*.h` -> modular public headers (umbrella: `<triesta/triesta.h>`).
- `/System/Libraries/tin32b/lib/` -> `libtin32b.a`, `tin_crt0.o`, `tin.ld`, and `tin_gcc.sh`.
- `/System/Libraries/tin32b/src/` -> Reference library & `crt` implementation sources.

Native binaries are strict static-PIE ELF executables (`ET_DYN` without `PT_INTERP`, linked with `-Bstatic -pie --no-dynamic-linker -z relro -z now -z noexecstack`); `tin_crt0.o` applies `R_X86_64_RELATIVE` relocations via `_DYNAMIC` and initializes `%fs:0x28` stack-canary TLS storage from `AT_RANDOM`.

## **Capabilities, handles n' quotas**

`typedef u32 tin_handle;` encodes `(u16 gen << 16) | (u16 idx)` in per-`task_vm` handle tables. Slot `0` / generation `0` (`TIN_HANDLE_INVALID`) is permanently invalid; closing increments generation tags so stale or double closed handles fail with `-err_badf`.
| Limit | Constant | Value |
|---|---|---|
| Per-`task_vm` handle capacity | `TIN_MAX_HANDLES` | `1024` (starts at `64`) |
| Max wait set size | `TIN_WAIT_MAX` | `64` |
| Channel max message | `TIN_CHAN_MAX_MSG` | `65536` bytes (`64 KiB`) |
| Channel max handles / msgs | `TIN_CHAN_MAX_HANDLES` | `16` |
| Channel queue depth | `TIN_CHAN_MAX_QUEUE` | `64` messages |
| Spawn inherit slots | `TIN_SLOT_MAX` | `32` (`0=in, 1=out, 2=err, 3=cwd, 4=root`) |
| Spawn argv / env blobs | `TIN_ABI_MAX_BLOB` | `262144` bytes (`256 KiB`), `<= 4096` args |

**Object kinds (`TIN_KIND_*`)** -> `FILE`, `DIR`, `SOCK`, `PROC`, `THREAD`, `CHAN`, `SHM`, `EVENT`, `TIMER`, `BLK`, `CON`.

**Rights (`TIN_RIGHT_*`)** -> `READ`, `WRITE`, `SEEK`, `STAT`, `EXEC`, `MAP_R`, `MAP_W`, `MAP_X`, `LOOKUP`, `CREATE`, `UNLINK`, `ADMIN`, `CROSS_MOUNT`, `DUP`, `TRANSFER`, `WAIT`, `KILL`, `SIGNAL`; `tin_handle_dup(h, rights, &out_h)` can only narrow existing rights (`(new and old) == new`).

## **Public headers** (`<triesta/*.h>`)

- **`<triesta/types.h>`** -> fixed-width types (`u8`..`u64`, `i8`..`i64`, `usize`, `isize`, `tin_status`, `tin_handle`, `tin_rights`), `TIN_API_VERSION` (`0x00010000U`), `-err_*` negative return codes. Zero global `errno`.
- **`<triesta/handle.h>`** -> `tin_handle_close`, `tin_handle_dup`, `tin_handle_info`.
- **`<triesta/path.h>`** -> userland hybrid canonicalizer (`/` `<->` `\`, `C:` mapped to `/` unless `TIN_PATH_RAW` is set): `tin_path_resolve`, `tin_path_join`, `tin_path_split`, `tin_path_is_abs`, `tin_path_to_dos`, `tin_path_to_posix`.
- **`<triesta/io.h>`** -> `tin_io_read`, `tin_io_write`, `tin_io_pread`, `tin_io_pwrite`, `tin_pipe_create`.
- **`<triesta/fs.h>`** -> Beneath directory capability VFS (`tin_fs_open`, `tin_fs_open_abs`, `tin_fs_stat`, `tin_fs_statvfs`, `tin_fs_readdir`, `tin_fs_mkdir`, `tin_fs_unlink`, `tin_fs_rename`, `tin_fs_link`, `tin_fs_symlink`, `tin_fs_readlink`, `tin_fs_truncate`, `tin_fs_sync`, `tin_fs_chmod`, `tin_fs_chown`, `tin_fs_chflags`, `tin_file_read_all_abs`, `tin_file_write_all_abs`).
- **`<triesta/console.h>`** -> `tin_con_get_mode`, `tin_con_set_mode` (`TIN_CON_CANON`, `TIN_CON_ECHO`, `TIN_CON_SIG`, `TIN_CON_OPOST`), `tin_con_get_size`.
- **`<triesta/proc.h>`** -> `tin_startinfo_get`, `tin_proc_spawn`, `tin_proc_exit`, `tin_proc_exit_code`, `tin_proc_kill`, `tin_proc_self`, `tin_proc_list`, `tin_thread_create`.
- **`<triesta/chan.h>`** -> `tin_chan_create`, `tin_chan_send`, `tin_chan_recv` (explicit msg boundaries, capability passing, peer cycle detection).
- **`<triesta/wait.h>`** -> `tin_wait` (`TIN_WAIT_FOREVER` or ns timeout; `0` polls), `tin_event_create`/`signal`/`reset`, `tin_timer_create`/`set`.
- **`<triesta/sandbox.h>`**: `tin_sandbox_apply`, `tin_rand_fill`, `TIN_PROFILE_*`, `TIN_PROFILE(mask)` `.note.triesta.profile` ELF note macro.
- **`<triesta/blk.h>`** -> `tin_blk_enum`, `tin_blk_open`, `tin_blk_subview` (LBA-windowed partition / extent handel), `tin_blk_info`, `tin_blk_read`, `tin_blk_write`, `tin_blk_flush`, `tin_blk_rescan`.
- **`<triesta/net.h>`** -> `tin_net_tcp_listen`, `tin_net_tcp_accept`, `tin_net_tcp_connect`, `tin_net_udp_open`, `tin_net_udp_sendto`, `tin_net_udp_recvfrom`.
- **`<triesta/mem.h>`** -> `tin_mem_map` (`TIN_MEM_PRIVATE` / `TIN_MEM_SHARED`), `tin_mem_unmap`, `tin_mem_protect`, `tin_shm_create`, `tin_shm_seal`.
- **`<triesta/sync.h>`** -> `tin_futex_wait`, `tin_futex_wake`.
- **`<triesta/sys.h>`** -> `tin_sys_info` (read only mapped kernel info page), `tin_sys_mono_ns` and `tin_sys_realtime_ns` (zero syscall RDTSC-based reads), `tin_sys_mount`, `tin_sys_umount`.
- **`<triesta/raw.h>`** -> `SYS_TIN_*` numbers (`160..228`) and inline `tin_raw_call*` stubs.