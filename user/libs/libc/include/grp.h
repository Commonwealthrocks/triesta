// grp.h
// last updated: 27/11/2026
#pragma once
#include <stddef.h>
#include <sys/types.h>
struct group
{
    char *gr_name;
    char *gr_passwd;
    gid_t gr_gid;
    char **gr_mem;
};
#ifdef __cplusplus
extern "C"
{
#endif
    struct group *getgrnam(const char *name);
    struct group *getgrgid(gid_t gid);
    int getgrnam_r(const char *name, struct group *grp, char *buf, size_t buflen, struct group **result);
    int getgrgid_r(gid_t gid, struct group *grp, char *buf, size_t buflen, struct group **result);
    int getgrouplist(const char *user, gid_t group, gid_t *groups, int *ngroups);
    int initgroups(const char *user, gid_t group);
    void setgrent(void);
    struct group *getgrent(void);
    void endgrent(void);
#ifdef __cplusplus
}
#endif

// end