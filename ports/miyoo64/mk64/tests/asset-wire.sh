#!/bin/sh
# Usage: sh asset-wire.sh /path/to/patched/mario-kart-64/base-psp /path/to/aarch64-linux-gcc
set -eu
src=$(cd "$1" && pwd)
cc=$2
testdir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
cd "$work"
cat > fixture.S <<'ASM'
.text
.global _start
_start:
    nop
.section .assetdata,"aw"
.balign 8
.global test_internal,test_absolute,test_pattern
test_internal:
    .xword test_pattern + 1
test_absolute:
    .xword _start
test_pattern:
    .ascii "ABCDEFGHIJKLMNOP"
ASM
cat > bad.S <<'ASM'
.text
.global _start
_start:
    nop
.section .assetdata,"aw"
.global test_bad
test_bad:
    .word _start - .
ASM
cat > prod.ld <<'LINK'
SECTIONS {
    . = 0x150000000;
    .text : { *(.text) }
    .assetdata : ALIGN(8) { *(.assetdata) }
}
LINK
sed 's/\.assetdata :/.assetdata (NOLOAD) :/' prod.ld > noload.ld
"$cc" -c fixture.S -o fixture.o
"$cc" -nostdlib -static -no-pie -Wl,--emit-relocs,-T,prod.ld fixture.o -o progbits
"$cc" -nostdlib -static -no-pie -Wl,--emit-relocs,-T,noload.ld fixture.o -o noload
"$cc" -nostdlib -static -no-pie -Wl,-T,prod.ld fixture.o -o without-relocs
python3 "$src/tools/psp/make_assets.py" progbits noload -o synthetic-assets.bin --page 4096
if python3 "$src/tools/psp/make_assets.py" without-relocs noload -o wrong.bin 2> missing.log; then
    echo 'Accepted ELF64 without --emit-relocs' >&2; exit 1
fi
grep -q 'lacks retained relocations' missing.log
"$cc" -c bad.S -o bad.o
"$cc" -nostdlib -static -no-pie -Wl,--emit-relocs,-T,prod.ld bad.o -o unsupported
"$cc" -nostdlib -static -no-pie -Wl,--emit-relocs,-T,noload.ld bad.o -o unsupported-noload
if python3 "$src/tools/psp/make_assets.py" unsupported unsupported-noload -o wrong.bin 2> unsupported.log; then
    echo 'Accepted non-ABS64 relocation' >&2; exit 1
fi
grep -q 'unexpected relocation type' unsupported.log
printf 'ABCDEFGHIJKLMNOP' > synthetic-input.bin
: > courses.c
python3 "$src/tools/psp/derive_recipes.py" synthetic-assets.bin synthetic-input.bin \
    --course-table courses.c -o synthetic-recipes.json
python3 "$src/tools/psp/emit_recipes.py" synthetic-recipes.json synthetic-assets.bin \
    -o synthetic-recipes.bin --stamp AABBCCDD
${HOSTCC:-cc} -std=gnu11 -D_GNU_SOURCE -D_LANGUAGE_C -DTARGET_PC -DRGDS_BANANAOS \
    -fPIE -pie -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I"$src/include" -I"$src/src/port" -I"$src/src/port/sdl" \
    "$testdir/asset-wire.c" -o asset-wire
./asset-wire synthetic-recipes.bin synthetic-cache.bin
echo 'MK64 ELF64/ABS64 and above-4-GiB runtime/cache round trip passed.'
