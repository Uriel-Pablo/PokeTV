#!/usr/bin/env python3
"""Rasteriza los SVG de referencias/iconos/ (Lucide, trazo) y de
referencias/botones/ (botones de mando de Uriel, relleno even-odd,
0.54; Start/Select fuera desde 0.56) a un atlas alfa4 embebido en src/iconos.h (0.52). Sin parser
SVG en consola: aqui, offline, se aplanan los paths Lucide (viewBox
24, stroke-width 2, extremos y uniones redondos) con PIL a 4x y los
de botones (lienzo 64x64 sin viewBox, paths M/Q/L de relleno con
huecos de letra) por scanline even-odd a 4x; todo se reduce con
LANCZOS y el atlas se guarda en alfa4 (2 px/byte, como fuente.h)
comprimido con un RLE trivial que main.c descomprime una vez.

Uso: python3 tools/generar_iconos.py [--preview DIR]
  --preview DIR: ademas deja un PNG por icono en DIR (maquetas).

Tamanos exactos de uso, para no escalar en consola:
  menu 96 px, reproductor 88 px, barra superior 40 px,
  guia de controles 36 px (0.54), chevrones de configuracion
  32 px (0.57, chevron-left/right del zip de Uriel, a los
  costados del valor en vez de los signos < >).
Botones (0.54): A/B/X/Y, cruceta, joystick izquierdo, L/R y Home
(boton Anbernic = configuracion). Start/Select fuera desde 0.56
(Uriel: solo A y B en la guia); switch_buttons.svg sobra, fuera.
Y va embebido aunque en menus no hace nada (en reproduccion es
siguiente y la guia nunca va sobre el video): queda listo sin
mostrar una accion falsa.
pokeball-1.svg queda fuera: es de relleno (no Lucide) y no tiene
ningun elemento asignado en la 0.52; se conserva en referencias/.
Licencia de los iconos Lucide: ISC (ver referencias/iconos/).
"""
import math
import os
import re
import sys
import xml.etree.ElementTree as ET

from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SVG_DIR = os.path.join(ROOT, "referencias", "iconos")
BTN_DIR = os.path.join(ROOT, "referencias", "botones")
OUT = os.path.join(ROOT, "src", "iconos.h")
SS = 4  # supersampling

# (nombre en el enum C, archivo svg, lado en px)
ICONS = [
    # Menu de series (tarjetas 152x240)
    ("ICONO_CONTINUAR", "circle-play.svg", 96),
    ("ICONO_FAVORITOS", "star.svg", 96),
    ("ICONO_HISTORIAL", "clock.svg", 96),
    ("ICONO_ALEATORIO", "dices.svg", 96),
    ("ICONO_CONFIG", "sliders-horizontal.svg", 96),
    ("ICONO_INFO", "info.svg", 96),
    # Reproductor (botones 184x224)
    ("ICONO_ANTERIOR", "skip-back.svg", 88),
    ("ICONO_MENOS10", "chevrons-left.svg", 88),
    ("ICONO_PLAY", "play.svg", 88),
    ("ICONO_PAUSA", "pause.svg", 88),
    ("ICONO_MAS10", "chevrons-right.svg", 88),
    ("ICONO_SIGUIENTE", "skip-forward.svg", 88),
    ("ICONO_VELOCIDAD", "fast-forward.svg", 88),
    ("ICONO_AUDIO", "volume-2.svg", 88),
    ("ICONO_SUBS", "captions.svg", 88),
    ("ICONO_SUBS_OFF", "captions-off.svg", 88),
    ("ICONO_FAV_MAS", "star-plus.svg", 88),
    ("ICONO_FAV_MENOS", "star-minus.svg", 88),
    ("ICONO_SALIR", "log-out.svg", 88),
    # Barra superior (wifi izquierda, bateria derecha)
    ("ICONO_WIFI", "wifi.svg", 40),
    ("ICONO_WIFI_ALTO", "wifi-high.svg", 40),
    ("ICONO_WIFI_BAJO", "wifi-low.svg", 40),
    ("ICONO_WIFI_CERO", "wifi-zero.svg", 40),
    ("ICONO_WIFI_OFF", "wifi-off.svg", 40),
    ("ICONO_BAT_LLENA", "battery-full.svg", 40),
    ("ICONO_BAT_MEDIA", "battery-medium.svg", 40),
    ("ICONO_BAT_BAJA", "battery-low.svg", 40),
    ("ICONO_BAT_CARGANDO", "battery-charging.svg", 40),
    ("ICONO_BAT_AVISO", "battery-exclamation-point.svg", 40),
    # Configuracion (0.57): chevrones a los costados del valor
    ("ICONO_CHEVRON_IZQ", "chevron-left.svg", 32),
    ("ICONO_CHEVRON_DER", "chevron-right.svg", 32),
]

