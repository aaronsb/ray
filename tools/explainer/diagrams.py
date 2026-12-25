"""Draws the diagrams of the pages on the engine. Text is measured in DejaVu
Sans, the wider of the two fonts, so it fits in the other as well."""
import math, sys
from pathlib import Path
from xml.sax.saxutils import escape
from PIL import ImageFont

OUT = Path(sys.argv[1] if len(sys.argv) > 1 else "docs/media")
F = "DejaVuSans%s.ttf"
fonts = {}
INK, SOFT, CARD = "#152e40", "#4c6070", "#f5f7f7"
# One meaning each, in all diagrams.
C = {
    "cpu": ("#20599e", "#e1eaf6"),     # the processor and its memory
    "gpu": ("#00706a", "#dcf0ec"),     # the graphics card and its memory
    "light": ("#8a5208", "#f8ecd6"),   # light, and what is remembered of it
    "ask": ("#b43d26", "#fbe5df"),     # queries and their budgets
    "splat": ("#6a42a3", "#ebe3f6"),   # splats
    "plain": ("#8295a1", "#ffffff"),
}


def width(text, size, bold=False):
    key = size, bold
    if key not in fonts:
        fonts[key] = ImageFont.truetype(F % ("-Bold" if bold else ""), size)
    return fonts[key].getlength(text)


class Drawing:
    def __init__(self, name, title, desc, w, h):
        self.name, self.w, self.h = name, w, h
        self.parts, self.texts = [], []
        self.head = f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}" role="img" aria-labelledby="title desc">
  <title id="title">{escape(title)}</title>
  <desc id="desc">{escape(desc)}</desc>
  <defs>
    <style>
      text {{ font-family:"IBM Plex Sans","DejaVu Sans",sans-serif; fill:{INK} }}
      .b {{ font-weight:600 }}
    </style>
