#!/usr/bin/env python3
"""A small NTFS image for the tests: mkntfs.py OUT. One MBR partition, NTFS 1.2, with a resident, a fragmented, a sparse
and a compressed file and a folder that needs an index buffer. No free-standing NTFS formatter comes with a Mac."""
import struct
import sys

SEC, CL, REC = 512, 4096, 1024
CLUSTERS = 16384  # 64 MiB
START = 2048
NOW = 133800000000000000  # late 2024
vol = bytearray(CLUSTERS * CL)
used = bytearray(CLUSTERS)
MFT, MIRR = 4, 8000
NREC = 128


def put(lcn, data):
    vol[lcn * CL : lcn * CL + len(data)] = data


def take(lcn, n):
    assert not any(used[lcn : lcn + n])
    used[lcn : lcn + n] = b"\1" * n


def ceil(n, a):
    return (n + a - 1) // a * a


def runs(rl):
    out, last = b"", 0
    for lcn, n in rl:
        ln = n.to_bytes((n.bit_length() // 8) + 1, "little", signed=True)
        if lcn is None:
            out += bytes([len(ln)]) + ln
            continue
        d = lcn - last
        last = lcn
        size = 1
        while not -(1 << (size * 8 - 1)) <= d < 1 << (size * 8 - 1):
            size += 1
        out += bytes([size << 4 | len(ln)]) + ln + d.to_bytes(size, "little", signed=True)
    return out + b"\0"


def attr(t, i, res=None, name="", rl=None, size=0, init=None, flags=0, comp=None, indexed=0):
    nm = name.encode("utf-16le")
    if res is not None:
        off = ceil(24 + len(nm), 8)
        b = struct.pack("<IIBBHHHIHBB", t, 0, 0, len(name), 24, flags, i, len(res), off, indexed, 0) + nm
        b = b.ljust(off, b"\0") + res
    else:
        n = sum(k for _, k in rl)
        head = 72 if comp is not None else 64
        ro = ceil(head + len(nm), 8)
        alloc = n * CL
        b = struct.pack("<IIBBHHHQQHBB4xQQQ", t, 0, 1, len(name), head, flags, i, 0, n - 1, ro, 4 if comp is not None else 0, 0,
                        alloc, size, size if init is None else init)
        if comp is not None:
            b += struct.pack("<Q", comp)
        b = (b + nm).ljust(ro, b"\0") + runs(rl)
    b = b.ljust(ceil(len(b), 8), b"\0")
    return b[:4] + struct.pack("<I", len(b)) + b[8:]


def fixup(b, usa, n):
    b = bytearray(b)
    struct.pack_into("<H", b, usa, 1)
    for i in range(n):
        e = (i + 1) * SEC - 2
        b[usa + 2 + i * 2 : usa + 4 + i * 2] = b[e : e + 2]
        struct.pack_into("<H", b, e, 1)
    return bytes(b)


def ref(n):
    return n | (n if 0 < n < 16 else 1) << 48


def file_name(parent, name, size=0, alloc=0, folder=False, ns=3):
    f = (0x10000000 if folder else 0) | (0x06 if name.startswith("$") else 0x20)
    return struct.pack("<QQQQQQQIIBB", ref(parent), NOW, NOW, NOW, NOW, alloc, size, f, 0, len(name), ns) + name.encode("utf-16le")


def record(n, attrs, folder=False, links=1):
    body = b"".join(attrs) + struct.pack("<II", 0xFFFFFFFF, 0)
    h = struct.pack("<4sHHQHHHHIIQHHI", b"FILE", 48, 3, 0, n if 0 < n < 16 else 1, links, 56, 3 if folder else 1,
                    56 + len(body), REC, 0, len(attrs) + 2, 0, n)
    b = (h.ljust(56, b"\0") + body).ljust(REC, b"\0")
    assert len(b) == REC, (n, len(b))
    b = fixup(b, 48, 2)
    vol[MFT * CL + n * REC : MFT * CL + (n + 1) * REC] = b


STD = struct.pack("<QQQQII8x", NOW, NOW, NOW, NOW, 0x20, 0)
upcase = [i if len(chr(i).upper()) != 1 or 0xD800 <= i < 0xE000 else ord(chr(i).upper()) for i in range(65536)]


def key(name):
    return [upcase[c] for c in struct.unpack("<%dH" % len(name), name.encode("utf-16le"))]


def entry(n, fn, sub=None):
    size = ceil(16 + len(fn), 8) + (8 if sub is not None else 0)
    b = struct.pack("<QHHHH", ref(n), size, len(fn), 1 if sub is not None else 0, 0) + fn
    b = b.ljust(size - (8 if sub is not None else 0), b"\0")
    return b + (struct.pack("<Q", sub) if sub is not None else b"")


def end(sub=None):
    return struct.pack("<QHHHH", 0, 24 if sub is not None else 16, 0, 3 if sub is not None else 2, 0) + (
        struct.pack("<Q", sub) if sub is not None else b"")


def index_root(body, large):
    return struct.pack("<IIIBxxx", 0x30, 1, 4096, 1) + struct.pack("<IIIBxxx", 16, 16 + len(body), 16 + len(body), int(large)) + body


def index_block(vcn, body):
    h = struct.pack("<4sHHQQ", b"INDX", 40, 9, 0, vcn) + struct.pack("<IIIBxxx", 40, 40 + len(body), 4096 - 24, 0)
    b = (h.ljust(64, b"\0") + body).ljust(4096, b"\0")
    return fixup(b, 40, 8)


def folder(n, parent, name, kids, lcn=None):
    """kids: (record, name, size, alloc, is folder)"""
    kids = sorted(kids, key=lambda k: key(k[1]))
    ents = [(k[0], file_name(n, k[1], k[2], k[3], k[4])) for k in kids]
    a = [attr(0x10, 0, STD), attr(0x30, 1, file_name(parent, name, folder=True), indexed=1)]
    if lcn is None:
        a.append(attr(0x90, 2, index_root(b"".join(entry(*e) for e in ents) + end(), False), "$I30"))
    else:  # leaves of index buffers, with the entries between them in the root
        blocks, up, cur = [], [], b""
        for r, fn in ents:
            if len(cur) + len(entry(r, fn)) + 16 > 4096 - 64 - 200:
                blocks.append(cur)
                up.append((r, fn))
                cur = b""
            else:
                cur += entry(r, fn)
        blocks.append(cur)
        take(lcn, len(blocks))
        for v, b in enumerate(blocks):
            put(lcn + v, index_block(v, b + end()))
        root = b"".join(entry(r, fn, v) for v, (r, fn) in enumerate(up)) + end(len(blocks) - 1)
        a.append(attr(0x90, 2, index_root(root, True), "$I30"))
        a.append(attr(0xA0, 3, name="$I30", rl=[(lcn, len(blocks))], size=len(blocks) * 4096))
        a.append(attr(0xB0, 4, ((1 << len(blocks)) - 1).to_bytes(8, "little"), "$I30"))
    record(n, a, folder=True)


def data(d, pieces):
    """d in the given clusters (lcn, count; None: a hole)"""
    at = 0
    for lcn, n in pieces:
        if lcn is not None:
            take(lcn, n)
            put(lcn, d[at * CL : (at + n) * CL])
        at += n


def file(n, parent, name, d=None, rl=None, size=None, **kw):
    f = {0: 0x20, 1: 0x820, 0x8000: 0x220}[kw.get("flags", 0)]
    a = [attr(0x10, 0, STD[:32] + struct.pack("<I", f) + STD[36:]), attr(0x30, 1, file_name(parent, name, size or 0, 0), indexed=1)]
    a.append(attr(0x80, 2, d) if rl is None else attr(0x80, 2, rl=rl, size=size, **kw))
    record(n, a)


big = bytes((i * 7 + (i >> 9) * 13 + (i >> 17)) & 255 for i in range(3000001))
nb = ceil(len(big), CL) // CL
top, sub, many = [], [], []
# ---- the user's files
file(24, 5, "hello.txt", b"Hello, drive!\n")
top.append((24, "hello.txt", 14, 16, False))
rl = [(9000, 100), (12000, 300), (9500, nb - 400)]  # forward, then backward
data(big, rl)
file(26, 25, "big.bin", rl=rl, size=len(big))
sub.append((26, "big.bin", len(big), nb * CL, False))
name = "Gr\u00f6\u00dfe \u65e5\u672c.bin"
file(27, 25, name, b"unicode")
sub.append((27, name, 7, 8, False))
hole = b"S" * CL + bytes(CL * 40) + b"E" * 100
rl = [(6000, 1), (None, 40), (6010, 1)]
data(hole.ljust(42 * CL, b"\0"), rl)
file(28, 25, "sparse.bin", rl=rl, size=len(hole), flags=0x8000, comp=2 * CL)
sub.append((28, "sparse.bin", len(hole), 42 * CL, False))
# two compression units: 64 KiB of one letter each packs into a cluster; then one stored as it is
chunk = lambda c: struct.pack("<H", 0xB000 | 3) + bytes([2, c]) + struct.pack("<H", 4092)
packed = (chunk(ord("A")) * 16).ljust(CL, b"\0")
plain = big[: 16 * CL]
rl = [(6100, 1), (None, 15), (6200, 16)]
data(packed + bytes(15 * CL) + plain, rl)
file(29, 25, "packed.bin", rl=rl, size=32 * CL, flags=1, comp=17 * CL)
sub.append((29, "packed.bin", 32 * CL, 32 * CL, False))
for i in range(90):
    nm = "file number %03d.txt" % i
    file(31 + i, 30, nm, nm.encode())
    many.append((31 + i, nm, len(nm), 24, False))
folder(25, 5, "sub folder", sub)
folder(30, 5, "many", many, 7000)
top += [(25, "sub folder", 0, 0, True), (30, "many", 0, 0, True)]
# ---- the system's
take(0, 2)  # $Boot
take(MFT, NREC * REC // CL)
take(MIRR, 1)
LOG, UPC, BMP, ATT, MBM = 1000, 2000, 2100, 2110, 2120
take(LOG, 512), take(UPC, 32), take(BMP, 1), take(ATT, 1), take(MBM, 1)
put(LOG, b"\xff" * 512 * CL)
put(UPC, struct.pack("<65536H", *upcase))
defs = b""
for nm, t, fl, lo, hi in [("$STANDARD_INFORMATION", 0x10, 0x40, 48, 72), ("$ATTRIBUTE_LIST", 0x20, 0x80, 0, 2**64 - 1),
                          ("$FILE_NAME", 0x30, 0x42, 68, 578), ("$VOLUME_VERSION", 0x40, 0x40, 8, 8),
                          ("$SECURITY_DESCRIPTOR", 0x50, 0x80, 0, 2**64 - 1), ("$VOLUME_NAME", 0x60, 0x40, 2, 256),
                          ("$VOLUME_INFORMATION", 0x70, 0x40, 12, 12), ("$DATA", 0x80, 0, 0, 2**64 - 1),
                          ("$INDEX_ROOT", 0x90, 0x40, 0, 2**64 - 1), ("$INDEX_ALLOCATION", 0xA0, 0x80, 0, 2**64 - 1),
                          ("$BITMAP", 0xB0, 0x80, 0, 2**64 - 1), ("$SYMBOLIC_LINK", 0xC0, 0x80, 0, 2**64 - 1),
                          ("$EA_INFORMATION", 0xD0, 0x40, 8, 8), ("$EA", 0xE0, 0, 0, 0x10000)]:
    defs += struct.pack("<128sIIIIQQ", nm.encode("utf-16le"), t, 0, 1 if t == 0x30 else 0, fl, lo, hi)
defs += bytes(160)
put(ATT, defs)
last = 31 + len(many)
put(MBM, ((1 << last) - 1).to_bytes(NREC // 8, "little"))


def system(n, nm, size, rl, extra=(), **kw):
    record(n, [attr(0x10, 0, STD), attr(0x30, 1, file_name(5, nm, size, size), indexed=1),
               attr(0x80, 2, rl=rl, size=size, **kw) if rl else attr(0x80, 2, b"")] + list(extra))
    top.append((n, nm, size, size, False))


system(0, "$MFT", NREC * REC, [(MFT, NREC * REC // CL)], [attr(0xB0, 3, rl=[(MBM, 1)], size=NREC // 8)])
system(1, "$MFTMirr", CL, [(MIRR, 1)])
system(2, "$LogFile", 512 * CL, [(LOG, 512)])
record(3, [attr(0x10, 0, STD), attr(0x30, 1, file_name(5, "$Volume"), indexed=1), attr(0x60, 2, "TEST".encode("utf-16le")),
           attr(0x70, 3, struct.pack("<8xBBH", 1, 2, 0)), attr(0x80, 4, b"")])
top.append((3, "$Volume", 0, 0, False))
system(4, "$AttrDef", len(defs), [(ATT, 1)])
system(7, "$Boot", 2 * CL, [(0, 2)])
system(8, "$BadClus", 0, None, [attr(0x80, 3, name="$Bad", rl=[(None, CLUSTERS)], size=CLUSTERS * CL, init=0)])
system(9, "$Quota", 0, None)
system(10, "$UpCase", 131072, [(UPC, 32)])
system(6, "$Bitmap", CLUSTERS // 8, [(BMP, 1)])
for n in list(range(11, 24)):
    record(n, [attr(0x10, 0, STD), attr(0x80, 1, b"")])
folder(5, 5, ".", top + [(5, ".", 0, 0, True)], 7100)
bm = bytearray(CLUSTERS // 8)
for i, u in enumerate(used):
    bm[i >> 3] |= u << (i & 7)
put(BMP, bytes(bm))
put(MIRR, bytes(vol[MFT * CL : MFT * CL + 4 * REC]))
total = CLUSTERS * CL // SEC
boot = bytearray(SEC)
boot[0:11] = b"\xeb\x52\x90NTFS    "
struct.pack_into("<HB", boot, 11, SEC, CL // SEC)
struct.pack_into("<BHHHI", boot, 21, 0xF8, 0, 63, 255, START)
struct.pack_into("<IQQQbxxxbxxxQ", boot, 36, 0x800080, total - 1, MFT, MIRR, -10, 1, 0x1234567890ABCDEF)
boot[510:] = b"\x55\xaa"
put(0, bytes(boot))
vol[-SEC:] = boot  # the backup, in the volume's last sector
disk = bytearray(START * SEC)
struct.pack_into("<BBBBBBBBII", disk, 446, 0, 0, 2, 0, 7, 0xFE, 0xFF, 0xFF, START, total)
disk[510:512] = b"\x55\xaa"
open(sys.argv[1], "wb").write(bytes(disk) + bytes(vol))
