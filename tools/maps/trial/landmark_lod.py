"""PLATEAU map LOD generation. Input points are local ENU metres.

No external geometry dependencies. Keep an original mesh separately and
derive every zoom directly from it. No invented points are introduced, so
an already quantized input remains on the B3D2 grid. Use the same local
origin for every LOD when packing. This is for display, not solid modelling.
"""
import heapq
import math
from collections import Counter


def _normal(p, q, r):
    a, b, c = q[0]-p[0], q[1]-p[1], q[2]-p[2]
    d, e, f = r[0]-p[0], r[1]-p[1], r[2]-p[2]
    return b*f-c*e, c*d-a*f, a*e-b*d


def _dot(a, b):
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2]


def _clean(vertices, faces):
    points = {}
    remap = []
    for v in vertices:
        if len(v) != 3 or not all(map(math.isfinite, v)):
            raise ValueError("expected finite east, north, height")
        remap.append(points.setdefault(tuple(v), len(points)))
    xyz = list(points)
    triangles = []
    seen = set()
    for face in faces:
        if len(face) != 3 or any(not isinstance(i, int) or i < 0 or i >= len(remap)
                                 for i in face):
            raise ValueError("invalid triangle")
        t = tuple(remap[i] for i in face)
        key = min(t, t[1:]+t[:1], t[2:]+t[:2])
        if key not in seen and math.hypot(*_normal(*(xyz[i] for i in t))) > 1e-10:
            triangles.append(t)
            seen.add(key)
    if not triangles:
        raise ValueError("no nondegenerate faces")
    return _compact(xyz, triangles)


def _compact(xyz, faces):
    indices = sorted({i for f in faces for i in f})
    ids = {i: j for j, i in enumerate(indices)}
    return [xyz[i] for i in indices], [tuple(ids[i] for i in f) for f in faces]


def _span(values):
    return max(values) - min(values)


def _weld_ground(xyz, faces):
    # PLATEAU walls and floor slabs may be independently quantized. Bridge
    # seams up to one B3D2 grid diagonal. Leave the crown untouched.
    ground = min(v[2] for v in xyz)
    if max(v[2] for v in xyz) - ground <= .25:
        return xyz, faces
    edges = Counter(tuple(sorted((i, j))) for f in faces
                    for i, j in zip(f, f[1:]+f[:1]))
    boundary = {i for e, count in edges.items() if count == 1
                for i in e if xyz[i][2] <= ground + .25}
    if not boundary:
        return xyz, faces
    weld = list(xyz)
    bins = {}
    for i in sorted(boundary, key=lambda i: (xyz[i][2], i)):
        p = xyz[i]
        x, y = math.floor(p[0]/.18), math.floor(p[1]/.18)
        near = [q for dx in (-1, 0, 1) for dy in (-1, 0, 1)
                for q in bins.get((x+dx, y+dy), ()) if math.dist(q, p) <= .18]
        if near:
            weld[i] = min(near, key=lambda q: math.dist(q, p))
        else:
            bins.setdefault((x, y), []).append(p)
    for t in faces:
        if any(i in boundary for i in t):
            old = _normal(*(xyz[i] for i in t))
            new = _normal(*(weld[i] for i in t))
            if _dot(old, new) <= .5 * math.hypot(*old)*math.hypot(*new):
                return xyz, faces
    return _clean(weld, faces)


def _classify(xyz, faces):
    x, y, z = zip(*xyz)
    width = max(_span(x), _span(y))
    h = _span(z)
    slope = roof = 0.0
    for f in faces:
        n = _normal(*(xyz[i] for i in f))
        if n[2] > 0:
            roof += n[2]
            if n[2] < .98 * math.hypot(*n):
                slope += n[2]
    ratio = slope/roof if roof else 0.
    # A spire may share a large low podium with other buildings.
    upper = [p for p in xyz if p[2] >= min(z) + .60*h]
    crown = max(_span(a) for a in list(zip(*upper))[:2])
    if h >= 60 and (h > 3.4*width or (h >= 120 and crown < .22*h)):
        kind = "spire"
    elif h >= 60:
        kind = "highrise"
    elif ratio > .2:
        kind = "roof"
    elif width >= 60 and width > 6*h:
        kind = "strip"
    else:
        kind = "plain"
    return dict(type=kind, height=h, width=width, roof_slope_fraction=ratio)


def _outline(xyz, mpp):
    # Match the oblique map projection for eight different bearings.
    outlines = Counter()
    for bearing in range(8):
        c, s = math.cos(math.pi*bearing/4), math.sin(math.pi*bearing/4)
        limits = {}
        for i, (x, y, z) in enumerate(xyz):
            u, v = x*c-y*s+z/6, x*s+y*c+z/2
            for axis, a, b in ((0, u, v), (1, v, u)):
                band = round(a/(2*mpp))
                for sign in (-1, 1):
                    key = axis, band, sign
                    if key not in limits or sign*b > limits[key][0]:
                        limits[key] = sign*b, i
        outlines.update({i for _, i in limits.values()})
    return outlines


