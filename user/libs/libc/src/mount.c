// mount.c
// last updated: 06/12/2026
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/syscall.h>
#include <triesta_types.h>
#include <unistd.h>
static void app_opt(char *dst, usize cap, const char *tok)
{
    if (!tok || !tok[0])
        return;
    usize cur = strlen(dst);
    usize tlen = strlen(tok);
    if (cur > 0 && cur + 1 + tlen < cap)
    {
        dst[cur++] = ',';
        dst[cur] = '\0';
    }
    if (cur + tlen < cap)
        memcpy(dst + cur, tok, tlen + 1);
}
int mount(const char *source, const char *target, const char *filesystemtype, unsigned long mountflags, const void *data)
{
    if (!target)
    {
        errno = EFAULT;
        return -1;
    }
    char spec[256];
    spec[0] = '\0';
    if (filesystemtype && filesystemtype[0])
        snprintf(spec, sizeof(spec), "%s", filesystemtype);
    else
        snprintf(spec, sizeof(spec), "auto");
    if (mountflags & MS_RDONLY)
        app_opt(spec, sizeof(spec), "ro");
    if (mountflags & MS_NOSUID)
        app_opt(spec, sizeof(spec), "nosuid");
    if (mountflags & MS_NODEV)
        app_opt(spec, sizeof(spec), "nodev");
    if (mountflags & MS_NOEXEC)
        app_opt(spec, sizeof(spec), "noexec");
    if (mountflags & MS_REMOUNT)
        app_opt(spec, sizeof(spec), "remount");
    if (data && ((const char *)data)[0])
        app_opt(spec, sizeof(spec), (const char *)data);
    i64 rc = syscall3(SYS_MOUNT, (i64)(source ? source : ""), (i64)target, (i64)spec);
    if (rc < 0)
    {
        errno = (int)(-rc);
        return -1;
    }
    return 0;
}
int umount2(const char *target, int flags)
{
    (void)flags;
    if (!target)
    {
        errno = EFAULT;
        return -1;
    }
    i64 rc = syscall1(SYS_UMOUNT, (i64)target);
    if (rc < 0)
    {
        errno = (int)(-rc);
        return -1;
    }
    return 0;
}
int umount(const char *target)
{
    return umount2(target, 0);
}

// end
