"""Build, verify and manage local CMP1 city packs on a mounted SD card."""
import argparse
from contextlib import contextmanager
from dataclasses import dataclass
from pathlib import Path
import mmap
import re
import shutil
import struct
import sys
import tempfile
from zlib import crc32

from pack_header import probe
from trial.pack_tokyo import ENTRY, BOUNDS, EXTENT, proj
from trial.audit import check, records
from vectors import HEADER, POI, VECTOR, WORD_BYTES, fnv1a

META = struct.Struct("<4sHH7I8iI16sII")
TOKYO = (356812000, 1397640000)
FILES = ("map.idx", "bounds.bin", "d0000.bin")
EXTRAS = ("places.bin", "vectors.bin", "graph.bin")
ALLOWED = (*FILES, "trip.bin", *EXTRAS, "pack.bin")


def identifier(value):
    check(re.fullmatch(r"[a-z0-9_-]{1,15}", value) and
          not re.fullmatch(r"con|prn|aux|nul|com[1-9]|lpt[1-9]", value), "invalid pack id")
    return value


@dataclass(frozen=True)
class Info:
    name: str
    revision: int
    origin: tuple = TOKYO
    bounds: tuple = EXTENT
    zone: int = 9
    grid: tuple = None
    version: int = 1

    def fields(self):
        identifier(self.name)
        check(self.version in (1, 2), "unsupported pack version")
        check(0 < self.revision <= 0xffffffff, "revision must be a positive u32")
        lat, lon = self.origin
        check(abs(lat) <= 850000000 and abs(lon) <= 1800000000, "invalid geographic origin")
        w, s, e, n = self.bounds
        check(-20000 <= w < e <= 20000 and -20000 <= s < n <= 20000, "bad coverage")
        check(self.zone in (0, 9), "unsupported projection")
        grid = self.grid
        if self.zone == 9:
            expected = proj(lon/1e7, lat/1e7)
            check(grid in (None, expected), "Zone IX grid does not match origin")
            grid = expected
        x, y = grid or (0, 0)
        check(max(abs(x), abs(y)) <= 100000000, "invalid projected origin")
        return (x, y, lat, lon, w, s, e, n, self.revision, self.name.encode(), self.zone)

    @property
    def tokyo(self):
        return self.zone == 9 and self.origin == TOKYO


def regular(path):
    return path.is_file() and not path.is_symlink()


def read(path, limit):
    check(regular(path) and 0 < path.stat().st_size <= limit, f"invalid {path.name}")
    return path.read_bytes()


def validate_trip(data):
    check(12 <= len(data) <= 516 and data[:2] == b"\x07\0" and
          struct.unpack_from("<H", data, 2)[0] * 4 == len(data)-4, "trip length")
    xy = list(struct.iter_unpack("<hh", data[4:]))
    check(all(abs(x) <= 2048 and abs(y) <= 2048 for x, y in xy), "trip point")
    check(0 < sum(abs(a-c)+abs(b-d) for (a,b), (c,d) in zip(xy, xy[1:])) <= 2000,
          "trip distance")


def validate_extras(root, info):
    extras = {n for n in EXTRAS if (root/n).exists()}
    west, south, east, north = info.bounds
    if "places.bin" in extras:
        data = read(root/"places.bin", 4+2048*POI.size)
        check(data[:4] == b"POI1" and len(data) > 4, "places header")
        for x, y, name, tags in POI.iter_unpack(data[4:]):
            check(west <= x <= east and south <= y <= north and name[0] and not name[-1] and
                  not tags[-1], "bad place")
            for field in (name, tags):
                field.partition(b"\0")[0].decode()
    if "vectors.bin" in extras:
        check("places.bin" in extras, "vectors need matching places")
        vec = read(root/"vectors.bin", 1024*1024)
        magic, count, words, digest = HEADER.unpack_from(vec)
        check(magic == b"VEC1" and 0 < words <= 1024 and count == (len(data)-4)//POI.size
              and digest == fnv1a(data) and
              len(vec) == HEADER.size + count*VECTOR.size + words*(WORD_BYTES+VECTOR.size),
              "vectors and places mismatch")
    if "graph.bin" in extras:
        data = read(root/"graph.bin", 512*1024)
        magic, n, m = struct.unpack_from("<4sHH", data)
        check(magic == b"WRK1" and 2 <= n <= 8192 and len(data) == 8+n*8+m*4, "graph header")
        offset = 0
        for x, y, start, count in struct.iter_unpack("<hhHH", data[8:8+n*8]):
            check(west <= x <= east and south <= y <= north and start == offset and count, "graph vertex")
            offset += count
        check(offset == m, "graph edge count")
        for target, cost in struct.iter_unpack("<HH", data[8+n*8:]):
            check(target < n and cost, "graph edge")


