"""Summarize lmtrace output and untouched top-down RGB565 captures."""
import argparse
import statistics
import json
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

NAMES = ("Tokyo Station", "Tokyo Tower", "Tokyo Skytree", "Tokyo Metro Gov.", "Senso-ji Main Hall")


def read_frame(path):
    raw = path.read_bytes()
    if len(raw) not in (2*320*106, 2*320*158):
        raise ValueError(path)
    img = Image.frombytes("RGB", (320, len(raw)//640), raw, "raw", "BGR;16")
    if not img.getbbox():
        raise ValueError("blank capture")
    return img


def summarize(root, logs, headings, prefix):
    lines = []
    for log in logs:
        run = log.read_text().strip().splitlines()
        if not run or run[-1] != "end 0":
            raise ValueError("incomplete run")
        lines.extend(run)
    times = {}
    for row in lines:
        if row.startswith("draw "):
            site, m, version, run, duration, n, *extra = map(int, row.split()[1:])
            if n <= 0 or duration <= 0:
                raise ValueError(row)
            times.setdefault((site, m, version), []).append(duration/headings)
    result = {}
    for m in (2, 4):
        height = read_frame(root/f"{prefix}0_{m}_0.raw").height
        sheet = Image.new("RGB", (1030, 84 + len(NAMES)*(height+18)), "#142638")
        draw = ImageDraw.Draw(sheet)
        def title(x, y, text, size=16):
            draw.text((x, y), text, font=ImageFont.load_default(size), fill="#e0f5ff")
        title(14, 12, f"Cardputer Zero    /    {'V3D classic' if prefix=='v' else 'Maps GL'}     {m} m per pixel    /    15 deg    /    320 x {height} RGB565", 21)
        for j, text in enumerate(("Original", "Simplified", "Absolute RGB difference x 3")):
            title(14+338*j, 46, text)
        for site, name in enumerate(NAMES):
            left, right = [read_frame(root/f"{prefix}{site}_{m}_{v}.raw") for v in range(2)]
            if left.height != height or right.height != height:
                raise ValueError("mixed map viewport sizes")
            diff = Image.new("RGB", left.size)
            diff.putdata([tuple(min(255,3*abs(x-y)) for x,y in zip(a,b))
                          for a,b in zip(left.getdata(),right.getdata())])
            y = 74 + (height+18)*site
            for j, img in enumerate((left, right, diff)):
                sheet.paste(img, (14+j*338, y+15))
            title(14,y-2,name,14)
            a,b = [times[site,m,v] for v in range(2)]
            if len(a)!=len(b) or len(a)<3:
                raise ValueError("unpaired measurements")
            x,z = map(statistics.median,(a,b))
            masks = [{i for i,p in enumerate(img.getdata()) if any(p)} for img in (left,right)]
            iou = len(masks[0]&masks[1])/len(masks[0]|masks[1])
            result[f"{site}-{m}"] = dict(original_us=x, simplified_us=z, change_pct=100*(z/x-1),
                                        lcd_iou=iou, original_samples=a, simplified_samples=b)
            print(m,name, round(x,1),round(z,1),round(100*(z/x-1),1),round(iou*100,2))
        sheet.save(root/f"hardware{m}.png")
    (root/"hardware.json").write_text(json.dumps(result, indent=2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("trace", type=Path, nargs="+")
    parser.add_argument("--headings", type=int, choices=[1,8], default=8)
    parser.add_argument("--prefix", default="p", choices=["p","v"])
    args = parser.parse_args()
    summarize(args.root, args.trace, args.headings, args.prefix)
