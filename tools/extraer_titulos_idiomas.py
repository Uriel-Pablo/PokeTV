#!/usr/bin/env python3
"""Titulos de capitulo por idioma de Pokemon Project para PokeTV.

Solo datos: no toca src/main.c ni catalogo-completo.json.
Genera titulos-idiomas.json en la raiz del proyecto:
  {"idiomas": {"es": {"ash": {"1": ["titulo", ...]}, "liko": {...}}, ...}}
con las listas en el orden del listado de cada temporada, mas conteos,
diferencias de conteo frente al catalogo latino, notas y resumen de
caracteres fuera de Latin-1.

Secciones por idioma: las enlazadas por banderas en cada listado
(muestreado 2026-12-27 en Ash T1/T11 y Liko T1-T3): castellano, ingles,
italiano, aleman, frances, neerlandes, portugues y latino. No hay seccion
japonesa de listados: el titulo japones solo aparece en la ficha de cada
capitulo ("En otros idiomas"), asi que no entra en esta extraccion ligera
de listados por temporada (28 por idioma: Ash 25 + Liko 3).

Peticiones amables: UA propio, pausa entre peticiones (defecto 1,5 s) y
cache en tools/.cache/titulos-idiomas/ (<idioma>-<serie>-<temporada>.html;
un 404 se cachea como .404). Repetir no genera trafico salvo --refrescar.
"""
import argparse
import collections
import datetime
import html as htmlmod
import html.parser
import json
import pathlib
import re
import shutil
import subprocess
import sys
import time
import urllib.parse
import zoneinfo

ROOT = pathlib.Path(__file__).resolve().parent.parent
CACHE = ROOT / "tools" / ".cache" / "titulos-idiomas"
SALIDA = ROOT / "titulos-idiomas.json"
UA = "PokeTV-BananaOS titulos idiomas; uso personal"

# codigo -> (nombre, patron Ash, patron Liko); {n} = temporada
IDIOMAS = {
    "es": ("Castellano",
           "episodios/serie-ash/temporada-{n}",
           "episodios/serie-liko/temporada-{n}"),
    "en": ("Inglés",
           "episodes/ash-series/season-{n}",
           "episodes/liko-series/season-{n}"),
    "it": ("Italiano",
           "episodi/serie-ash/stagione-{n}",
           "episodi/serie-liko/stagione-{n}"),
    "de": ("Alemán",
           "episoden/ash-serie/staffel-{n}",
           "episoden/liko-serie/staffel-{n}"),
    "fr": ("Francés",
           "épisodes/série-ash/saison-{n}",
           "épisodes/série-liko/saison-{n}"),
    "nl": ("Neerlandés",
           "afleveringen/ash-serie/seizoen-{n}",
           "afleveringen/liko-serie/seizoen-{n}"),
    "pt": ("Portugués",
           "episódios/série-ash/temporada-{n}",
           "episódios/série-liko/temporada-{n}"),
    "es-la": ("Latino",
              "episodios/latino/serie-ash/temporada-{n}",
              "episodios/latino/serie-liko/temporada-{n}"),
}
TEMPORADAS = {"ash": 25, "liko": 3}
# Conteo del catalogo latino (catalogo-completo.json), para comparar.
CONTEO_LATINO = {
    "ash": [83, 35, 41, 52, 65, 40, 52, 54, 47, 52, 52, 53, 34, 48, 49,
            45, 49, 43, 48, 43, 49, 54, 48, 42, 58],
    "liko": [45, 44, 47],
}

peticiones = 0
pausa = 1.5
refrescar = False


def pedir(url, destino):
    """GET con cache. Devuelve texto, o None si el listado da 404."""
    global peticiones
    marca_404 = destino.with_suffix(".404")
    if not refrescar:
        if destino.exists() and destino.stat().st_size:
            return destino.read_text(encoding="utf-8", errors="ignore")
        if marca_404.exists():
            return None
    for intento in (1, 2):
        if peticiones:
            time.sleep(pausa)
        peticiones += 1
        r = subprocess.run(
            ["curl", "-sS", "--compressed", "--max-time", "30", "-A", UA,
             "-H", "Accept: text/html", "-w", "\n%{http_code}", url],
            capture_output=True)
        salida = r.stdout.decode("utf-8", errors="ignore")
        cuerpo, _, codigo = salida.rpartition("\n")
        codigo = codigo.strip()
        if codigo == "200" and cuerpo:
            destino.parent.mkdir(parents=True, exist_ok=True)
            destino.write_text(cuerpo, encoding="utf-8")
            marca_404.unlink(missing_ok=True)
            return cuerpo
        if codigo == "404":
            destino.parent.mkdir(parents=True, exist_ok=True)
            marca_404.write_text(url + "\n", encoding="utf-8")
            return None
        if intento == 1:
            print(f"  reintento ({codigo or r.returncode}) {url}",
                  file=sys.stderr)
            time.sleep(pausa * 2)
    sys.exit(f"fallo {codigo} en {url}: {r.stderr.decode()[:200]}")


