"""Read only the CMP1 header. No payload or sidecar I/O."""
import argparse
from pathlib import Path
import re
import struct
from zlib import crc32


class Unsupported(ValueError):
    pass


def probe(path):
    """Return (ID, format, revision, profile). Accept staging directories."""
    size = path.stat().st_size
    with path.open("rb", buffering=0) as f:
        h = f.read(size if size in (96, 128) else 8)
    if len(h) < 8 or h[:4] != b"CMP1":
        raise ValueError("invalid magic or short prefix")
    version, length = struct.unpack_from("<HH", h, 4)
    if version not in (1, 2):
        raise Unsupported("unsupported format")
    if length != (96 if version == 1 else 128) or size != length or len(h) != length:
        raise ValueError("invalid length")
    if crc32(h[:-4]) != int.from_bytes(h[-4:], "little"):
        raise ValueError("header CRC mismatch")
    entries, payload, _, _, _, trip_crc, trip = struct.unpack_from("<7I", h, 8)
    x, y, lat, lon, w, s, e, n, revision, raw, zone = struct.unpack_from("<8iI16sI", h, 36)
    name = raw.rstrip(b"\0").decode("ascii")
    if (not re.fullmatch(r"[a-z0-9_-]{1,15}", name) or
            re.fullmatch(r"con|prn|aux|nul|com[1-9]|lpt[1-9]", name)):
        raise ValueError("invalid ID")
    if not (revision and 1 <= entries <= 65535 and 0 < payload <= 512*1024**2
            and payload % 4096 == 0 and zone in (0, 9)
            and max(abs(x), abs(y)) <= 100000000 and abs(lat) <= 850000000
            and abs(lon) <= 1800000000 and -20000 <= w < e <= 20000
            and -20000 <= s < n <= 20000):
        raise ValueError("invalid pack fields")
    if (not trip and trip_crc) or (trip and (not 12 <= trip <= 516 or trip % 4)):
        raise ValueError("invalid trip")
    profile = 0
    if version == 2:
        profile, reserved = struct.unpack_from("<II", h, 116)
        if reserved or profile > 1:
            raise Unsupported("unsupported profile or flags")
        for offset, limit in ((92, 262148), (100, 1048576), (108, 524288)):
            count, checksum = struct.unpack_from("<II", h, offset)
            if count > limit or (not count and checksum):
                raise ValueError("invalid sidecar metadata")
        places, vectors = struct.unpack_from("<I4xI", h, 92)
        if vectors and not places:
            raise ValueError("vectors require places")
        if profile and (trip or any(h[92:116])):
            raise ValueError("intermediate pack has sidecars")
    return name, version, revision, profile


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("header", type=Path, nargs="+")
    for path in parser.parse_args().header:
        try:
            name, version, revision, profile = probe(path)
        except (OSError, ValueError) as error:
            parser.error(f"{path}: {error}")
        print(f"{name} CMP1 v{version} revision={revision} profile={profile}")
