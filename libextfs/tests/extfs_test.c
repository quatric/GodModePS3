/* extfs on a disk image: extfs_test IMAGE KIND [write|format]. See run.sh, which makes the images with the Mac's own
 * tools and has them check what was written. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "extfs.h"

static int checks, failed;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        checks++;                                                                                                      \
        if (!(x)) failed++, printf("FAILED %s:%d %s\n", __FILE__, __LINE__, #x);                                       \
    } while (0)

static bool rd(void *c, uint64_t lba, uint32_t n, void *b)
{
    return pread(*(int *)c, b, (size_t)n * 512, (off_t)lba * 512) == (ssize_t)n * 512;
}
static bool wr(void *c, uint64_t lba, uint32_t n, const void *b)
{
    return pwrite(*(int *)c, b, (size_t)n * 512, (off_t)lba * 512) == (ssize_t)n * 512;
}
static unsigned char pat(uint64_t i)
{
    return (unsigned char)(i * 7 + (i >> 9) * 13 + (i >> 17));
}

/* big.bin, from the image's maker or from here: 3,000,001 bytes of pat() */
#define BIG 3000001u
static void read_big(const char *path)
{
    extfs_file *f;
    CHECK(extfs_open(0, path, O_RDONLY, &f) == 0);
    if (!f) return;
    CHECK(extfs_size(f) == BIG);
    static unsigned char b[70001];
    uint64_t at = 0;
    int64_t n;
    bool same = true;
    while ((n = extfs_read(f, b, sizeof(b))) > 0)
        for (int64_t i = 0; i < n; i++, at++)
            same &= b[i] == pat(at);
    CHECK(n == 0 && at == BIG && same);
    CHECK(extfs_seek(f, 1234567) && extfs_read(f, b, 100) == 100 && b[0] == pat(1234567) && b[99] == pat(1234666));
    CHECK(extfs_seek(f, BIG - 5) && extfs_read(f, b, 100) == 5 && b[4] == pat(BIG - 1));
    CHECK(extfs_close(f) == 0);
}

static int count(const char *path, const char *want)
{
    extfs_dir *d;
    extfs_entry e;
    int n = 0;
    bool found = !want;
    if (extfs_opendir(0, path, &d) != 0) return -1;
    while (extfs_readdir(d, &e)) {
        n++;
        if (want && !strcmp(e.name, want)) found = true;
    }
    extfs_closedir(d);
    return found ? n : -2;
}

