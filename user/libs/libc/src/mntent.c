// mntent.c
// last updated: 06/12/2026
#include <mntent.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
FILE *setmntent(const char *filename, const char *type)
{
    if (!filename || !type)
        return NULL;
    return fopen(filename, type);
}
int endmntent(FILE *stream)
{
    if (stream)
        fclose(stream);
    return 1;
}
static char *next_mnt_tok(char **io_p)
{
    char *p = *io_p;
    while (*p == ' ' || *p == '\t')
        p++;
    if (*p == '\0' || *p == '\n' || *p == '\r')
    {
        *io_p = p;
        return NULL;
    }
    char *start = p;
    while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r')
        p++;
    if (*p)
        *p++ = '\0';
    *io_p = p;
    return start;
}
struct mntent *getmntent_r(FILE *stream, struct mntent *mntbuf, char *buf, int buflen)
{
    if (!stream || !mntbuf || !buf || buflen < 16)
        return NULL;
    while (fgets(buf, buflen, stream))
    {
        char *p = buf;
        while (*p == ' ' || *p == '\t')
            p++;
        if (*p == '\0' || *p == '\n' || *p == '\r' || *p == '#')
            continue;
        char *fsname = next_mnt_tok(&p);
        char *dir = next_mnt_tok(&p);
        char *type = next_mnt_tok(&p);
        char *opts = next_mnt_tok(&p);
        char *freq = next_mnt_tok(&p);
        char *passno = next_mnt_tok(&p);
        if (!fsname || !dir || !type)
            continue;
        mntbuf->mnt_fsname = fsname;
        mntbuf->mnt_dir = dir;
        mntbuf->mnt_type = type;
        mntbuf->mnt_opts = opts ? opts : (char *)"defaults";
        mntbuf->mnt_freq = freq ? atoi(freq) : 0;
        mntbuf->mnt_passno = passno ? atoi(passno) : 0;
        return mntbuf;
    }
    return NULL;
}
struct mntent *getmntent(FILE *stream)
{
    static struct mntent mnt_static__;
    static char mnt_line__[1024];
    return getmntent_r(stream, &mnt_static__, mnt_line__, (int)sizeof(mnt_line__));
}
int addmntent(FILE *stream, const struct mntent *mnt)
{
    if (!stream || !mnt || !mnt->mnt_fsname || !mnt->mnt_dir || !mnt->mnt_type || !mnt->mnt_opts)
        return 1;
    if (fseek(stream, 0, SEEK_END) != 0)
        return 1;
    int rc = fprintf(stream, "%s %s %s %s %d %d\n",
                     mnt->mnt_fsname, mnt->mnt_dir, mnt->mnt_type,
                     mnt->mnt_opts, mnt->mnt_freq, mnt->mnt_passno);
    return (rc < 0) ? 1 : 0;
}
char *hasmntopt(const struct mntent *mnt, const char *opt)
{
    if (!mnt || !mnt->mnt_opts || !opt || !opt[0])
        return NULL;
    usize olen = strlen(opt);
    char *p = mnt->mnt_opts;
    while (*p)
    {
        if (strncmp(p, opt, olen) == 0 &&
            (p[olen] == '\0' || p[olen] == ',' || p[olen] == '='))
            return p;
        char *comma = strchr(p, ',');
        if (!comma)
            break;
        p = comma + 1;
    }
    return NULL;
}

// end
