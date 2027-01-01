"""Install and check a JPZ1 + JWA3 set on a mounted SD. No extraction to disk."""
import argparse
from collections import defaultdict
from pathlib import Path
import shutil
import struct
import zlib

from japan_zip import HEAD, ROW
from walk_layout import read_index, SHARD_HEADER, LIMIT, CAP


def require(ok, context):
    if not ok:
        raise ValueError(f"invalid or missing {context}")


def file(root, name, limit):
    p = root/name
    require(p.is_file() and not p.is_symlink() and 0 < p.stat().st_size <= limit, p)
    return p


def inflate(f, length, size, crc):
    stream = zlib.decompressobj(-15)
    blob = f.read(length)
    data = stream.decompress(blob, size+1)
    require(len(blob) == length and stream.eof and not stream.unused_data and
            len(data) == size and zlib.crc32(data) == crc, f"{f.name} at {f.tell()-length}")
    return data


def geometry(root, deep):
    idx = file(root, "japan.idx", 16+3200000)
    data = idx.read_bytes()
    magic, count, stride, checksum = HEAD.unpack_from(data)
    body = data[16:]
    require(magic == b"JPZ1" and count and stride == ROW.size and
            len(body) == stride*count and zlib.crc32(body) == checksum, idx)
    paths = [idx]
    if (root/"japan.edg").exists():
        edge = file(root, "japan.edg", 16+2*count)
        buf = edge.read_bytes()
        require(len(buf) == 16+2*count and
                HEAD.unpack_from(buf) == (b"JPE1", count, checksum, zlib.crc32(buf[16:])), edge)
        paths.append(edge)
    groups = defaultdict(list)
    last = -1
    for x, y, shard, off, n, size, crc, length, mask in ROW.iter_unpack(body):
        key = (y << 16) | x
        require(last < key and max(x,y) <= 9999 and shard < 64 and off <= 0x50000000 and
                0 < n <= 65535 and 0 < size <= 16 << 20 and size%4096 == 0 and
                0 < length <= 20 << 20, f"cell {x}/{y}")
        last = key
        groups[shard].append((off, length, n*38+size, crc, f"{x:04}-{y:04}".encode()))
    for shard, rows in sorted(groups.items()):
        path = file(root, f"g{shard:03}.zip", 0xffffffff)
        paths.append(path)
        end = 0
        with path.open("rb") as f:
            for off, length, size, crc, name in sorted(rows):
                require(end <= off, path)
                f.seek(off)
                h = f.read(39)
                require(h[:4] == b"PK\x03\x04" and h[6:10] == b"\0\0\x08\0" and
                        h[14:] == struct.pack("<IIIHH", crc, length, size, 9, 0)+name,
                        f"{path} at {off}")
                end = off+39+length
                if deep:
                    inflate(f, length, size, crc)
            require(end <= path.stat().st_size, path)
    return count, paths


def walking(root, deep, search_dir=None):
    idx = file(root, "walk3.idx", 4 << 20)
    rows, tag = read_index(idx.read_bytes(), True)
    groups = defaultdict(list)
    paths = [idx, file(root, "walk3-license.txt", 4 << 20),
             file(root, "walk3-sources.json", 16 << 20)]
    for key, desc in rows.items():
        for i in (0, 4):
            off, field, size, crc = desc[i:i+4]
            if not (off or field or size or crc):
                continue
            shard, length = divmod(field, LIMIT)
            require(shard < 1000 and length and 8 <= size <= LIMIT and off+length <= CAP,
                    f"navigation row {key}")
            groups[shard].append((off, length, size, crc, i))
    for shard, entries in sorted(groups.items()):
        path = file(root, f"u{shard:03}.bin", CAP)
        paths.append(path)
        with path.open("rb") as f:
            end = SHARD_HEADER.size
            require(f.read(end) == SHARD_HEADER.pack(b"JWS3", shard, *tag), path)
            for off, length, size, crc, i in sorted(entries):
                require(off == end, f"{path} at {off}")
                if deep:
                    data = inflate(f, length, size, crc)
                    require(data.startswith((b"NET2", b"CHN2", b"DNT2", b"DCH2") if i else b"POI2"), path)
                end += length
            require(end == path.stat().st_size, path)
    if search_dir is not None or (root/"search.idx").exists():
        search_dir = search_dir or root
        search = file(search_dir, "search.idx", 524287*4096)
        with search.open("rb") as f:
            header = f.read(4096)
            magic, stride, pages, count, lo, hi, version = struct.unpack_from("<4s6I", header)
            require(magic == b"JSI1" and stride == 4096 and 0 < pages <= count and
                    (version == 0 or (version == 3 and (lo, hi) == tag)) and
                    search.stat().st_size == (1+pages)*4096, search)
            for i in range(pages+1 if deep else 1):
                buf = f.read(4096) if i else header
                require(len(buf) == 4096 and zlib.crc32(buf[:-4]) ==
                        int.from_bytes(buf[-4:], "little"), f"{search} page {i}")
        paths.extend((search, file(search_dir, "search-license.txt", 4 << 20)))
    return len(rows), paths


def verify(geo, walk, deep=True, search=None):
    cells, a = geometry(geo, deep)
    routes, b = walking(walk, deep, search)
    paths = a+b
    return (cells, routes, len(paths), sum(p.stat().st_size for p in paths)), paths


def installation(sd):
    require(sd.is_dir(), sd)
    maps = sd.resolve()/"maps"
    require(maps.resolve() == maps and not maps.is_symlink(), maps)
    target = maps/"japan"
    require(target.resolve() == target and not target.is_symlink(), target)
    return target


def install(sd, geo, walk, search=None):
    target = installation(sd)
    target.parent.mkdir(exist_ok=True)
    stage = target.with_name(".japan-new")
    previous = target.with_name(".japan-prev")
    for path in (previous, stage):
        require(not path.exists() and not path.is_symlink(), f"free staging name {path}")
    require(not target.exists() or target.is_dir(), target)
    expected, files = verify(geo, walk, False, search)
    require(shutil.disk_usage(target.parent).free >= expected[-1], "free SD space")
    stage.mkdir()
    for p in files:
        shutil.copyfile(p, stage/p.name)
    # Read the actual destination through the same local headers and streams
    # as Maps. On failure retain staging for investigation, never mix files.
    require(verify(stage, stage)[0] == expected, "copy")
    if target.exists():
        target.rename(previous)
    try:
        stage.rename(target)
    except OSError:
        if previous.exists():
            previous.rename(target)
        raise
    return expected


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="cmd", required=True)
    add = commands.add_parser("install")
    add.add_argument("geometry", type=Path)
    add.add_argument("walk", type=Path)
    add.add_argument("sd", type=Path)
    add.add_argument("--search", type=Path, help="directory containing search.idx and its license")
    check = commands.add_parser("check")
    check.add_argument("sd", type=Path)
    check.add_argument("--quick", action="store_true", help="skip payload inflation")
    args = parser.parse_args()
    try:
        if args.cmd == "install":
            result = install(args.sd, args.geometry, args.walk, args.search)
        else:
            root = installation(args.sd)
            result = verify(root, root, not args.quick)[0]
        print("geometry=%d walk=%d files=%d bytes=%d" % result)
    except (OSError, ValueError, struct.error, zlib.error) as error:
        parser.error(str(error))
