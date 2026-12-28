#!/usr/bin/env python3
"""Atlas de caratulas completo para PokeTV 0.42.

Lee los 30 posters originales de referencias/caratulas/ (aportados por
Uriel, 1500x2250, titulos en ingles: serie Ash + S1-S25 y serie
Horizons/Liko + S1-S3) y compone package/PokeTV/caratulas.jpg:
6x5 posters de 256x384 en un solo JPEG (calidad 82, submuestreo 4:2:2).

Orden del atlas (indice = fila*6 + columna):
  0      serie de Ash
  1..25  Ash temporadas 1..25
  26     serie de Liko (Horizons)
  27..29 Liko temporadas 1..3

Por que JPEG y no el BMP con paleta de la 0.26: con 30 posters
distintos una paleta compartida de 256 colores bandearia mucho y el
BMP ocuparia ~2,9 MB en tarjeta; el JPEG ocupa ~0,6 MB con mejor
calidad y la app ya trae stb_image solo-JPEG para las miniaturas
(0.29), asi que no entra ningun decodificador nuevo. Se decodifica
una vez al arrancar a una textura SDL y se retiene en RGB565
(~5,6 MB) para componer la pantalla superior de temporada.

Resolucion 256x384: la tarjeta de temporada se muestra a 216x324
(reduccion, nitida), la de serie a 272x408 y la superior a 300x450
(ampliaciones suaves de 1,06x y 1,17x; antes 208x312 ampliaba 1,44x
en la superior).
"""
from PIL import Image
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CARD_W, CARD_H = 256, 384
COLS, ROWS = 6, 5
QUALITY = 82


def poster_paths():
    ash = os.path.join(ROOT, "referencias", "caratulas", "ash")
    liko = os.path.join(ROOT, "referencias", "caratulas", "horizons")
    paths = [os.path.join(ash, "Pokmon (1997).jpg")]
    paths += [os.path.join(ash, f"Pokmon (1997) - Season {i}.jpg")
              for i in range(1, 26)]
    paths.append(os.path.join(liko, "Pokmon Horizons (2023).jpg"))
    paths += [os.path.join(liko, f"Pokmon Horizons (2023) - Season {i}.jpg")
              for i in range(1, 4)]
    return paths


def main():
    paths = poster_paths()
    assert len(paths) == COLS * ROWS == 30, len(paths)
    atlas = Image.new("RGB", (CARD_W * COLS, CARD_H * ROWS))
    for i, path in enumerate(paths):
        if not os.path.exists(path):
            raise SystemExit(f"falta la caratula: {path}")
        poster = Image.open(path).convert("RGB").resize(
            (CARD_W, CARD_H), Image.LANCZOS)
        atlas.paste(poster, ((i % COLS) * CARD_W, (i // COLS) * CARD_H))
    out = os.path.join(ROOT, "package", "PokeTV", "caratulas.jpg")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    atlas.save(out, "JPEG", quality=QUALITY, optimize=True,
               progressive=False, subsampling=1)
    print(f"{out}: {atlas.size[0]}x{atlas.size[1]} "
          f"(6x5 posters {CARD_W}x{CARD_H}, JPEG q{QUALITY}), "
          f"{os.path.getsize(out)} bytes")


if __name__ == "__main__":
    main()
