// glob.c
// last updated: 26/12/2026
#include <dirent.h>
#include <errno.h>
#include <fnmatch.h>
#include <glob.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#define GLOB_MAX_DEPTH 128
#define GLOB_MAX_MATCHES 131072U
#define GLOB_MAX_OFFS 65536U
static bool is_glob_magic(const char *s, int flags)
{
    bool is_noesc = (flags & GLOB_NOESCAPE) != 0;
    for (const char *p = s; *p; p++)
    {
        if (!is_noesc && *p == '\\' && p[1])
        {
            p++;
            continue;
        }
        if (*p == '*' || *p == '?' || *p == '[')
            return true;
    }
    return false;
}
static int glob_push(glob_t *pg, const char *path, size_t *cap)
{
    size_t offs = pg->gl_offs;
    if (offs > GLOB_MAX_OFFS || pg->gl_pathc >= GLOB_MAX_MATCHES)
        return GLOB_NOSPACE;
    size_t total = offs + pg->gl_pathc;
    size_t need = total + 2U;
    if (need > *cap)
    {
        size_t ncap = (*cap == 0) ? 16U : (*cap * 2U);
        size_t limit = GLOB_MAX_MATCHES + GLOB_MAX_OFFS + 16U;
        while (ncap < need)
        {
            if (ncap > limit / 2U)
            {
                ncap = need;
                break;
            }
            ncap *= 2U;
        }
        if (ncap > SIZE_MAX / sizeof(char *))
            return GLOB_NOSPACE;
        char **nv = (char **)realloc(pg->gl_pathv, ncap * sizeof(char *));
        if (!nv)
            return GLOB_NOSPACE;
        for (size_t i = *cap; i < ncap; i++)
            nv[i] = NULL;
        pg->gl_pathv = nv;
        *cap = ncap;
    }
    size_t len = strlen(path);
    char *dup = (char *)malloc(len + 1U);
    if (!dup)
        return GLOB_NOSPACE;
    memcpy(dup, path, len + 1U);
    pg->gl_pathv[total] = dup;
    pg->gl_pathc++;
    pg->gl_pathv[total + 1U] = NULL;
    return 0;
}
static int glob_cmp(const void *a, const void *b)
{
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    return strcmp(sa, sb);
}
static int glob_walk(const char *dir, const char *rem, int flags, int (*errfunc)(const char *, int), glob_t *pg, size_t *cap, int depth)
{
    if (depth > GLOB_MAX_DEPTH)
        return 0;
    const char *slash = strchr(rem, '/');
    char comp[256];
    const char *next_rem = NULL;
    if (slash)
    {
        size_t clen = (size_t)(slash - rem);
        if (clen >= sizeof(comp))
            return 0;
        memcpy(comp, rem, clen);
        comp[clen] = '\0';
        next_rem = slash + 1;
        while (*next_rem == '/')
            next_rem++;
    }
    else
    {
        size_t clen = strlen(rem);
        if (clen >= sizeof(comp))
            return 0;
        memcpy(comp, rem, clen + 1U);
    }
    if (comp[0] == '\0')
    {
        if (next_rem && next_rem[0])
            return glob_walk(dir, next_rem, flags, errfunc, pg, cap, depth + 1);
        return glob_push(pg, dir[0] ? dir : "/", cap);
    }
    if (!is_glob_magic(comp, flags))
    {
        char joined[4096];
        int n = 0;
        if (!dir[0])
            n = snprintf(joined, sizeof(joined), "%s", comp);
        else if (strcmp(dir, "/") == 0)
            n = snprintf(joined, sizeof(joined), "/%s", comp);
        else
            n = snprintf(joined, sizeof(joined), "%s/%s", dir, comp);
        if (n < 0 || (size_t)n >= sizeof(joined))
            return 0;
        struct stat st;
        if (lstat(joined, &st) != 0)
            return 0;
        if (next_rem && next_rem[0])
        {
            if (stat(joined, &st) != 0 || !S_ISDIR(st.st_mode))
                return 0;
            return glob_walk(joined, next_rem, flags, errfunc, pg, cap, depth + 1);
        }
        if ((flags & GLOB_MARK) && stat(joined, &st) == 0 && S_ISDIR(st.st_mode))
        {
            if ((size_t)n + 1U < sizeof(joined))
            {
                joined[n] = '/';
                joined[n + 1] = '\0';
            }
        }
        return glob_push(pg, joined, cap);
    }
    const char *open_path = dir[0] ? dir : ".";
    DIR *dp = opendir(open_path);
    if (!dp)
    {
        if ((errfunc && errfunc(open_path, errno)) || (flags & GLOB_ERR))
            return GLOB_ABORTED;
        return 0;
    }
    int fn_flags = ((flags & GLOB_NOESCAPE) ? FNM_NOESCAPE : 0) | ((flags & GLOB_PERIOD) ? 0 : FNM_PERIOD);
    struct dirent *de;
    while ((de = readdir(dp)) != NULL)
    {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        if (fnmatch(comp, de->d_name, fn_flags) != 0)
            continue;
        char joined[4096];
        int n = 0;
        if (!dir[0])
            n = snprintf(joined, sizeof(joined), "%s", de->d_name);
        else if (strcmp(dir, "/") == 0)
            n = snprintf(joined, sizeof(joined), "/%s", de->d_name);
        else
            n = snprintf(joined, sizeof(joined), "%s/%s", dir, de->d_name);
        if (n < 0 || (size_t)n >= sizeof(joined))
            continue;
        if (next_rem && next_rem[0])
        {
            struct stat st;
            if (stat(joined, &st) == 0 && S_ISDIR(st.st_mode))
            {
                int rc = glob_walk(joined, next_rem, flags, errfunc, pg, cap, depth + 1);
                if (rc != 0)
                {
                    closedir(dp);
                    return rc;
                }
            }
            continue;
        }
        if (flags & GLOB_MARK)
        {
            struct stat st;
            if (stat(joined, &st) == 0 && S_ISDIR(st.st_mode) && (size_t)n + 1U < sizeof(joined))
            {
                joined[n] = '/';
                joined[n + 1] = '\0';
            }
        }
        int prc = glob_push(pg, joined, cap);
        if (prc != 0)
        {
            closedir(dp);
            return prc;
        }
    }
    closedir(dp);
    return 0;
}
int glob(const char *pattern, int flags, int (*errfunc)(const char *epath, int eerrno), glob_t *pglob)
{
    if (!pattern || !pglob)
        return GLOB_NOMATCH;
    size_t cap = 0;
    size_t old_cnt = 0;
    if (flags & GLOB_APPEND)
    {
        if (pglob->gl_offs > GLOB_MAX_OFFS || pglob->gl_pathc > GLOB_MAX_MATCHES)
            return GLOB_NOSPACE;
        old_cnt = pglob->gl_pathc;
        cap = pglob->gl_offs + pglob->gl_pathc + 1U;
    }
    else
    {
        pglob->gl_pathc = 0;
        pglob->gl_pathv = NULL;
        if (!(flags & GLOB_DOOFFS))
            pglob->gl_offs = 0;
        else if (pglob->gl_offs > GLOB_MAX_OFFS)
            return GLOB_NOSPACE;
    }
    char pat_buf[4096];
    const char *use_pat = pattern;
    if ((flags & GLOB_TILDE) && pattern[0] == '~' && (pattern[1] == '\0' || pattern[1] == '/'))
    {
        const char *home = getenv("HOME");
        if (home && home[0])
        {
            int n = snprintf(pat_buf, sizeof(pat_buf), "%s%s", home, pattern + 1);
            if (n > 0 && (size_t)n < sizeof(pat_buf))
                use_pat = pat_buf;
        }
    }
    int rc = 0;
    if (use_pat[0] == '/')
    {
        const char *rem = use_pat;
        while (*rem == '/')
            rem++;
        rc = glob_walk("/", rem, flags, errfunc, pglob, &cap, 0);
    }
    else
    {
        rc = glob_walk("", use_pat, flags, errfunc, pglob, &cap, 0);
    }
    if (rc != 0)
        return rc;
    size_t added = pglob->gl_pathc - old_cnt;
    if (added == 0)
    {
        if (flags & GLOB_NOCHECK)
        {
            rc = glob_push(pglob, use_pat, &cap);
            return rc;
        }
        return GLOB_NOMATCH;
    }
    if (!(flags & GLOB_NOSORT) && added > 1U)
        qsort(pglob->gl_pathv + pglob->gl_offs + old_cnt, added, sizeof(char *), glob_cmp);
    return 0;
}
void globfree(glob_t *pglob)
{
    if (!pglob || !pglob->gl_pathv)
        return;
    for (size_t i = 0; i < pglob->gl_pathc; i++)
        free(pglob->gl_pathv[pglob->gl_offs + i]);
    free(pglob->gl_pathv);
    pglob->gl_pathv = NULL;
    pglob->gl_pathc = 0;
}

// end