def _trim(xyz, faces, mpp, anchors):
    # Skip only disconnected ornaments too small to resolve. Never remove
    # a global extremum, or a part that reaches the crown of the building.
    adj = [set() for _ in xyz]
    for k, f in enumerate(faces):
        for i in f:
            adj[i].add(k)
    seen = set()
    drop = set()
    low, high = min(p[2] for p in xyz), max(p[2] for p in xyz)
    for first in range(len(xyz)):
        if first in seen:
            continue
        part = {first}
        todo = [first]
        while todo:
            for k in adj[todo.pop()]:
                for i in faces[k]:
                    if i not in part:
                        part.add(i)
                        todo.append(i)
        seen.update(part)
        if part & anchors:
            continue
        x, y, z = zip(*(xyz[i] for i in part))
        if (max(z) < low + .85*(high-low)
                and math.hypot(_span(x), _span(y)) + .53*_span(z) < 1.5*mpp):
            drop.update(part)
    return [t for t in faces if t[0] not in drop]


def _quadric(n, p, weight):
    x, y, z = n
    d = -_dot(n, p)
    return [weight*v for v in (x*x, y*y, z*z, d*d, 2*x*y, 2*x*z,
                               2*x*d, 2*y*z, 2*y*d, 2*z*d)]


def _error(q, p):
    x, y, z = p
    return max(0., x*(q[0]*x + q[4]*y + q[5]*z + q[6])
               + y*(q[1]*y + q[7]*z + q[8]) + z*(q[2]*z + q[9]) + q[3])


def _collapse(xyz, faces, target, info, anchors, mpp, views=None):
    triangles = dict(enumerate(faces))
    adj = [set() for _ in xyz]
    edge = Counter()
    quadrics = [[0.]*10 for _ in xyz]
    silhouette = _outline(xyz, mpp)
    kind = info["type"]
    ground = min(p[2] for p in xyz)
    for k, f in triangles.items():
        normal = _normal(*(xyz[i] for i in f))
        length = math.hypot(*normal)
        unit = tuple(x/length for x in normal)
        z = sum(xyz[i][2] - ground for i in f)/3
        relative = z/max(info["height"], 1e-6)
        weight = math.sqrt(length) * (1 + max(silhouette[i] for i in f)*.25)
        gain = {"spire": 12, "highrise": 8, "roof": 6}.get(kind, 3)
        weight *= 1 + gain*min(1., z/30)*relative**2
        if kind == "roof" and .15 < abs(unit[2]) < .98:
            weight *= 4
        if kind == "strip" and abs(unit[2]) < .1:
            weight *= 3
        if kind == "spire" and abs(unit[2]) > .8:
            weight *= 2  # observation decks
        plane = _quadric(unit, xyz[f[0]], weight)
        for i, j in zip(f, f[1:]+f[:1]):
            adj[i].add(k)
            edge[min(i, j), max(i, j)] += 1
            quadrics[i] = [a+b for a, b in zip(quadrics[i], plane)]

    # Open boundaries and non-manifold edges must not move.
    fixed = anchors | {i for e, n in edge.items() if n != 2 for i in e}
    heap = []
    stamps = [0]*len(xyz)

    def enqueue(i, j):
        if views:
            # Only contract short projected edges. A long displacement
            # can hide behind a small quadric error on a flat facade.
            changes = 0
            for view in views:
                x, y = view[i]
                u, v = view[j]
                if abs(x-u) > 1 or abs(y-v) > 1:
                    return
                changes += (x, y) != (u, v)
            if changes * 4 > 3 * len(views):
                return
        # Retaining an endpoint incurs error only for the deleted endpoint.
        for keep, lose in ((i, j), (j, i)):
            if lose in fixed:
                continue
            score = _error(quadrics[lose], xyz[keep])
            score += 1e-7 * math.dist(xyz[keep], xyz[lose])**2
            heapq.heappush(heap, (score, keep, lose, stamps[keep], stamps[lose]))

    def neighbors(i):
        return {a for k in adj[i] for a in triangles[k]} - {i}

    def allowed(a, b):
        if len(adj[a] & adj[b]) != 2 or len(neighbors(a) & neighbors(b)) != 2:
            return False
        # Reject duplicate triangles, local inversions and severe normal changes.
        pairs = set()
        for k in adj[a] ^ adj[b]:
            f = triangles[k]
            opposite = tuple(sorted(set(f) - {a, b}))
            if opposite in pairs:
                return False
            pairs.add(opposite)
            if b in f:
                n = _normal(*(xyz[i] for i in f))
                m = _normal(*(xyz[a if i == b else i] for i in f))
                if _dot(n, m) <= .5 * math.hypot(*n)*math.hypot(*m):
                    return False
        return True

    for a, b in edge:
        enqueue(a, b)
    while heap and len(triangles) > target:
        cost, a, b, sa, sb = heapq.heappop(heap)
        if stamps[a] != sa or stamps[b] != sb or not allowed(a, b):
            continue
        # Avoid forcing a coarse budget on a landmark with few large panels.
        if cost > (25 if kind in ("spire", "roof") else 150)*mpp*mpp:
            break
        stamps[a] += 1
        stamps[b] += 1
        quadrics[a] = [x+y for x, y in zip(quadrics[a], quadrics[b])]
        for k in list(adj[b]):
            if k in adj[a]:
                for i in triangles.pop(k):
                    adj[i].remove(k)
            else:
                triangles[k] = tuple(a if i == b else i for i in triangles[k])
                adj[a].add(k)
        adj[b].clear()
        for i in neighbors(a):
            enqueue(i, a)
    return list(triangles.values())


