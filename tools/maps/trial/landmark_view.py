"""PC comparison of two local PLATEAU meshes under the Maps SD trial camera.

Requires Pillow. Coordinates are metres. Subtract the same reference x/y
bounding-box centre and ground elevation from both inputs before calling.
Image generation stays local. No on-device dependencies or network access.
"""
import math
from functools import lru_cache
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFont

WIDTH, HEIGHT = 320, 158
# Hold out headings between the cardinal and diagonal feature tests.
ANGLES = tuple(range(15, 360, 45))
PAPER, INK, SLATE = "#f4f7f9", "#102f42", "#426176"
TEAL, LOST, ADDED = "#007974", "#ed4f20", "#009977"


def _mesh(vertices, faces):
    points = [tuple(round(x * 8) for x in p) for p in vertices]
    if not points or not faces:
        raise ValueError("expected a nonempty indexed triangle mesh")
    ordered = []
    for i, j, k in faces:
        if min(i, j, k) < 0 or max(i, j, k) >= len(points):
            raise ValueError("triangle outside vertex array")
        a, b, c = vertices[i], vertices[j], vertices[k]
        ux, uy, uz = (t - s for t, s in zip(b, a))
        vx, vy, vz = (t - s for t, s in zip(c, a))
        x, y, z = uy*vz-uz*vy, uz*vx-ux*vz, ux*vy-uy*vx
        light = max(0, (-.48*x+.36*y+.8*z)/max(1e-9, math.hypot(x, y, z)))
        shade = 91 + round(122 * light)
        ordered.append((points[i][2]+points[j][2]+points[k][2], i, j, k, shade))
    ordered.sort(key=lambda t: t[0])
    return points, ordered