# Guia de controles (0.54): relleno even-odd, celdas 36 px.
# (nombre en el enum C, archivo svg en referencias/botones/)
BOTONES = [
    ("ICONO_BTN_A", "switch_button_a.svg"),
    ("ICONO_BTN_B", "switch_button_b.svg"),
    ("ICONO_BTN_X", "switch_button_x.svg"),
    ("ICONO_BTN_Y", "switch_button_y.svg"),
    ("ICONO_BTN_CRUCETA", "switch_dpad.svg"),
    ("ICONO_BTN_JOYSTICK", "switch_stick_top_l.svg"),
    ("ICONO_BTN_L", "switch_button_l.svg"),
    ("ICONO_BTN_R", "switch_button_r.svg"),
    ("ICONO_BTN_HOME", "switch_button_home.svg"),
]
BTN_SIZE = 36

TOKEN = re.compile(r"[MmLlHhVvCcQqAaZz]|[-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?")


def arc_points(x1, y1, rx, ry, rot, large, sweep, x2, y2):
    """Arco SVG (extremos) -> polilinea. Conversion estandar F.6.5."""
    if rx == 0 or ry == 0 or (x1 == x2 and y1 == y2):
        return [(x2, y2)]
    phi = math.radians(rot % 360)
    cos_p, sin_p = math.cos(phi), math.sin(phi)
    dx, dy = (x1 - x2) / 2, (y1 - y2) / 2
    x1p = cos_p * dx + sin_p * dy
    y1p = -sin_p * dx + cos_p * dy
    rx, ry = abs(rx), abs(ry)
    lam = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry)
    if lam > 1:
        s = math.sqrt(lam)
        rx, ry = rx * s, ry * s
    num = rx * rx * ry * ry - rx * rx * y1p * y1p - ry * ry * x1p * x1p
    den = rx * rx * y1p * y1p + ry * ry * x1p * x1p
    co = math.sqrt(max(0.0, num / den)) if den else 0.0
    if large == sweep:
        co = -co
    cxp = co * rx * y1p / ry
    cyp = -co * ry * x1p / rx
    cx = cos_p * cxp - sin_p * cyp + (x1 + x2) / 2
    cy = sin_p * cxp + cos_p * cyp + (y1 + y2) / 2

    def angle(ux, uy, vx, vy):
        d = math.sqrt((ux * ux + uy * uy) * (vx * vx + vy * vy))
        a = math.acos(max(-1.0, min(1.0, (ux * vx + uy * vy) / d)))
        return -a if ux * vy - uy * vx < 0 else a

    ux, uy = (x1p - cxp) / rx, (y1p - cyp) / ry
    vx, vy = (-x1p - cxp) / rx, (-y1p - cyp) / ry
    theta = angle(1, 0, ux, uy)
    dtheta = angle(ux, uy, vx, vy) % (2 * math.pi)
    if not sweep and dtheta > 0:
        dtheta -= 2 * math.pi
    if sweep and dtheta < 0:
        dtheta += 2 * math.pi
    steps = max(4, int(abs(dtheta) / (math.pi / 24)) + 1)
    pts = []
    for i in range(1, steps + 1):
        t = theta + dtheta * i / steps
        ex, ey = rx * math.cos(t), ry * math.sin(t)
        pts.append((cos_p * ex - sin_p * ey + cx,
                    sin_p * ex + cos_p * ey + cy))
    pts[-1] = (x2, y2)
    return pts


