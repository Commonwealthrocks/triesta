// types.h
// last updated: 20/11/2026
#pragma once
#include <stdbool.h>
#include <triesta_types.h>
#ifdef __cplusplus
extern "C"
{
#endif
#define TIN_API_VERSION 0x00010000U
    typedef int tin_status;
    typedef u32 tin_handle;
    typedef u32 tin_rights;
#define TIN_HANDLE_INVALID 0U
#define TIN_MAX_HANDLES 1024U
#define TIN_WAIT_MAX 64U
#define TIN_CHAN_MAX_MSG 65536U
#define TIN_CHAN_MAX_HANDLES 16U
#define TIN_CHAN_MAX_QUEUE 64U
#define TIN_SLOT_MAX 32U
#define TIN_WAIT_FOREVER (~0ULL)
#define TIN_FLAG_NONBLOCK (1U << 0)
    enum
    {
        TIN_KIND_NONE = 0,
        TIN_KIND_FILE = 1,
        TIN_KIND_DIR = 2,
        TIN_KIND_SOCK = 3,
        TIN_KIND_PROC = 4,
        TIN_KIND_THREAD = 5,
        TIN_KIND_CHAN = 6,
        TIN_KIND_SHM = 7,
        TIN_KIND_EVENT = 8,
        TIN_KIND_TIMER = 9,
        TIN_KIND_BLK = 10,
        TIN_KIND_CON = 11
    };
    enum
    {
        TIN_RIGHT_READ = (1U << 0),
        TIN_RIGHT_WRITE = (1U << 1),
        TIN_RIGHT_SEEK = (1U << 2),
        TIN_RIGHT_STAT = (1U << 3),
        TIN_RIGHT_EXEC = (1U << 4),
        TIN_RIGHT_MAP_R = (1U << 5),
        TIN_RIGHT_MAP_W = (1U << 6),
        TIN_RIGHT_MAP_X = (1U << 7),
        TIN_RIGHT_LOOKUP = (1U << 8),
        TIN_RIGHT_CREATE = (1U << 9),
        TIN_RIGHT_UNLINK = (1U << 10),
        TIN_RIGHT_ADMIN = (1U << 11),
        TIN_RIGHT_CROSS_MOUNT = (1U << 12),
        TIN_RIGHT_DUP = (1U << 13),
        TIN_RIGHT_TRANSFER = (1U << 14),
        TIN_RIGHT_WAIT = (1U << 15),
        TIN_RIGHT_KILL = (1U << 16),
        TIN_RIGHT_SIGNAL = (1U << 17),
        TIN_RIGHT_ALL_VALID = ((1U << 18) - 1U)
    };
#ifdef __cplusplus
}
#endif

// end
