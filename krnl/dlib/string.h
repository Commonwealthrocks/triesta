// string.h
// last updated: 17/11/2026
#pragma once
#include "types.h"
void *memcpy(void *dest, const void *src, usize n);
void *memmove(void *dest, const void *src, usize n);
void *memset(void *s, int c, usize n);
int memcmp(const void *s1, const void *s2, usize n);
usize strlen(const char *s);
int strcmp(const char *s1, const char *s2);
int strncmp(const char *s1, const char *s2, usize n);
char *strcpy(char *dest, const char *src);
char *strncpy(char *dest, const char *src, usize n);
char *strcat(char *dest, const char *src);
char *strstr(const char *haystack, const char *needle);

// end