def flatten_path(d):
    """Path SVG -> lista de polilineas [(x, y), ...] en coords viewBox."""
    toks = TOKEN.findall(d)
    lines, cur = [], []
    x = y = sx = sy = 0.0
    cmd = None
    i = 0

    def num():
        nonlocal i
        v = float(toks[i])
        i += 1
        return v

    def line_to(nx, ny):
        nonlocal x, y
        if not cur:
            cur.append((x, y))
        cur.append((nx, ny))
        x, y = nx, ny

    while i < len(toks):
        if re.fullmatch(r"[MmLlHhVvCcQqAaZz]", toks[i]):
            cmd = toks[i]
            i += 1
            if cmd in "Zz":
                if cur:
                    cur.append((sx, sy))
                    lines.append(cur)
                    cur = []
                x, y = sx, sy
                cmd = None
            continue
        if cmd is None:
            raise ValueError("path sin comando: %r" % d)
        rel = cmd.islower()
        c = cmd.upper()
        if c == "M":
            nx, ny = num(), num()
            if rel:
                nx, ny = x + nx, y + ny
            if cur:
                lines.append(cur)
            cur = [(nx, ny)]
            x, y = sx, sy = nx, ny
            cmd = "l" if rel else "L"  # siguientes pares = lineto
        elif c == "L":
            nx, ny = num(), num()
            line_to(x + nx if rel else nx, y + ny if rel else ny)
        elif c == "H":
            nx = num()
            line_to(x + nx if rel else nx, y)
        elif c == "V":
            ny = num()
            line_to(x, y + ny if rel else ny)
        elif c == "C":
            pts = [num() for _ in range(6)]
            if rel:
                pts = [pts[j] + (x if j % 2 == 0 else y) for j in range(6)]
            x0, y0 = x, y
            for k in range(1, 25):
                t = k / 24
                mt = 1 - t
                bx = (mt**3 * x0 + 3 * mt * mt * t * pts[0] +
                      3 * mt * t * t * pts[2] + t**3 * pts[4])
                by = (mt**3 * y0 + 3 * mt * mt * t * pts[1] +
                      3 * mt * t * t * pts[3] + t**3 * pts[5])
                line_to(bx, by)
        elif c == "Q":
            pts = [num() for _ in range(4)]
            if rel:
                pts = [pts[j] + (x if j % 2 == 0 else y) for j in range(4)]
            x0, y0 = x, y
            for k in range(1, 25):
                t = k / 24
                mt = 1 - t
                bx = mt * mt * x0 + 2 * mt * t * pts[0] + t * t * pts[2]
                by = mt * mt * y0 + 2 * mt * t * pts[1] + t * t * pts[3]
                line_to(bx, by)
        elif c == "A":
            rx, ry, rot = num(), num(), num()
            large, sweep = int(num()), int(num())
            nx, ny = num(), num()
            if rel:
                nx, ny = x + nx, y + ny
            if not cur:
                cur.append((x, y))
            for px, py in arc_points(x, y, rx, ry, rot, large, sweep, nx, ny):
                cur.append((px, py))
            x, y = nx, ny
        else:
            raise ValueError("comando no soportado %r en %r" % (cmd, d))
    if cur:
        lines.append(cur)
    return lines


def svg_polylines(path):
    """Polilineas + (ancho viewBox, stroke-width) de un SVG Lucide."""
    root = ET.parse(path).getroot()
    vb = [float(v) for v in root.get("viewBox", "0 0 24 24").split()]
    stroke = float(root.get("stroke-width", "2"))
    lines = []
    for el in root.iter():
        tag = el.tag.rsplit("}", 1)[-1]
        if tag == "path":
            lines.extend(flatten_path(el.get("d")))
        elif tag == "circle":
            cx, cy, r = (float(el.get("cx")), float(el.get("cy")),
                         float(el.get("r")))
            lines.append([(cx + r * math.cos(2 * math.pi * k / 72),
                           cy + r * math.sin(2 * math.pi * k / 72))
                          for k in range(73)])
        elif tag == "rect":
            rx = float(el.get("x", 0))
            ry = float(el.get("y", 0))
            w = float(el.get("width"))
            h = float(el.get("height"))
            rad = float(el.get("rx", el.get("ry", 0)) or 0)
            if rad <= 0:
                lines.append([(rx, ry), (rx + w, ry), (rx + w, ry + h),
                              (rx, ry + h), (rx, ry)])
            else:
                pts = []
                for ccx, ccy, a0 in ((rx + w - rad, ry + rad, -90),
                                     (rx + w - rad, ry + h - rad, 0),
                                     (rx + rad, ry + h - rad, 90),
                                     (rx + rad, ry + rad, 180)):
                    for k in range(13):
                        a = math.radians(a0 + 90 * k / 12)
                        pts.append((ccx + rad * math.cos(a),
                                    ccy + rad * math.sin(a)))
                pts.append(pts[0])
                lines.append(pts)
        elif tag not in ("svg", "g"):
            raise ValueError("%s: elemento <%s> no soportado" % (path, tag))
    return lines, vb[2], stroke


