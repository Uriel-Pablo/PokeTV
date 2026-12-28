#!/usr/bin/env python3
"""Rasteriza referencias/pokeball-1.svg (relleno even-odd, sin el
texto de credito del Noun Project) a una baldosa alfa4 embebida en
src/papel_tapiz.h (0.53; variante B en 0.54): patron repetido de la pantalla superior
de menus, tinte solo un poco mas oscuro que el fondo #0A346E para
que se mezcle como papel tapiz. Sin parser SVG en consola: aqui,
offline, se aplanan los paths (tools/generar_iconos.py) y se
rellenan por scanline even-odd a 4x, reduciendo con LANCZOS.

Baldosa 192x192 con una pokeball de 160 px centrada (variante B
de Uriel, referencias/papel-tapiz-b.jpg; la 0.53 era de 96 px);
main.c la
repite con desplazamiento de media baldosa en filas alternas.
Alfa4 (2 px/byte) con el mismo RLE trivial que iconos.h.
Credito del icono: SoyGalem, Noun Project (ver README).
Uso: python3 tools/generar_papel_tapiz.py [--preview RUTA]
"""
import os
import sys
import xml.etree.ElementTree as ET

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from generar_iconos import flatten_path, rle  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SVG = os.path.join(ROOT, "referencias", "pokeball-1.svg")
OUT = os.path.join(ROOT, "src", "papel_tapiz.h")
TILE = 192
BALL = 160  # variante B (0.54); 0.53: 96
SS = 4
BG = (10, 52, 110)        # #0A346E fondo de menus
TINT = (8, 44, 96)        # solo un poco mas oscuro: papel tapiz


def ball_alpha():
    """Alfa 0-255 de la pokeball recortada a su caja, BALLxBALL."""
    root = ET.parse(SVG).getroot()
    polys = []
    for el in root.iter():
        if el.tag.rsplit("}", 1)[-1] == "path":
            polys.extend(flatten_path(el.get("d")))
    xs = [p[0] for poly in polys for p in poly]
    ys = [p[1] for poly in polys for p in poly]
    x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
    big = BALL * SS
    scale = big / max(x1 - x0, y1 - y0)
    ox = (big - (x1 - x0) * scale) / 2
    oy = (big - (y1 - y0) * scale) / 2
    polys = [[((px - x0) * scale + ox, (py - y0) * scale + oy)
              for px, py in poly] for poly in polys]
    # Relleno even-odd por scanline: cruces de todos los poligonos.
    img = np.zeros((big, big), dtype=np.uint8)
    edges = []
    for poly in polys:
        for (ax, ay), (bx, by) in zip(poly, poly[1:] + poly[:1]):
            if ay != by:
                edges.append((ax, ay, bx, by))
    for row in range(big):
        yc = row + 0.5
        hits = sorted(ax + (yc - ay) * (bx - ax) / (by - ay)
                      for ax, ay, bx, by in edges
                      if min(ay, by) <= yc < max(ay, by))
        for i in range(0, len(hits) - 1, 2):
            a = max(0, int(np.ceil(hits[i] - 0.5)))
            b = min(big, int(np.ceil(hits[i + 1] - 0.5)))
            if b > a:
                img[row, a:b] = 255
    return np.asarray(Image.fromarray(img).resize(
        (BALL, BALL), Image.LANCZOS))


def tile_alpha():
    tile = np.zeros((TILE, TILE), dtype=np.uint8)
    off = (TILE - BALL) // 2
    tile[off:off + BALL, off:off + BALL] = ball_alpha()
    return tile


def preview(path):
    """Maqueta 1024x768: patron + barra + logo centrado."""
    tile = tile_alpha().astype(np.float32) / 255.0
    canvas = np.zeros((768, 1024, 3), dtype=np.float32)
    canvas[:] = BG
    for y in range(768):
        shift = TILE // 2 if (y // TILE) % 2 else 0
        row = tile[y % TILE]
        alpha = np.roll(np.tile(row, 1024 // TILE + 2),
                        shift)[:1024][:, None]
        canvas[y] = canvas[y] * (1 - alpha) + np.array(TINT) * alpha
    img = Image.fromarray(canvas.astype(np.uint8))
    from PIL import ImageDraw
    dr = ImageDraw.Draw(img)
    dr.rectangle([0, 0, 1023, 47], fill=(1, 25, 87))  # barra 0.52
    logo = Image.open(os.path.join(ROOT, "package", "PokeTV",
                                   "logo.png")).convert("RGBA")
    img.paste(logo, ((1024 - logo.width) // 2,
                     (768 - logo.height) // 2), logo)
    img.save(path, quality=90)
    print("maqueta", path)


def main():
    tile = tile_alpha()
    nivel = np.round(tile.astype(np.float32) / 17).astype(np.uint8)
    flat = nivel.flatten()
    packed = bytes((flat[i] << 4) | flat[i + 1]
                   for i in range(0, len(flat), 2))
    comp = rle(packed)
    with open(OUT, "w") as f:
        f.write("/* papel_tapiz.h - baldosa alfa4 de pokeball,\n"
                " * generado por tools/generar_papel_tapiz.py desde\n"
                " * referencias/pokeball-1.svg (SoyGalem, Noun\n"
                " * Project). NO editar a mano. Baldosa %dx%d con\n"
                " * pokeball de %d px; main.c la repite desplazando\n"
                " * media baldosa en filas alternas y la tinta un\n"
                " * poco mas oscura que el fondo. Alfa4 con el\n"
                " * mismo RLE trivial que iconos.h. */\n"
                % (TILE, TILE, BALL))
        f.write("#define PAPEL_TILE %d\n" % TILE)
        f.write("static const unsigned char papel_rle[%d] = {\n"
                % len(comp))
        for i in range(0, len(comp), 16):
            f.write("    " + ",".join(str(b) for b in comp[i:i + 16])
                    + ",\n")
        f.write("};\n")
    print("baldosa %dx%d alfa4 %d B, RLE %d B -> %s"
          % (TILE, TILE, len(packed), len(comp), OUT))
    if "--preview" in sys.argv:
        preview(sys.argv[sys.argv.index("--preview") + 1])


if __name__ == "__main__":
    main()
