// umount.c
// last updated: 24/11/2026
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <triesta_types.h>
int main(int argc, char **argv)
{
    if (argc < 2 || strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "/?") == 0)
    {
        printf("Usage: umount <mountpoint | drive:>\n");
        return (argc < 2) ? 1 : 0;
    }
    i64 res = syscall1(SYS_UMOUNT, (i64)argv[1]);
    if (res < 0)
    {
        printf("umount: failed to unmount %s (errno %d)\n", argv[1], (int)(-res));
        return 1;
    }
    printf("unmounted %s\n", argv[1]);
    return 0;
}

// end