def _screen_pass(xyz, faces, info, mpp):
    """Try a second pass, retaining the typed mesh on a failed image check."""
    from landmark_view import _mesh, _project, _evaluate
    ref = _mesh(xyz, faces)
    top = max(p[2] for p in ref[0])
    shift = round(4*mpp)
    views = []
    for dx, dy in ((0, 0), (shift, 0), (0, shift), (shift, shift)):
        points = [(x+dx, y+dy, z) for x, y, z in ref[0]]
        for angle in range(0, 360, 45):
            views.append(_project(points, top, angle, mpp))
    fixed = {choose(range(len(xyz)), key=lambda i: xyz[i][axis])
             for axis in range(3) for choose in (min, max)}
    # Back off when the image budget is exceeded. Rebuild from the same
    # typed input each time, never from a failed candidate.
    previous = len(faces)
    for budget in (20, 5, 1):
        target = max(24, len(faces) - max(2, len(faces)*budget//100))
        if target <= previous and previous < len(faces):
            continue
        trial = _collapse(xyz, faces, target, info, fixed, mpp, views)
        if len(trial) == len(faces):
            break
        previous = len(trial)
        points, candidate = _compact(xyz, trial)
        new = _mesh(points, candidate)
        worst, shade = 1., 0.
        # Hold out eight different headings and extra fractional pan
        # offsets. Include the whole silhouette even outside the panel.
        for dx, dy in ((0, 0), (round(2*mpp), round(6*mpp)), (round(6*mpp), 0)):
            def shifted(mesh):
                return [(x+dx, y+dy, z) for x, y, z in mesh[0]], mesh[1]
            quality = _evaluate(shifted(ref), shifted(new), mpp)[0]["full"]
            if quality["empty_pairs"]:
                break
            worst = min(worst, quality["worst_iou"])
            shade = max(shade, quality["shade_mae"])
            if worst < .995 or shade > 1:
                break
        else:
            info.update(screen_worst_iou=worst, screen_shade_mae=shade)
            return points, candidate
    return xyz, faces


def simplify(vertices, faces, mpp=2, *, screen=False):
    """Return vertices, index triples, metrics. Input is never mutated.

    Type names are geometric heuristics, not semantic building labels.
    The budget is soft. Thin or disconnected structures can require more
    triangles to preserve their topology than the requested fraction.
    """
    if not math.isfinite(mpp) or mpp <= 0:
        raise ValueError("expected positive metres per pixel")
    xyz, triangles = _clean(vertices, faces)
    info = _classify(xyz, triangles)
    info.update(vertices_in=len(xyz), triangles_in=len(triangles), mpp=mpp)
    if len(triangles) > 24:
        xyz, triangles = _weld_ground(xyz, triangles)
        anchors = {choose(range(len(xyz)), key=lambda i: xyz[i][axis])
                   for axis in range(3) for choose in (min, max)}
        fraction = {"roof": .39, "spire": .47, "highrise": .35,
                    "strip": .44, "plain": .34}[info["type"]]
        target = max(24, math.ceil(len(triangles)*fraction*(2/mpp)**.5))
        triangles = _trim(xyz, triangles, mpp, anchors)
        if len(triangles) > target:
            triangles = _collapse(xyz, triangles, target, info, anchors, mpp)
    xyz, triangles = _compact(xyz, triangles)
    if screen and len(triangles) > 24:
        info["typed_triangles"] = len(triangles)
        xyz, triangles = _screen_pass(xyz, triangles, info, mpp)
    info.update(vertices_out=len(xyz), triangles_out=len(triangles))
    return xyz, triangles, info
