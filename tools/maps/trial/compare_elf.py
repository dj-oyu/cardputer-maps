"""Compare paired extended-GL ELF runs with identical B3D2 inputs."""
from pathlib import Path
from statistics import median
import argparse
import json
from PIL import Image, ImageChops, ImageDraw
from landmark_results import NAMES, read_frame


def samples(folder):
    lines = (folder / "elfgl.txt").read_text().splitlines()
    if not lines or lines[-1] != "end 0":
        raise ValueError("incomplete ELF measurement")
    draws, gpu, chunks, phase = {}, {}, {}, {}
    for line in lines[:-1]:
        tag, *fields = line.split()
        site, m, v, *rest = map(int, fields)
        target = {"draw": draws, "gpu": gpu, "sd": chunks, "phase": phase}[tag]
        key = (site, m, v) if tag == "sd" else (site, m, v, rest.pop(0))
        if key in target:
            raise ValueError("duplicate measurement")
        target[key] = rest
    if (len(chunks), len(draws), len(gpu)) != (20, 80, 100):
        raise ValueError("unexpected sample count")
    if phase and phase.keys() != gpu.keys():
        raise ValueError("incomplete phase measurements")
    return draws, gpu, chunks, phase


def sheet(before, after, m, version, profile):
    image = Image.new("RGB", (1000, 640), "#152534")
    draw = ImageDraw.Draw(image)
    kind = "Simplified" if version else "Original"
    label = "V3D before" if profile else "CPU"
    draw.text((12, 6), f"ELF GL   /   {m} m per pixel   /   {kind}    {label}", fill="white")
    draw.text((339, 6), "V3D after" if profile else "V3D", fill="white")
    draw.text((668, 6), "RGB difference x3", fill="white")
    for i, name in enumerate(NAMES):
        draw.text((12, 23+122*i), name, fill="white")
        a, b = [read_frame(d / f"p{i}_{m}_{version}.raw") for d in (before, after)]
        difference = ImageChops.difference(a, b).point(lambda c: min(c*3, 255))
        for j, pixels in enumerate((a, b, difference)):
            image.paste(pixels, (12+328*j, 36+122*i))
    image.save(after / f"compare_{m}_{version}.png")


def compare(before, after, profile=False):
    old, prev, inputs, phase0 = samples(before)
    new, now, current, phase1 = samples(after)
    if profile and not (phase0 and phase1):
        raise ValueError("build both ELF apps with LM_EXTENDED and LM_PROFILE")
    report = {}
    status = sorted({row[-1] for row in now.values()})
    print("V3D ERRSTAT (raw)", [hex(value) for value in status])
    for k in now:
        if bool(prev[k][0]) != profile or not now[k][0] or not now[k][1] or now[k][-1] & ~0x7000:
            raise ValueError(f"unexpected backend or hardware error {k}")
        if profile and (not prev[k][1] or prev[k][-1] & ~0x7000):
            raise ValueError(f"unexpected baseline status {k}")
    for key in sorted(inputs):
        site, m, version = key
        if inputs[key][0] != current[key][0]:
            raise ValueError("changed payload length")
        runs = [(*key, r) for r in range(4)]
        if any(old[k][1] != new[k][1] for k in runs):
            raise ValueError("changed input triangle count")
        a, b = (median(samples[k][0] for k in runs) for samples in (old, new))
        path = f"p{site}_{m}_{version}.raw"
        x, y = (read_frame(folder / path) for folder in (before, after))
        masks = [{i for i, p in enumerate(im.getdata()) if any(p)} for im in (x, y)]
        union = len(masks[0] | masks[1])
        delta = ImageChops.difference(x, y)
        rgb_mae = sum((i % 256)*n for i, n in enumerate(delta.histogram()))/(3*union)
        iou = len(masks[0] & masks[1])/union
        result = dict(name=NAMES[site], mpp=m, simplified=bool(version),
                      before_us=a, after_us=b, speedup=a/b, iou=iou, rgb_mae=rgb_mae,
                      bin_us=median(now[k][2] for k in runs),
                      render_us=median(now[k][3] for k in runs),
                      input_triangles=old[runs[0]][1], errstat=[now[r][-1] for r in runs])
        print(site, m, version, a, b, round(a/b,1), round(iou*100,2), round(rgb_mae,2),
              result["bin_us"], result["render_us"])
        if profile:
            if (before / path).read_bytes() != (after / path).read_bytes():
                raise ValueError(f"RGB565 mismatch {path}")
            for prefix, phases in (("before", phase0), ("after", phase1)):
                for j, field in enumerate(("submit", "blit")):
                    result[f"{prefix}_{field}_us"] = median(phases[k][j] for k in runs)
        report[path] = result
    for m in (2, 4):
        for v in (0, 1):
            sheet(before, after, m, v, profile)
    (after / "comparison.json").write_text(json.dumps(report, indent=2))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("before", type=Path)
    p.add_argument("after", type=Path)
    p.add_argument("--profile", action="store_true", help="compare two profiled V3D runs")
    args = p.parse_args()
    compare(args.before, args.after, args.profile)
