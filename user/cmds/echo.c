// echo.c
// last updated: 17/11/2026
#include <stdio.h>
#include <string.h>
#include <unistd.h>
int main(int argc, char **argv)
{
    if (argc <= 1)
    {
        printf("\n");
        return 0;
    }
    if (argc == 2 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "/?") == 0))
    {
        printf("usage: echo [options] [string...]\n\n");
        printf("Options:\n");
        printf("  -h, /?, --help  Show this help message\n\n");
        return 0;
    }
    for (int i = 1; i < argc; i++)
        printf("%s%s", argv[i], (i == argc - 1) ? "" : " ");
    printf("\n");
    return 0;
}

// end