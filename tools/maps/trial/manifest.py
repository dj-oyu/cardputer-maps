"""Emit the trial reader header on stdout, after validating the local snapshot."""
from pathlib import Path
import struct
import sys
from zlib import crc32
from pack_tokyo import OX, OY

root = Path(sys.argv[1])
idx, bounds, data = (root.joinpath(name).read_bytes()
                     for name in ("map.idx", "bounds.bin", "d0000.bin"))
count = len(idx) // 32
if not count or len(idx) != count * 32 or len(bounds) != count * 6:
    raise ValueError("index lengths")
for i in range(count):
    off, size, check = struct.unpack_from("<III", idx, 32*i+20)
    if not size or off+size > len(data) or crc32(data[off:off+size]) != check:
        raise ValueError(f"chunk {i}")
print(f"#define SDX ({OX})")
print(f"#define SDY ({OY})")
for name, value in dict(ENTRY_COUNT=count, IDXCRC=crc32(idx), BNDCRC=crc32(bounds),
                        SDLEN=len(data)).items():
    print(f"#define {name} {value}u")

if len(sys.argv)>2 and sys.argv[2]=='--station':
    print('#define MT "/sd/tokfull/"')