def rasterize(path, size):
    lines, vb_w, stroke = svg_polylines(path)
    big = size * SS
    scale = big / vb_w
    img = Image.new("L", (big, big), 0)
    dr = ImageDraw.Draw(img)
    width = max(1, round(stroke * scale))
    for line in lines:
        pts = [(px * scale, py * scale) for px, py in line]
        if len(pts) >= 2:
            dr.line(pts, fill=255, width=width, joint="curve")
        # Extremos/uniones redondos (y el punto de "h.01"): disco en
        # cada vertice con el diametro del trazo.
        r = width / 2
        for px, py in pts:
            dr.ellipse([px - r, py - r, px + r, py + r], fill=255)
    return img.resize((size, size), Image.LANCZOS)


def rasterize_fill(path, size):
    """SVG de relleno (botones 0.54): scanline even-odd a 4x, como
    tools/generar_papel_tapiz.py, para que los huecos de las letras
    queden transparentes. Lienzo sin viewBox: width/height del svg."""
    import numpy as np
    root = ET.parse(path).getroot()
    vb = root.get("viewBox")
    if vb:
        vb_w = float(vb.split()[2])
    else:
        vb_w = float(root.get("width", "64"))
    polys = []
    for el in root.iter():
        if el.tag.rsplit("}", 1)[-1] == "path":
            polys.extend(flatten_path(el.get("d")))
    big = size * SS
    scale = big / vb_w
    polys = [[(px * scale, py * scale) for px, py in poly]
             for poly in polys]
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
    return Image.fromarray(img).resize((size, size), Image.LANCZOS)


