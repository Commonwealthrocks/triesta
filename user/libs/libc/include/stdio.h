// stdio.h
// last updated: 26/12/2026
#pragma once
#define _STDIO_H 1
#define __DEFINED_FILE 1
#include <stdarg.h>
#include <stddef.h>
#include <sys/types.h>
typedef struct _FILE FILE;
typedef long long fpos_t;
extern FILE __stdio_stdin;
extern FILE __stdio_stdout;
extern FILE __stdio_stderr;
#define stdin (&__stdio_stdin)
#define stdout (&__stdio_stdout)
#define stderr (&__stdio_stderr)
#define EOF (-1)
#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif
#ifndef BUFSIZ
#define BUFSIZ 4096
#endif
#define FILENAME_MAX 4096
#define FOPEN_MAX 1024
#define TMP_MAX 10000
#define L_tmpnam 32
#define L_ctermid 9
#define P_tmpdir "/tmp"
#define _IOFBF 0
#define _IOLBF 1
#define _IONBF 2
#ifdef __cplusplus
extern "C"
{
#endif
    int printf(const char *format, ...);
    int vprintf(const char *format, va_list args);
    int fprintf(FILE *stream, const char *format, ...);
    int vfprintf(FILE *stream, const char *format, va_list args);
    int sprintf(char *str, const char *format, ...);
    int vsprintf(char *str, const char *format, va_list args);
    int snprintf(char *str, unsigned long size, const char *format, ...);
    int vsnprintf(char *str, unsigned long size, const char *format, va_list args);
    int asprintf(char **strp, const char *format, ...);
    int vasprintf(char **strp, const char *format, va_list args);
    int dprintf(int fd, const char *format, ...);
    int vdprintf(int fd, const char *format, va_list args);
    ssize_t getdelim(char **lineptr, size_t *n, int delim, FILE *stream);
    ssize_t getline(char **lineptr, size_t *n, FILE *stream);
    int puts(const char *s);
    int putchar(int c);
    int getchar(void);
    FILE *fopen(const char *pathname, const char *mode);
    FILE *fdopen(int fd, const char *mode);
    FILE *freopen(const char *pathname, const char *mode, FILE *stream);
    int fclose(FILE *stream);
    int fflush(FILE *stream);
    int fpurge(FILE *stream);
    size_t fread(void *ptr, size_t size, size_t nmemb, FILE *stream);
    size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream);
    int fseek(FILE *stream, long offset, int whence);
    long ftell(FILE *stream);
    int fseeko(FILE *stream, off_t offset, int whence);
    off_t ftello(FILE *stream);
    int fgetpos(FILE *stream, fpos_t *pos);
    int fsetpos(FILE *stream, const fpos_t *pos);
    void rewind(FILE *stream);
    int fgetc(FILE *stream);
    int getc(FILE *stream);
    int ungetc(int c, FILE *stream);
    char *fgets(char *s, int size, FILE *stream);
    int fputc(int c, FILE *stream);
    int putc(int c, FILE *stream);
    int fputs(const char *s, FILE *stream);
    int feof(FILE *stream);
    int ferror(FILE *stream);
    void clearerr(FILE *stream);
    int fileno(FILE *stream);
    void perror(const char *s);
    int remove(const char *pathname);
    int rename(const char *oldpath, const char *newpath);
    FILE *tmpfile(void);
    char *tmpnam(char *s);
    char *ctermid(char *s);
    int setvbuf(FILE *stream, char *buf, int mode, size_t size);
    void setbuf(FILE *stream, char *buf);
    int sscanf(const char *str, const char *format, ...);
    int vsscanf(const char *str, const char *format, va_list args);
    int scanf(const char *format, ...);
    int fscanf(FILE *stream, const char *format, ...);
    int vfscanf(FILE *stream, const char *format, va_list args);
    int vscanf(const char *format, va_list args);
    FILE *popen(const char *command, const char *type);
    int pclose(FILE *stream);
    void flockfile(FILE *stream);
    int ftrylockfile(FILE *stream);
    void funlockfile(FILE *stream);
    int getc_unlocked(FILE *stream);
    int getchar_unlocked(void);
    int putc_unlocked(int c, FILE *stream);
    int putchar_unlocked(int c);
#ifdef __cplusplus
}
#endif

// end