static void write_tests(void)
{
    extfs_file *f;
    extfs_entry e;
    static unsigned char b[50000];
    CHECK(extfs_mkdir(0, "/made here") == 0 && extfs_mkdir(0, "/made here") == EEXIST);
    CHECK(extfs_open(0, "/made here/Größe 日本.bin", O_WRONLY | O_CREAT | O_TRUNC, &f) == 0);
    for (uint64_t at = 0; f && at < BIG;) {
        uint32_t n = BIG - at < sizeof(b) ? (uint32_t)(BIG - at) : sizeof(b);
        for (uint32_t i = 0; i < n; i++)
            b[i] = pat(at + i);
        if (extfs_write(f, b, n) != n) {
            CHECK(!"write");
            break;
        }
        at += n;
    }
    CHECK(f && extfs_close(f) == 0);
    read_big("/made here/Größe 日本.bin");
    CHECK(count("/made here", "Größe 日本.bin") == 1);
    CHECK(extfs_remove(0, "/made here") == EACCES); /* not empty */
    CHECK(extfs_rename(0, "/made here/Größe 日本.bin", "/moved.bin") == 0);
    CHECK(extfs_stat(0, "/made here/Größe 日本.bin", &e) == ENOENT);
    CHECK(extfs_stat(0, "/moved.bin", &e) == 0 && e.size == BIG && !e.is_dir && e.mtime > 1700000000);
    CHECK(extfs_remove(0, "/made here") == 0);
    CHECK(extfs_open(0, "/moved.bin", O_WRONLY | O_APPEND, &f) == 0);
    CHECK(f && extfs_write(f, "tail", 4) == 4 && extfs_close(f) == 0);
    CHECK(extfs_stat(0, "/moved.bin", &e) == 0 && e.size == BIG + 4);
    CHECK(extfs_open(0, "/moved.bin", O_RDWR, &f) == 0);
    CHECK(f && extfs_truncate(f, BIG) == 0 && extfs_close(f) == 0);
    read_big("/moved.bin");
    CHECK(extfs_open(0, "/moved.bin", O_WRONLY | O_CREAT | O_EXCL, &f) == EEXIST);
    char name[40];
    for (int i = 0; i < 300; i++) { /* a folder longer than a cluster */
        if (!i) CHECK(extfs_mkdir(0, "/many") == 0);
        snprintf(name, sizeof(name), "/many/file number %03d.txt", i);
        int r = extfs_open(0, name, O_WRONLY | O_CREAT | O_TRUNC, &f);
        if (r || extfs_write(f, name, 20) != 20 || extfs_close(f)) {
            CHECK(!"many files");
            break;
        }
    }
    CHECK(count("/many", "file number 299.txt") == 300);
    for (int i = 0; i < 300; i += 2) {
        snprintf(name, sizeof(name), "/many/file number %03d.txt", i);
        if (extfs_remove(0, name)) CHECK(!"remove");
    }
    CHECK(count("/many", "file number 299.txt") == 150);
}

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    const char *mode = argc > 3 ? argv[3] : "";
    int fd = open(argv[1], O_RDWR);
    off_t size = lseek(fd, 0, SEEK_END);
    extfs_dev d = {rd, wr, &fd, 512, (uint64_t)size / 512};
    extfs_entry e;
    extfs_file *f;
    uint64_t t = 0, fr = 0;
    if (fd < 0) return 2;
    if (!strcmp(mode, "format")) CHECK(extfs_format_fat32(&d, "PS3"));
    extfs_kind k = extfs_mount(0, &d);
    CHECK(k == (extfs_kind)atoi(argv[2]));
    if (k != EXTFS_NONE) {
        CHECK(extfs_space(0, &t, &fr) && t && fr <= t && t <= (uint64_t)size);
        CHECK(extfs_stat(0, "/", &e) == 0 && e.is_dir);
        CHECK(extfs_stat(0, "/no such file", &e) == ENOENT);
        CHECK(extfs_open(0, "/no such file", O_RDONLY, &f) == ENOENT);
        if (strcmp(mode, "format")) {
            CHECK(count("/", "sub folder") >= 2);
            CHECK(count("/sub folder", "big.bin") >= 1);
            CHECK(extfs_stat(0, "/sub folder", &e) == 0 && e.is_dir);
            CHECK(extfs_stat(0, "/hello.txt", &e) == 0 && e.size == 14 && !e.is_dir);
            read_big("/sub folder/big.bin");
        }
        if (k == EXTFS_NTFS) { /* mkntfs.py's image */
            static unsigned char b[168036];
            CHECK(count("/", NULL) == 3 && count("/many", "file number 089.txt") == 90);
            CHECK(extfs_stat(0, "/many/file number 040.txt", &e) == 0 && e.size == 19 && e.mtime > 1700000000);
            CHECK(extfs_open(0, "/sub folder/Größe 日本.bin", O_RDONLY, &f) == 0);
            CHECK(f && extfs_read(f, b, 100) == 7 && !memcmp(b, "unicode", 7) && extfs_close(f) == 0);
            CHECK(extfs_open(0, "/sub folder/sparse.bin", O_RDONLY, &f) == 0);
            CHECK(f && extfs_read(f, b, sizeof(b)) == 168036 && extfs_close(f) == 0);
            bool ok = true;
            for (int i = 0; i < 168036; i++)
                ok &= b[i] == (i < 4096 ? 'S' : i < 41 * 4096 ? 0 : 'E');
            CHECK(ok);
            CHECK(extfs_open(0, "/sub folder/packed.bin", O_RDONLY, &f) == 0);
            CHECK(f && extfs_read(f, b, sizeof(b)) == 131072 && extfs_close(f) == 0);
            ok = true;
            for (int i = 0; i < 131072; i++)
                ok &= b[i] == (i < 65536 ? 'A' : pat((uint64_t)i - 65536));
            CHECK(ok);
            CHECK(!extfs_writable(0) && extfs_mkdir(0, "/x") == EROFS && extfs_remove(0, "/hello.txt") == EROFS);
            CHECK(extfs_open(0, "/hello.txt", O_WRONLY, &f) == EROFS);
        } else if (*mode) {
            write_tests();
        }
        extfs_unmount(0);
    }
    printf("%s: %d checks, %d failed\n", argv[1], checks, failed);
    return failed != 0;
}
