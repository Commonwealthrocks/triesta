// mount.h
// last updated: 06/12/2026
#pragma once
#define MS_RDONLY 1UL
#define MS_NOSUID 2UL
#define MS_NODEV 4UL
#define MS_NOEXEC 8UL
#define MS_SYNCHRONOUS 16UL
#define MS_REMOUNT 32UL
#define MNT_FORCE 1
#define MNT_DETACH 2
#define MNT_EXPIRE 4
#ifdef __cplusplus
extern "C"
{
#endif
    int mount(const char *source, const char *target, const char *filesystemtype, unsigned long mountflags, const void *data);
    int umount(const char *target);
    int umount2(const char *target, int flags);
#ifdef __cplusplus
}
#endif

// end
