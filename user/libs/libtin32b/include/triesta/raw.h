// raw.h
// last updated: 24/11/2026
#pragma once
#include <triesta/types.h>
#ifdef __cplusplus
extern "C"
{
#endif
#define SYS_TIN_HANDLE_CLOSE 160
#define SYS_TIN_HANDLE_DUP 161
#define SYS_TIN_HANDLE_INFO 162
#define SYS_TIN_EVENT_CREATE 163
#define SYS_TIN_EVENT_SIGNAL 164
#define SYS_TIN_IO_READ 165
#define SYS_TIN_IO_WRITE 166
#define SYS_TIN_IO_PREAD 167
#define SYS_TIN_IO_PWRITE 168
#define SYS_TIN_PIPE_CREATE 169
#define SYS_TIN_FS_OPEN 170
#define SYS_TIN_FS_STAT 171
#define SYS_TIN_FS_READDIR 172
#define SYS_TIN_FS_MKDIR 173
#define SYS_TIN_FS_UNLINK 174
#define SYS_TIN_FS_RENAME 175
#define SYS_TIN_FS_LINK 176
#define SYS_TIN_FS_SYMLINK 177
#define SYS_TIN_FS_READLINK 178
#define SYS_TIN_FS_TRUNCATE 179
#define SYS_TIN_FS_SYNC 180
#define SYS_TIN_FS_CHMOD 181
#define SYS_TIN_FS_CHOWN 182
#define SYS_TIN_FS_CHFLAGS 183
#define SYS_TIN_FS_STATVFS 184
#define SYS_TIN_SYS_MOUNT 185
#define SYS_TIN_SYS_UMOUNT 186
#define SYS_TIN_CON_GET_MODE 187
#define SYS_TIN_CON_SET_MODE 188
#define SYS_TIN_CON_GET_SIZE 189
#define SYS_TIN_WAIT 190
#define SYS_TIN_EVENT_RESET 191
#define SYS_TIN_TIMER_CREATE 192
#define SYS_TIN_TIMER_SET 193
#define SYS_TIN_CHAN_CREATE 194
#define SYS_TIN_CHAN_SEND 195
#define SYS_TIN_CHAN_RECV 196
#define SYS_TIN_STARTINFO 197
#define SYS_TIN_PROC_SPAWN 198
#define SYS_TIN_PROC_EXIT 199
#define SYS_TIN_PROC_EXIT_CODE 200
#define SYS_TIN_PROC_KILL 201
#define SYS_TIN_PROC_SELF 202
#define SYS_TIN_PROC_LIST 203
#define SYS_TIN_THREAD_CREATE 204
#define SYS_TIN_SANDBOX_APPLY 205
#define SYS_TIN_RAND_FILL 206
#define SYS_TIN_BLK_ENUM 207
#define SYS_TIN_BLK_OPEN 208
#define SYS_TIN_BLK_SUBVIEW 209
#define SYS_TIN_BLK_INFO 210
#define SYS_TIN_BLK_READ 211
#define SYS_TIN_BLK_WRITE 212
#define SYS_TIN_BLK_FLUSH 213
#define SYS_TIN_BLK_RESCAN 214
#define SYS_TIN_NET_TCP_LISTEN 215
#define SYS_TIN_NET_TCP_ACCEPT 216
#define SYS_TIN_NET_TCP_CONNECT 217
#define SYS_TIN_NET_UDP_OPEN 218
#define SYS_TIN_NET_UDP_SENDTO 219
#define SYS_TIN_NET_UDP_RECVFROM 220
#define SYS_TIN_MEM_MAP 221
#define SYS_TIN_MEM_UNMAP 222
#define SYS_TIN_MEM_PROTECT 223
#define SYS_TIN_SHM_CREATE 224
#define SYS_TIN_SHM_SEAL 225
#define SYS_TIN_FUTEX_WAIT 226
#define SYS_TIN_FUTEX_WAKE 227
#define SYS_TIN_SYS_INFO 228
#define SYS_TIN_PROC_SIGNAL 229
    static inline i64 tin_raw_call3(i64 num, i64 arg1, i64 arg2, i64 arg3)
    {
        i64 ret;
        register i64 r1 __asm__("rdi") = arg1;
        register i64 r2 __asm__("rsi") = arg2;
        register i64 r3 __asm__("rdx") = arg3;
        __asm__ __volatile__("syscall" : "=a"(ret) : "a"(num), "r"(r1), "r"(r2), "r"(r3) : "rcx", "r11", "memory");
        return ret;
    }
    static inline i64 tin_raw_call2(i64 num, i64 arg1, i64 arg2)
    {
        return tin_raw_call3(num, arg1, arg2, 0);
    }
    static inline i64 tin_raw_call1(i64 num, i64 arg1)
    {
        return tin_raw_call3(num, arg1, 0, 0);
    }
#ifdef __cplusplus
}
#endif

// end