def limpiar(t):
    return " ".join(htmlmod.unescape(t).split())


SUFIJOS_H1 = ("Lista de episodios", "List of episodes",
              "Elenco degli episodi", "Episodenliste",
              "Liste des épisodes", "Afleveringenlijst",
              "Lista de episódios")


def nombre_temporada(html_texto):
    """Nombre de temporada del <h1> del listado: "Nombre - Lista
    de episodios" (sufijo localizado). Mismo listado cacheado que
    los titulos, sin peticiones extra."""
    m = re.search(r"<h1[^>]*>(.*?)</h1>", html_texto, re.S)
    if not m:
        return ""
    texto = limpiar(re.sub(r"<[^>]+>", " ", m.group(1)))
    for sufijo in SUFIJOS_H1:
        if texto.endswith(" - " + sufijo):
            return texto[:-(len(sufijo) + 3)].strip()
    return texto


def parsear_listado(html_texto, temporada):
    """Filas del listado en orden: enlace .../<temporada>-N/<capitulo>-M y
    titulo en el span de 18px (mismo formato en todos los idiomas).
    Devuelve [(numero, titulo), ...] sin reordenar."""
    class Listado(html.parser.HTMLParser):
        def __init__(self):
            super().__init__(convert_charrefs=True)
            self.filas, self.fila, self.en_titulo = [], None, False

        def handle_starttag(self, tag, attrs):
            a = dict(attrs)
            if tag == "tr":
                self.fila = {"numero": None, "titulo": ""}
            elif self.fila is None:
                return
            elif tag == "a":
                m = re.search(r"-(\d+)/[^/]*-(\d+)$",
                              a.get("href", "").rstrip("/"))
                if m and int(m.group(1)) == temporada:
                    self.fila["numero"] = int(m.group(2))
            elif tag == "span" and "18px" in a.get("style", ""):
                self.en_titulo = True
            elif tag == "br" and self.en_titulo:
                self.fila["titulo"] += " "

        def handle_endtag(self, tag):
            if tag == "tr" and self.fila is not None:
                if self.fila["numero"] is not None:
                    self.filas.append(self.fila)
                self.fila, self.en_titulo = None, False
            elif tag == "span":
                self.en_titulo = False

        def handle_data(self, data):
            if self.fila is not None and self.en_titulo:
                self.fila["titulo"] += data

    p = Listado()
    p.feed(html_texto)
    return [(f["numero"], limpiar(f["titulo"])) for f in p.filas]


