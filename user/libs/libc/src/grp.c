// grp.c
// last updated: 27/11/2026
#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <stdio.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
static struct group grp_entry__;
static char grp_name__[32];
static char grp_passwd__[4] = "x";
static char *grp_mem_null__[1] = {NULL};
static struct group *fill_group(const char *name, gid_t gid)
{
    strncpy(grp_name__, name, sizeof(grp_name__) - 1);
    grp_name__[sizeof(grp_name__) - 1] = '\0';
    grp_entry__.gr_name = grp_name__;
    grp_entry__.gr_passwd = grp_passwd__;
    grp_entry__.gr_gid = gid;
    grp_entry__.gr_mem = grp_mem_null__;
    return &grp_entry__;
}
struct group *getgrnam(const char *name)
{
    if (!name || !name[0])
        return NULL;
    if (strcmp(name, "root") == 0 || strcmp(name, "wheel") == 0)
        return fill_group("root", 0);
    if (strcmp(name, "sshd") == 0)
        return fill_group("sshd", 74);
    struct passwd *pw = getpwnam(name);
    if (pw)
        return fill_group(pw->pw_name, pw->pw_gid);
    return NULL;
}
struct group *getgrgid(gid_t gid)
{
    if (gid == 0)
        return fill_group("root", 0);
    if (gid == 74)
        return fill_group("sshd", 74);
    struct passwd *pw = getpwuid((uid_t)gid);
    if (pw)
        return fill_group(pw->pw_name, pw->pw_gid);
    char buf[32];
    snprintf(buf, sizeof(buf), "gid%u", (u32)gid);
    return fill_group(buf, gid);
}
int getgrouplist(const char *user, gid_t group, gid_t *groups, int *ngroups)
{
    (void)user;
    if (!ngroups)
    {
        errno = EINVAL;
        return -1;
    }
    int cap = *ngroups;
    *ngroups = 1;
    if (cap < 1 || !groups)
        return -1;
    groups[0] = group;
    return 1;
}
int initgroups(const char *user, gid_t group)
{
    (void)user;
    gid_t g = group;
    return setgroups(1, &g);
}
void setgrent(void)
{
}
struct group *getgrent(void)
{
    return NULL;
}
void endgrent(void)
{
}
static int copy_group_r(const struct group *src, struct group *grp, char *buf, size_t buflen, struct group **result)
{
    if (!result)
        return EINVAL;
    *result = NULL;
    if (!src)
        return 0;
    if (!grp || !buf)
        return EINVAL;
    usize n_len = strlen(src->gr_name ? src->gr_name : "") + 1;
    usize p_len = strlen(src->gr_passwd ? src->gr_passwd : "") + 1;
    usize ptr_off = (n_len + p_len + sizeof(char *) - 1) & ~(sizeof(char *) - 1);
    if (ptr_off + sizeof(char *) > buflen)
        return ERANGE;
    memcpy(buf, src->gr_name ? src->gr_name : "", n_len);
    grp->gr_name = buf;
    memcpy(buf + n_len, src->gr_passwd ? src->gr_passwd : "", p_len);
    grp->gr_passwd = buf + n_len;
    grp->gr_gid = src->gr_gid;
    grp->gr_mem = (char **)(buf + ptr_off);
    grp->gr_mem[0] = NULL;
    *result = grp;
    return 0;
}
int getgrnam_r(const char *name, struct group *grp, char *buf, size_t buflen, struct group **result)
{
    return copy_group_r(getgrnam(name), grp, buf, buflen, result);
}
int getgrgid_r(gid_t gid, struct group *grp, char *buf, size_t buflen, struct group **result)
{
    return copy_group_r(getgrgid(gid), grp, buf, buflen, result);
}

// end