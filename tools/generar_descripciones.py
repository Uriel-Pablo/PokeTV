#!/usr/bin/env python3
"""Extrae las descripciones latino T01-T10 de Pokemon Project y genera
catalogo-descripciones.json (temporada, numero, titulo, descripcion),
que es la entrada T01-T10 de tools/generar_catalogo_completo.py.

0.43: ya no genera la cabecera C de la era T01-T10 (sustituida por
src/catalogo_completo.h en la 0.42); ejecutarlo no resucita
archivos muertos en src/.

Fuente (una pagina por temporada, 10 peticiones en total):
  https://pkproject.net/episodios/latino/serie-ash/temporada-N   (N=1..10)

Amabilidad con el servidor: User-Agent propio e identificable, pausa entre
peticiones (2 s por defecto) y cache HTML en tools/.cache/ (ignorada por
git): si la pagina ya esta en cache no se vuelve a pedir, asi que repetir
la ejecucion no genera trafico. --refrescar fuerza la re-descarga de las 10.
Solo se reintenta una vez, tras una pausa larga, si la conexion se corta a
mitad de descarga; si aun asi falla, se aborta y al relanzar se reanuda
desde la cache (nunca se cachea una pagina parcial). La descarga usa curl
si esta disponible: en este entorno urllib recibe la conexion cortada a
mitad de pagina (IncompleteRead de Cloudflare) y curl la baja completa,
con el mismo User-Agent; sin curl se cae a urllib.

Verificacion antes de escribir nada:
  - conteos por temporada 83/35/41/52/65/40/52/54/47/52 = 521 y numeros
    correlativos 1..N en cada temporada;
  - correspondencia capitulo a capitulo contra catalogo-4x3.json: el titulo
    normalizado (minusculas, sin acentos ni puntuacion) debe coincidir,
    salvo los capitulos con titulo japones (censurados), que se listan;
  - descripciones vacias y notas de censura se listan como excepciones
    (la nota de censura del listado se conserva tal cual como descripcion;
    si el listado no trae descripcion, queda cadena vacia).

Codificacion: UTF-8 en el JSON. Latin-1 no sirve: los titulos japoneses
(kana) y signos como ’ “ ” … que trae el listado no existen en Latin-1,
y transliterarlos perderia el titulo real.
"""
import argparse
import gzip
import html.parser
import http.client
import json
import pathlib
import re
import shutil
import subprocess
import sys
import time
import unicodedata
import urllib.request

ROOT = pathlib.Path(__file__).resolve().parent.parent
URL_BASE = "https://pkproject.net/episodios/latino/serie-ash/temporada-{n}"
USER_AGENT = ("PokeTV-BananaOS/0.24 (+catalogo descripciones; "
              "uso personal; 10 paginas)")
ESPERADOS = [83, 35, 41, 52, 65, 40, 52, 54, 47, 52]  # T01..T10 = 521
# Variantes de titulo conocidas frente a catalogo-4x3.json (mismo capitulo,
# redaccion distinta en el listado latino). (temporada, numero): motivo.
EXCEPCIONES_TITULO = {}
RE_CENSURA = re.compile(
    r"censurad|no se emiti|no fue emitido|fuera de jap[oó]n", re.IGNORECASE)
RE_EPISODIO = re.compile(r"/temporada-(\d+)/episodio-(\d+)(?:[/?#]|$)")


def pedir_pagina(url):
    """Una peticion GET con nuestro User-Agent; devuelve los bytes del HTML."""
    if shutil.which("curl"):
        resultado = subprocess.run(
            ["curl", "-sS", "--fail", "--compressed", "--max-time", "30",
             "-A", USER_AGENT, "-H", "Accept: text/html", url],
            capture_output=True, check=True)
        return resultado.stdout
    peticion = urllib.request.Request(
        url, headers={"User-Agent": USER_AGENT, "Accept": "text/html",
                      "Accept-Encoding": "gzip"})
    with urllib.request.urlopen(peticion, timeout=30) as respuesta:
        datos = respuesta.read()
        if respuesta.headers.get("Content-Encoding") == "gzip":
            datos = gzip.decompress(datos)
        return datos


