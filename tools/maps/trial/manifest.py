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

if len(sys.argv)==4 and sys.argv[2]=="--paired":
    old = Path(sys.argv[3])
    directory = (old/"map.idx").read_bytes()
    original = (old/"d0000.bin").read_bytes()
    if (len(directory)!=len(idx) or bounds!=(old/"bounds.bin").read_bytes()
            or (root/"trip.bin").read_bytes()!=(old/"trip.bin").read_bytes()):
        raise ValueError("incompatible base pack")
    for i in range(0,len(idx),32):
        a, n = struct.unpack_from("<II",idx,i+20)
        b, = struct.unpack_from("<I",directory,i+20)
        if (idx[i:i+20]!=directory[i:i+20] or idx[i+24:i+32]!=directory[i+24:i+32]
                or data[a:a+n]!=original[b:b+n]):
            raise ValueError(f"changed record {i//32}")
    print('#define MT "/sd/tokpack/"')
    print('#define MT_BASE "/sd/tokfull/"')
    print(f'#define BASE_CRC {crc32(directory)}u')
    print(f'#define BASE_LEN {len(original)}u')
elif len(sys.argv)==3 and sys.argv[2]=="--station":
    print('#define MT "/sd/tokfull/"')
