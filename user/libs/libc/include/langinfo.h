// langinfo.h
// last updated: 27/11/2026
#pragma once
typedef int nl_item;
#define CODESET 1
#ifdef __cplusplus
extern "C"
{
#endif
    char *nl_langinfo(nl_item item);
#ifdef __cplusplus
}
#endif

// end