def descargar(temporada, cache_dir, refrescar, pausa):
    """Devuelve (html, desde_cache). Solo pide la pagina si no hay cache."""
    destino = cache_dir / f"temporada-{temporada}.html"
    if destino.exists() and not refrescar:
        texto = destino.read_text(encoding="utf-8")
        if "real-table" not in texto:
            sys.exit(f"cache corrupta: {destino} (borrala o usa --refrescar)")
        return texto, True
    datos = None
    for intento in (1, 2):
        try:
            datos = pedir_pagina(URL_BASE.format(n=temporada))
            break
        except (http.client.IncompleteRead, ConnectionError, TimeoutError,
                subprocess.CalledProcessError) as e:
            if intento == 2:
                sys.exit(f"T{temporada:02d}: descarga cortada dos veces ({e}); "
                         "relanza para reanudar desde la cache")
            print(f"T{temporada:02d}: descarga cortada ({e}); "
                  f"un reintento en {max(pausa, 5):.0f} s", file=sys.stderr)
            time.sleep(max(pausa, 5))
    texto = datos.decode("utf-8")  # la pagina declara charset=UTF-8
    if "real-table" not in texto:
        sys.exit(f"T{temporada:02d}: la pagina no trae la tabla de episodios")
    cache_dir.mkdir(parents=True, exist_ok=True)
    temporal = destino.with_suffix(".html.tmp")
    temporal.write_bytes(datos)
    temporal.replace(destino)  # escritura atomica de la cache
    return texto, False


class Listado(html.parser.HTMLParser):
    """Filas <tr> del listado: enlace episodio-N, <span> titulo y
    <small><p> descripcion (puede faltar). El resto de la pagina se ignora."""

    def __init__(self, temporada):
        super().__init__(convert_charrefs=True)
        self.temporada = temporada
        self.filas = []
        self.fila = None      # dict de la fila en curso
        self.captura = None   # 'titulo' | 'descripcion' | None
        self.en_small = False

    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        if tag == "tr":
            self.fila = {"numero": None, "titulo": "", "descripcion": ""}
        elif self.fila is None:
            return
        elif tag == "a":
            m = RE_EPISODIO.search(attrs.get("href", ""))
            if m and int(m.group(1)) == self.temporada:
                numero = int(m.group(2))
                if self.fila["numero"] not in (None, numero):
                    sys.exit(f"T{self.temporada:02d}: fila con dos episodios "
                             f"{self.fila['numero']} y {numero}")
                self.fila["numero"] = numero
        elif tag == "span" and "18px" in attrs.get("style", ""):
            self.captura = "titulo"
        elif tag == "small":
            self.en_small = True
        elif tag == "p" and self.en_small:
            self.captura = "descripcion"
        elif tag == "br" and self.captura:
            self.fila[self.captura] += " "

    def handle_endtag(self, tag):
        if tag == "tr" and self.fila is not None:
            if self.fila["numero"] is not None:
                self.filas.append(self.fila)
            self.fila, self.captura, self.en_small = None, None, False
        elif tag == "span" and self.captura == "titulo":
            self.captura = None
        elif tag == "p" and self.captura == "descripcion":
            self.captura = None
        elif tag == "small":
            self.en_small = False

    def handle_data(self, data):
        if self.fila is not None and self.captura:
            self.fila[self.captura] += data


def limpiar(texto):
    return " ".join(texto.split())  # colapsa saltos/espacios, conserva acentos


def es_japones(titulo):
    return any(ord(c) > 0x2FFF for c in titulo)  # kana/kanji (titulo japones)


