// mount.c
// last updated: 24/11/2026
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <triesta_types.h>
#include <unistd.h>
int main(int argc, char **argv)
{
    if (argc == 1)
    {
        int fd = open("/System/Drivers/storage", O_RDONLY);
        if (fd < 0)
        {
            printf("mount: failed to open /System/Drivers/storage\n");
            return 1;
        }
        char buf[1024];
        isize n;
        while ((n = read(fd, buf, sizeof(buf) - 1)) > 0)
        {
            buf[n] = '\0';
            printf("%s", buf);
        }
        close(fd);
        return 0;
    }
    if (argc >= 2 && (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "/?") == 0))
    {
        printf("Usage: mount [<device> <mountpoint | drive: | auto> [ext2|fat32]]\n");
        return 0;
    }
    if (argc < 3)
    {
        printf("Usage: mount [<device> <mountpoint | drive: | auto> [ext2|fat32]]\n");
        return 1;
    }
    const char *fstype = (argc >= 4) ? argv[3] : "";
    i64 res = syscall3(SYS_MOUNT, (i64)argv[1], (i64)argv[2], (i64)fstype);
    if (res < 0)
    {
        printf("mount: failed to mount %s on %s (errno %d)\n", argv[1], argv[2], (int)(-res));
        return 1;
    }
    printf("mounted %s on %s\n", argv[1], argv[2]);
    return 0;
}

// end