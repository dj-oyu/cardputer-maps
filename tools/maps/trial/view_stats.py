"""Summarize toktrace 6 captures, or mode 9 with --station.

Supply DIR/{base,layout,cache,both}{a,b,c,v}.txt. Only v runs include
viewport hashes. Time is in microseconds per frame, counts and bytes are
means of per-run totals. Draw includes prepare. Issue includes draw and
the blocking part of flush; wall includes worker drains for the whole run.
An asynchronous read is counted at the frame snapshot where it completed.
"""
import argparse
from collections import Counter, defaultdict
from pathlib import Path
from statistics import mean

CONFIGS = ("base", "layout", "cache", "both")
SEGMENTS = {
    6: (("all", 0, 96), ("pan", 0, 80), ("zoom_turn", 80, 96)),
    9: (("all", 0, 96), ("zoom", 0, 48), ("turn", 48, 96)),
}
TWO_M = {
    6: set(range(20, 40)) | {81, 85, 89, 93},
    9: set(range(1, 48, 4)) | set(range(48, 96)),
}


def capture(path, verify, mode):
    rows = defaultdict(list)
    widths = {"trace": 18, "pipeline": 10, "frame": 11, "reuse": 1, "io": 4}
    for line in path.read_text(encoding="utf-8-sig").splitlines():
        parts = line.split()
        if not parts or parts[0] not in widths:
            continue
        tag, *values = parts
        if len(values) != widths[tag]:
            raise ValueError(f"{path}: invalid {tag} row")
        numbers = [int(s, 16 if tag == "frame" and j == 10 else 10)
                   for j, s in enumerate(values)]
        if any(n < 0 for n in numbers):
            raise ValueError(f"{path}: negative counter")
        rows[tag].append(numbers)
    if len(rows["trace"]) != 1 or len(rows["pipeline"]) != 1:
        raise ValueError(f"{path}: missing or duplicate summary")
    t, p = rows["trace"][0], rows["pipeline"][0]
    if t[0] != mode or t[14] or any(t[16:]) or p[5] != 96 or p[0] <= p[2]+p[3]:
        raise ValueError(f"{path}: wrong mode, SD error or unexpected LCD activity")
    frames, io = rows["frame"], rows["io"]
    for tag in ("frame", "io"):
        if [f[0] for f in rows[tag]] != list(range(96)):
            raise ValueError(f"{path}: incomplete or unordered {tag} rows")
    if bool(p[1]) != verify or any(bool(f[10]) != verify for f in frames):
        raise ValueError(f"{path}: expected {'verification' if verify else 'fast'} mode")
    reuse = {v for v, in rows["reuse"]}
    if len(reuse) != len(rows["reuse"]) or not reuse <= TWO_M[mode]:
        raise ValueError(f"{path}: unexpected LOD reuse")
    if (any(f[7] != i[3] for f, i in zip(frames, io))
            or sum(f[9] for f in frames) != t[9]
            or sum(i[2] for i in io) != t[15]
            or sum(i[1] for i in io) > t[3] or sum(i[3] for i in io) > t[11]):
        raise ValueError(f"{path}: inconsistent I/O counters")
    return t, p, frames, io, reuse


def p95(values):
    return sorted(values)[(len(values)*95-1)//100]


def compare(root, rounds, mode):
    refs = {}
    counts = Counter()
    runs = {}
    for name in CONFIGS:
        _, _, frames, _, reused = capture(root / f"{name}v.txt", True, mode)
        for f in frames:
            key = (f[0], f[0] in reused)
            pixel = (f[10], f[4])
            if refs.setdefault(key, pixel) != pixel:
                raise ValueError(f"{name}: hash or triangle mismatch at frame {f[0]}")
            counts[key] += 1
        runs[name] = [capture(root / f"{name}{r}.txt", False, mode) for r in rounds]

    # A changed LOD can legitimately change both the hash and triangle count.
    # Do not claim cross-checks for views observed in just one configuration.
    for name, group in runs.items():
        for _, _, frames, _, reused in group:
            for f in frames:
                key = (f[0], f[0] in reused)
                if key not in refs or refs[key][1] != f[4]:
                    raise ValueError(f"{name}: unverified geometry at frame {f[0]}")
    singles = [k for k, v in counts.items() if v == 1]
    print(f"matched frame/LOD groups={len(refs)-len(singles)}, single-source={singles}")
    print("config section wall_us prep_us prep95_us draw_us draw95_us issue_us issue95_us"
          " reads read_B copy_B misses evictions reuse")
    for label, begin, end in SEGMENTS[mode]:
        for name, group in runs.items():
            frames = [f for _, _, fs, _, _ in group for f in fs[begin:end]]
            io = [i for _, _, _, items, _ in group for i in items[begin:end]]
            prep = [f[2] for f in frames]
            draw = [f[1] for f in frames]
            issue = [f[1]+f[3] for f in frames]
            n = len(group)
            # At the end of a run only the cumulative totals include tail I/O.
            if label == "all":
                wall = f"{mean(p[0] for _, p, *_ in group)/96:.1f}"
                totals = [mean(run[0][k] for run in group) for k in (2, 3, 15, 9, 11)]
            else:
                wall = "-"
                totals = [sum(row[k] for row in source)/n for source, k in
                          ((frames, 6), (io, 1), (io, 2), (frames, 9), (io, 3))]
            reused = mean(len(r.intersection(range(begin, end))) for *_, r in group)
            print(name, label, wall, *(f"{v:.1f}" for v in (
                mean(prep), p95(prep), mean(draw), p95(draw), mean(issue), p95(issue),
                *totals, reused)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--rounds", default="abc")
    parser.add_argument("--station", action="store_true", help="mode 9: separate zoom and turn legs")
    args = parser.parse_args()
    if not args.rounds.isalpha() or "v" in args.rounds or len(set(args.rounds)) != len(args.rounds):
        parser.error("use distinct round letters excluding v")
    compare(args.root, args.rounds, 9 if args.station else 6)