'''
        self.markers = set()

    def add(self, s):
        self.parts.append("  " + s)

    def text(self, x, y, s, size=18, color=INK, bold=False, anchor="start", room=None):
        w = width(s, size, bold)
        if room is not None and w > room:
            print(f"{self.name}: too wide by {w - room:.0f}: {s}")
        left = x - (w / 2 if anchor == "middle" else w if anchor == "end" else 0)
        if left < 8 or left + w > self.w - 8 or y > self.h - 6:
            print(f"{self.name}: outside: {s}")
        for l, t, r, b, other in self.texts:
            if left < r and left + w > l and y - size * .75 < b and y + size * .2 > t:
                print(f"{self.name}: '{s}' meets '{other}'")
        self.texts.append((left, y - size * .75, left + w, y + size * .2, s))
        a = "" if anchor == "start" else f' text-anchor="{anchor}"'
        b = ' class="b"' if bold else ""
        self.add(f'<text x="{x:g}" y="{y:g}" font-size="{size}" style="fill:{color}"{a}{b}>{escape(s)}</text>'.replace(f' style="fill:{INK}"', ""))

    def box(self, x, y, w, h, kind, title=None, lines=(), size=20, small=18, r=8, dash=False, anchor="middle", heavy=2):
        stroke, fill = C[kind]
        d = ' stroke-dasharray="6 5"' if dash else ""
        self.add(f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" rx="{r}" fill="{fill}" stroke="{stroke}" stroke-width="{heavy}"{d}/>')
        rows = ([(title, size, True, stroke)] if title else []) + [(l, small, False, INK) for l in lines]
        step = [s * 1.28 for _, s, _, _ in rows]
        top = y + (h - sum(step)) / 2
        cx = x + w / 2 if anchor == "middle" else x + 14
        for (s, z, bold, color), dy in zip(rows, step):
            self.text(cx, top + z * 1.02, s, z, color if color != C["plain"][0] else INK, bold, anchor, w - 10)
            top += dy

    def arrow(self, points, kind="plain", dash=False, wide=2.5, head=True):
        color = SOFT if kind == "plain" else C[kind][0]
        m = kind
        if head and m not in self.markers:
            self.markers.add(m)
            self.head += f'    <marker id="{m}" markerWidth="13" markerHeight="13" refX="8.5" refY="5" orient="auto" markerUnits="userSpaceOnUse" viewBox="0 0 10 10"><path d="M0 0 10 5 0 10Z" fill="{color}"/></marker>\n'
        d = "M" + " ".join(f"{x:g} {y:g}" for x, y in points) if isinstance(points, list) else points
        extra = (' stroke-dasharray="7 6"' if dash else "") + (f' marker-end="url(#{m})"' if head else "")
        self.add(f'<path d="{d}" fill="none" stroke="{color}" stroke-width="{wide}" stroke-linejoin="round"{extra}/>')

    def save(self):
        body = "\n".join(self.parts)
        (OUT / f"{self.name}.svg").write_text(self.head + f'  </defs>\n  <rect width="{self.w}" height="{self.h}" rx="14" fill="{CARD}"/>\n{body}\n</svg>\n')


def frame():
    d = Drawing("how-frame", "One frame of a land",
                "The processor moves things, places tiles and picks levels, then writes one list of commands. The graphics card works through ten steps in order. Threads make tiles beside it over many frames. Counts go back to the processor for a later frame.", 1000, 716)
    d.text(24, 38, "One frame of a land, from left to right. Widths are not times.", 19, SOFT)
    d.text(24, 80, "PROCESSOR", 18, C["cpu"][0], True)
    y = 94
    for x, w, t, l in [(24, 186, "Move", ["camera, tracks,", "wind"]), (226, 238, "Land", ["place finished", "tiles, choose tiles"]),
                       (480, 222, "Levels", ["triangles or splats", "for each plant"]), (718, 258, "Commands", ["one list for the", "frame, then submit"])]:
        d.box(x, y, w, 100, "cpu", t, l)
    for a, b in [(210, 226), (464, 480), (702, 718)]:
        d.arrow([(a, 144), (b - 1, 144)], "cpu")
    d.box(24, 212, 678, 46, "cpu", None, ["Threads: make tiles, draw maps of shadows, follow lamp light"], dash=True)
    d.arrow([(345, 212), (345, 195)], "cpu")
    d.arrow([(847, 194), (847, 284), (192, 284), (192, 317)], "cpu")
    d.text(24, 306, "GRAPHICS CARD", 18, C["gpu"][0], True)
    row = [("trees", "gpu", "Ray trees", ["ground, near", "plants, lamps"]), ("field", "light", "Patches", ["measure what", "is queued"]),
           ("air", "gpu", "Air, blocks", ["light in the air,", "who draws what"]), ("camera", "gpu", "Camera rays", ["triangles and", "shapes"]),
           ("find", "splat", "Find splats", ["leave out what", "is hidden"])]
    row2 = [("light", "splat", "Light splats", ["look up,", "estimate, queue"]), ("sunrays", "ask", "Sun rays", ["trace the", "queue"]),
            ("draw", "splat", "Sort, draw", ["from far", "to near"]), ("resolve", "splat", "Mix", ["over the traced", "picture"]),
            ("smooth", "gpu", "Smooth, show", ["edges, then", "the screen"])]
    w, gap = 178, 15.5
    for yy, items in [(318, row), (500, row2)]:
        for i, (key, kind, t, l) in enumerate(items):
            x = 24 + i * (w + gap)
            d.box(x, yy, w, 102, kind, t, l)
            d.text(x + w / 2, yy + 125, key, 18, SOFT, anchor="middle")
            if i:
                d.arrow([(x - gap, yy + 51), (x - 1, yy + 51)], "gpu")
    d.arrow([(24 + 5 * w + 4 * gap, 369), (988, 369), (988, 472), (113, 472), (113, 499)], "gpu")
    d.text(24, 684, "The small names are those of --stats.", 18, SOFT)
    d.arrow([(976 - w / 2, 636), (976 - w / 2, 678), (700, 678)], "ask", dash=True)
    d.text(690, 684, "counts for a later frame", 18, C["ask"][0], anchor="end")
    d.save()


def splat_light():
    d = Drawing("how-splat-light", "How a splat gets its sunlight",
                "A splat looks up the rays cached for its place. Their share is mixed with an estimate from a map of shadows and from its surroundings. If it has few rays or its turn has come, it puts a query in a queue. A later pass sends the rays and caches what they met for the next frame.", 1000, 664)
    d.box(24, 48, 190, 124, "splat", "A splat", ["in this frame, up", "to 250 m away"])
    d.box(300, 24, 420, 172, "light")
    d.text(510, 58, "The cache of sun rays", 20, C["light"][0], True, "middle")
    d.text(510, 88, "16.8 million places of 4 bytes", 18, INK, False, "middle")
    x = 312
    for w, a, b in [(126, "20 bits", "who"), (87, "4 bits", "when"), (87, "4 bits", "rays"), (87, "4 bits", "lit")]:
        d.add(f'<rect x="{x}" y="106" width="{w}" height="62" fill="#fff" stroke="{C["light"][0]}" stroke-width="1.5"/>')
        d.text(x + w / 2, 131, a, 17, SOFT, anchor="middle")
        d.text(x + w / 2, 156, b, 18, INK, True, anchor="middle")
        x += w + 3
    d.arrow([(214, 110), (299, 110)], "splat")
    d.text(257, 99, "look up", 18, SOFT, anchor="middle")
    d.box(782, 48, 194, 124, "light", "Its sunlight", ["rays that got", "through / sent"])
    d.arrow([(720, 110), (781, 110)], "light")
    d.box(560, 258, 416, 122, "light", "An estimate, while rays are few", ["a map of the shadows of plants,", "and the share of the cell around"])
    d.arrow([(879, 258), (879, 173)], "light", dash=True)
    d.box(24, 258, 420, 122, "ask", "A query", ["at once if it has no ray, then every", "8th frame, later every 128th"])
    d.arrow([(119, 172), (119, 257)], "ask")
    d.box(24, 474, 280, 112, "ask", "The queue", ["up to 524,288 rays", "in one frame"])
    d.arrow([(164, 380), (164, 473)], "ask")
    d.box(390, 474, 324, 112, "gpu", "One pass sends them all", ["in groups of 256, each to", "another point of the sun"])
    d.arrow([(304, 530), (389, 530)], "ask")
    d.arrow([(500, 474), (500, 197)], "light")
    d.text(516, 430, "cache the result", 18, SOFT)
    d.text(516, 453, "for the next frame", 18, SOFT)
    d.add(f'<circle cx="910" cy="462" r="28" fill="#f3b63c" stroke="{C["light"][0]}" stroke-width="2"/>')
    d.add(f'<ellipse cx="782" cy="562" rx="28" ry="14" transform="rotate(-20 782 562)" fill="{C["splat"][1]}" stroke="{C["splat"][0]}" stroke-width="2"/>')
    d.arrow([(796, 549), (892, 444)], "light", wide=2)
    d.arrow([(803, 557), (896, 485)], "light", wide=2)
    d.text(976, 612, "the disk gives soft edges", 18, SOFT, anchor="end")
    d.text(24, 640, "All splats go on to be drawn. None waits for a ray.", 19)
    d.save()


def loop():
    d = Drawing("how-loop", "Look up, estimate, queue, refresh",
                "A query about light is first looked up in the cache. If nothing is there, a cheap estimate is used. The query goes into a queue with a budget. A pass traces the queue and stores the results. Cached results are traced again now and then.", 1000, 372)
    y, h = 64, 140
    d.box(24, y, 214, h, "light", "1  Look up", ["use the cached", "result if there is", "one that still holds"])
    d.box(278, y, 214, h, "light", "2  Estimate", ["or else a map,", "a neighbor or an", "older result"])
    d.box(532, y, 214, h, "ask", "3  Queue", ["put the query", "in a queue with", "a fixed length"])
    d.box(786, y, 190, h, "gpu", "Trace", ["the queue in full", "groups, and", "store it"])
    d.arrow([(238, 134), (277, 134)], "light")
    d.arrow([(492, 134), (531, 134)], "ask")
    d.arrow([(746, 134), (785, 134)], "ask")
    d.arrow([(881, 64), (881, 30), (131, 30), (131, 63)], "light")
    d.arrow([(131, 204), (131, 258), (639, 258), (639, 205)], "ask", dash=True)
    d.text(385, 246, "4  Refresh: trace again now and then", 20, C["ask"][0], True, anchor="middle")
    d.text(24, 310, "The picture is drawn with what there is after step 2. What the", 19)
    d.text(24, 338, "budget does not cover comes up again in one of the next frames.", 19)
    d.save()


def memory():
    d = Drawing("how-memory", "Where things are kept and how they get there",
                "System memory on the left and graphics memory on the right, joined by the bus. The processor writes tiles, maps and captures straight into graphics memory through the resizable BAR. Lists of plants, textures and lamp states are copied. Small changes travel inside the commands. Counts come back.", 1000, 770)
    d.add(f'<rect x="20" y="20" width="350" height="730" rx="12" fill="#eef3fa" stroke="{C["cpu"][0]}" stroke-width="2"/>')
    d.add(f'<rect x="630" y="20" width="350" height="730" rx="12" fill="#e9f5f2" stroke="{C["gpu"][0]}" stroke-width="2"/>')
    d.text(195, 54, "System memory", 22, C["cpu"][0], True, "middle")
    d.text(805, 54, "Graphics memory", 22, C["gpu"][0], True, "middle")
    d.text(500, 54, "The bus", 22, SOFT, True, "middle")
    pairs = [(72, ("splat", "Finished tiles", "just made by a thread"), ("splat", "Splats of all tiles", "24 million, 1.3 GB")),
             (166, ("light", "Maps in work", "drawn by threads"), ("light", "Maps of shadows and clouds", "a spare, then the one in use")),
             (268, ("cpu", "Plants of this frame", "and their levels"), ("splat", "Splats in view", "4 million, sorted, 0.2 GB")),
             (362, ("light", "Lamp states not in use", "light memory, up to 2 GiB"), ("light", "Lamp states in use", "128 of 2 MiB")),
             (464, ("cpu", "Camera, lamps, moves", "written in every frame"), ("gpu", "Small buffers", "one for each kind of thing")),
             (558, ("cpu", "Corners and triangles", "of all meshes"), ("gpu", "Ray trees", "over the triangles")),
             (660, ("ask", "Counts", "what was queued and drawn"), ("light", "Cached light", "patches, cells, sun rays"))]
    for y, l, r in pairs:
        d.box(32, y, 326, 78, l[0], l[1], [l[2]], 19, 18)
        d.box(642, y, 326, 78, r[0], r[1], [r[2]], 19, 18)
    for y in (111, 205):
        d.arrow([(358, y), (641, y)], "gpu", wide=5)
        d.text(500, y - 13, "written in place (BAR)", 18, C["gpu"][0], True, "middle")
    d.arrow([(358, 307), (641, 307)], "plain")
    d.text(500, 295, "copied by the card", 18, SOFT, False, "middle")
    d.arrow([(358, 392), (641, 392)], "plain")
    d.arrow([(642, 412), (359, 412)], "plain")
    d.text(500, 380, "copied both ways", 18, SOFT, False, "middle")
    d.arrow([(358, 503), (641, 503)], "plain", dash=True)
    d.text(500, 491, "inside the commands", 18, SOFT, False, "middle")
    d.arrow([(358, 597), (641, 597)], "plain")
    d.text(500, 585, "read when a ray hits", 18, SOFT, False, "middle")
    d.arrow([(642, 699), (359, 699)], "ask", dash=True)
    d.text(500, 687, "counts come back", 18, C["ask"][0], False, "middle")
    d.save()


def focus():
    d = Drawing("how-focus", "The focus and what it steers",
                "On the left the picture with rings where the focus falls by a tenth, from 1 in the middle to one half in the corners. On the right what it steers: how wide splats may be, how far away single trees show, and which tile is made first. In a turn the focus for tiles runs ahead.", 1000, 640)
    x0, y0, w, h = 24, 62, 480, 270
    cx, cy, corner = x0 + w / 2, y0 + h / 2, math.hypot(w, h) / 2
    stops = "".join(f'<stop offset="{r:.2f}" stop-color="{C["splat"][0]}" stop-opacity="{.62 * (.5 ** (r * r) - .5) / .5 + .06:.3f}"/>' for r in [0, .2, .4, .6, .8, 1])
    d.head += f'    <radialGradient id="g" gradientUnits="userSpaceOnUse" cx="{cx}" cy="{cy}" r="{corner:.1f}">{stops}</radialGradient>\n    <clipPath id="c"><rect x="{x0}" y="{y0}" width="{w}" height="{h}" rx="6"/></clipPath>\n'
    d.text(24, 42, "The share of detail over the picture", 20, INK, True)
    d.add(f'<rect x="{x0}" y="{y0}" width="{w}" height="{h}" rx="6" fill="#fff"/><rect x="{x0}" y="{y0}" width="{w}" height="{h}" rx="6" fill="url(#g)" stroke="{C["splat"][0]}" stroke-width="2"/>')
    for share in (.9, .8, .7, .6):
        r = corner * math.sqrt(math.log(share) / math.log(.5))
        d.add(f'<circle cx="{cx}" cy="{cy}" r="{r:.1f}" fill="none" stroke="#fff" stroke-width="1.6" clip-path="url(#c)"/>')
    d.text(cx, cy + 7, "1", 21, "#ffffff", True, "middle")
    d.text(cx + 132, cy + 6, "0.9", 18, INK, True, "middle")
    d.text(cx + 177, cy + 6, "0.8", 18, INK, True, "middle")
    ax, ay = cx - 84, cy - 58
    d.arrow([(cx - 14, cy - 12), (ax + 20, ay + 15)], "ask")
    d.add(f'<path d="M{ax - 13} {ay}h26M{ax} {ay - 13}v26" stroke="{C["ask"][0]}" stroke-width="4"/>')
    d.text(24, 368, "Red: while you turn, the focus for tiles", 19)
    d.text(24, 394, "runs about 0.3 seconds ahead, by", 19)
    d.text(24, 420, "20 degrees at most.", 19)
    gx, gy, gw, gh = 74, 466, 410, 120
    pts = [(gx + gw * i / 40, gy + gh * (1 - (.5 ** ((i / 40) ** 2)))) for i in range(41)]
    d.arrow([(gx, gy + gh), (gx + gw + 12, gy + gh)], head=False, wide=1.5)
    d.arrow([(gx, gy - 8), (gx, gy + gh)], head=False, wide=1.5)
    d.add(f'<path d="M{" ".join(f"{a:.1f} {b:.1f}" for a, b in pts)}" fill="none" stroke="{C["splat"][0]}" stroke-width="3.5"/>')
    for v, t in ((0, "1"), (.5, "0.5"), (1, "0")):
        d.text(gx - 9, gy + gh * v + 6, t, 18, INK, anchor="end")
    d.text(gx, gy + gh + 28, "middle", 18, SOFT)
    d.text(gx + gw, gy + gh + 28, "corner", 18, SOFT, anchor="end")
    d.text(540, 42, "What it steers", 20, INK, True)
    d.box(540, 62, 436, 128, "splat", "How wide splats may be", ["If not all of them fit, 1 / share times", "as wide: twice in the corners"])
    d.box(540, 206, 436, 128, "splat", "How far single trees show", ["ten or four splats for a tree reach", "twice as far in the middle"])
    d.box(540, 350, 436, 128, "cpu", "Which tile is made first", ["the one that looks largest, times", "the square of the share"])
    d.text(540, 522, "Too little room for tiles? The second", 19)
    d.text(540, 548, "gives way first. Then whole trees", 19)
    d.text(540, 574, "reach less far, but at least 200 m.", 19)
    d.save()

def detail():
    d = Drawing("how-detail", "What stands for a tree at each distance",
                "Up close a tree is triangles. When its leaves are as wide as a pixel it turns into splats, one for each leaf, then one for 4, 16 and so on. From 700 m about ten splats stand for it, from 1.8 km about four. From 3.3 km one splat stands for all trees on a cell of the ground. Tiles wider than 100 km only have the color of the ground.", 1000, 520)
    cols = [("Triangles", "all leaves", "plain"), ("Its splats", "4 make 1, again", "splat"), ("About 10", "splats for a tree", "splat"),
            ("About 4", "splats for a tree", "splat"), ("Stands", "1 for each cell", "splat"), ("Ground", "only its color", "plain")]
    w = 151
    v, fv = C["splat"]
    import random
    for i, (a, b, kind) in enumerate(cols):
        x = 24 + i * (w + 9.2)
        d.add(f'<rect x="{x:.1f}" y="56" width="{w}" height="196" rx="8" fill="#fff" stroke="{C[kind][0]}" stroke-width="2"/>')
        cx, base = x + w / 2, 236
        rnd = random.Random(7)
        g, trunk = SOFT, "#8295a1"
        if i < 2:
            d.add(f'<path d="M{cx - 4:.1f} {base}L{cx - 2:.1f} 96h4L{cx + 4:.1f} {base}Z" fill="{trunk}"/>')
            out = []
            for k in range(70 if i == 0 else 60):
                t = rnd.random() ** .8
                half = 8 + 44 * t
                px, py = cx + rnd.uniform(-half, half), 84 + 128 * t + rnd.uniform(-5, 5)
                if i == 0:
                    turn = rnd.uniform(0, 6.28)
                    pts = [(px + 8 * math.cos(turn + q), py + 8 * math.sin(turn + q)) for q in (0, 2.5, 3.8)]
                    out.append("M" + "L".join(f"{p:.1f} {q:.1f}" for p, q in pts) + "Z")
                else:
                    big = 4 if k < 30 else 7
                    out.append(f'<ellipse cx="{px:.1f}" cy="{py:.1f}" rx="{big * 1.5:g}" ry="{big * .8:g}" transform="rotate({rnd.uniform(-40, 40):.0f} {px:.1f} {py:.1f})"/>')
            d.add(f'<path d="{"".join(out)}" fill="{g}" fill-opacity=".75"/>' if i == 0 else f'<g fill="{v}" fill-opacity=".45">{"".join(out)}</g>')
        elif i in (2, 3):
            trees = [(cx - 40, .62), (cx + 4, .8), (cx + 44, .58)]
            blobs = [(0, 0, 11, 14), (-9, 22, 13, 11), (9, 24, 13, 11), (-14, 46, 15, 11), (12, 48, 16, 11), (0, 36, 13, 14), (-18, 70, 16, 10), (18, 72, 16, 10), (0, 66, 15, 13), (0, 92, 4, 17)] if i == 2 else [(0, 8, 13, 20), (-12, 52, 20, 21), (13, 56, 20, 20), (0, 92, 5, 18)]
            out = ""
            for tx, s in trees:
                top = base - 108 * s
                out += "".join(f'<ellipse cx="{tx + s * bx:.1f}" cy="{top + s * by:.1f}" rx="{s * rx:.1f}" ry="{s * ry:.1f}"/>' for bx, by, rx, ry in blobs)
            d.add(f'<g fill="{v}" fill-opacity=".5">{out}</g>')
        else:
            d.add(f'<path d="M{x + 3:.1f} 210Q{cx - 20:.1f} 150 {cx:.1f} 166T{x + w - 3:.1f} 140V249H{x + 3:.1f}Z" fill="#dfe5e8" stroke="{g}" stroke-width="2"/>' if i == 4 else
                  f'<path d="M{x + 3:.1f} 214Q{cx:.1f} 168 {x + w - 3:.1f} 214V249H{x + 3:.1f}Z" fill="{g}" fill-opacity=".55" stroke="{g}" stroke-width="2"/>')
            if i == 4:
                out = "".join(f'<ellipse cx="{x + 18 + 23 * (k % 6):.1f}" cy="{yy + 7 * (k // 6) * 3:.1f}" rx="13" ry="7"/>' for k, yy in enumerate([194, 178, 162, 160, 156, 144, 206, 194, 182, 176, 172, 162]))
                d.add(f'<g fill="{v}" fill-opacity=".5">{out}</g>')
        d.text(cx, 284, a, 20, C[kind][0] if kind != "plain" else INK, True, "middle", w)
        d.text(cx, 308, b, 17, INK, False, "middle", w + 6)
    d.text(24, 36, "Near", 19, SOFT)
    d.text(976, 36, "Orbit", 19, SOFT, anchor="end")
    d.arrow([(84, 30), (908, 30)], "plain", wide=1.5)
    # borders
    for i, (s, t) in enumerate([("a leaf is a", "pixel wide"), ("700 m", ""), ("1.8 km, in the", "focus twice"), ("3.3 km, in the", "focus twice"), ("tiles wider", "than 100 km")]):
        x = 24 + (i + 1) * (w + 9.2) - 4.6
        d.arrow([(x, 252), (x, 330)], "ask", head=False, wide=1.5, dash=True)
        d.text(x, 353, s, 18, C["ask"][0], False, "middle")
        if t:
            d.text(x, 376, t, 18, C["ask"][0], False, "middle")
    d.text(24, 424, "The distances hold for a picture of 1,200 lines through a lens of 30 mm. What", 19)
    d.text(24, 450, "counts is the angle of a pixel, so a longer lens moves them outward.", 19)
    d.text(24, 490, "Rays for shadows and mirrors meet triangles and shapes, never splats.", 19)
    d.save()


def blocks():
    d = Drawing("how-blocks", "Three shaders share one picture",
                "The picture is cut into blocks of 16 by 16 pixels. Blocks that only see land go to the small shader, blocks near a matte wall or a shadow to a medium one, and blocks near glass or a mirror to the whole one. Bars show how many instructions each shader has.", 1000, 500)
    x0, y0, s, nx, ny = 24, 60, 28, 18, 11
    d.text(24, 40, "Which shader draws which block", 20, INK, True)
    shade = ["#dcf0ec", "#7fc4ba", "#00706a"]
    W, H = nx * s, ny * s
    wall = (8, 3, 13, 8)
    glass = (10, 5, 12, 7)
    for j in range(ny):
        for i in range(nx):
            k = 0
            if wall[0] <= i < wall[2] and wall[1] <= j < wall[3]: k = 1
            for a in range(9):
                for b in range(9):
                    px, py = i + a / 8, j + b / 8
                    t = (py - 7.7) / 1.1
                    if 0 <= t <= 1 and 8.3 + t * (3.6 - 8.3) <= px <= 12.7 + t * (8.4 - 12.7): k = max(k, 1)
            if glass[0] <= i < glass[2] and glass[1] <= j < glass[3]: k = 2
            d.add(f'<rect x="{x0 + i * s}" y="{y0 + j * s}" width="{s}" height="{s}" fill="{shade[k]}" stroke="#fff" stroke-width="1"/>')
    # scene lines on top
    bx, by = x0 + 8.3 * s, y0 + 3.3 * s
    d.add(f'<path d="M{x0} {y0 + 5.6 * s}Q{x0 + 5 * s} {y0 + 4.4 * s} {bx} {y0 + 5.2 * s}M{x0 + 12.8 * s} {y0 + 5 * s}Q{x0 + 15 * s} {y0 + 4 * s} {x0 + W} {y0 + 4.7 * s}" fill="none" stroke="{INK}" stroke-width="2"/>')
    d.add(f'<rect x="{bx:.1f}" y="{by:.1f}" width="{4.4 * s:.1f}" height="{4.4 * s:.1f}" fill="none" stroke="{INK}" stroke-width="2.5"/>')
    d.add(f'<path d="M{bx:.1f} {by + 4.4 * s:.1f}L{x0 + 3.6 * s:.1f} {y0 + 8.8 * s:.1f}H{x0 + 8.4 * s:.1f}L{bx + 4.4 * s:.1f} {by + 4.4 * s:.1f}" fill="{INK}" fill-opacity=".13" stroke="{INK}" stroke-width="1.5" stroke-dasharray="5 4"/>')
    d.add(f'<circle cx="{x0 + 11 * s}" cy="{y0 + 6 * s}" r="{.82 * s:.1f}" fill="#fff" fill-opacity=".35" stroke="#fff" stroke-width="2.5"/>')
    d.add(f'<rect x="{x0}" y="{y0}" width="{W}" height="{H}" fill="none" stroke="{C["gpu"][0]}" stroke-width="2"/>')
    d.text(24, 400, "A box with a glass ball on a meadow, and its shadow. Before", 19)
    d.text(24, 427, "the camera rays, one pass works out for each block what its rays", 19)
    d.text(24, 454, "could meet. All three shaders then follow that list.", 19)
    d.text(560, 40, "How large each shader is", 20, INK, True)
    rows = [("Small", "land without shapes near", 17064, 0), ("Matte", "walls, and shadows of shapes", 27390, 1), ("Whole", "glass, mirrors, lamps, floors", 39161, 2)]
    for i, (a, b, n, k) in enumerate(rows):
        y = 72 + i * 92
        d.text(560, y + 12, a, 19, INK, True)
        d.text(632, y + 12, b, 18)
        full = 300
        d.add(f'<rect x="560" y="{y + 24}" width="{full * n / rows[-1][2]:.0f}" height="26" fill="{shade[k]}" stroke="{C["gpu"][0]}" stroke-width="1.5"/>')
        d.text(560 + full * n / rows[-1][2] + 10, y + 43, f"{n:,}", 18)
    d.text(560, 348, "Lines of SPIR-V for the camera", 18, SOFT)
    d.text(560, 371, "step, with the constants filled in", 18, SOFT)
    d.save()


def grain():
    import random
    d = Drawing("how-grain", "New random numbers in each frame, or the same ones",
                "Above, a renderer that draws new random numbers in each frame: the grain differs from frame to frame, and only a blend of many frames is even. Below, a room in Ray: the grain is the same in every frame, and a stored mean replaces it.", 1000, 566)
    size, cell = 160, 10

    def tile(x, y, seed, amount):
        rnd = random.Random(seed)
        d.add(f'<rect x="{x}" y="{y}" width="{size}" height="{size}" fill="#fff"/>')
        shades = {}
        for j in range(size // cell):
            for i in range(size // cell):
                mean = .25 + .5 * i / 15
                v = mean + amount * ((rnd.random() < mean) - mean)
                g = [round(a + (b - a) * v) for a, b in zip((74, 44, 6), (250, 226, 178))]
                shades.setdefault("#%02x%02x%02x" % tuple(g), []).append(f"M{x + i * cell} {y + j * cell}h{cell}v{cell}h-{cell}z")
        d.add('<g shape-rendering="crispEdges">' + "".join(f'<path d="{"".join(p)}" fill="{c}"/>' for c, p in shades.items()) + "</g>")
        d.add(f'<rect x="{x}" y="{y}" width="{size}" height="{size}" fill="none" stroke="{C["light"][0]}" stroke-width="2"/>')

    xs = (24, 208, 392)
    for y, title, seeds, amount, words in (
            (56, "New random numbers in each frame, then a blend", (1, 2, 3), .13, ("The blend", ["Smooth after many", "frames. What moves", "leaves a trail."])),
            (328, "The same numbers in each frame, as in a room", (4, 4, 4), 0, ("A stored mean", ["Smooth at once, where", "Ray has one. Else the", "grain stays and shows."]))):
        d.text(24, y - 18, title, 20, INK, True)
        for k, (x, seed) in enumerate(zip(xs, seeds)):
            tile(x, y, seed, 1)
            d.text(x + size / 2, y + size + 26, f"frame {k + 1}", 18, SOFT, anchor="middle")
        d.arrow([(560, y + 80), (590, y + 80)], "light")
        tile(596, y, 9, amount)
        name, lines = words
        d.text(770, y + 24, name, 19, C["light"][0], True)
        for k, line in enumerate(lines):
            d.text(770, y + 54 + 25 * k, line, 18)
    d.save()


def late():
    d = Drawing("how-late", "How long a thing may wait",
                "A chart with the distance from 10 meters to 10 kilometers across and the time until a thing is wrong by one pixel upward, both in steps of ten. For a walker the time reaches one frame at 29 meters, for a flight at 150 meters per second at 3.1 kilometers.", 1000, 560)
    x0, y0, w, h = 120, 60, 640, 400
    lo, hi, tlo, thi = 1, 4, -4, 1
    X = lambda m: x0 + w * (math.log10(m) - lo) / (hi - lo)
    Y = lambda s: y0 + h * (1 - (math.log10(s) - tlo) / (thi - tlo))
    pixel = 24 / 30 / 997
    frame = 1 / 60
    d.text(24, 36, "Time until a thing beside the way is wrong by one pixel", 20, INK, True)
    d.add(f'<rect x="{x0}" y="{y0}" width="{w}" height="{Y(frame) - y0:.1f}" fill="{C["gpu"][1]}"/>')
    for s, t in ((10, "10 s"), (1, "1 s"), (.1, "100 ms"), (.01, "10 ms"), (.001, "1 ms"), (.0001, "0.1 ms")):
        d.add(f'<path d="M{x0} {Y(s):.1f}h{w}" stroke="#c9d3d8" stroke-width="1"/>')
        d.text(x0 - 12, Y(s) + 6, t, 18, SOFT, anchor="end")
    for m, t in ((10, "10 m"), (100, "100 m"), (1000, "1 km"), (10000, "10 km")):
        d.add(f'<path d="M{X(m):.1f} {y0}v{h}" stroke="#c9d3d8" stroke-width="1"/>')
        d.text(X(m), y0 + h + 28, t, 18, SOFT, anchor="middle")
    d.text(x0 + w / 2, y0 + h + 60, "distance", 18, SOFT, anchor="middle")
    d.add(f'<path d="M{x0} {Y(frame):.1f}h{w}" stroke="{C["ask"][0]}" stroke-width="2" stroke-dasharray="7 6"/>')
    d.text(x0 + w + 14, Y(frame) + 6, "one frame, 16.7 ms", 18, INK)
    for v in (1.4, 150):
        d.add(f'<path d="M{X(max(10, 1e-4 * v / pixel)):.1f} {Y(max(1e-4, 10 * pixel / v)):.1f}L{X(10000):.1f} {Y(10000 * pixel / v):.1f}" stroke="{INK}" stroke-width="2.5" fill="none"/>')
        m = frame * v / pixel
        d.add(f'<circle cx="{X(m):.1f}" cy="{Y(frame):.1f}" r="6" fill="{INK}" stroke="{CARD}" stroke-width="2"/>')
    d.text(x0 + w + 14, Y(10000 * pixel / 1.4) + 2, "a walker", 18, INK, True)
    d.text(x0 + w + 14, Y(10000 * pixel / 1.4) + 26, "1.4 m/s", 18)
    d.text(x0 + w + 14, Y(10000 * pixel / 150) - 14, "a flight, 150 m/s", 18, INK, True)
    d.text(X(29) + 12, Y(frame) + 26, "29 m", 18, INK, True)
    d.text(X(3110) + 6, Y(frame) + 28, "3.1 km", 18, INK, True)
    d.text(X(12), y0 + 34, "may wait for a later frame", 18, C["gpu"][0], True)
    d.text(24, 548, "Worked out for a picture of 997 lines through a lens of 30 mm.", 18, SOFT)
    d.save()


for f in (frame, splat_light, loop, memory, focus, detail, blocks, grain, late):
    f()
