// pwd.h
// last updated: 17/11/2026
#pragma once
#include <sys/types.h>
struct passwd
{
    char *pw_name;
    char *pw_passwd;
    uid_t pw_uid;
    gid_t pw_gid;
    char *pw_gecos;
    char *pw_dir;
    char *pw_shell;
};
#ifdef __cplusplus
extern "C"
{
#endif
    struct passwd *getpwnam(const char *name);
    struct passwd *getpwuid(uid_t uid);
    void setpwent(void);
    struct passwd *getpwent(void);
    void endpwent(void);
#ifdef __cplusplus
}
#endif

// end