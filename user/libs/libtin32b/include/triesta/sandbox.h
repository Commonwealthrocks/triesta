// sandbox.h
// last updated: 20/11/2026
#pragma once
#include <triesta/types.h>
#ifdef __cplusplus
extern "C"
{
#endif
#ifndef TIN_PROFILE_STDIO
#define TIN_PROFILE_STDIO (1U << 0)
#define TIN_PROFILE_RPATH (1U << 1)
#define TIN_PROFILE_WPATH (1U << 2)
#define TIN_PROFILE_CPATH (1U << 3)
#define TIN_PROFILE_INET (1U << 4)
#define TIN_PROFILE_UNIX (1U << 5)
#define TIN_PROFILE_PROC (1U << 6)
#define TIN_PROFILE_CONFIG (1U << 7)
#endif
#define TIN_PROFILE_ALL 0xFFU
    tin_status tin_sandbox_apply(u32 profile);
    tin_status tin_rand_fill(void *buf, usize len);
#define TIN_PROFILE(mask)                                      \
    __asm__(".pushsection .note.triesta.profile,\"a\",@note\n" \
            ".balign 4\n"                                      \
            ".long 8, 8, 1\n"                                  \
            ".asciz \"TRIESTA\"\n"                             \
            ".long 1, " #mask "\n"                             \
            ".popsection\n")
#define TIN_PROFILE_CONST(mask)                                                             \
    static const struct __attribute__((section(".note.triesta.profile"), aligned(4), used)) \
    {                                                                                       \
        u32 namesz_;                                                                        \
        u32 descsz_;                                                                        \
        u32 type_;                                                                          \
        char name_[8];                                                                      \
        u32 ver_;                                                                           \
        u32 mask_;                                                                          \
    } tin_note_profile__ = {8U, 8U, 1U, "TRIESTA", 1U, (u32)(mask)}
#ifdef __cplusplus
}
#endif

// end