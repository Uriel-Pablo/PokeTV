#!/usr/bin/env python3
"""Prepara el icono de PokeTV para el menú de BananaOS (0.29).

Fuente: referencias/logo-tv-pokemon.png (Logo TV Pokémon 360x360 RGBA
con transparencia, aportado por Uriel; sustituye al Pikachu cuadrado
de 0.28). Destino (convención BananaOS):
  - package/media/box/PokeTV.png  -> roms/ports/media/box/PokeTV.png
  - package/PokeTV/icon.png       -> roms/ports/PokeTV/icon.png
PNG cuadrado 240x240 con paleta y alfa conservado: mismo tamaño que
el icono anterior ya probado en el menú, ~9 KB.
"""
from PIL import Image
import os

ROOT = os.path.join(os.path.dirname(__file__), "..")
src = os.path.join(ROOT, "referencias", "logo-tv-pokemon.png")
img = Image.open(src).convert("RGBA").resize((240, 240), Image.LANCZOS)
for dst in ("package/media/box/PokeTV.png", "package/PokeTV/icon.png"):
    path = os.path.join(ROOT, dst)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    img.quantize(colors=256, method=Image.FASTOCTREE).save(
        path, "PNG", optimize=True)
    print(dst, os.path.getsize(path), "bytes")