def _project(points, top, angle, mpp):
    c = round(math.cos(math.radians(angle)) * 16384)
    s = round(math.sin(math.radians(angle)) * 16384)
    # int() matches signed C division toward zero in sd_city.inc.
    return [(WIDTH//2 + int((int((x*c-y*s)/16384) + int(h/6) - top//12)/(8*mpp)),
             HEIGHT//2 - int((int((x*s+y*c)/16384) + int(h/2) - top//4)/(8*mpp)))
            for x, y, h in points]


def _raster(points, faces, box):
    # Approximate GL fill at pixel centres. Half-open spans avoid treating a
    # subpixel sliver as a full line, and never draw a degenerate triangle.
    left, upper, right, lower = box
    im = Image.new("L", (right - left, lower - upper))
    draw = ImageDraw.Draw(im)
    for _, i, j, k, shade in faces:
        (x, y), (u, v), (p, q) = sorted((points[i], points[j], points[k]),
                                       key=lambda a: a[1])
        if (u-x)*(q-y) == (p-x)*(v-y):
            continue
        for x0, y0, x1, y1 in ((x, y, u, v), (u, v, p, q)):
            for row in range(y0, y1):
                # ceil(x_intersection - 0.5) using integers at y = row + 0.5
                a = x + ((p-x)*(2*(row-y)+1)+(q-y)-1)//(2*(q-y))
                b = x0 + ((x1-x0)*(2*(row-y0)+1)+(y1-y0)-1)//(2*(y1-y0))
                if a > b:
                    a, b = b, a
                if b > a:
                    draw.line((a-left, row-upper, b-left-1, row-upper), shade)
    return im


def _count(im):
    return im.width * im.height - im.histogram()[0]


def _compare(a, b):
    ma, mb = (im.point([0]+[255]*255) for im in (a, b))
    lost, added = ImageChops.subtract(ma, mb), ImageChops.subtract(mb, ma)
    absolute = ImageChops.difference(a, b)
    union = _count(ImageChops.lighter(ma, mb))
    common = _count(ImageChops.darker(ma, mb))
    metrics = dict(ref_px=_count(ma), simplified_px=_count(mb),
                   lost_px=_count(lost), added_px=_count(added),
                   common_px=common, union_px=union,
                   iou=common/union if union else None,
                   shade_abs=sum(i*n for i, n in enumerate(absolute.histogram())))
    return metrics, ma, lost, added


def _summary(samples):
    union = sum(s["union_px"] for s in samples)
    common = sum(s["common_px"] for s in samples)
    valid = [s["iou"] for s in samples if s["iou"] is not None]
    return dict(iou=common/union if union else None,
                worst_iou=min(valid, default=None),
                mean_delta_px=(union-common)/len(samples),
                shade_mae=sum(s["shade_abs"] for s in samples)/union if union else None,
                empty_pairs=len(samples)-len(valid))


def _evaluate(ref, new, mpp):
    top = max(v[2] for v in ref[0])
    views, best = [], None
    for angle in ANGLES:
        p, q = (_project(mesh[0], top, angle, mpp) for mesh in (ref, new))
        xs, ys = zip(*(p + q))
        left, upper = min(0, min(xs)), min(0, min(ys))
        box = (left, upper, max(WIDTH, max(xs)), max(HEIGHT, max(ys)))
        if max(box[2]-left, box[3]-upper) > 4096:
            raise ValueError("expected a building in local metres")
        a = _raster(p, ref[1], box)
        b = _raster(q, new[1], box)
        crop = (-left, -upper, WIDTH-left, HEIGHT-upper)
        full, mask, lost, added = _compare(a, b)
        lcd = _compare(a.crop(crop), b.crop(crop))[0]
        clipped = full["ref_px"] - lcd["ref_px"]
        views.append(dict(angle=angle, full=full, lcd=lcd, clipped_px=clipped))
        # Select using only the reference, independent of simplification quality.
        score = (-clipped, lcd["ref_px"])
        if best is None or score > best[0]:
            delta = Image.new("RGB", a.size, PAPER)
            delta.paste("#b4c8d2", mask=mask)
            delta.paste(LOST, mask=lost)
            delta.paste(ADDED, mask=added)
            best = score, views[-1], (a, b, delta), crop
    summary = {k: _summary([v[k] for v in views]) for k in ("full", "lcd")}
    summary.update(views=views, heading=best[1]["angle"])
    return summary, best[1:]


@lru_cache(maxsize=24)
def _font(size, bold=False):
    for name in (("segoeuib.ttf", "DejaVuSans-Bold.ttf") if bold
                 else ("segoeui.ttf", "DejaVuSans.ttf")):
        try:
            return ImageFont.truetype(name, size)
        except OSError:
            pass
    return ImageFont.load_default(size=size)


def _color(im):
    # station.py shading and the Maps per-channel transform.
    palette = list(bytes.fromhex(PAPER[1:]))
    for n in range(1, 256):
        palette.extend((3*n//4, min(255, 20+4*n//5), min(255, 36+5*n//6)))
    out = im.copy()
    out.putpalette(palette)
    return out.convert("RGB")


def _percent(v):
    return f"{100*v:.2f}%" if v is not None else "n/a"


def render_report(rows, output_path, mpp=2):
    """Save PNG and return per-site metrics, including the 320x158 crop.

    Rows are (name, reference_xyz, reference_faces, simplified_xyz,
    simplified_faces). Faces are zero-based index triples. IoU aggregates
    intersections and unions across angles. shade_mae uses the face shade
    byte with zero background, averaged on the silhouette union.
    """
    if mpp not in (1, 2, 4, 8):
        raise ValueError("use 1, 2, 4 or 8 metres per pixel")
    rows = list(rows)
    if not rows:
        raise ValueError("empty report")
    # At the default 2 m/px, allow for the full Skytree plus its podium.
    panel_h = 278 if mpp <= 2 else 180
    width, row_h, top = 1620, panel_h + 50, 182
    bottom = top + row_h*len(rows)
    sheet = Image.new("RGB", (width, bottom+93), "white")
    d = ImageDraw.Draw(sheet)

    def label(x, y, s, size=18, color=SLATE, bold=False):
        d.text((x, y), s, fill=color, font=_font(size, bold))

    cols = (350, 770, 1190)
    d.rectangle((0, 0, width, 105), INK)
    label(30, 12, "Tokyo landmarks   /   PLATEAU mesh comparison", 34, "white", True)
    label(32, 63, f"Maps projection     /     {mpp} m per pixel     /     "
          f"{WIDTH} x {HEIGHT} px map area     /     {len(ANGLES)} headings", 20, "#b8d5e4")
    for x, name in zip((30, *cols), ("Landmark", "Original", "Simplified", "Silhouette change")):
        label(x, 127, name, 22, INK, True)
    for x, color, name in ((1420, LOST, "Lost"), (1512, ADDED, "Added")):
        d.rectangle((x, 137, x+13, 150), color)
        label(x+20, 131, name, 16)

    results = {}
    for index, (name, va, fa, vb, fb) in enumerate(rows):
        if name in results:
            raise ValueError("duplicate site name")
        stats, (view, (a, b, delta), crop) = _evaluate(_mesh(va, fa), _mesh(vb, fb), mpp)
        results[name] = stats
        y = top + index*row_h
        info_y = y + (panel_h-180)//2
        d.line((30, y-8, width-30, y-8), "#d2e1e6")
        size = 23
        while size > 12 and d.textlength(name, font=_font(size, True)) > 300:
            size -= 1
        label(30, info_y+8, name, size, INK, True)
        label(30, info_y+49, f"{len(va):,}  \u2192  {len(vb):,} vertices")
        label(30, info_y+76, f"{len(fa):,}  \u2192  {len(fb):,} triangles")
        label(30, info_y+113, f"Full IoU    {_percent(stats['full']['iou'])}", 20, TEAL, True)
        label(30, info_y+145, f"LCD IoU    {_percent(stats['lcd']['iou'])}", 18, INK)
        # Keep the full silhouette visible including pixels outside the LCD.
        bounds = ImageChops.lighter(a, b).getbbox() or crop
        l, t, r, u = bounds
        scale = min(8, 374/(r-l), (panel_h-20)/(u-t))
        if scale >= 1:
            scale = int(scale)
        target = (max(1, round(scale*(r-l))), max(1, round(scale*(u-t))))
        label(30, info_y+179, f"View {view['angle']} deg    /    {scale:.2g}x display", 16)
        stats.update(display_scale=scale, display_clipped_px=view["clipped_px"])
        for col, im in zip(cols, (_color(a), _color(b), delta)):
            d.rounded_rectangle((col, y+5, col+399, y+panel_h+4), radius=8, fill=PAPER)
            ox, oy = col+200-target[0]//2, y+5+panel_h//2-target[1]//2
            sheet.paste(im.crop(bounds).resize(target, Image.Resampling.NEAREST), (ox, oy))
            for edge in (crop[1], crop[3]):
                if t < edge < u:
                    yy = oy + round((edge-t)*scale)
                    for xx in range(col+8, col+389, 10):
                        d.line((xx, yy, xx+4, yy), SLATE)
            for edge in (crop[0], crop[2]):
                if l < edge < r:
                    xx = ox + round((edge-l)*scale)
                    for yy in range(y+12, y+panel_h-5, 10):
                        d.line((xx, yy, xx, yy+4), SLATE)
        for col, key in zip(cols, ("ref_px", "simplified_px")):
            full = view["full"][key]
            label(col+7, y+panel_h+6, f"{full:,} px    /    {full-view['lcd'][key]:,} px outside LCD", 16)
        label(cols[2]+7, y+panel_h+6, f"{view['full']['lost_px']:,} lost    /    "
              f"{view['full']['added_px']:,} added in shown view", 16)
    d.line((30, bottom-4, width-30, bottom-4), "#d2e1e6")
    label(30, bottom+9, "Dashed lines mark LCD limits. Each row shows the least-clipped original view. "
          "IoU pools silhouette overlap across all headings.", 18, INK)
    label(30, bottom+42, "Source: Project PLATEAU, MLIT Japan. PC raster simulation with flat face shading. "
          "Display scaling follows rasterization.", 17)
    sheet.save(Path(output_path), "PNG")
    return results