def normalizar(titulo):
    """Para comparar titulos: minusculas, sin acentos ni puntuacion."""
    t = (titulo.replace("’", "'").replace("‘", "'")
               .replace("“", '"').replace("”", '"').replace("…", "..."))
    t = unicodedata.normalize("NFKD", t)
    t = "".join(c for c in t if not unicodedata.combining(c)).casefold()
    return " ".join(re.sub(r"[^a-z0-9]+", " ", t).split())


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--refrescar", action="store_true",
                    help="re-descarga las 10 paginas aunque haya cache")
    ap.add_argument("--pausa", type=float, default=2.0,
                    help="segundos entre peticiones (defecto: 2)")
    ap.add_argument("--cache-dir", type=pathlib.Path,
                    default=pathlib.Path(__file__).resolve().parent / ".cache",
                    help="directorio de cache HTML (defecto: tools/.cache)")
    args = ap.parse_args()

    episodios, descargas = [], 0
    for temporada in range(1, 11):
        pedira = args.refrescar or not \
            (args.cache_dir / f"temporada-{temporada}.html").exists()
        if descargas and pedira:
            time.sleep(args.pausa)  # pausa solo antes de pedir de verdad
        texto, desde_cache = descargar(temporada, args.cache_dir,
                                       args.refrescar, args.pausa)
        descargas += not desde_cache
        parser = Listado(temporada)
        parser.feed(texto)
        filas = [{"temporada": temporada, "numero": f["numero"],
                  "titulo": limpiar(f["titulo"]),
                  "descripcion": limpiar(f["descripcion"])}
                 for f in parser.filas]
        filas.sort(key=lambda e: e["numero"])
        esperado = ESPERADOS[temporada - 1]
        numeros = [e["numero"] for e in filas]
        if numeros != list(range(1, esperado + 1)):
            sys.exit(f"T{temporada:02d}: esperados {esperado} capitulos "
                     f"1..{esperado}, obtenidos {len(filas)}: {numeros}")
        if any(not e["titulo"] for e in filas):
            sys.exit(f"T{temporada:02d}: capitulo sin titulo en el listado")
        print(f"T{temporada:02d}: {len(filas)} capitulos "
              f"({'cache' if desde_cache else 'descargado'})")
        episodios += filas
    assert len(episodios) == 521 == sum(ESPERADOS), len(episodios)

    # Correspondencia capitulo a capitulo contra catalogo-4x3.json.
    catalogo = [e for e in json.loads((ROOT / "catalogo-4x3.json")
                                       .read_text(encoding="utf-8"))
                if e["temporada"] <= 10]
    catalogo.sort(key=lambda e: (e["temporada"], e["numero"]))
    assert len(catalogo) == 521, len(catalogo)
    japoneses, vacias, censurados, variantes, errores = [], [], [], [], []
    for ep, ref in zip(episodios, catalogo):
        clave = (ep["temporada"], ep["numero"])
        assert clave == (ref["temporada"], ref["numero"]), (clave, ref)
        etiqueta = f"T{clave[0]:02d}E{clave[1]:02d}"
        if es_japones(ep["titulo"]) or es_japones(ref["titulo"]):
            japoneses.append(etiqueta)
        elif normalizar(ep["titulo"]) != normalizar(ref["titulo"]):
            detalle = (f"{etiqueta}: listado={ep['titulo']!r} "
                       f"catalogo={ref['titulo']!r}")
            if clave in EXCEPCIONES_TITULO:
                variantes.append(detalle + f" ({EXCEPCIONES_TITULO[clave]})")
            else:
                errores.append(detalle)
        if not ep["descripcion"]:
            vacias.append(etiqueta)
        elif RE_CENSURA.search(ep["descripcion"]):
            censurados.append(etiqueta)
    if errores:
        sys.exit("titulos que no corresponden con catalogo-4x3.json:\n  "
                 + "\n  ".join(errores))

    # Salida: JSON (UTF-8, acentos literales, mismo estilo que catalogo-4x3).
    ruta_json = ROOT / "catalogo-descripciones.json"
    ruta_json.write_text(json.dumps(episodios, ensure_ascii=False, indent=1)
                         + "\n", encoding="utf-8")

    con_desc = sum(1 for e in episodios if e["descripcion"])
    print(f"total: {len(episodios)} capitulos, {con_desc} con descripcion, "
          f"{len(vacias)} vacias")
    print("conteos:", "/".join(map(str, ESPERADOS)), "= 521")
    print("japoneses (titulo no comparado):", ", ".join(japoneses) or "ninguno")
    print("nota de censura como descripcion:",
          ", ".join(censurados) or "ninguno")
    print("sin descripcion en el listado:", ", ".join(vacias) or "ninguno")
    for v in variantes:
        print("variante de titulo conocida:", v)
    print(f"{ruta_json.name}: {ruta_json.stat().st_size} bytes")
    print(f"peticiones de red: {descargas} (resto desde {args.cache_dir})")


if __name__ == "__main__":
    main()
