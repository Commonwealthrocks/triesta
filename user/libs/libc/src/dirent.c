// dirent.c
// last updated: 26/12/2026
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
extern bool __fd_fetch_path(int fd, char *out_buf, size_t out_sz);
extern int triesta_readdir_off(const char *path, unsigned long long offset, struct tin_dirent *entries, int max_entries);
#define DIR_BATCH_SIZE 64
struct __dirstream
{
    struct tin_dirent raw_[DIR_BATCH_SIZE];
    struct dirent cur_;
    char *path_;
    unsigned long long offset_;
    int count_;
    int pos_;
    bool is_eof_;
    int fd_;
    bool own_fd_;
};
static DIR *open_dir_stream(const char *name, int fd, bool own_fd)
{
    struct __dirstream *d = (struct __dirstream *)malloc(sizeof(struct __dirstream));
    if (!d)
    {
        errno = ENOMEM;
        return NULL;
    }
    size_t plen = strlen(name) + 1;
    d->path_ = (char *)malloc(plen);
    if (!d->path_)
    {
        free(d);
        errno = ENOMEM;
        return NULL;
    }
    memcpy(d->path_, name, plen);
    int n = triesta_readdir_off(d->path_, 0, d->raw_, DIR_BATCH_SIZE);
    if (n < 0)
    {
        int saved = errno;
        free(d->path_);
        free(d);
        errno = saved;
        return NULL;
    }
    d->offset_ = (unsigned long long)n;
    d->count_ = n;
    d->pos_ = 0;
    d->is_eof_ = (n < DIR_BATCH_SIZE);
    d->fd_ = fd;
    d->own_fd_ = own_fd;
    return d;
}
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
    int fd = open(name, O_RDONLY | O_CLOEXEC);
    DIR *d = open_dir_stream(name, fd, fd >= 0);
    if (!d && fd >= 0)
        close(fd);
    return d;
}
DIR *fdopendir(int fd)
{
    struct stat st;
    if (fstat(fd, &st) != 0)
        return NULL;
    if (!st.is_dir)
    {
        errno = ENOTDIR;
        return NULL;
    }
    char path[PATH_MAX];
    if (!__fd_fetch_path(fd, path, sizeof(path)))
    {
        errno = ENOSYS;
        return NULL;
    }
    return open_dir_stream(path, fd, true);
}
int dirfd(DIR *dirp)
{
    if (!dirp)
    {
        errno = EINVAL;
        return -1;
    }
    if (dirp->fd_ < 0)
    {
        errno = ENOTSUP;
        return -1;
    }
    return dirp->fd_;
}
struct dirent *readdir(DIR *dirp)
{
    if (!dirp)
    {
        errno = EBADF;
        return NULL;
    }
    if (dirp->pos_ >= dirp->count_)
    {
        if (dirp->is_eof_)
            return NULL;
        int n = triesta_readdir_off(dirp->path_, dirp->offset_, dirp->raw_, DIR_BATCH_SIZE);
        if (n <= 0)
        {
            dirp->is_eof_ = true;
            return NULL;
        }
        dirp->offset_ += (unsigned long long)n;
        dirp->count_ = n;
        dirp->pos_ = 0;
        if (n < DIR_BATCH_SIZE)
            dirp->is_eof_ = true;
    }
    unsigned long long logical_idx = (dirp->offset_ - (unsigned long long)dirp->count_) + (unsigned long long)dirp->pos_;
    const struct tin_dirent *src = &dirp->raw_[dirp->pos_];
    memset(&dirp->cur_, 0, sizeof(dirp->cur_));
    dirp->cur_.d_ino = (ino_t)(logical_idx + 1ULL);
    dirp->cur_.d_off = (off_t)(logical_idx + 1ULL);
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
    if (dirp->own_fd_ && dirp->fd_ >= 0)
        close(dirp->fd_);
    free(dirp->path_);
    free(dirp);
    return 0;
}
void rewinddir(DIR *dirp)
{
    if (dirp)
    {
        dirp->offset_ = 0;
        dirp->count_ = 0;
        dirp->pos_ = 0;
        dirp->is_eof_ = false;
    }
}
int alphasort(const struct dirent **a, const struct dirent **b)
{
    return strcmp((*a)->d_name, (*b)->d_name);
}
int scandir(const char *dirp, struct dirent ***namelist, int (*filter)(const struct dirent *), int (*compar)(const struct dirent **, const struct dirent **))
{
    DIR *d = opendir(dirp);
    if (!d)
        return -1;
    size_t cap = 16;
    size_t count = 0;
    struct dirent **list = (struct dirent **)malloc(cap * sizeof(struct dirent *));
    if (!list)
    {
        closedir(d);
        errno = ENOMEM;
        return -1;
    }
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL)
    {
        if (filter && !filter(ent))
            continue;
        if (count == cap)
        {
            size_t new_cap = cap * 2;
            struct dirent **grown = (struct dirent **)realloc(list, new_cap * sizeof(struct dirent *));
            if (!grown)
            {
                for (size_t i = 0; i < count; i++)
                    free(list[i]);
                free(list);
                closedir(d);
                errno = ENOMEM;
                return -1;
            }
            list = grown;
            cap = new_cap;
        }
        struct dirent *copy = (struct dirent *)malloc(sizeof(struct dirent));
        if (!copy)
        {
            for (size_t i = 0; i < count; i++)
                free(list[i]);
            free(list);
            closedir(d);
            errno = ENOMEM;
            return -1;
        }
        memcpy(copy, ent, sizeof(struct dirent));
        list[count++] = copy;
    }
    closedir(d);
    if (compar && count > 1)
        qsort(list, count, sizeof(struct dirent *), (int (*)(const void *, const void *))compar);
    *namelist = list;
    return (int)count;
}

// end