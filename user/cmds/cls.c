// cls.c
// last updated: 17/11/2026
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv)
{
    if (argc > 1 && (strcmp(argv[1], "/?") == 0 || strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "/h") == 0))
    {
        printf("usage: cls [options]\n\n");
        printf("Options:\n");
        printf("  -h, /?, --help  Show this help message\n\n");
        return 0;
    }
    // home cursor, clear viewport, and clear scrollback buffer
    printf("\033[H\033[2J\033[3J");
    fflush(stdout);
    return 0;
}

// end