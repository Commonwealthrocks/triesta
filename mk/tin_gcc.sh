#!/bin/sh
## tin_gcc.sh
## last updated: 20/11/2026
set -eu
script_dir=$(cd "$(dirname "$0")" && pwd)
root_dir=$(cd "$script_dir/.." && pwd)
cc="${CC:-gcc}"
ld="${LD:-ld}"
obj_dir="${OBJ_DIR:-$root_dir/binary_files}"
crt0="$obj_dir/tin_crt0.o"
libtin="$obj_dir/libtin32b.a"
ld_script="$root_dir/user/libs/libtin32b/tin.ld"
inc_tin="$root_dir/user/libs/libtin32b/include"
inc_c="$root_dir/user/libs/libc/include"
cflags="-std=gnu17 -m64 -mabi=sysv -O2 -fPIE -fstack-protector-strong -fno-strict-aliasing -fno-builtin -fno-tree-loop-distribute-patterns -ffreestanding -nostdlib -mno-red-zone -mno-stack-arg-probe -fno-asynchronous-unwind-tables -fno-unwind-tables -I$inc_tin -I$inc_c"
out="a.out"
srcs=""
extra_cflags=""
extra_ldflags=""
next_is_o=0
for arg in "$@"; do
    if [ "$next_is_o" -eq 1 ]; then
        out="$arg"
        next_is_o=0
        continue
    fi
    case "$arg" in
        -o)
            next_is_o=1
            ;;
        -o*)
            out="${arg#-o}"
            ;;
        *.c)
            srcs="$srcs $arg"
            ;;
        -I*|-D*|-O*|-W*|-std=*)
            extra_cflags="$extra_cflags $arg"
            ;;
        *)
            extra_ldflags="$extra_ldflags $arg"
            ;;
    esac
done
tmp_objs=""
cleanup() {
    rm -f $tmp_objs
}
trap cleanup EXIT
i=0
for s in $srcs; do
    o="/tmp/tin_gcc_$$_$i.o"
    i=$((i + 1))
    $cc $cflags $extra_cflags -c "$s" -o "$o"
    tmp_objs="$tmp_objs $o"
done
mkdir -p "$(dirname "$out")"
$ld -m elf_x86_64 -Bstatic -pie --no-dynamic-linker -z relro -z now -z noexecstack -T "$ld_script" "$crt0" $tmp_objs $extra_ldflags "$libtin" -o "$out"

## end