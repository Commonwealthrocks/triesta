// dirent.c
// last updated: 17/11/2026
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define DIR_MAX_ENTRIES 256
struct __dirstream
{
    struct tin_dirent raw_[DIR_MAX_ENTRIES];
    struct dirent cur_;
    int count_;
    int pos_;
};
DIR *opendir(const char *name)
{
    if (!name || name[0] == '\0')
    {
        errno = ENOENT;
        return NULL;
    }
    struct stat st;
    if (stat(name, &st) != 0)
        return NULL;
    if (!st.is_dir)
    {
        errno = ENOTDIR;
        return NULL;
    }
    struct __dirstream *d = malloc(sizeof(struct __dirstream));
    if (!d)
    {
        errno = ENOMEM;
        return NULL;
    }
    int n = triesta_readdir(name, d->raw_, DIR_MAX_ENTRIES);
    if (n < 0)
    {
        int saved = errno;
        free(d);
        errno = saved;
        return NULL;
    }
    d->count_ = n;
    d->pos_ = 0;
    return d;
}
struct dirent *readdir(DIR *dirp)
{
    if (!dirp)
    {
        errno = EBADF;
        return NULL;
    }
    if (dirp->pos_ >= dirp->count_)
        return NULL;
    const struct tin_dirent *src = &dirp->raw_[dirp->pos_];
    memset(&dirp->cur_, 0, sizeof(dirp->cur_));
    dirp->cur_.d_ino = (ino_t)(dirp->pos_ + 1);
    dirp->cur_.d_off = (off_t)(dirp->pos_ + 1);
    dirp->cur_.d_reclen = (unsigned short)sizeof(dirp->cur_);
    dirp->cur_.d_type = src->is_dir ? DT_DIR : DT_REG;
    dirp->cur_.d_size = src->size;
    strncpy(dirp->cur_.d_name, src->name, sizeof(dirp->cur_.d_name) - 1);
    dirp->cur_.d_name[sizeof(dirp->cur_.d_name) - 1] = '\0';
    dirp->pos_++;
    return &dirp->cur_;
}
int closedir(DIR *dirp)
{
    if (!dirp)
    {
        errno = EBADF;
        return -1;
    }
    free(dirp);
    return 0;
}
void rewinddir(DIR *dirp)
{
    if (dirp)
        dirp->pos_ = 0;
}

// end