def main():
    global pausa, refrescar
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--pausa", type=float, default=1.5,
                    help="segundos entre peticiones (defecto 1.5)")
    ap.add_argument("--refrescar", action="store_true",
                    help="ignorar la cache y volver a pedir los listados")
    args = ap.parse_args()
    pausa, refrescar = args.pausa, args.refrescar
    if not shutil.which("curl"):
        sys.exit("hace falta curl")
    CACHE.mkdir(parents=True, exist_ok=True)

    idiomas, conteos, diferencias, notas = {}, {}, [], []
    nombres_temporada = {}
    fuera_latin1 = {}
    for codigo, (nombre, patron_ash, patron_liko) in IDIOMAS.items():
        patrones = {"ash": patron_ash, "liko": patron_liko}
        idiomas[codigo], conteos[codigo] = {}, {}
        nombres_temporada[codigo] = {}
        chars = collections.Counter()
        titulos_con_char = collections.Counter()
        ejemplo_char = {}
        total = 0
        for serie, n_temporadas in TEMPORADAS.items():
            idiomas[codigo][serie], conteos[codigo][serie] = {}, {}
            nombres_temporada[codigo][serie] = {}
            for n in range(1, n_temporadas + 1):
                ruta = patrones[serie].format(n=n)
                url = "https://pkproject.net/" + urllib.parse.quote(ruta)
                texto = pedir(url, CACHE / f"{codigo}-{serie}-{n}.html")
                if texto is None:
                    filas = []
                    notas.append(f"{codigo} {serie} T{n}: listado 404 "
                                 f"({ruta})")
                else:
                    filas = parsear_listado(texto, n)
                    nombre_temp = nombre_temporada(texto)
                    nombres_temporada[codigo][serie][str(n)] = nombre_temp
                    if not nombre_temp:
                        notas.append(f"{codigo} {serie} T{n}: sin nombre "
                                     "de temporada en el h1")
                    if not filas:
                        notas.append(f"{codigo} {serie} T{n}: listado sin "
                                     f"filas parseables ({ruta})")
                numeros = [num for num, _ in filas]
                if numeros != list(range(1, len(filas) + 1)):
                    notas.append(f"{codigo} {serie} T{n}: numeros del "
                                 f"listado no correlativos 1..{len(filas)}: "
                                 f"{numeros}")
                vacios = [num for num, t in filas if not t]
                if vacios:
                    notas.append(f"{codigo} {serie} T{n}: titulos vacios en "
                                 f"capitulos {vacios}")
                titulos = [t for _, t in filas]
                idiomas[codigo][serie][str(n)] = titulos
                conteos[codigo][serie][str(n)] = len(titulos)
                total += len(titulos)
                latino = CONTEO_LATINO[serie][n - 1]
                if len(titulos) != latino:
                    diferencias.append({
                        "idioma": codigo, "serie": serie, "temporada": n,
                        "conteo": len(titulos), "conteo_latino": latino})
                for t in titulos:
                    for c in set(t):
                        if ord(c) > 0xFF:
                            titulos_con_char[c] += 1
                            ejemplo_char.setdefault(c, t)
                    for c in t:
                        if ord(c) > 0xFF:
                            chars[c] += 1
        fuera_latin1[codigo] = [
            {"caracter": c, "codigo": f"U+{ord(c):04X}", "veces": veces,
             "titulos": titulos_con_char[c], "ejemplo": ejemplo_char[c]}
            for c, veces in chars.most_common()]
        ash = sum(conteos[codigo]["ash"].values())
        liko = sum(conteos[codigo]["liko"].values())
        n_temp = sum(1 for serie in nombres_temporada[codigo].values()
                     for v in serie.values() if v)
        print(f"{codigo:6} {nombre:12} ash {ash}/1236  liko {liko}/136  "
              f"total {total}  temporadas {n_temp}/28")

    datos = {
        "generado": datetime.datetime.now(
            zoneinfo.ZoneInfo("America/Mexico_City")).date().isoformat(),
        "fuente": ("pkproject.net, listados por temporada de cada seccion "
                   "por idioma (banderas en cada listado); sin seccion "
                   "japonesa de listados: el titulo japones solo esta en "
                   "la ficha de cada capitulo"),
        "patrones": {c: {"ash": p[1], "liko": p[2]}
                     for c, p in IDIOMAS.items()},
        "idiomas": idiomas,
        "nombres_temporada": nombres_temporada,
        "conteos": conteos,
        "diferencias_conteo_latino": diferencias,
        "notas": notas,
        "caracteres_fuera_latin1": fuera_latin1,
    }
    SALIDA.write_text(json.dumps(datos, ensure_ascii=False, indent=1) + "\n",
                      encoding="utf-8")
    print(f"\n{SALIDA.name}: {SALIDA.stat().st_size} B, "
          f"{peticiones} peticiones (resto cache)")
    print(f"diferencias de conteo vs latino: {len(diferencias)}")
    for d in diferencias:
        print(f"  {d['idioma']} {d['serie']} T{d['temporada']}: "
              f"{d['conteo']} vs latino {d['conteo_latino']}")
    for nota in notas:
        print(f"  nota: {nota}")
    print("caracteres fuera de Latin-1 por idioma:")
    for codigo, lista in fuera_latin1.items():
        resumen = ", ".join(f"{e['caracter']} {e['codigo']} x{e['veces']} "
                            f"({e['titulos']} titulos)" for e in lista)
        print(f"  {codigo}: {resumen or 'ninguno'}")


if __name__ == "__main__":
    main()
