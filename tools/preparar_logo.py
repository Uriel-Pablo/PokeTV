#!/usr/bin/env python3
"""Prepara el logo de bienvenida de PokeTV (0.40).

Fuente: referencias/logo-tv-pokemon.png (360x360 RGBA con
transparencia, aportado por Uriel). Destino:
package/PokeTV/logo.png -> roms/ports/PokeTV/logo.png

PNG 320x320 con paleta de 256 colores y alfa conservado (~12 KB).
La app lo decodifica una vez al arrancar (stb_image, PNG) y compone
la pantalla superior de bienvenida en RAM sobre el fondo sólido
#0A346E, igual que la superior de temporada: sin splash.bmp de
1024x768 ni collage.
"""
from PIL import Image
import os

ROOT = os.path.join(os.path.dirname(__file__), "..")
src = os.path.join(ROOT, "referencias", "logo-tv-pokemon.png")
dst = os.path.join(ROOT, "package", "PokeTV", "logo.png")
img = Image.open(src).convert("RGBA").resize((320, 320), Image.LANCZOS)
os.makedirs(os.path.dirname(dst), exist_ok=True)
img.quantize(colors=256, method=Image.FASTOCTREE).save(
    dst, "PNG", optimize=True)
print("package/PokeTV/logo.png", os.path.getsize(dst), "bytes")
