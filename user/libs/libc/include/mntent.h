// mntent.h
// last updated: 06/12/2026
#pragma once
#include <stdio.h>
#define _PATH_MOUNTED "/proc/mounts"
#define _PATH_MNTTAB "/etc/fstab"
#define MOUNTED _PATH_MOUNTED
#define MNTTAB _PATH_MNTTAB
#define MNTTYPE_IGNORE "ignore"
#define MNTTYPE_NFS "nfs"
#define MNTTYPE_SWAP "swap"
#define MNTOPT_DEFAULTS "defaults"
#define MNTOPT_RO "ro"
#define MNTOPT_RW "rw"
#define MNTOPT_SUID "suid"
#define MNTOPT_NOSUID "nosuid"
#define MNTOPT_NOAUTO "noauto"
struct mntent
{
    char *mnt_fsname;
    char *mnt_dir;
    char *mnt_type;
    char *mnt_opts;
    int mnt_freq;
    int mnt_passno;
};
#ifdef __cplusplus
extern "C"
{
#endif
    FILE *setmntent(const char *filename, const char *type);
    struct mntent *getmntent(FILE *stream);
    struct mntent *getmntent_r(FILE *stream, struct mntent *mntbuf, char *buf, int buflen);
    int addmntent(FILE *stream, const struct mntent *mnt);
    int endmntent(FILE *stream);
    char *hasmntopt(const struct mntent *mnt, const char *opt);
#ifdef __cplusplus
}
#endif

// end
