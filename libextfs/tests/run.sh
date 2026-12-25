#!/bin/bash
# The extfs tests, on a Mac: images made by hdiutil, written by extfs, then checked by fsck_exfat and fsck_msdos.
set -e
cd "$(dirname "$0")/.."
B=build/host; T=$B/img; mkdir -p $T
F="-O1 -g -fsanitize=address,undefined -fno-strict-aliasing -Iinclude"
NT="-w -include tests/host.h -DHAVE_CONFIG_H -DPS3_GEKKO -DNO_NTFS_DEVICE_DEFAULT_IO_OPS -D__timespec_defined -Itests/shim -iquote ntfs -iquote . -Wno-everything"
export F NT B
rm -f $B/*.o
ls ntfs/*.c extntfs.c | xargs -P8 -n1 bash -c 'clang $F $NT -c $0 -o $B/$(basename $0 .c).o'
ls fatfs/ff.c fatfs/ffunicode.c extfs.c | xargs -P8 -n1 bash -c 'clang $F -w -iquote fatfs -c $0 -o $B/$(basename $0 .c).o'
clang $F tests/extfs_test.c $B/*.o -o $B/extfs_test

python3 - "$T" <<'P'
import sys, os
d = sys.argv[1] + "/src"
os.makedirs(d + "/sub folder", exist_ok=True)
open(d + "/hello.txt", "wb").write(b"Hello, drive!\n")
open(d + "/sub folder/big.bin", "wb").write(bytes((i * 7 + (i >> 9) * 13 + (i >> 17)) & 255 for i in range(3000001)))
P
image() { # name fs layout
    [ -f $T/$1.dmg ] || hdiutil create -quiet -size 96m -fs "$2" -layout $3 -volname TEST -srcfolder $T/src -format UDRW $T/$1.dmg
    cp $T/$1.dmg $T/$1.img
}
check() { # image fsck
    local dev=$(hdiutil attach -nomount -imagekey diskimage-class=CRawDiskImage $T/$1.img | tee $T/$1.att | awk 'NR==1{print $1}')
    local part=$(awk '/s[0-9]+ /{print $1}' $T/$1.att | tail -1)
    local r=0; $2 -n ${part:-$dev} > $T/$1.fsck 2>&1 || r=$?
    hdiutil detach -quiet $dev
    echo "$1: $2 says $r"; [ $r = 0 ] || { cat $T/$1.fsck; exit 1; }
}
image exmbr ExFAT MBRSPUD & image exgpt ExFAT GPTSPUD & image fatgpt "MS-DOS FAT32" GPTSPUD & wait
$B/extfs_test $T/exmbr.img 1 write
$B/extfs_test $T/exgpt.img 1 write
$B/extfs_test $T/fatgpt.img 2 write
rm -f $T/new.img; mkfile -n 700m $T/new.img; $B/extfs_test $T/new.img 2 format
check exmbr fsck_exfat; check exgpt fsck_exfat; check fatgpt fsck_msdos; check new fsck_msdos
python3 tests/mkntfs.py $T/ntfs.img
$B/extfs_test $T/ntfs.img 3
echo ok