def validate_chunks(index, bounds, data, grid):
    previous = ()
    remainder = 0
    spans = {}
    levels = set()
    buildings = [set() for _ in range(4)]
    for row, bound in zip(ENTRY.iter_unpack(index), BOUNDS.iter_unpack(bounds)):
        east, north, layer, lod, leaf, flags, ordinal, reserved, part, total, pos, size, digest = row
        check(layer in (1, 2, 7) and (lod == 255 if layer == 2 else lod <= 3), "layer")
        check(not (flags or reserved or part) and ordinal < total and row[:7] > previous, "key")
        if remainder:
            check(previous[:5] == row[:5] and previous[6]+1 == ordinal and
                  remainder == total-ordinal, "incomplete chunk group")
        else:
            check(not ordinal and previous[:5] != row[:5], "bad first ordinal")
        remainder = total-ordinal-1
        previous = row[:7]
        check(layer == 7 or bound == (0, 0, 0), "non-mesh bounds")
        check(max(abs(east*32768-grid[0]), abs(north*32768-grid[1])) <= 8*20000+32768,
              "tile outside grid")
        check(pos % 8 == 0 and 8 < size <= 32768 and pos+size <= len(data), "chunk span")
        span = pos, pos+size
        if span in spans:
            check(layer == 7 and spans[span] == (layer, bound), "invalid shared chunk")
        spans[span] = layer, bound
        chunk = data[pos:pos+size]
        check(crc32(chunk) == digest, "chunk CRC")
        records(chunk, layer, bound[2])
        if layer == 1:
            levels.add(lod)
        elif layer == 7:
            uid, x, y = struct.unpack_from("<Qii", chunk, 8)
            check(((x-grid[0])//8, (y-grid[1])//8) == bound[:2], "building origin")
            check(uid not in buildings[lod], "duplicate building")
            buildings[lod].add(uid)
    check(not remainder, "incomplete final group")
    end = 0
    for a, b in sorted(spans):
        check(a >= end, "overlapping chunks")
        end = b
    check(len(levels) == 4 and all(group == buildings[0] for group in buildings), "LOD coverage")

def metadata(root, info):
    fields = info.fields()
    index = read(root/FILES[0], 65535*ENTRY.size)
    count, extra = divmod(len(index), ENTRY.size)
    bounds = read(root/FILES[1], count*BOUNDS.size)
    check(not extra and len(bounds) == count*BOUNDS.size, "directory sizes")
    payload = root/FILES[2]
    check(regular(payload), "missing payload")
    size = payload.stat().st_size
    check(0 < size <= 512*1024*1024 and size % 4096 == 0, "payload size")
    trip = b""
    if (root/"trip.bin").exists() or (info.tokyo and info.version==1):
        check(info.tokyo, "trip requires Tokyo coordinates")
        trip = read(root/"trip.bin", 516)
        validate_trip(trip)
    validate_extras(root, info)
    with payload.open("rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as data:
        validate_chunks(index, bounds, data, fields[:2])
        raw = META.pack(b"CMP1", 1, META.size, count, size, crc32(index), crc32(bounds),
                        crc32(data), crc32(trip), len(trip), *fields, 0)
    body = raw[:-4]
    if info.version == 2:
        body = body[:4] + struct.pack("<HH", 2, 128) + body[8:]
        for name in EXTRAS:
            data = read(root/name, 1024*1024) if (root/name).exists() else b""
            body += struct.pack("<II", len(data), crc32(data))
        body += bytes(8)  # detail profile, reserved
    return body + struct.pack("<I", crc32(body))


def verify(root):
    raw = read(root/"pack.bin", 128)
    name, version, revision, profile = probe(root/"pack.bin")
    check(profile == 0, "intermediate profile requires a separate reader")
    if version == 2:
        check(all(p.name in ALLOWED and regular(p) for p in root.iterdir()), "unmanaged files")
    fields = META.unpack_from(raw)
    info = Info(name, revision, fields[12:14], fields[14:18], fields[20], fields[10:12], version)
    check(raw == metadata(root, info), "pack metadata mismatch")
    return info


def copy(source, target, names):
    for name in names:
        check(regular(source/name), f"missing or linked file: {name}")
        shutil.copyfile(source/name, target/name)


def clear(root):
    # Never recursively delete the destination or follow links in the pack.
    files = list(root.iterdir())
    check(all(p.name.lower() in ALLOWED and regular(p) for p in files), "unmanaged pack files")
    for path in files:
        path.unlink()
    root.rmdir()


@contextmanager
def staging(parent):
    stage = Path(tempfile.mkdtemp(dir=parent, prefix=".cmp-"))
    try:
        yield stage
    finally:
        if stage.exists():
            clear(stage)


def build(source, target, info, extras=None):
    check(not target.exists() and not target.is_symlink(), "output directory exists")
    target.parent.mkdir(parents=True, exist_ok=True)
    with staging(target.parent) as stage:
        copy(source, stage, FILES)
        if info.tokyo and (info.version==1 or (source/"trip.bin").exists()):
            copy(source, stage, ["trip.bin"])
        if extras is not None:
            files = [n for n in EXTRAS if (extras/n).exists()]
            check(files, "no supported extras")
            copy(extras, stage, files)
        (stage/"pack.bin").write_bytes(metadata(stage, info))
        verify(stage)
        stage.rename(target)


def directory(sd, create=False):
    check(sd.is_dir(), "SD root not found")
    path = sd.resolve()
    for name in ("maps", "packs"):
        path /= name
        if create:
            path.mkdir(exist_ok=True)
        check(path.is_dir() and path.resolve() == path, f"invalid directory {path}")
    return path


def catalog(root):
    result = {}
    for p in root.iterdir():
        if p.name.startswith(".") or not p.is_dir():
            continue
        check(p.resolve() == p, "linked pack directory")
        key = identifier(p.name.lower())
        check(key not in result, "case collision")
        result[key] = p
    return result


def managed(root, name):
    check(all(p.name.lower() in ALLOWED and regular(p) for p in root.iterdir()), "unmanaged files")
    info = verify(root)
    check(info.name == name, "directory and pack id differ")
    return info


def compatible(old, new):
    check(old.name == new.name and old.zone == new.zone and old.fields()[:4] == new.fields()[:4],
          "changed coordinate system requires a different pack ID")
    check(old.revision < new.revision, "revision must increase")


def recover(sd, name):
    root = directory(sd)
    previous = root/(".prev-"+identifier(name))
    check(previous.is_dir() and previous.resolve() == previous, "no safe previous pack")
    old = managed(previous, name)
    live = catalog(root).get(name)
    if live:
        try:
            current = managed(live, name)
        except (ValueError, struct.error):
            # Preserve every file, including unknown files, for inspection.
            quarantine = root/(".bad-"+name)
            check(not quarantine.exists() and not quarantine.is_symlink(), "quarantine exists")
            live.rename(quarantine)
        else:
            compatible(old, current)
            clear(previous)
            return current
    target = root/name
    check(not target.exists() and not target.is_symlink(), "occupied target")
    previous.rename(target)
    return managed(target, name)


def install(source, sd):
    info = verify(source)
    root = directory(sd, True)
    installed = catalog(root)
    previous = root/(".prev-"+info.name)
    check(not previous.exists() and not previous.is_symlink(), "recover .prev- first")
    old = installed.get(info.name)
    if old:
        compatible(managed(old, info.name), info)
    else:
        check(len(installed) < 32, "pack limit exceeded")
    with staging(root) as stage:
        copy(source, stage, [n for n in ALLOWED if (source/n).exists()])
        check(verify(stage) == info, "copy failed")
        target = old or root/info.name
        if old:
            old.rename(previous)
        try:
            stage.rename(target)
        except OSError:
            if old:
                previous.rename(old)
            raise
        try:
            check(managed(target, info.name) == info, "readback failed")
        except (OSError, ValueError, struct.error):
            target.rename(stage)
            if old:
                previous.rename(old)
            raise
        if old:
            clear(previous)


def remove(sd, name):
    old = catalog(directory(sd)).get(identifier(name))
    check(old, "pack not installed")
    managed(old, name)
    clear(old)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    b = commands.add_parser("build")
    b.add_argument("source", type=Path)
    b.add_argument("output", type=Path)
    b.add_argument("--id", required=True)
    b.add_argument("--revision", type=int, default=1)
    b.add_argument("--origin", type=int, nargs=2, metavar=("LAT_E7","LON_E7"), default=TOKYO)
    b.add_argument("--bounds", type=int, nargs=4, metavar=("W","S","E","N"), default=EXTENT)
    b.add_argument("--zone", type=int, choices=[0,9], default=9)
    b.add_argument("--grid", type=int, nargs=2, metavar=("SDX","SDY"))
    b.add_argument("--format", type=int, choices=(1, 2), default=1)
    b.add_argument("--extras", type=Path)
    commands.add_parser("check").add_argument("source", type=Path)
    i = commands.add_parser("install")
    i.add_argument("source", type=Path)
    i.add_argument("sd", type=Path)
    commands.add_parser("list").add_argument("sd", type=Path)
    fix = commands.add_parser("recover")
    fix.add_argument("sd", type=Path)
    fix.add_argument("id")
    r = commands.add_parser("remove")
    r.add_argument("sd", type=Path)
    r.add_argument("id")
    a = parser.parse_args()
    try:
        if a.command == "build":
            info = Info(a.id, a.revision, tuple(a.origin), tuple(a.bounds), a.zone,
                        tuple(a.grid) if a.grid else None, a.format)
            build(a.source, a.output, info, a.extras)
            print(verify(a.output))
        elif a.command == "check":
            print(verify(a.source))
        elif a.command == "install":
            install(a.source, a.sd)
        elif a.command == "recover":
            print(recover(a.sd, a.id))
        elif a.command == "list":
            for name, path in sorted(catalog(directory(a.sd)).items()):
                print(managed(path, name))
        else:
            remove(a.sd, a.id)
    except (OSError, ValueError, struct.error) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
