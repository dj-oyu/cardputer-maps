"""Compare complete toktrace console captures. No device access."""
from pathlib import Path
from statistics import mean
import sys

groups = [[], [], []]
reference = None
for name in sys.argv[1:]:
    lines = Path(name).read_text().splitlines()
    stats, = [list(map(int, line.split()[1:])) for line in lines if line.startswith("trace ")]
    frames = [line.split()[1:] for line in lines if line.startswith("frame ")]
    if len(stats) != 18 or stats[14] or any(stats[16:]) or stats[0] not in range(3):
        raise ValueError(f"{name}: error, skipped transfer or unsupported mode")
    if [int(row[0]) for row in frames] != list(range(96)) or any(len(row) != 11 for row in frames):
        raise ValueError(f"{name}: incomplete trace")
    hashes = [int(row[-1], 16) for row in frames]
    if reference is not None and hashes != reference:
        raise ValueError(f"{name}: viewport mismatch")
    reference = hashes
    groups[stats[0]].extend([list(map(int, row[:-1])) for row in frames])

print("mode frames prepare_us draw_us lcd_us total_us p95_us dma_frames")
for mode, rows in enumerate(groups):
    if not rows:
        raise ValueError(f"missing mode {mode}")
    totals = sorted(row[1] + row[3] for row in rows)
    print(mode, len(rows), *(round(mean(row[i] for row in rows)) for i in (2, 1, 3)),
          round(mean(totals)), totals[(95*len(rows)-1)//100], sum(bool(row[5]) for row in rows))
