## pkgs.mk
## last updated: 27/12/2026
PKG_LIBC_ISYSTEM = -isystem user/libs/libc/include -isystem user/libs/libcrypto/include -Ipkgs/argon2id/include -Ipkgs/blake2b/ref -Ipkgs/mbedtls/include -Ipkgs/mbedtls -DMBEDTLS_USER_CONFIG_FILE=\"triesta_mbedtls_config.h\"
PKG_CFLAGS = $(COMMON_FLAGS) -MD $(STACK_PROT_FLAGS) -mcmodel=large -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-pie $(PKG_LIBC_ISYSTEM)
PKG_PIC_CFLAGS = $(COMMON_FLAGS) -MD $(STACK_PROT_FLAGS) -fPIC -fno-asynchronous-unwind-tables -fno-unwind-tables $(PKG_LIBC_ISYSTEM)
PKG_POSIX_CFLAGS = -U__linux__ -Ulinux -U__gnu_linux__ -D__unix__ -D__triesta__ -nostdinc -isystem $(GCC_INC)
PKG_TRIPLET_FLAGS = -U__linux__ -Ulinux -U__gnu_linux__ -D__triesta__ -nostdinc -isystem $(GCC_INC)
ZLIB_DIR = pkgs/zlib
ZLIB_SRCS = $(addprefix $(ZLIB_DIR)/,adler32.c compress.c crc32.c deflate.c gzclose.c gzlib.c gzread.c gzwrite.c infback.c inffast.c inflate.c inftrees.c trees.c uncompr.c zutil.c)
ZLIB_OBJS = $(patsubst $(ZLIB_DIR)/%.c,$(OBJ_DIR)/pkgs/zlib/%.o,$(ZLIB_SRCS))
ZLIB_PIC_OBJS = $(patsubst $(ZLIB_DIR)/%.c,$(OBJ_DIR)/pkgs/zlib_pic/%.o,$(ZLIB_SRCS))
ZLIB_CFLAGS = -DHAVE_HIDDEN -D_POSIX_C_SOURCE=200809L -I$(ZLIB_DIR)
$(OBJ_DIR)/pkgs/zlib/%.o: $(ZLIB_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(PKG_CFLAGS) $(ZLIB_CFLAGS) -c $< -o $@
$(OBJ_DIR)/pkgs/zlib_pic/%.o: $(ZLIB_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(PKG_PIC_CFLAGS) $(ZLIB_CFLAGS) -c $< -o $@
$(LIBZ_A): $(ZLIB_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^
$(LIBZ_SO): $(ZLIB_PIC_OBJS)
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 $(USER_LDFLAGS) -shared -soname libz.so -o $@ $^
BLAKE2B_DIR = pkgs/blake2b/ref
BLAKE2B_SRCS = $(addprefix $(BLAKE2B_DIR)/,blake2b-ref.c blake2s-ref.c blake2bp-ref.c blake2sp-ref.c blake2xb-ref.c blake2xs-ref.c)
BLAKE2B_OBJS = $(patsubst $(BLAKE2B_DIR)/%.c,$(OBJ_DIR)/pkgs/blake2b/%.o,$(BLAKE2B_SRCS))
BLAKE2B_PIC_OBJS = $(patsubst $(BLAKE2B_DIR)/%.c,$(OBJ_DIR)/pkgs/blake2b_pic/%.o,$(BLAKE2B_SRCS))
BLAKE2B_CFLAGS = $(PKG_POSIX_CFLAGS) -DNATIVE_LITTLE_ENDIAN -I$(BLAKE2B_DIR)
$(OBJ_DIR)/pkgs/blake2b/%.o: $(BLAKE2B_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(PKG_CFLAGS) $(BLAKE2B_CFLAGS) -c $< -o $@
$(OBJ_DIR)/pkgs/blake2b_pic/%.o: $(BLAKE2B_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(PKG_PIC_CFLAGS) $(BLAKE2B_CFLAGS) -c $< -o $@
$(LIBBLAKE2B_A): $(BLAKE2B_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^
$(LIBBLAKE2B_SO): $(BLAKE2B_PIC_OBJS) $(LIBC_SO)
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 $(USER_LDFLAGS) -shared -soname libblake2b.so -o $@ $(BLAKE2B_PIC_OBJS) $(LIBC_SO)
ARGON2ID_DIR = pkgs/argon2id
ARGON2ID_SRCS = $(addprefix $(ARGON2ID_DIR)/src/,argon2.c core.c encoding.c ref.c blake2/blake2b.c)
ARGON2ID_OBJS = $(patsubst $(ARGON2ID_DIR)/src/%.c,$(OBJ_DIR)/pkgs/argon2id/%.o,$(ARGON2ID_SRCS))
ARGON2ID_PIC_OBJS = $(patsubst $(ARGON2ID_DIR)/src/%.c,$(OBJ_DIR)/pkgs/argon2id_pic/%.o,$(ARGON2ID_SRCS))
ARGON2ID_CFLAGS = $(PKG_POSIX_CFLAGS) -DARGON2_NO_THREADS -DNATIVE_LITTLE_ENDIAN -I$(ARGON2ID_DIR)/include -I$(ARGON2ID_DIR)/src -Dblake2b=argon2_internal_blake2b -Dblake2b_init=argon2_internal_blake2b_init -Dblake2b_init_key=argon2_internal_blake2b_init_key -Dblake2b_init_param=argon2_internal_blake2b_init_param -Dblake2b_update=argon2_internal_blake2b_update -Dblake2b_final=argon2_internal_blake2b_final -Dblake2b_long=argon2_internal_blake2b_long
$(OBJ_DIR)/pkgs/argon2id/%.o: $(ARGON2ID_DIR)/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(PKG_CFLAGS) $(ARGON2ID_CFLAGS) -c $< -o $@
$(OBJ_DIR)/pkgs/argon2id_pic/%.o: $(ARGON2ID_DIR)/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(PKG_PIC_CFLAGS) $(ARGON2ID_CFLAGS) -c $< -o $@
$(LIBARGON2ID_A): $(ARGON2ID_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^
$(LIBARGON2ID_SO): $(ARGON2ID_PIC_OBJS) $(LIBC_SO)
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 $(USER_LDFLAGS) -shared -soname libargon2id.so -o $@ $(ARGON2ID_PIC_OBJS) $(LIBC_SO)
include pkgs/mbedtls/sources.mk
MBEDTLS_CFLAGS = $(PKG_POSIX_CFLAGS) -I$(MBEDTLS_DIR) -I$(MBEDTLS_DIR)/include -I$(MBEDTLS_DIR)/library -I$(MBEDTLS_DIR)/3rdparty/everest/include -I$(MBEDTLS_DIR)/3rdparty/everest/include/everest -I$(MBEDTLS_DIR)/3rdparty/everest/include/everest/kremlib -I$(MBEDTLS_DIR)/3rdparty/p256-m/p256-m/include -I$(MBEDTLS_DIR)/3rdparty/p256-m/p256-m/include/p256-m -I$(MBEDTLS_DIR)/3rdparty/p256-m/p256-m_driver_interface
MBEDCRYPTO_OBJS = $(patsubst $(MBEDTLS_DIR)/library/%.c,$(OBJ_DIR)/pkgs/mbedcrypto/lib/%.o,$(filter $(MBEDTLS_DIR)/library/%.c,$(MBEDCRYPTO_SRCS))) \
	$(patsubst $(MBEDTLS_DIR)/3rdparty/%.c,$(OBJ_DIR)/pkgs/mbedcrypto/3rd/%.o,$(filter $(MBEDTLS_DIR)/3rdparty/%.c,$(MBEDCRYPTO_SRCS))) \
	$(OBJ_DIR)/pkgs/mbedcrypto/entropy_alt.o
MBEDCRYPTO_PIC_OBJS = $(patsubst $(MBEDTLS_DIR)/library/%.c,$(OBJ_DIR)/pkgs/mbedcrypto_pic/lib/%.o,$(filter $(MBEDTLS_DIR)/library/%.c,$(MBEDCRYPTO_SRCS))) \
	$(patsubst $(MBEDTLS_DIR)/3rdparty/%.c,$(OBJ_DIR)/pkgs/mbedcrypto_pic/3rd/%.o,$(filter $(MBEDTLS_DIR)/3rdparty/%.c,$(MBEDCRYPTO_SRCS))) \
	$(OBJ_DIR)/pkgs/mbedcrypto_pic/entropy_alt.o
MBEDX509_OBJS = $(patsubst $(MBEDTLS_DIR)/library/%.c,$(OBJ_DIR)/pkgs/mbedx509/%.o,$(MBEDX509_SRCS))
MBEDX509_PIC_OBJS = $(patsubst $(MBEDTLS_DIR)/library/%.c,$(OBJ_DIR)/pkgs/mbedx509_pic/%.o,$(MBEDX509_SRCS))
MBEDTLS_OBJS = $(patsubst $(MBEDTLS_DIR)/library/%.c,$(OBJ_DIR)/pkgs/mbedtls/%.o,$(MBEDTLS_SRCS))
MBEDTLS_PIC_OBJS = $(patsubst $(MBEDTLS_DIR)/library/%.c,$(OBJ_DIR)/pkgs/mbedtls_pic/%.o,$(MBEDTLS_SRCS))
$(OBJ_DIR)/pkgs/mbedcrypto/lib/%.o: $(MBEDTLS_DIR)/library/%.c $(MBEDTLS_DIR)/triesta_mbedtls_config.h
	@mkdir -p $(dir $@)
	$(CC) $(PKG_CFLAGS) $(MBEDTLS_CFLAGS) -c $< -o $@
$(OBJ_DIR)/pkgs/mbedcrypto/3rd/%.o: $(MBEDTLS_DIR)/3rdparty/%.c $(MBEDTLS_DIR)/triesta_mbedtls_config.h
	@mkdir -p $(dir $@)
	$(CC) $(PKG_CFLAGS) $(MBEDTLS_CFLAGS) -c $< -o $@
$(OBJ_DIR)/pkgs/mbedcrypto/entropy_alt.o: user/libs/libcrypto/src/mbedtls_platform_entropy.c $(MBEDTLS_DIR)/triesta_mbedtls_config.h
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) $(MBEDTLS_CFLAGS) -c $< -o $@
$(OBJ_DIR)/pkgs/mbedcrypto_pic/lib/%.o: $(MBEDTLS_DIR)/library/%.c $(MBEDTLS_DIR)/triesta_mbedtls_config.h
	@mkdir -p $(dir $@)
	$(CC) $(PKG_PIC_CFLAGS) $(MBEDTLS_CFLAGS) -c $< -o $@
$(OBJ_DIR)/pkgs/mbedcrypto_pic/3rd/%.o: $(MBEDTLS_DIR)/3rdparty/%.c $(MBEDTLS_DIR)/triesta_mbedtls_config.h
	@mkdir -p $(dir $@)
	$(CC) $(PKG_PIC_CFLAGS) $(MBEDTLS_CFLAGS) -c $< -o $@
$(OBJ_DIR)/pkgs/mbedcrypto_pic/entropy_alt.o: user/libs/libcrypto/src/mbedtls_platform_entropy.c $(MBEDTLS_DIR)/triesta_mbedtls_config.h
	@mkdir -p $(dir $@)
	$(CC) $(USER_PIC_CFLAGS) $(MBEDTLS_CFLAGS) -c $< -o $@
$(OBJ_DIR)/pkgs/mbedx509/%.o: $(MBEDTLS_DIR)/library/%.c $(MBEDTLS_DIR)/triesta_mbedtls_config.h
	@mkdir -p $(dir $@)
	$(CC) $(PKG_CFLAGS) $(MBEDTLS_CFLAGS) -c $< -o $@
$(OBJ_DIR)/pkgs/mbedx509_pic/%.o: $(MBEDTLS_DIR)/library/%.c $(MBEDTLS_DIR)/triesta_mbedtls_config.h
	@mkdir -p $(dir $@)
	$(CC) $(PKG_PIC_CFLAGS) $(MBEDTLS_CFLAGS) -c $< -o $@
$(OBJ_DIR)/pkgs/mbedtls/%.o: $(MBEDTLS_DIR)/library/%.c $(MBEDTLS_DIR)/triesta_mbedtls_config.h
	@mkdir -p $(dir $@)
	$(CC) $(PKG_CFLAGS) $(MBEDTLS_CFLAGS) -c $< -o $@
$(OBJ_DIR)/pkgs/mbedtls_pic/%.o: $(MBEDTLS_DIR)/library/%.c $(MBEDTLS_DIR)/triesta_mbedtls_config.h
	@mkdir -p $(dir $@)
	$(CC) $(PKG_PIC_CFLAGS) $(MBEDTLS_CFLAGS) -c $< -o $@
$(LIBMBEDCRYPTO_A): $(MBEDCRYPTO_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^
$(LIBMBEDCRYPTO_SO): $(MBEDCRYPTO_PIC_OBJS) $(LIBC_SO)
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 $(USER_LDFLAGS) -shared -soname libmbedcrypto.so -o $@ $(MBEDCRYPTO_PIC_OBJS) $(LIBC_SO)
$(LIBMBEDX509_A): $(MBEDX509_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^
$(LIBMBEDX509_SO): $(MBEDX509_PIC_OBJS) $(LIBMBEDCRYPTO_SO) $(LIBC_SO)
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 $(USER_LDFLAGS) -shared -soname libmbedx509.so -o $@ $(MBEDX509_PIC_OBJS) $(LIBMBEDCRYPTO_SO) $(LIBC_SO)
$(LIBMBEDTLS_A): $(MBEDTLS_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^
$(LIBMBEDTLS_SO): $(MBEDTLS_PIC_OBJS) $(LIBMBEDX509_SO) $(LIBMBEDCRYPTO_SO) $(LIBC_SO)
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 $(USER_LDFLAGS) -shared -soname libmbedtls.so -o $@ $(MBEDTLS_PIC_OBJS) $(LIBMBEDX509_SO) $(LIBMBEDCRYPTO_SO) $(LIBC_SO)
include pkgs/ncurses/sources.mk
NCURSES_DIR = pkgs/ncurses
NCURSES_PUB_HDRS = $(addprefix $(NCURSES_DIR)/include/,curses.h ncurses.h term.h termcap.h unctrl.h ncurses_dll.h panel.h menu.h form.h eti.h)
NCURSES_CFLAGS = -DHAVE_CONFIG_H -DNDEBUG -I$(NCURSES_DIR)/include -I$(NCURSES_DIR)/ncurses -I$(NCURSES_DIR)/ncurses/tinfo --param max-inline-insns-single=1200
NCURSES_OBJS = $(patsubst $(NCURSES_DIR)/%.c,$(OBJ_DIR)/pkgs/ncurses/%.o,$(NCURSES_SRCS))
NCURSES_PIC_OBJS = $(patsubst $(NCURSES_DIR)/%.c,$(OBJ_DIR)/pkgs/ncurses_pic/%.o,$(NCURSES_SRCS))
PANEL_OBJS = $(patsubst $(NCURSES_DIR)/%.c,$(OBJ_DIR)/pkgs/ncurses/%.o,$(PANEL_SRCS))
PANEL_PIC_OBJS = $(patsubst $(NCURSES_DIR)/%.c,$(OBJ_DIR)/pkgs/ncurses_pic/%.o,$(PANEL_SRCS))
MENU_OBJS = $(patsubst $(NCURSES_DIR)/%.c,$(OBJ_DIR)/pkgs/ncurses/%.o,$(MENU_SRCS))
MENU_PIC_OBJS = $(patsubst $(NCURSES_DIR)/%.c,$(OBJ_DIR)/pkgs/ncurses_pic/%.o,$(MENU_SRCS))
FORM_OBJS = $(patsubst $(NCURSES_DIR)/%.c,$(OBJ_DIR)/pkgs/ncurses/%.o,$(FORM_SRCS))
FORM_PIC_OBJS = $(patsubst $(NCURSES_DIR)/%.c,$(OBJ_DIR)/pkgs/ncurses_pic/%.o,$(FORM_SRCS))
$(OBJ_DIR)/pkgs/ncurses/ncurses/%.o: $(NCURSES_DIR)/ncurses/%.c
	@mkdir -p $(dir $@)
	$(CC) $(PKG_CFLAGS) $(NCURSES_CFLAGS) -DBUILDING_NCURSES -DNCURSES_STATIC -c $< -o $@
$(OBJ_DIR)/pkgs/ncurses_pic/ncurses/%.o: $(NCURSES_DIR)/ncurses/%.c
	@mkdir -p $(dir $@)
	$(CC) $(PKG_PIC_CFLAGS) $(NCURSES_CFLAGS) -DBUILDING_NCURSES -c $< -o $@
$(OBJ_DIR)/pkgs/ncurses/panel/%.o: $(NCURSES_DIR)/panel/%.c
	@mkdir -p $(dir $@)
	$(CC) $(PKG_CFLAGS) $(NCURSES_CFLAGS) -DBUILDING_PANEL -I$(NCURSES_DIR)/panel -DNCURSES_STATIC -c $< -o $@
$(OBJ_DIR)/pkgs/ncurses_pic/panel/%.o: $(NCURSES_DIR)/panel/%.c
	@mkdir -p $(dir $@)
	$(CC) $(PKG_PIC_CFLAGS) $(NCURSES_CFLAGS) -DBUILDING_PANEL -I$(NCURSES_DIR)/panel -c $< -o $@
$(OBJ_DIR)/pkgs/ncurses/menu/%.o: $(NCURSES_DIR)/menu/%.c
	@mkdir -p $(dir $@)
	$(CC) $(PKG_CFLAGS) $(NCURSES_CFLAGS) -DBUILDING_MENU -I$(NCURSES_DIR)/menu -DNCURSES_STATIC -c $< -o $@
$(OBJ_DIR)/pkgs/ncurses_pic/menu/%.o: $(NCURSES_DIR)/menu/%.c
	@mkdir -p $(dir $@)
	$(CC) $(PKG_PIC_CFLAGS) $(NCURSES_CFLAGS) -DBUILDING_MENU -I$(NCURSES_DIR)/menu -c $< -o $@
$(OBJ_DIR)/pkgs/ncurses/form/%.o: $(NCURSES_DIR)/form/%.c
	@mkdir -p $(dir $@)
	$(CC) $(PKG_CFLAGS) $(NCURSES_CFLAGS) -DBUILDING_FORM -I$(NCURSES_DIR)/form -DNCURSES_STATIC -c $< -o $@
$(OBJ_DIR)/pkgs/ncurses_pic/form/%.o: $(NCURSES_DIR)/form/%.c
	@mkdir -p $(dir $@)
	$(CC) $(PKG_PIC_CFLAGS) $(NCURSES_CFLAGS) -DBUILDING_FORM -I$(NCURSES_DIR)/form -c $< -o $@
$(LIBNCURSES_A): $(NCURSES_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^
$(LIBNCURSES_SO): $(NCURSES_PIC_OBJS) $(LIBC_SO)
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 $(USER_LDFLAGS) -shared -soname libncursesw.so -o $@ $(NCURSES_PIC_OBJS) $(LIBC_SO)
$(LIBPANEL_A): $(PANEL_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^
$(LIBPANEL_SO): $(PANEL_PIC_OBJS) $(LIBNCURSES_SO) $(LIBC_SO)
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 $(USER_LDFLAGS) -shared -soname libpanelw.so -o $@ $(PANEL_PIC_OBJS) $(LIBNCURSES_SO) $(LIBC_SO)
$(LIBMENU_A): $(MENU_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^
$(LIBMENU_SO): $(MENU_PIC_OBJS) $(LIBNCURSES_SO) $(LIBC_SO)
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 $(USER_LDFLAGS) -shared -soname libmenuw.so -o $@ $(MENU_PIC_OBJS) $(LIBNCURSES_SO) $(LIBC_SO)
$(LIBFORM_A): $(FORM_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^
$(LIBFORM_SO): $(FORM_PIC_OBJS) $(LIBNCURSES_SO) $(LIBC_SO)
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 $(USER_LDFLAGS) -shared -soname libformw.so -o $@ $(FORM_PIC_OBJS) $(LIBNCURSES_SO) $(LIBC_SO)
include pkgs/nano/sources.mk
NANO_DIR = pkgs/nano
NANO_ELF = $(OBJ_DIR)/cmds/nano.elf
NANO_SYNTAX_FILES = $(wildcard $(NANO_DIR)/syntax/*.nanorc)
NANO_PRE_CFLAGS = -I$(NANO_DIR) -I$(NANO_DIR)/lib -I$(NANO_DIR)/src -I$(NCURSES_DIR)/include -I$(NCURSES_DIR)/include/ncursesw
NANO_CFLAGS = -DHAVE_CONFIG_H $(PKG_TRIPLET_FLAGS)
NANO_LIB_OBJS = $(patsubst $(NANO_DIR)/%.c,$(OBJ_DIR)/pkgs/nano/%.o,$(NANO_LIB_SRCS))
NANO_OBJS = $(patsubst $(NANO_DIR)/%.c,$(OBJ_DIR)/pkgs/nano/%.o,$(NANO_SRCS))
$(OBJ_DIR)/pkgs/nano/%.o: $(NANO_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(NANO_PRE_CFLAGS) $(PKG_PIC_CFLAGS) $(NANO_CFLAGS) -c $< -o $@
$(NANO_ELF): $(NANO_OBJS) $(NANO_LIB_OBJS) $(OBJ_DIR)/libc/crt0.o $(LIBNCURSES_SO) $(LIBC_SO) user/linker_dyn.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 $(USER_LDFLAGS) --no-relax -T user/linker_dyn.ld -dynamic-linker /System/Libraries/ld.so $(OBJ_DIR)/libc/crt0.o $(NANO_OBJS) $(NANO_LIB_OBJS) $(LIBNCURSES_SO) $(LIBC_SO) -o $@
include pkgs/curl/sources.mk
CURL_DIR = pkgs/curl
LIBCURL_A = $(OBJ_DIR)/libcurl.a
LIBCURL_SO = $(OBJ_DIR)/libcurl.so
CURL_ELF = $(OBJ_DIR)/cmds/curl.elf
CURL_PUB_HDRS = $(wildcard $(CURL_DIR)/include/curl/*.h)
CURL_INC_FLAGS = -I$(CURL_DIR)/include -I$(CURL_DIR)/lib -I$(ZLIB_DIR)
CURL_COMMON_FLAGS = -DHAVE_CONFIG_H $(PKG_TRIPLET_FLAGS)
CURL_LIB_OBJS = $(patsubst $(CURL_DIR)/%.c,$(OBJ_DIR)/pkgs/curl_lib/%.o,$(CURL_LIB_SRCS))
CURL_LIB_PIC_OBJS = $(patsubst $(CURL_DIR)/%.c,$(OBJ_DIR)/pkgs/curl_lib_pic/%.o,$(CURL_LIB_SRCS))
CURL_TOOL_OBJS = $(patsubst $(CURL_DIR)/%.c,$(OBJ_DIR)/pkgs/curl_tool/%.o,$(CURL_TOOL_SRCS))
$(OBJ_DIR)/pkgs/curl_lib/%.o: $(CURL_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CURL_INC_FLAGS) $(PKG_CFLAGS) $(CURL_COMMON_FLAGS) -DBUILDING_LIBCURL -DCURL_STATICLIB -c $< -o $@
$(OBJ_DIR)/pkgs/curl_lib_pic/%.o: $(CURL_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CURL_INC_FLAGS) $(PKG_PIC_CFLAGS) $(CURL_COMMON_FLAGS) -DBUILDING_LIBCURL -c $< -o $@
$(OBJ_DIR)/pkgs/curl_tool/%.o: $(CURL_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CURL_INC_FLAGS) -I$(CURL_DIR)/src $(PKG_PIC_CFLAGS) $(CURL_COMMON_FLAGS) -c $< -o $@
$(LIBCURL_A): $(CURL_LIB_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^
$(LIBCURL_SO): $(CURL_LIB_PIC_OBJS) $(LIBMBEDTLS_SO) $(LIBMBEDX509_SO) $(LIBMBEDCRYPTO_SO) $(LIBZ_SO) $(LIBC_SO)
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 $(USER_LDFLAGS) -shared -soname libcurl.so -o $@ $(CURL_LIB_PIC_OBJS) $(LIBMBEDTLS_SO) $(LIBMBEDX509_SO) $(LIBMBEDCRYPTO_SO) $(LIBZ_SO) $(LIBC_SO)
$(CURL_ELF): $(CURL_TOOL_OBJS) $(OBJ_DIR)/libc/crt0.o $(LIBCURL_SO) $(LIBMBEDTLS_SO) $(LIBMBEDX509_SO) $(LIBMBEDCRYPTO_SO) $(LIBZ_SO) $(LIBC_SO) user/linker_dyn.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 $(USER_LDFLAGS) --no-relax -T user/linker_dyn.ld -dynamic-linker /System/Libraries/ld.so $(OBJ_DIR)/libc/crt0.o $(CURL_TOOL_OBJS) $(LIBCURL_SO) $(LIBMBEDTLS_SO) $(LIBMBEDX509_SO) $(LIBMBEDCRYPTO_SO) $(LIBZ_SO) $(LIBC_SO) -o $@
include pkgs/openssh/sources.mk
OPENSSH_DIR = pkgs/openssh
LIBOPENBSD_COMPAT_A = $(OBJ_DIR)/libopenbsd-compat.a
LIBSSH_A = $(OBJ_DIR)/libssh.a
SSH_ELF = $(OBJ_DIR)/cmds/ssh.elf
SCP_ELF = $(OBJ_DIR)/cmds/scp.elf
SFTP_ELF = $(OBJ_DIR)/cmds/sftp.elf
SSH_KEYGEN_ELF = $(OBJ_DIR)/cmds/ssh-keygen.elf
SSHD_ELF = $(OBJ_DIR)/server/sshd.elf
SSHD_SESSION_ELF = $(OBJ_DIR)/server/sshd-session.elf
SSHD_AUTH_ELF = $(OBJ_DIR)/server/sshd-auth.elf
SFTP_SERVER_ELF = $(OBJ_DIR)/server/sftp-server.elf
OPENSSH_CLIENT_ELFS = $(SSH_ELF) $(SCP_ELF) $(SFTP_ELF) $(SSH_KEYGEN_ELF)
OPENSSH_SERVER_ELFS = $(SSHD_ELF) $(SSHD_SESSION_ELF) $(SSHD_AUTH_ELF) $(SFTP_SERVER_ELF)
OPENSSH_ELFS = $(OPENSSH_CLIENT_ELFS) $(OPENSSH_SERVER_ELFS)
SSH_HOST_ED25519 = $(OBJ_DIR)/ssh_keys/ssh_host_ed25519_key
SSH_HOST_ECDSA = $(OBJ_DIR)/ssh_keys/ssh_host_ecdsa_key
OPENSSH_INC_FLAGS = -I$(OPENSSH_DIR) -I$(OPENSSH_DIR)/triesta-compat-include -I$(ZLIB_DIR)
OPENSSH_PATHS_FLAGS = \
	-DSSHDIR=\"/System/Server/ssh\" \
	-D_PATH_SSH_PROGRAM=\"/System/Commands/ssh\" \
	-D_PATH_SSH_ASKPASS_DEFAULT=\"/System/Server/ssh-askpass.elf\" \
	-D_PATH_SFTP_SERVER=\"/System/Server/sftp-server.elf\" \
	-D_PATH_SSH_KEY_SIGN=\"/System/Server/ssh-keysign.elf\" \
	-D_PATH_SSHD_SESSION=\"/System/Server/sshd-session.elf\" \
	-D_PATH_SSHD_AUTH=\"/System/Server/sshd-auth.elf\" \
	-D_PATH_SSH_PKCS11_HELPER=\"/System/Server/ssh-pkcs11-helper.elf\" \
	-D_PATH_SSH_SK_HELPER=\"/System/Server/ssh-sk-helper.elf\" \
	-D_PATH_SSH_PIDDIR=\"/System/Server\" \
	-D_PATH_PRIVSEP_CHROOT_DIR=\"/System/Server/ssh-empty\"
OPENSSH_COMMON_FLAGS = -DHAVE_CONFIG_H $(OPENSSH_PATHS_FLAGS) -Wno-error=discarded-qualifiers -Wno-error=format-truncation -Wno-pointer-sign -Wno-unused-parameter -Wno-unused-result -fzero-call-used-regs=used -ftrivial-auto-var-init=zero -fno-builtin-memset $(PKG_POSIX_CFLAGS) -idirafter $(OPENSSH_DIR)/openbsd-compat
OPENBSD_COMPAT_OBJS = $(patsubst $(OPENSSH_DIR)/%.c,$(OBJ_DIR)/pkgs/openssh/%.o,$(OPENBSD_COMPAT_SRCS))
OPENSSH_LIBSSH_OBJS = $(patsubst $(OPENSSH_DIR)/%.c,$(OBJ_DIR)/pkgs/openssh/%.o,$(OPENSSH_LIBSSH_SRCS))
OPENSSH_SSH_OBJS = $(patsubst $(OPENSSH_DIR)/%.c,$(OBJ_DIR)/pkgs/openssh/%.o,$(OPENSSH_SSH_SRCS))
OPENSSH_SCP_OBJS = $(patsubst $(OPENSSH_DIR)/%.c,$(OBJ_DIR)/pkgs/openssh/%.o,$(OPENSSH_SCP_SRCS))
OPENSSH_SFTP_OBJS = $(patsubst $(OPENSSH_DIR)/%.c,$(OBJ_DIR)/pkgs/openssh/%.o,$(OPENSSH_SFTP_SRCS))
OPENSSH_SSHKEYGEN_OBJS = $(patsubst $(OPENSSH_DIR)/%.c,$(OBJ_DIR)/pkgs/openssh/%.o,$(OPENSSH_SSHKEYGEN_SRCS))
OPENSSH_SSHD_OBJS = $(patsubst $(OPENSSH_DIR)/%.c,$(OBJ_DIR)/pkgs/openssh/%.o,$(OPENSSH_SSHD_SRCS))
OPENSSH_SSHD_SESSION_OBJS = $(patsubst $(OPENSSH_DIR)/%.c,$(OBJ_DIR)/pkgs/openssh/%.o,$(OPENSSH_SSHD_SESSION_SRCS))
OPENSSH_SSHD_AUTH_OBJS = $(patsubst $(OPENSSH_DIR)/%.c,$(OBJ_DIR)/pkgs/openssh/%.o,$(OPENSSH_SSHD_AUTH_SRCS))
OPENSSH_SFTPSERVER_OBJS = $(patsubst $(OPENSSH_DIR)/%.c,$(OBJ_DIR)/pkgs/openssh/%.o,$(OPENSSH_SFTPSERVER_SRCS))
$(OBJ_DIR)/pkgs/openssh/%.o: $(OPENSSH_DIR)/%.c $(OPENSSH_DIR)/config.h
	@mkdir -p $(dir $@)
	$(CC) $(OPENSSH_INC_FLAGS) $(PKG_PIC_CFLAGS) $(OPENSSH_COMMON_FLAGS) -c $< -o $@
$(LIBOPENBSD_COMPAT_A): $(OPENBSD_COMPAT_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^
$(LIBSSH_A): $(OPENSSH_LIBSSH_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^
OPENSSH_DEPS = $(LIBSSH_A) $(LIBOPENBSD_COMPAT_A) $(OBJ_DIR)/libc/crt0.o $(LIBM_A) $(LIBCRYPTO_SO) $(CRYPTO_PKG_SO) $(LIBZ_SO) $(LIBC_SO) user/linker_dyn.ld
OPENSSH_LINK_LIBS = $(LIBSSH_A) $(LIBOPENBSD_COMPAT_A) $(LIBM_A) --as-needed $(LIBCRYPTO_SO) $(CRYPTO_PKG_SO) --no-as-needed $(LIBZ_SO) $(LIBC_SO)
define openssh_link_rule
$(1): $(2) $(OPENSSH_DEPS)
	@mkdir -p $$(dir $$@)
	$(LD) -m elf_x86_64 $(USER_LDFLAGS) --no-relax -T user/linker_dyn.ld -dynamic-linker /System/Libraries/ld.so $(OBJ_DIR)/libc/crt0.o $(2) $(OPENSSH_LINK_LIBS) -o $$@
endef
$(eval $(call openssh_link_rule,$(SSH_ELF),$(OPENSSH_SSH_OBJS)))
$(eval $(call openssh_link_rule,$(SCP_ELF),$(OPENSSH_SCP_OBJS)))
$(eval $(call openssh_link_rule,$(SFTP_ELF),$(OPENSSH_SFTP_OBJS)))
$(eval $(call openssh_link_rule,$(SSH_KEYGEN_ELF),$(OPENSSH_SSHKEYGEN_OBJS)))
$(eval $(call openssh_link_rule,$(SSHD_ELF),$(OPENSSH_SSHD_OBJS)))
$(eval $(call openssh_link_rule,$(SSHD_SESSION_ELF),$(OPENSSH_SSHD_SESSION_OBJS)))
$(eval $(call openssh_link_rule,$(SSHD_AUTH_ELF),$(OPENSSH_SSHD_AUTH_OBJS)))
$(eval $(call openssh_link_rule,$(SFTP_SERVER_ELF),$(OPENSSH_SFTPSERVER_OBJS)))
$(SSH_HOST_ED25519):
	@mkdir -p $(dir $@)
	rm -f $@ $@.pub
	ssh-keygen -q -N "" -t ed25519 -f $@
$(SSH_HOST_ECDSA):
	@mkdir -p $(dir $@)
	rm -f $@ $@.pub
	ssh-keygen -q -N "" -t ecdsa -b 256 -f $@
GNU_BINUTILS_STAMP = $(OBJ_DIR)/pkgs/gnu_binutils.stamp
GCC_STAMP = $(OBJ_DIR)/pkgs/gcc.stamp
$(GNU_BINUTILS_STAMP): pkgs/gnu_binutils/VERSION pkgs/gnu_binutils/build.sh \
		pkgs/gnu_binutils/patches/binutils-2.43.1-triesta.patch \
		pkgs/gnu_binutils/overlay/ld/emulparams/elf_x86_64_triesta.sh
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/gnu_binutils/build.sh
	@touch $@
$(GCC_STAMP): pkgs/gcc/VERSION pkgs/gcc/build.sh \
		pkgs/gcc/patches/gcc-14.2.0-triesta.patch \
		pkgs/gcc/overlay/gcc/config/triesta.h
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/gcc/build.sh
	@touch $@
MAKE_STAMP = $(OBJ_DIR)/pkgs/make.stamp
XZ_STAMP = $(OBJ_DIR)/pkgs/xz.stamp
LIBARCHIVE_STAMP = $(OBJ_DIR)/pkgs/libarchive.stamp
GZIP_STAMP = $(OBJ_DIR)/pkgs/gzip.stamp
NINJA_STAMP = $(OBJ_DIR)/pkgs/ninja.stamp
CMAKE_STAMP = $(OBJ_DIR)/pkgs/cmake.stamp
PERL_STAMP = $(OBJ_DIR)/pkgs/perl.stamp
GIT_STAMP = $(OBJ_DIR)/pkgs/git.stamp
NASM_STAMP = $(OBJ_DIR)/pkgs/nasm.stamp
DASH_STAMP = $(OBJ_DIR)/pkgs/dash.stamp
M4_STAMP = $(OBJ_DIR)/pkgs/m4.stamp
AUTOCONF_STAMP = $(OBJ_DIR)/pkgs/autoconf.stamp
AUTOMAKE_STAMP = $(OBJ_DIR)/pkgs/automake.stamp
PKGCONF_STAMP = $(OBJ_DIR)/pkgs/pkgconf.stamp
PATCH_STAMP = $(OBJ_DIR)/pkgs/patch.stamp
BISON_STAMP = $(OBJ_DIR)/pkgs/bison.stamp
FLEX_STAMP = $(OBJ_DIR)/pkgs/flex.stamp
BZIP2_STAMP = $(OBJ_DIR)/pkgs/bzip2.stamp
ZSTD_STAMP = $(OBJ_DIR)/pkgs/zstd.stamp
LIBFFI_STAMP = $(OBJ_DIR)/pkgs/libffi.stamp
EXPAT_STAMP = $(OBJ_DIR)/pkgs/expat.stamp
PCRE2_STAMP = $(OBJ_DIR)/pkgs/pcre2.stamp
SQLITE3_STAMP = $(OBJ_DIR)/pkgs/sqlite3.stamp
READLINE_STAMP = $(OBJ_DIR)/pkgs/readline.stamp
LUA_STAMP = $(OBJ_DIR)/pkgs/lua.stamp
PYTHON_STAMP = $(OBJ_DIR)/pkgs/python.stamp
LESS_STAMP = $(OBJ_DIR)/pkgs/less.stamp
BC_STAMP = $(OBJ_DIR)/pkgs/bc.stamp
JQ_STAMP = $(OBJ_DIR)/pkgs/jq.stamp
FILE_STAMP = $(OBJ_DIR)/pkgs/file.stamp
VIM_STAMP = $(OBJ_DIR)/pkgs/vim.stamp
RSYNC_STAMP = $(OBJ_DIR)/pkgs/rsync.stamp
SOCAT_STAMP = $(OBJ_DIR)/pkgs/socat.stamp
IPERF3_STAMP = $(OBJ_DIR)/pkgs/iperf3.stamp
LIGHTTPD_STAMP = $(OBJ_DIR)/pkgs/lighttpd.stamp
VALKEY_STAMP = $(OBJ_DIR)/pkgs/valkey.stamp
$(MAKE_STAMP): pkgs/make/VERSION pkgs/make/build.sh
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/make/build.sh
	@touch $@
$(XZ_STAMP): pkgs/xz/VERSION pkgs/xz/SHA256 pkgs/xz/build.sh | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/xz/build.sh
	@touch $@
$(LIBARCHIVE_STAMP): pkgs/libarchive/VERSION pkgs/libarchive/SHA256 pkgs/libarchive/build.sh | $(LIBZ_A) $(XZ_STAMP) $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/libarchive/build.sh
	@touch $@
$(GZIP_STAMP): pkgs/gzip/VERSION pkgs/gzip/SHA256 pkgs/gzip/build.sh | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/gzip/build.sh
	@touch $@
$(NINJA_STAMP): pkgs/ninja/VERSION pkgs/ninja/SHA256 pkgs/ninja/build.sh \
		pkgs/ninja/patches/ninja-1.13.1-triesta.patch | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/ninja/build.sh
	@touch $@
$(CMAKE_STAMP): pkgs/cmake/VERSION pkgs/cmake/SHA256 pkgs/cmake/build.sh \
		pkgs/cmake/patches/cmake-4.5.1-triesta.patch \
		pkgs/cmake/overlay/Utilities/cmlibuv/src/unix/triesta.c \
		| $(LIBZ_SO) $(LIBCURL_SO) $(XZ_STAMP) $(LIBARCHIVE_STAMP) $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/cmake/build.sh
	@touch $@
$(PERL_STAMP): pkgs/perl/VERSION pkgs/perl/SHA256 pkgs/perl/build.sh | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/perl/build.sh
	@touch $@
$(GIT_STAMP): pkgs/git/VERSION pkgs/git/SHA256 pkgs/git/build.sh | $(LIBZ_SO) $(LIBCURL_SO) $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/git/build.sh
	@touch $@
$(NASM_STAMP): pkgs/nasm/VERSION pkgs/nasm/SHA256 pkgs/nasm/build.sh | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/nasm/build.sh
	@touch $@
$(DASH_STAMP): pkgs/dash/VERSION pkgs/dash/SHA256 pkgs/dash/build.sh | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/dash/build.sh
	@touch $@
$(M4_STAMP): pkgs/m4/VERSION pkgs/m4/SHA256 pkgs/m4/build.sh | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/m4/build.sh
	@touch $@
$(AUTOCONF_STAMP): pkgs/autoconf/VERSION pkgs/autoconf/SHA256 pkgs/autoconf/build.sh
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/autoconf/build.sh
	@touch $@
$(AUTOMAKE_STAMP): pkgs/automake/VERSION pkgs/automake/SHA256 pkgs/automake/build.sh $(AUTOCONF_STAMP)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/automake/build.sh
	@touch $@
$(PKGCONF_STAMP): pkgs/pkgconf/VERSION pkgs/pkgconf/SHA256 pkgs/pkgconf/build.sh | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/pkgconf/build.sh
	@touch $@
$(PATCH_STAMP): pkgs/patch/VERSION pkgs/patch/SHA256 pkgs/patch/build.sh | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/patch/build.sh
	@touch $@
$(BISON_STAMP): pkgs/bison/VERSION pkgs/bison/SHA256 pkgs/bison/build.sh | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/bison/build.sh
	@touch $@
$(FLEX_STAMP): pkgs/flex/VERSION pkgs/flex/SHA256 pkgs/flex/build.sh | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/flex/build.sh
	@touch $@
$(BZIP2_STAMP): pkgs/bzip2/VERSION pkgs/bzip2/SHA256 pkgs/bzip2/build.sh | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/bzip2/build.sh
	@touch $@
$(ZSTD_STAMP): pkgs/zstd/VERSION pkgs/zstd/SHA256 pkgs/zstd/build.sh | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/zstd/build.sh
	@touch $@
$(LIBFFI_STAMP): pkgs/libffi/VERSION pkgs/libffi/SHA256 pkgs/libffi/build.sh | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/libffi/build.sh
	@touch $@
$(EXPAT_STAMP): pkgs/expat/VERSION pkgs/expat/SHA256 pkgs/expat/build.sh | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/expat/build.sh
	@touch $@
$(PCRE2_STAMP): pkgs/pcre2/VERSION pkgs/pcre2/SHA256 pkgs/pcre2/build.sh | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/pcre2/build.sh
	@touch $@
$(SQLITE3_STAMP): pkgs/sqlite3/VERSION pkgs/sqlite3/SHA256 pkgs/sqlite3/build.sh | $(READLINE_STAMP) $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/sqlite3/build.sh
	@touch $@
$(READLINE_STAMP): pkgs/readline/VERSION pkgs/readline/SHA256 pkgs/readline/build.sh | $(LIBNCURSES_A) $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/readline/build.sh
	@touch $@
$(LUA_STAMP): pkgs/lua/VERSION pkgs/lua/SHA256 pkgs/lua/build.sh | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/lua/build.sh
	@touch $@
$(PYTHON_STAMP): pkgs/python/VERSION pkgs/python/SHA256 pkgs/python/build.sh | $(LIBZ_A) $(XZ_STAMP) $(BZIP2_STAMP) $(LIBFFI_STAMP) $(EXPAT_STAMP) $(SQLITE3_STAMP) $(READLINE_STAMP) $(LIBNCURSES_A) $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/python/build.sh
	@touch $@
$(LESS_STAMP): pkgs/less/VERSION pkgs/less/SHA256 pkgs/less/build.sh | $(LIBNCURSES_A) $(PCRE2_STAMP) $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/less/build.sh
	@touch $@
$(BC_STAMP): pkgs/bc/VERSION pkgs/bc/SHA256 pkgs/bc/build.sh | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/bc/build.sh
	@touch $@
$(JQ_STAMP): pkgs/jq/VERSION pkgs/jq/SHA256 pkgs/jq/build.sh | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/jq/build.sh
	@touch $@
$(FILE_STAMP): pkgs/file/VERSION pkgs/file/SHA256 pkgs/file/build.sh | $(LIBZ_A) $(BZIP2_STAMP) $(XZ_STAMP) $(ZSTD_STAMP) $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/file/build.sh
	@touch $@
$(VIM_STAMP): pkgs/vim/VERSION pkgs/vim/SHA256 pkgs/vim/build.sh | $(LIBNCURSES_A) $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/vim/build.sh
	@touch $@
$(RSYNC_STAMP): pkgs/rsync/VERSION pkgs/rsync/SHA256 pkgs/rsync/build.sh | $(LIBZ_A) $(ZSTD_STAMP) $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/rsync/build.sh
	@touch $@
$(SOCAT_STAMP): pkgs/socat/VERSION pkgs/socat/SHA256 pkgs/socat/build.sh | $(READLINE_STAMP) $(LIBNCURSES_A) $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/socat/build.sh
	@touch $@
$(IPERF3_STAMP): pkgs/iperf3/VERSION pkgs/iperf3/SHA256 pkgs/iperf3/build.sh | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/iperf3/build.sh
	@touch $@
$(LIGHTTPD_STAMP): pkgs/lighttpd/VERSION pkgs/lighttpd/SHA256 pkgs/lighttpd/build.sh | $(LIBMBEDTLS_A) $(LIBZ_A) $(ZSTD_STAMP) $(PCRE2_STAMP) $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/lighttpd/build.sh
	@touch $@
$(VALKEY_STAMP): pkgs/valkey/VERSION pkgs/valkey/SHA256 pkgs/valkey/build.sh | $(LIBC_SO)
	@mkdir -p $(dir $@)
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh pkgs/valkey/build.sh
	@touch $@

## end