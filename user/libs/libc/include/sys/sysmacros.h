// sysmacros.h
// last updated: 29/11/2026
#pragma once
#include <sys/types.h>
#define major(dev) ((unsigned int)(((unsigned long long)(dev) >> 8) & 0xFFFU))
#define minor(dev) ((unsigned int)((unsigned long long)(dev) & 0xFFU))
#define makedev(maj, min) ((dev_t)((((unsigned long long)(maj) & 0xFFFU) << 8) | ((unsigned long long)(min) & 0xFFU)))

// end