// utime.h
// last updated: 17/11/2026
#pragma once
#include <time.h>
struct utimbuf {
    time_t actime;
    time_t modtime;
};
#ifdef __cplusplus
extern "C" {
#endif
int utime(const char *filename, const struct utimbuf *times);
#ifdef __cplusplus
}
#endif

// end