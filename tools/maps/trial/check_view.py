"""Independently enumerate projected station buildings for the north-up SIM view."""
from pathlib import Path
import struct
import sys
from pack_tokyo import ENTRY, BOUNDS, OX, OY


def verify(root, scale, lod, east=163, north=48):
    data = (root/"d0000.bin").read_bytes()
    bounds = BOUNDS.iter_unpack((root/"bounds.bin").read_bytes())
    rows = ENTRY.iter_unpack((root/"map.idx").read_bytes())
    selected, submitted, visible = set(), set(), set()
    triangles = 0
    for row, (cx, cy, r) in zip(rows, bounds):
        if row[2:4] != (7,lod):
            continue
        pos = row[-3]+8
        uid, x, y, nv, nt = struct.unpack_from("<QiiHH", data, pos)
        if abs(cx-east)<=168*scale+r and abs(cy-north)<=87*scale+r:
            selected.add(uid)
        pts = []
        pos += 20
        for dx,dy,h in struct.iter_unpack("<hhh",data[pos:pos+6*nv]):
            pts.append((160+int((x+dx-OX-east*8+int(h/6))/(8*scale)),
                        91-int((y+dy-OY-north*8+int(h/2))/(8*scale))))
        pos += 6*nv
        for a,b,c,_,_ in struct.iter_unpack("<HHHBB",data[pos:pos+8*nt]):
            p,q,t = pts[a],pts[b],pts[c]
            if (q[0]-p[0])*(t[1]-p[1]) == (q[1]-p[1])*(t[0]-p[0]):
                continue
            xs,ys = zip(p,q,t)
            if max(xs)<0 or min(xs)>=320 or max(ys)<12 or min(ys)>=170:
                continue
            triangles += 1
            submitted.add(uid)
            # Separating axis test against the map rectangle.
            for u,v in ((p,q),(q,t),(t,p)):
                dx,dy = v[1]-u[1],u[0]-v[0]
                s = [dx*i+dy*j for i,j in (p,q,t)]
                corners = [dx*i+dy*j for i in (0,320) for j in (12,170)]
                if max(s)<=min(corners) or min(s)>=max(corners):
                    break
            else:
                visible.add(uid)
    if not visible <= submitted <= selected:
        raise ValueError("missing projected building")
    print(f"{scale} m/px selected={len(selected)} submitted={len(submitted)} "
          f"intersecting={len(visible)} triangles={triangles}")


if __name__ == "__main__":
    for lod, scale in enumerate((1,2,4,8)):
        verify(Path(sys.argv[1]), scale, lod)