def rasterize_png(path, size):
    """PNG de boton (Start/Select, 0.55): alfa tal cual, recortado
    a la forma del boton. El PNG trae la palabra sobre la forma,
    separada por un hueco de filas vacias; se toma el ultimo bloque
    de filas con alfa (la forma) y se ajusta a la celda con margen
    de 2 px por lado, centrado, sin deformar."""
    import numpy as np
    alpha = Image.open(path).convert("RGBA").getchannel("A")
    a = np.array(alpha)
    rows = np.where(a.max(axis=1) > 10)[0]
    # Bloques de filas separadas por huecos: el ultimo es la forma.
    start = rows[0]
    for prev, cur in zip(rows, rows[1:]):
        if cur - prev > 2:
            start = cur
    shape = alpha.crop((0, int(start), alpha.width, int(rows[-1]) + 1))
    shape = shape.crop(shape.getbbox())
    inner = size - 4
    scale = min(inner / shape.width, inner / shape.height)
    w = max(1, round(shape.width * scale))
    h = max(1, round(shape.height * scale))
    img = Image.new("L", (size, size), 0)
    img.paste(shape.resize((w, h), Image.LANCZOS),
              ((size - w) // 2, (size - h) // 2))
    return img


def rle(data):
    """Byte <128: racha de ceros de byte+1. Byte >=128: literal de
    byte-127 bytes a continuacion."""
    out = bytearray()
    i, n = 0, len(data)
    while i < n:
        if data[i] == 0:
            j = i
            while j < n and data[j] == 0 and j - i < 128:
                j += 1
            out.append(j - i - 1)
            i = j
        else:
            j = i
            while j < n and data[j] != 0 and j - i < 128:
                # Cortar si vienen >=3 ceros: sale mas barato la racha.
                if data[j:j + 3] == b"\0\0\0" and j > i:
                    break
                j += 1
            out.append(127 + (j - i))
            out.extend(data[i:j])
            i = j
    return bytes(out)


def main():
    preview = None
    if "--preview" in sys.argv:
        preview = sys.argv[sys.argv.index("--preview") + 1]
        os.makedirs(preview, exist_ok=True)
    atlas_w = 0
    cells = []  # (nombre, svg, size, x, y)
    # Filas por tamano: 96 (6), 88 (13 -> 7+6), 40 (10), 36 (9), 32 (2).
    todos = [(name, os.path.join(SVG_DIR, svg), size)
             for name, svg, size in ICONS]
    todos += [(name, os.path.join(BTN_DIR, svg), BTN_SIZE)
              for name, svg in BOTONES]
    rows = {}
    for name, svg, size in todos:
        rows.setdefault(size, []).append((name, svg))
    y = 0
    placed = {}
    for size in sorted(rows, reverse=True):
        per_row = max(1, 768 // size)
        group = rows[size]
        for k, (name, svg) in enumerate(group):
            x = (k % per_row) * size
            yy = y + (k // per_row) * size
            placed[name] = (svg, size, x, yy)
            atlas_w = max(atlas_w, x + size)
        y += ((len(group) + per_row - 1) // per_row) * size
    atlas_h = y
    atlas = Image.new("L", (atlas_w, atlas_h), 0)
    for name, svg, size in todos:
        if svg.endswith(".png"):
            img = rasterize_png(svg, size)
        elif os.path.dirname(svg) == BTN_DIR:
            img = rasterize_fill(svg, size)
        else:
            img = rasterize(svg, size)
        _, _, x, yy = placed[name]
        atlas.paste(img, (x, yy))
        cells.append((name, svg, size, x, yy))
        if preview:
            img.save(os.path.join(
                preview, os.path.basename(svg).rsplit(".", 1)[0] + ".png"))
        # Sanidad: ningun icono vacio ni pegado al borde de su celda.
        px = img.load()
        borde = max([px[i, 0] for i in range(size)] +
                    [px[i, size - 1] for i in range(size)] +
                    [px[0, i] for i in range(size)] +
                    [px[size - 1, i] for i in range(size)])
        assert img.getextrema()[1] > 200, (name, "vacio")
        assert borde < 128, (name, "toca el borde", borde)
    if preview:
        atlas.save(os.path.join(preview, "_atlas.png"))
    # alfa4: nibble alto = pixel par.
    raw = atlas.tobytes()
    packed = bytearray((len(raw) + 1) // 2)
    for i, v in enumerate(raw):
        if i % 2 == 0:
            packed[i // 2] |= (v >> 4) << 4
        else:
            packed[i // 2] |= v >> 4
    comp = rle(bytes(packed))
    with open(OUT, "w") as f:
        f.write("/* iconos.h - atlas alfa4 de iconos, generado por\n"
                " * tools/generar_iconos.py desde referencias/iconos/\n"
                " * (Lucide, licencia ISC) y referencias/botones/\n"
                " * (botones de mando, relleno even-odd, 0.54). NO\n"
                " * editar a mano. Celdas a tamano exacto de uso\n"
                " * (menu 96, reproductor 88, barra superior 40, guia\n"
                " * de controles 36, chevrones de configuracion 32),\n"
                " * alfa4 con RLE trivial:\n"
                " * byte <128 = racha de ceros de byte+1; byte >=128 =\n"
                " * literal de byte-127 bytes. main.c lo descomprime\n"
                " * una vez; sin parser SVG en consola. */\n")
        f.write("#define ICONO_ATLAS_W %d\n#define ICONO_ATLAS_H %d\n"
                % (atlas_w, atlas_h))
        f.write("enum icono_id {\n")
        for name, svg, size, x, yy in cells:
            f.write("    %s, /* %s %dpx */\n"
                    % (name, os.path.basename(svg), size))
        f.write("    ICONO_N\n};\n")
        f.write("static const struct { short x, y, lado; } "
                "icono_celda[ICONO_N] = {\n")
        for name, svg, size, x, yy in cells:
            f.write("    {%d, %d, %d}, /* %s */\n" % (x, yy, size, name))
        f.write("};\n")
        f.write("static const unsigned char icono_rle[%d] = {\n" % len(comp))
        for i in range(0, len(comp), 16):
            f.write("    " + ",".join(str(b) for b in comp[i:i + 16]) + ",\n")
        f.write("};\n")
    print("atlas %dx%d, alfa4 %d B, RLE %d B -> %s"
          % (atlas_w, atlas_h, len(packed), len(comp), OUT))


if __name__ == "__main__":
    main()
