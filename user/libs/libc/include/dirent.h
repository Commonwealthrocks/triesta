// dirent.h
// last updated: 17/11/2026
#pragma once
#include <sys/types.h>
#define DT_UNKNOWN 0
#define DT_FIFO 1
#define DT_CHR 2
#define DT_DIR 4
#define DT_BLK 6
#define DT_REG 8
#define DT_LNK 10
#define DT_SOCK 12
#define DT_WHT 14
struct dirent
{
    ino_t d_ino;
    off_t d_off;
    unsigned short d_reclen;
    unsigned char d_type;
    char d_name[256];
    unsigned int d_size;
};
typedef struct __dirstream DIR;
#ifdef __cplusplus
extern "C"
{
#endif
    DIR *opendir(const char *name);
    struct dirent *readdir(DIR *dirp);
    int closedir(DIR *dirp);
    void rewinddir(DIR *dirp);
#ifdef __cplusplus
}
#endif

// end