"""Check toktrace verification passes and compare hash-free timed passes."""
import argparse
from pathlib import Path
from statistics import mean


def capture(path):
    lines = [s.split() for s in path.read_text().splitlines() if s.strip()]
    def rows(name):
        return [row[1:] for row in lines if row[0] == name]
    trace, = rows("trace")
    pipe, = rows("pipeline")
    t = list(map(int, trace))
    p = list(map(int, pipe))
    f = rows("frame")
    reuse = {int(i) for i, in rows("reuse")}
    if (len(t) != 18 or t[14] or any(t[16:]) or len(p) != 10 or p[5] != 96 or t[0] != int(path.name[0])
            or [int(row[0]) for row in f] != list(range(96))
            or any(len(row) != 11 for row in f)
            or not reuse <= (set(range(20, 40)) | {81, 85, 89, 93})):
        raise ValueError(f"invalid trace or transfer error {path}")
    return t, p, reuse, [list(map(int, row[:-1])) + [int(row[-1], 16)] for row in f]


def compare(root, rounds):
    modes = "24567"
    verify = {m: capture(root / f"{m}v.txt") for m in modes+"8"}
    for m in modes:
        t, p, reused, frames = verify[m]
        if (m not in "67" and reused) or not p[1]:
            raise ValueError(f"unexpected reuse or missing hashes {m}")
        for i, row in enumerate(frames):
            ref = verify["8" if i in reused else "2"][3][i]
            if not row[-1] or row[-1] != ref[-1] or row[4] != ref[4]:
                raise ValueError(f"viewport mismatch mode {m} frame {i}")
    print("mode avg_us draw_us ready_us lcd_call_us p95_issue_us copies_B read_B misses reuse sd_seen lcd_start lcd_end both")
    for m in modes:
        runs = [capture(root / f"{m}{r}.txt") for r in rounds]
        for t, p, reuse, frames in runs:
            if p[1] or any(f[-1] for f in frames) or reuse != verify[m][2]:
                raise ValueError(f"hash overhead or LOD selection changed {m}")
        all_frames = [row for _, _, _, frames in runs for row in frames]
        issue = sorted(row[1]+row[3] for row in all_frames)
        print(m, round(mean(p[0] for _, p, _, _ in runs)/96),
              *(round(mean(row[j] for row in all_frames)) for j in [1, 2, 3]),
              issue[(95*len(issue)-1)//100],
              *(round(mean(t[j] for t, _, _, _ in runs)) for j in [15, 3, 9]),
              len(verify[m][2]), sum(row[5] for row in all_frames),
              *(sum(p[j] for _, p, _, _ in runs) for j in [7, 8, 9]))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--rounds", default="abcde")
    args = parser.parse_args()
    compare(args.root, args.rounds)
