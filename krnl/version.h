// version.h
// last updated: 01/12/2026
#pragma once
#define _OS_NAME "TriestaOS"
#define _TVER_STR "0.2.0"
#define KERNEL_REL "0.2.0-smp"
#define EDITION_ "headless :("
#define TRIESTA_ARCH "x86_64"
#define TRIESTA_DEFAULT_HOSTNAME "triesta"
#define TRIESTA_BUILD_STRING "#1 SMP " __DATE__ " " __TIME__
void kernel__init_os_info(void);
const char *kernel__fetch_hostname(void);
void kernel__set_hostname(const char *name);

// end