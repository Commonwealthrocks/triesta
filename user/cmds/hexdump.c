// hexdump.c
// last updated: 17/11/2026
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <triesta_types.h>
#include <unistd.h>
#define O_RDONLY 0x0000
#define SCREEN_H 30
int main(int argc, char **argv)
{
    int max_bytes = -1;
    const char *filename = NULL;
    for (int i = 1; i < argc; i++)
    {
        if ((strcmp(argv[i], "-n") == 0 || strcmp(argv[i], "/n") == 0 || strcmp(argv[i], "/N") == 0) && i + 1 < argc)
            max_bytes = atoi(argv[++i]);
        else if (strcmp(argv[i], "/?") == 0 || strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "/h") == 0)
        {
            printf("usage: hexdump [options] <file>\n\n");
            printf("Options:\n");
            printf("  -n, /n <length> Interpret only length bytes of input\n");
            printf("  -h, /?, --help  Show this help message\n\n");
            return 0;
        }
        else if (!filename)
            filename = argv[i];
    }
    int fd = 0;
    if (filename)
    {
        fd = open(filename, O_RDONLY);
        if (fd < 0)
        {
            printf("\033[31mhexdump:\033[0m cannot open file '%s'.\n\n", filename);
            return 1;
        }
    }
    u8 buf[16];
    int bytes_read;
    u32 offset = 0;
    int line_count = 0;
    bool is_tty_out = (isatty(1) != 0);
    bool is_tty_in = (isatty(0) != 0);
    int total_dumped = 0;
    if (is_tty_out)
    {
        printf("\033[36mOffset   00 01 02 03 04 05 06 07  ASCII\033[0m\n");
        printf("\033[36m---------------------------------------\033[0m\n");
    }
    else
    {
        printf("Offset   00 01 02 03 04 05 06 07  ASCII\n");
        printf("---------------------------------------\n");
    }
    while (true)
    {
        int to_read = 8;
        if (max_bytes >= 0)
        {
            int remain = max_bytes - total_dumped;
            if (remain <= 0)
                break;
            if (remain < to_read)
                to_read = remain;
        }
        bytes_read = read(fd, buf, to_read);
        if (bytes_read <= 0)
            break;
        if (is_tty_out)
            printf("\033[36m%08x\033[0m ", offset);
        else
            printf("%08x ", offset);
        for (int i = 0; i < 8; i++)
        {
            if (i < bytes_read)
            {
                if (buf[i] == 0)
                    printf("%s", is_tty_out ? "\033[90m00\033[0m " : "00 ");
                else
                    printf("%02x ", buf[i]);
            }
            else
                printf("   ");
        }
        printf(" ");
        for (int i = 0; i < 8; i++)
        {
            if (i < bytes_read)
            {
                if (buf[i] >= 32 && buf[i] <= 126)
                {
                    if (is_tty_out)
                        printf("\033[32m%c\033[0m", buf[i]);
                    else
                        printf("%c", buf[i]);
                }
                else
                    printf(".");
            }
            else
                printf(" ");
        }
        printf("\n");
        offset += (u32)bytes_read;
        total_dumped += bytes_read;
        line_count++;
        // page only when both stdin and stdout are interactive terminals
        if (line_count >= SCREEN_H - 4 && fd != 0 && is_tty_in && is_tty_out)
        {
            printf("\033[36m-- Press ENTER for more, Q to quit --\033[0m");
            char c = 0;
            read(0, &c, 1);
            printf("\r                                     \r");
            if (c == 'q' || c == 'Q')
                break;
            line_count = 0;
        }
    }
    if (fd != 0)
        close(fd);
    printf("\n");
    return 0;
}

// end