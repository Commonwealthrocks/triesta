// triesta.h
// last updated: 12/12/2026
#undef TARGET_TRIESTA
#define TARGET_TRIESTA 1
#undef LIB_SPEC
#define LIB_SPEC "%{pthread:-lpthread} -lc"
#undef CPP_SPEC
#define CPP_SPEC "%{pthread:-D_REENTRANT}"
#undef STARTFILE_SPEC
#define STARTFILE_SPEC "%{!shared:crt0.o%s} crti.o%s crtbegin.o%s"
#undef ENDFILE_SPEC
#define ENDFILE_SPEC "crtend.o%s crtn.o%s"
#undef LINK_EH_SPEC
#define LINK_EH_SPEC "--eh-frame-hdr "
#undef LINK_SPEC
#define LINK_SPEC "-m elf_x86_64_triesta --no-relax -z noexecstack" \
                  " %{shared:-shared}"                   \
                  " %{rdynamic:-export-dynamic}"         \
                  " %{!shared:%{!static:-dynamic-linker /System/Libraries/ld.so} %{static:-static}}"
#undef DRIVER_SELF_SPECS
#define DRIVER_SELF_SPECS \
  "%{!fpic:%{!fPIC:%{!fpie:%{!fPIE:%{!mcmodel=*:-mcmodel=large}}}}} %{!mred-zone:-mno-red-zone}"
#undef TARGET_DL_ITERATE_PHDR
#define TARGET_DL_ITERATE_PHDR 1
#undef INT64_TYPE
#define INT64_TYPE "long long int"
#undef UINT64_TYPE
#define UINT64_TYPE "long long unsigned int"
#undef INT_LEAST64_TYPE
#define INT_LEAST64_TYPE "long long int"
#undef UINT_LEAST64_TYPE
#define UINT_LEAST64_TYPE "long long unsigned int"
#undef INT_FAST16_TYPE
#define INT_FAST16_TYPE "long int"
#undef INT_FAST32_TYPE
#define INT_FAST32_TYPE "long int"
#undef INT_FAST64_TYPE
#define INT_FAST64_TYPE "long long int"
#undef UINT_FAST16_TYPE
#define UINT_FAST16_TYPE "long unsigned int"
#undef UINT_FAST32_TYPE
#define UINT_FAST32_TYPE "long unsigned int"
#undef UINT_FAST64_TYPE
#define UINT_FAST64_TYPE "long long unsigned int"
#undef INTMAX_TYPE
#define INTMAX_TYPE "long long int"
#undef UINTMAX_TYPE
#define UINTMAX_TYPE "long long unsigned int"
#undef TARGET_OS_CPP_BUILTINS
#define TARGET_OS_CPP_BUILTINS()      \
  do                                  \
  {                                   \
    builtin_define("__triesta__");    \
    builtin_define("__unix__");       \
    builtin_assert("system=triesta"); \
    builtin_assert("system=unix");    \
    builtin_assert("system=posix");   \
  } while (0)

#undef TARGET_ASM_FILE_END
#define TARGET_ASM_FILE_END file_end_indicate_exec_stack

// end