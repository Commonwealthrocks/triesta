// loop.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
#include "drivers/dev_lock.h"
#include "fs/vfs.h"
#define MAX_LOOP_DEVICES 8
struct loop_dev
{
    bool is_active_;
    int minor_;
    bool is_ro_;
    char backing_file_[256];
    struct vfs_node *backing_node_;
    u64 sz_;
    struct dev_lock lock_;
};
#ifdef __cplusplus
extern "C"
{
#endif
    void loop__init(void);
    int loop__attach(int minor, const char *file_path);
    int loop__detach(int minor);
    int loop__read(int minor, u64 off, u8 *buf, u32 sz);
    int loop__write(int minor, u64 off, const u8 *buf, u32 sz);
    int loop__fetch_sz(int minor, u64 *out_sz);
    bool is_loop_active(int minor);
    void loop__cleanup_task(int pid);
#ifdef __cplusplus
}
#endif

// end