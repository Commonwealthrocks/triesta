## Makefile
## last updated: 27/12/2026
.PHONY: all kernel user pkgs images uefi tests sysroot check \
	fuzz fuzz-start fuzz-status fuzz-stop fuzz-repro \
	run run-only run-noaccel run-only-noaccel run-uefi run-uefi-noaccel \
	boot boot-noaccel qemu qemu-accel qemu-noaccel run-vga run-vga-noaccel debug \
	clean clean-os clean-pkgs rebuild rebuild-os rebuild-pkgs help
.SECONDARY:
CC = gcc
AR = ar
LD = ld
OBJ_DIR = binary_files
KRNL_DIR = krnl
BOOT_DIR = boot
GCC_INC := $(shell $(CC) -print-file-name=include)
OPTFLAGS = -O2 -fno-strict-aliasing -fno-builtin -fno-tree-loop-distribute-patterns
DEPFLAGS = -MMD -MP
COMMON_FLAGS = -std=gnu17 -m64 -mabi=sysv $(OPTFLAGS) $(DEPFLAGS) -ffreestanding -nostdlib -mno-red-zone -mno-stack-arg-probe
KRNL_CFLAGS = $(COMMON_FLAGS) -mgeneral-regs-only -fno-pie -I$(KRNL_DIR) -Ipkgs/uacpi/include -DUACPI_USE_BUILTIN_STRING
USER_INC_FLAGS = -Iuser/libs/libc/include -Iuser/libs/libtin32b/include -Iuser/libs/libcrypto/include -Ipkgs/argon2id/include -Ipkgs/blake2b/ref -Ipkgs/mbedtls/include -Ipkgs/mbedtls -DMBEDTLS_USER_CONFIG_FILE=\"triesta_mbedtls_config.h\"
USER_CFLAGS = $(COMMON_FLAGS) -mcmodel=large -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-pie $(USER_INC_FLAGS)
USER_PIC_CFLAGS = $(COMMON_FLAGS) -fPIC -fno-asynchronous-unwind-tables -fno-unwind-tables $(USER_INC_FLAGS)
rwildcard = $(shell find $(1) -type f -name '$(2)')
KRNL_SRCS = $(call rwildcard,$(KRNL_DIR),*.c)
KRNL_OBJS = $(patsubst $(KRNL_DIR)/%.c,$(OBJ_DIR)/%.o,$(KRNL_SRCS))
UACPI_SRCS = $(wildcard pkgs/uacpi/source/*.c)
UACPI_OBJS = $(patsubst pkgs/uacpi/source/%.c,$(OBJ_DIR)/uacpi/%.o,$(UACPI_SRCS))
BOOT_OBJS = $(OBJ_DIR)/isr.o
LIBC_SRCS = $(call rwildcard,user/libs/libc/src,*.c)
LIBC_OBJS = $(patsubst user/libs/libc/src/%.c,$(OBJ_DIR)/libc/%.o,$(LIBC_SRCS))
LIBC_SO_SRCS = $(filter-out user/libs/libc/src/crt0.c,$(LIBC_SRCS))
LIBC_SO_OBJS = $(patsubst user/libs/libc/src/%.c,$(OBJ_DIR)/libc_pic/%.o,$(LIBC_SO_SRCS))
CRT_OBJS = $(OBJ_DIR)/libc/crt0.o $(OBJ_DIR)/libc/crti.o $(OBJ_DIR)/libc/crtn.o
LIBC_A = $(OBJ_DIR)/libc.a
LIBC_SO = $(OBJ_DIR)/libc.so
LIBM_A = $(OBJ_DIR)/libm.a
LIBDL_A = $(OBJ_DIR)/libdl.a
LIBPTHREAD_A = $(OBJ_DIR)/libpthread.a
LIBSSP_A = $(OBJ_DIR)/libssp.a
LIBSSP_NS_A = $(OBJ_DIR)/libssp_nonshared.a
LIBTIN32B_SRCS = $(call rwildcard,user/libs/libtin32b/src,*.c)
LIBTIN32B_OBJS = $(patsubst user/libs/libtin32b/src/%.c,$(OBJ_DIR)/libtin32b/%.o,$(LIBTIN32B_SRCS))
LIBTIN32B_A = $(OBJ_DIR)/libtin32b.a
LIBCRYPTO_SRCS = $(filter-out user/libs/libcrypto/src/mbedtls_platform_entropy.c,$(call rwildcard,user/libs/libcrypto/src,*.c))
LIBCRYPTO_OBJS = $(patsubst user/libs/libcrypto/src/%.c,$(OBJ_DIR)/libcrypto/%.o,$(LIBCRYPTO_SRCS))
LIBCRYPTO_PIC_OBJS = $(patsubst user/libs/libcrypto/src/%.c,$(OBJ_DIR)/libcrypto_pic/%.o,$(LIBCRYPTO_SRCS))
LIBCRYPTO_A = $(OBJ_DIR)/libcrypto.a
LIBCRYPTO_SO = $(OBJ_DIR)/libcrypto.so
LIBBLAKE2B_A = $(OBJ_DIR)/libblake2b.a
LIBBLAKE2B_SO = $(OBJ_DIR)/libblake2b.so
LIBARGON2ID_A = $(OBJ_DIR)/libargon2id.a
LIBARGON2ID_SO = $(OBJ_DIR)/libargon2id.so
LIBMBEDCRYPTO_A = $(OBJ_DIR)/libmbedcrypto.a
LIBMBEDCRYPTO_SO = $(OBJ_DIR)/libmbedcrypto.so
LIBMBEDX509_A = $(OBJ_DIR)/libmbedx509.a
LIBMBEDX509_SO = $(OBJ_DIR)/libmbedx509.so
LIBMBEDTLS_A = $(OBJ_DIR)/libmbedtls.a
LIBMBEDTLS_SO = $(OBJ_DIR)/libmbedtls.so
CRYPTO_PKG_A = $(LIBBLAKE2B_A) $(LIBARGON2ID_A) $(LIBMBEDCRYPTO_A) $(LIBMBEDX509_A) $(LIBMBEDTLS_A)
CRYPTO_PKG_SO = $(LIBBLAKE2B_SO) $(LIBARGON2ID_SO) $(LIBMBEDCRYPTO_SO) $(LIBMBEDX509_SO) $(LIBMBEDTLS_SO)
LIBZ_A = $(OBJ_DIR)/libz.a
LIBZ_SO = $(OBJ_DIR)/libz.so
LIBNCURSES_A = $(OBJ_DIR)/libncursesw.a
LIBNCURSES_SO = $(OBJ_DIR)/libncursesw.so
LIBPANEL_A = $(OBJ_DIR)/libpanelw.a
LIBPANEL_SO = $(OBJ_DIR)/libpanelw.so
LIBMENU_A = $(OBJ_DIR)/libmenuw.a
LIBMENU_SO = $(OBJ_DIR)/libmenuw.so
LIBFORM_A = $(OBJ_DIR)/libformw.a
LIBFORM_SO = $(OBJ_DIR)/libformw.so
CMD_SRCS = $(wildcard user/cmds/*.c)
CMD_ELFS = $(patsubst user/cmds/%.c,$(OBJ_DIR)/cmds/%.elf,$(CMD_SRCS))
SHELL_SRCS = $(wildcard user/shell/*.c)
SHELL_OBJS = $(patsubst user/shell/%.c,$(OBJ_DIR)/shell/%.o,$(SHELL_SRCS))
ASI_SRCS = $(wildcard user/services/asi/*.c)
ASI_OBJS = $(patsubst user/services/asi/%.c,$(OBJ_DIR)/services/asi/%.o,$(ASI_SRCS))
TELNETD_SRCS = $(wildcard user/services/telnetd/*.c)
TELNETD_OBJS = $(patsubst user/services/telnetd/%.c,$(OBJ_DIR)/services/telnetd/%.o,$(TELNETD_SRCS))
TEST_SRCS = $(wildcard user/tests/*.c)
TEST_ELFS = $(patsubst user/tests/%.c,$(OBJ_DIR)/tests/%.elf,$(TEST_SRCS))
LIBDLTEST_SO = $(OBJ_DIR)/tests/libdltest.so
include mk/pkgs.mk
BASE_FS_FILES = \
	$(wildcard base_fs/system/configuration/*) \
	$(wildcard base_fs/system/fonts/*) \
	$(wildcard base_fs/system/help/*) \
	$(wildcard base_fs/system/tin32b/*) \
	$(wildcard base_fs/system/server/ssh/*) \
	user/libs/libc/include/triesta.h \
	user/libs/libc/include/tin32b.h
IMAGE_DEPS = \
	$(OBJ_DIR)/asi.elf $(OBJ_DIR)/init.elf $(OBJ_DIR)/shell.elf $(OBJ_DIR)/telnetd.elf \
	$(LIBC_A) $(LIBC_SO) $(LIBM_A) $(LIBDL_A) $(LIBPTHREAD_A) $(LIBSSP_A) $(LIBSSP_NS_A) $(LIBTIN32B_A) $(OBJ_DIR)/tin_crt0.o $(CRT_OBJS) \
	$(LIBCRYPTO_A) $(LIBCRYPTO_SO) $(CRYPTO_PKG_A) $(CRYPTO_PKG_SO) \
	$(LIBZ_A) $(LIBZ_SO) $(LIBCURL_A) $(LIBCURL_SO) \
	$(LIBNCURSES_A) $(LIBNCURSES_SO) $(LIBPANEL_A) $(LIBPANEL_SO) \
	$(LIBMENU_A) $(LIBMENU_SO) $(LIBFORM_A) $(LIBFORM_SO) \
	$(CMD_ELFS) $(NANO_ELF) $(CURL_ELF) $(OPENSSH_ELFS) \
	$(GNU_BINUTILS_STAMP) $(GCC_STAMP) \
	$(MAKE_STAMP) $(XZ_STAMP) $(LIBARCHIVE_STAMP) $(GZIP_STAMP) $(NINJA_STAMP) $(CMAKE_STAMP) $(PERL_STAMP) $(GIT_STAMP) $(NASM_STAMP) \
	$(DASH_STAMP) $(M4_STAMP) $(AUTOCONF_STAMP) $(AUTOMAKE_STAMP) $(PKGCONF_STAMP) $(PATCH_STAMP) $(BISON_STAMP) $(FLEX_STAMP) \
	$(BZIP2_STAMP) $(ZSTD_STAMP) $(LIBFFI_STAMP) $(EXPAT_STAMP) $(PCRE2_STAMP) $(SQLITE3_STAMP) $(READLINE_STAMP) \
	$(LUA_STAMP) $(PYTHON_STAMP) \
	$(LESS_STAMP) $(BC_STAMP) $(JQ_STAMP) $(FILE_STAMP) $(VIM_STAMP) $(RSYNC_STAMP) \
	$(SOCAT_STAMP) $(IPERF3_STAMP) $(LIGHTTPD_STAMP) $(VALKEY_STAMP) \
	$(SSH_HOST_ED25519) $(SSH_HOST_ECDSA) $(NANO_SYNTAX_FILES) $(BASE_FS_FILES)
SYSROOT ?= $(HOME)/triesta-toolchain/sysroot
export OBJ_DIR LIBC_A LIBC_SO LIBM_A LIBDL_A LIBPTHREAD_A LIBSSP_A LIBSSP_NS_A LIBTIN32B_A CRT_OBJS \
	LIBCRYPTO_A LIBCRYPTO_SO CRYPTO_PKG_A CRYPTO_PKG_SO LIBZ_A LIBZ_SO \
	LIBCURL_A LIBCURL_SO LIBNCURSES_A LIBNCURSES_SO LIBPANEL_A LIBPANEL_SO \
	LIBMENU_A LIBMENU_SO LIBFORM_A LIBFORM_SO CMD_ELFS NANO_ELF CURL_ELF \
	OPENSSH_CLIENT_ELFS OPENSSH_SERVER_ELFS SSH_HOST_ED25519 SSH_HOST_ECDSA \
	NCURSES_PUB_HDRS CURL_PUB_HDRS SYSROOT
all: os.bin rootfs.ext4 fat32.img
kernel: os.bin
user: $(OBJ_DIR)/asi.elf $(OBJ_DIR)/init.elf $(OBJ_DIR)/shell.elf $(OBJ_DIR)/telnetd.elf \
	$(LIBC_A) $(LIBC_SO) $(LIBTIN32B_A) $(OBJ_DIR)/tin_crt0.o $(LIBCRYPTO_A) $(LIBCRYPTO_SO) $(CMD_ELFS) tests
pkgs: $(LIBZ_A) $(LIBZ_SO) $(LIBNCURSES_A) $(LIBNCURSES_SO) \
	$(LIBPANEL_A) $(LIBPANEL_SO) $(LIBMENU_A) $(LIBMENU_SO) $(LIBFORM_A) $(LIBFORM_SO) \
	$(CRYPTO_PKG_A) $(CRYPTO_PKG_SO) $(LIBCURL_A) $(LIBCURL_SO) \
	$(NANO_ELF) $(CURL_ELF) $(OPENSSH_ELFS) $(SSH_HOST_ED25519) $(SSH_HOST_ECDSA) \
	$(GNU_BINUTILS_STAMP) $(GCC_STAMP) $(MAKE_STAMP) $(XZ_STAMP) $(LIBARCHIVE_STAMP) $(GZIP_STAMP) $(NINJA_STAMP) $(CMAKE_STAMP) $(PERL_STAMP) $(GIT_STAMP) $(NASM_STAMP) \
	$(DASH_STAMP) $(M4_STAMP) $(AUTOCONF_STAMP) $(AUTOMAKE_STAMP) $(PKGCONF_STAMP) $(PATCH_STAMP) $(BISON_STAMP) $(FLEX_STAMP) \
	$(BZIP2_STAMP) $(ZSTD_STAMP) $(LIBFFI_STAMP) $(EXPAT_STAMP) $(PCRE2_STAMP) $(SQLITE3_STAMP) $(READLINE_STAMP) \
	$(LUA_STAMP) $(PYTHON_STAMP) \
	$(LESS_STAMP) $(BC_STAMP) $(JQ_STAMP) $(FILE_STAMP) $(VIM_STAMP) $(RSYNC_STAMP) \
	$(SOCAT_STAMP) $(IPERF3_STAMP) $(LIGHTTPD_STAMP) $(VALKEY_STAMP)
images: rootfs.ext4 fat32.img
tests: $(TEST_ELFS) $(OBJ_DIR)/tests/test_tin_m3_pie.elf $(OBJ_DIR)/tests/test_tin_m5_pie.elf $(LIBDLTEST_SO)
check: all tests
	python3 mk/run_check.py $(CHECK_SUITES)
$(OBJ_DIR)/boot.bin: $(BOOT_DIR)/boot.asm
	@mkdir -p $(dir $@)
	nasm -f bin $< -o $@
$(OBJ_DIR)/trampoline.bin: $(KRNL_DIR)/arch/trampoline.asm
	@mkdir -p $(dir $@)
	nasm -f bin $< -o $@
krnl/arch/trampoline_data.h: $(OBJ_DIR)/trampoline.bin
	@python3 -c "b = open('$<', 'rb').read(); open('$@', 'w', newline='\n').write('// trampoline_data.h\n// last updated: 18/11/2026\n#pragma once\nstatic const unsigned char ap_trampoline_code[] = {\n    ' + ', '.join(f'0x{byte:02x}' for byte in b) + '\n};\nstatic const unsigned int ap_trampoline_size = ' + str(len(b)) + ';\n\n// end')"
$(OBJ_DIR)/isr.o: $(BOOT_DIR)/isr.asm
	@mkdir -p $(dir $@)
	nasm -f win64 $< -o $@
$(OBJ_DIR)/arch/smp.o: $(KRNL_DIR)/arch/trampoline_data.h

$(OBJ_DIR)/%.o: $(KRNL_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(KRNL_CFLAGS) -c $< -o $@
$(OBJ_DIR)/uacpi/%.o: pkgs/uacpi/source/%.c
	@mkdir -p $(dir $@)
	$(CC) $(KRNL_CFLAGS) -Wno-unused-parameter -c $< -o $@
$(OBJ_DIR)/kernel.tmp: $(BOOT_OBJS) $(KRNL_OBJS) $(UACPI_OBJS) $(BOOT_DIR)/linker.ld
	$(LD) -m i386pep -T $(BOOT_DIR)/linker.ld --image-base 0 -Map=$(OBJ_DIR)/kernel.map -e kernel_main $(BOOT_OBJS) $(KRNL_OBJS) $(UACPI_OBJS) -o $@
$(OBJ_DIR)/kernel.bin: $(OBJ_DIR)/kernel.tmp
	objcopy -O binary $< $@
os.bin: $(OBJ_DIR)/boot.bin $(OBJ_DIR)/kernel.bin
	@python3 -c "import struct; b=bytearray(open('$(OBJ_DIR)/boot.bin','rb').read()); k=open('$(OBJ_DIR)/kernel.bin','rb').read(); sects=(len(k)+511)//512; pad=(512-(len(k)%512))%512; struct.pack_into('<I', b, 516, sects); open('$@','wb').write(b+k+b'\x00'*pad)"
$(OBJ_DIR)/efi_boot.o: $(BOOT_DIR)/efi_boot.c
	@mkdir -p $(dir $@)
	$(CC) -std=gnu17 -m64 -O2 -ffreestanding -fno-stack-protector -mno-red-zone -mgeneral-regs-only -fshort-wchar -fPIC -I$(KRNL_DIR) -c $< -o $@
$(OBJ_DIR)/BOOTX64.EFI: $(OBJ_DIR)/efi_boot.o $(BOOT_DIR)/efi.ld
	$(LD) -m i386pep -T $(BOOT_DIR)/efi.ld --image-base 0 --enable-reloc-section --subsystem=10 -e efi_main $< -o $@
$(OBJ_DIR)/libc/crt0.o: user/libs/libc/src/crt0.c
	@mkdir -p $(dir $@)
	$(CC) $(USER_PIC_CFLAGS) -fno-plt -c $< -o $@
$(OBJ_DIR)/libc/%.o: user/libs/libc/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@
$(OBJ_DIR)/libc/%.o: user/libs/libc/src/%.s
	@mkdir -p $(dir $@)
	$(CC) -m64 -c $< -o $@
$(OBJ_DIR)/libc_pic/%.o: user/libs/libc/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(USER_PIC_CFLAGS) -c $< -o $@
$(LIBC_A): $(LIBC_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^
$(LIBC_SO): $(LIBC_SO_OBJS)
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -shared -soname libc.so -o $@ $^
$(LIBM_A): Makefile
	@mkdir -p $(dir $@)
	rm -f $@ && $(AR) rcs $@
$(LIBDL_A): Makefile
	@mkdir -p $(dir $@)
	rm -f $@ && $(AR) rcs $@
$(LIBPTHREAD_A): Makefile
	@mkdir -p $(dir $@)
	rm -f $@ && $(AR) rcs $@
$(LIBSSP_A): Makefile
	@mkdir -p $(dir $@)
	rm -f $@ && $(AR) rcs $@
$(LIBSSP_NS_A): Makefile
	@mkdir -p $(dir $@)
	rm -f $@ && $(AR) rcs $@
$(OBJ_DIR)/tin_crt0.o: user/libs/libtin32b/crt/tin_crt0.c
	@mkdir -p $(dir $@)
	$(CC) $(USER_PIC_CFLAGS) -c $< -o $@
$(OBJ_DIR)/libtin32b/%.o: user/libs/libtin32b/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(USER_PIC_CFLAGS) -c $< -o $@
$(LIBTIN32B_A): $(LIBTIN32B_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^
$(OBJ_DIR)/libcrypto/%.o: user/libs/libcrypto/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) $(PKG_POSIX_CFLAGS) -c $< -o $@
$(OBJ_DIR)/libcrypto_pic/%.o: user/libs/libcrypto/src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(USER_PIC_CFLAGS) $(PKG_POSIX_CFLAGS) -c $< -o $@
$(LIBCRYPTO_A): $(LIBCRYPTO_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^
$(LIBCRYPTO_SO): $(LIBCRYPTO_PIC_OBJS) $(CRYPTO_PKG_SO) $(LIBC_SO)
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -shared -soname libcrypto.so -o $@ $(LIBCRYPTO_PIC_OBJS) $(CRYPTO_PKG_SO) $(LIBC_SO)
$(OBJ_DIR)/shell/%.o: user/shell/%.c
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -Iuser/shell -c $< -o $@
$(OBJ_DIR)/shell.elf: $(SHELL_OBJS) $(OBJ_DIR)/libc/crt0.o $(LIBC_SO) user/linker_dyn.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T user/linker_dyn.ld -dynamic-linker /System/Libraries/ld.so $(OBJ_DIR)/libc/crt0.o $(SHELL_OBJS) $(LIBC_SO) -o $@
$(OBJ_DIR)/services/asi/%.o: user/services/asi/%.c user/services/asi/asi.h
	@mkdir -p $(dir $@)
	$(CC) $(USER_PIC_CFLAGS) -c $< -o $@
$(OBJ_DIR)/asi.elf: $(ASI_OBJS) $(OBJ_DIR)/tin_crt0.o $(LIBTIN32B_A) user/libs/libtin32b/tin.ld
	$(LD) -m elf_x86_64 -Bstatic -pie --no-dynamic-linker -z relro -z now -z noexecstack -T user/libs/libtin32b/tin.ld $(OBJ_DIR)/tin_crt0.o $(ASI_OBJS) $(LIBTIN32B_A) -o $@
$(OBJ_DIR)/init.elf: $(OBJ_DIR)/asi.elf
	cp $< $@
$(OBJ_DIR)/services/telnetd/%.o: user/services/telnetd/%.c
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -Iuser/services/telnetd -c $< -o $@
$(OBJ_DIR)/telnetd.elf: $(TELNETD_OBJS) $(OBJ_DIR)/libc/crt0.o $(LIBC_SO) $(LIBCRYPTO_SO) $(CRYPTO_PKG_SO) user/linker_dyn.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T user/linker_dyn.ld -dynamic-linker /System/Libraries/ld.so $(OBJ_DIR)/libc/crt0.o $(TELNETD_OBJS) --as-needed $(LIBCRYPTO_SO) $(CRYPTO_PKG_SO) --no-as-needed $(LIBC_SO) -o $@
$(OBJ_DIR)/cmds/%.o: user/cmds/%.c
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@
$(OBJ_DIR)/cmds/%.elf: $(OBJ_DIR)/cmds/%.o $(OBJ_DIR)/libc/crt0.o $(LIBC_SO) $(LIBCRYPTO_SO) $(CRYPTO_PKG_SO) user/linker_dyn.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T user/linker_dyn.ld -dynamic-linker /System/Libraries/ld.so $(OBJ_DIR)/libc/crt0.o $< --as-needed $(LIBCRYPTO_SO) $(CRYPTO_PKG_SO) --no-as-needed $(LIBC_SO) -o $@
$(OBJ_DIR)/tests/%.o: user/tests/%.c
	@mkdir -p $(dir $@)
	$(CC) $(USER_CFLAGS) -c $< -o $@
$(OBJ_DIR)/tests/%.elf: $(OBJ_DIR)/tests/%.o $(OBJ_DIR)/libc/crt0.o $(LIBTIN32B_A) $(LIBC_SO) $(LIBCRYPTO_SO) $(CRYPTO_PKG_SO) user/linker_dyn.ld
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -T user/linker_dyn.ld -dynamic-linker /System/Libraries/ld.so $(OBJ_DIR)/libc/crt0.o $< --as-needed $(LIBCRYPTO_SO) $(CRYPTO_PKG_SO) --no-as-needed $(LIBC_SO) $(LIBTIN32B_A) -o $@
$(OBJ_DIR)/tests/libdltest.o: user/tests/dltest/libdltest.c
	@mkdir -p $(dir $@)
	$(CC) $(USER_PIC_CFLAGS) -c $< -o $@
$(OBJ_DIR)/tests/test_tin_m3_pie.elf: user/tests/m3_pie/test_tin_m3_pie.c $(OBJ_DIR)/tin_crt0.o $(LIBTIN32B_A) user/libs/libtin32b/tin.ld mk/tin_gcc.sh
	@mkdir -p $(dir $@)
	chmod +x mk/tin_gcc.sh
	CC="$(CC)" LD="$(LD)" OBJ_DIR="$(OBJ_DIR)" sh mk/tin_gcc.sh $< -o $@
$(OBJ_DIR)/tests/test_tin_m5_pie.elf: user/tests/m5_pie/test_tin_m5_pie.c $(OBJ_DIR)/tin_crt0.o $(LIBTIN32B_A) user/libs/libtin32b/tin.ld mk/tin_gcc.sh
	@mkdir -p $(dir $@)
	chmod +x mk/tin_gcc.sh
	CC="$(CC)" LD="$(LD)" OBJ_DIR="$(OBJ_DIR)" sh mk/tin_gcc.sh $< -o $@
fuzz:
	chmod +x fuzz/fuzz_run.sh
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh fuzz/fuzz_run.sh run
fuzz-start:
	chmod +x fuzz/fuzz_run.sh
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh fuzz/fuzz_run.sh start
fuzz-status:
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh fuzz/fuzz_run.sh status
fuzz-stop:
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh fuzz/fuzz_run.sh stop
fuzz-repro:
	chmod +x fuzz/fuzz_run.sh
	OBJ_DIR=$(CURDIR)/$(OBJ_DIR) sh fuzz/fuzz_run.sh repro "$(TARGET)" "$(FILE)"
$(LIBDLTEST_SO): $(OBJ_DIR)/tests/libdltest.o $(LIBC_SO)
	@mkdir -p $(dir $@)
	$(LD) -m elf_x86_64 -shared -soname libdltest.so -o $@ $< $(LIBC_SO)
rootfs.ext4: $(IMAGE_DEPS) mk/images.sh
	sh mk/images.sh ext4
fat32.img: $(IMAGE_DEPS) mk/images.sh
	sh mk/images.sh fat32
uefi.img: $(OBJ_DIR)/BOOTX64.EFI $(OBJ_DIR)/kernel.bin rootfs.ext4 mk/images.sh
	sh mk/images.sh uefi
uefi: uefi.img
usb-img: uefi.img
	@echo "usb-img ready: uefi.img (GPT + FAT32 ESP + ext4 rootfs)"
	@echo "flash with: dd if=uefi.img of=/dev/sdX bs=4M status=progress conv=fsync"
OVMF_FW ?= /usr/share/ovmf/OVMF.fd
QEMU_ACCEL ?= auto
run-uefi: uefi.img
	QEMU_ACCEL=$(QEMU_ACCEL) OVMF_FW=$(OVMF_FW) sh mk/qemu_run.sh uefi
run-uefi-noaccel: uefi.img
	QEMU_ACCEL=tcg OVMF_FW=$(OVMF_FW) sh mk/qemu_run.sh uefi
sysroot: $(LIBC_A) $(LIBM_A) $(LIBDL_A) $(LIBPTHREAD_A) $(LIBSSP_A) $(LIBSSP_NS_A) $(LIBNCURSES_A) $(LIBNCURSES_SO) \
	$(LIBPANEL_A) $(LIBPANEL_SO) $(LIBMENU_A) $(LIBMENU_SO) $(LIBFORM_A) $(LIBFORM_SO) \
	$(CRT_OBJS) $(LIBC_SO) $(CRYPTO_PKG_A) $(CRYPTO_PKG_SO) $(LIBCRYPTO_A) $(LIBCRYPTO_SO) \
	$(LIBZ_A) $(LIBZ_SO) $(LIBCURL_A) $(LIBCURL_SO) mk/sysroot.sh
	sh mk/sysroot.sh
run: all
	QEMU_ACCEL=$(QEMU_ACCEL) sh mk/qemu_run.sh bios
run-only:
	QEMU_ACCEL=$(QEMU_ACCEL) sh mk/qemu_run.sh bios
boot: run-only
qemu: run
qemu-accel: run
run-noaccel: all
	QEMU_ACCEL=tcg sh mk/qemu_run.sh bios
run-only-noaccel:
	QEMU_ACCEL=tcg sh mk/qemu_run.sh bios
boot-noaccel: run-only-noaccel
qemu-noaccel: run-noaccel
run-vga: all
	QEMU_ACCEL=$(QEMU_ACCEL) sh mk/qemu_run.sh vga
run-vga-noaccel: all
	QEMU_ACCEL=tcg sh mk/qemu_run.sh vga
debug: all
	QEMU_ACCEL=tcg sh mk/qemu_run.sh debug
clean:
	rm -rf $(OBJ_DIR)/* os.bin fat32.img rootfs.ext2 rootfs.ext4 uefi.img rootfs_staging offset
clean-os:
	rm -rf \
		$(OBJ_DIR)/arch $(OBJ_DIR)/core $(OBJ_DIR)/dlib $(OBJ_DIR)/drivers \
		$(OBJ_DIR)/exec $(OBJ_DIR)/fs $(OBJ_DIR)/mm $(OBJ_DIR)/net \
		$(OBJ_DIR)/posix $(OBJ_DIR)/security $(OBJ_DIR)/syscalls $(OBJ_DIR)/tin \
		$(OBJ_DIR)/libc $(OBJ_DIR)/libc_pic $(OBJ_DIR)/libtin32b $(OBJ_DIR)/libcrypto $(OBJ_DIR)/libcrypto_pic \
		$(OBJ_DIR)/shell $(OBJ_DIR)/services $(OBJ_DIR)/tests $(OBJ_DIR)/uacpi \
		$(OBJ_DIR)/cmds/*.o $(OBJ_DIR)/cmds/*.d \
		$(CMD_ELFS) $(OBJ_DIR)/user_asi.* \
		$(OBJ_DIR)/boot.bin $(OBJ_DIR)/efi_boot.o $(OBJ_DIR)/BOOTX64.EFI $(OBJ_DIR)/isr.* $(OBJ_DIR)/trampoline.bin \
		$(OBJ_DIR)/kernel.* $(OBJ_DIR)/asi.elf $(OBJ_DIR)/init.elf \
		$(OBJ_DIR)/shell.elf $(OBJ_DIR)/telnetd.elf \
		$(LIBC_A) $(LIBC_SO) $(LIBM_A) $(LIBDL_A) $(LIBPTHREAD_A) $(LIBTIN32B_A) \
		$(LIBCRYPTO_A) $(LIBCRYPTO_SO) os.bin fat32.img rootfs.ext2 rootfs.ext4 uefi.img offset
clean-pkgs:
	rm -rf \
		$(OBJ_DIR)/pkgs $(CRYPTO_PKG_A) $(CRYPTO_PKG_SO) \
		$(LIBZ_A) $(LIBZ_SO) $(LIBNCURSES_A) $(LIBNCURSES_SO) \
		$(LIBPANEL_A) $(LIBPANEL_SO) $(LIBMENU_A) $(LIBMENU_SO) \
		$(LIBFORM_A) $(LIBFORM_SO) $(LIBCURL_A) $(LIBCURL_SO) \
		$(LIBOPENBSD_COMPAT_A) $(LIBSSH_A) $(NANO_ELF) $(CURL_ELF) \
		$(OPENSSH_ELFS) $(OBJ_DIR)/ssh_keys
rebuild:
	$(MAKE) clean
	$(MAKE) all
rebuild-os:
	$(MAKE) clean-os
	$(MAKE) all
rebuild-pkgs:
	$(MAKE) clean-pkgs
	$(MAKE) pkgs
help:
	@echo "targets:"
	@echo "  all              incremental build (os.bin, rootfs.ext4, fat32.img)"
	@echo "  kernel           incremental kernel build (os.bin)"
	@echo "  user             incremental 1st party userspace + tests"
	@echo "  pkgs             incremental 3rd party ports"
	@echo "  images           rebuild rootfs.ext4 and fat32.img"
	@echo "  usb-img          build bootable GPT+UEFI+ext4 USB image (uefi.img)"
	@echo "  tests            build user/tests/*.elf"
	@echo "  check            build OS + tests and run headless QEMU SMP regression suite"
	@echo "  fuzz             run bounded host fuzzer suite (libFuzzer + ASan + UBSan)"
	@echo "  fuzz-start       start unbounded background fuzzers for all targets"
	@echo "  fuzz-status      show live table of background fuzzer progress"
	@echo "  fuzz-stop    	  stop background fuzzers and print summaries"
	@echo "  fuzz-repro       replay crash file (TARGET=<name> FILE=<path>)"
	@echo "  run              update if needed, boot QEMU (auto WHPX/KVM/TCG; alias: qemu)"
	@echo "  run-only         boot QEMU immediately without rebuilding (alias: boot)"
	@echo "  run-noaccel      update if needed, boot QEMU with TCG (aliases: qemu-noaccel)"
	@echo "  boot-noaccel     boot QEMU immediately with TCG (alias: run-only-noaccel)"
	@echo "  run-vga          update if needed, boot QEMU with VGA (auto accel)"
	@echo "  run-uefi         boot UEFI image (auto WHPX/KVM/TCG)"
	@echo "  debug            update if needed, boot QEMU logging interrupts"
	@echo "  clean            wipe all build artifacts"
	@echo "  clean-os         wipe kernel + 1st party userspace + images (keep pkgs)"
	@echo "  clean-pkgs       wipe 3rd party pkg builds"
	@echo "  rebuild          clean + all"
	@echo "  rebuild-os       clean-os + all"
	@echo "  rebuild-pkgs     clean-pkgs + pkgs"
ALL_OS_DEP_FILES = $(patsubst %.o,%.d,$(KRNL_OBJS) $(BOOT_OBJS) \
	$(LIBC_OBJS) $(LIBC_SO_OBJS) $(CRT_OBJS) $(LIBTIN32B_OBJS) $(OBJ_DIR)/tin_crt0.o \
	$(LIBCRYPTO_OBJS) $(LIBCRYPTO_PIC_OBJS) \
	$(SHELL_OBJS) $(ASI_OBJS) $(TELNETD_OBJS)) \
	$(patsubst $(OBJ_DIR)/cmds/%.elf,$(OBJ_DIR)/cmds/%.d,$(CMD_ELFS)) \
	$(patsubst $(OBJ_DIR)/tests/%.elf,$(OBJ_DIR)/tests/%.d,$(TEST_ELFS))
ALL_PKG_DEP_FILES = $(patsubst %.o,%.d,$(ZLIB_OBJS) $(ZLIB_PIC_OBJS) \
	$(BLAKE2B_OBJS) $(BLAKE2B_PIC_OBJS) \
	$(ARGON2ID_OBJS) $(ARGON2ID_PIC_OBJS) \
	$(MBEDCRYPTO_OBJS) $(MBEDCRYPTO_PIC_OBJS) \
	$(MBEDX509_OBJS) $(MBEDX509_PIC_OBJS) \
	$(MBEDTLS_OBJS) $(MBEDTLS_PIC_OBJS) \
	$(NCURSES_OBJS) $(NCURSES_PIC_OBJS) \
	$(PANEL_OBJS) $(PANEL_PIC_OBJS) \
	$(MENU_OBJS) $(MENU_PIC_OBJS) $(FORM_OBJS) $(FORM_PIC_OBJS) \
	$(NANO_LIB_OBJS) $(NANO_OBJS) \
	$(CURL_LIB_OBJS) $(CURL_LIB_PIC_OBJS) $(CURL_TOOL_OBJS) \
	$(OPENBSD_COMPAT_OBJS) $(OPENSSH_LIBSSH_OBJS) \
	$(OPENSSH_SSH_OBJS) $(OPENSSH_SCP_OBJS) $(OPENSSH_SFTP_OBJS) \
	$(OPENSSH_SSHKEYGEN_OBJS) $(OPENSSH_SSHD_OBJS) \
	$(OPENSSH_SSHD_SESSION_OBJS) $(OPENSSH_SSHD_AUTH_OBJS) \
	$(OPENSSH_SFTPSERVER_OBJS))
ifeq ($(filter help clean clean-os clean-pkgs run-only boot,$(MAKECMDGOALS)),)
-include $(ALL_OS_DEP_FILES)
ifneq ($(filter pkgs rebuild-pkgs,$(MAKECMDGOALS)),)
-include $(ALL_PKG_DEP_FILES)
endif
endif

## end