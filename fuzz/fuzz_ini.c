// fuzz_ini.c
// last updated: 28/11/2026
#include "fuzz_common.h"
#include "dlib/ini.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
static int fuzz_ini_cb(void *ctx, int line, const char *sec, const char *key, const char *val, struct ini_diag *diag)
{
    (void)line;
    (void)diag;
    int *count = (int *)ctx;
    (*count)++;
    if (sec)
    {
        (void)ini__case_eq(sec, "paths");
        (void)ini__case_prefix(sec, "omission");
    }
    if (val)
    {
        bool bval = false;
        i32 ival = 0;
        (void)ini__parse_bool(val, &bval);
        (void)ini__parse_i32_range(val, -100000, 100000, &ival);
    }
    (void)key;
    return (*count > 512) ? -1 : 0;
}
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    fz_tick("fuzz_ini", size);
    if (size < 2 || size > 65536)
        return 0;
    bool req_sec = (data[0] & 1U) != 0;
    size_t txt_len = size - 1;
    char *buf = (char *)malloc(txt_len + 1);
    if (!buf)
        return 0;
    memcpy(buf, data + 1, txt_len);
    buf[txt_len] = '\0';
    struct ini_diag diag;
    memset(&diag, 0, sizeof(diag));
    int count = 0;
    ini__parse(buf, req_sec, fuzz_ini_cb, &count, &diag);
    free(buf);
    return 0;
}

// end