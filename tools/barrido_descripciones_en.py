#!/usr/bin/env python3
"""Barrido de textos en ingles desde pokemon.com/us (region en ingles).

Rutas verificadas el 2026-12-27:
  Ash:     https://www.pokemon.com/us/animation/seasons/N   (N=1..25)
  Liko:    https://www.pokemon.com/us/animation/horizons/N  (N=1..3)

La pagina de temporada trae nombre (title), descripcion de temporada
(div.season-description) y el listado de capitulos con numero, titulo y
enlace, pero NO la descripcion de cada capitulo; por eso hace falta la
ficha de cada capitulo, igual que en el barrido latino
(tools/barrido_descripciones.py).

Descripcion de capitulo: el cuerpo visible de la ficha
(div.full-article-body, parrafos unidos con linea en blanco), no el meta
description. Motivo: las fichas de Horizons en ingles no traen meta
description, y en Ash el meta es una frase corta distinta de la sinopsis
visible; el cuerpo es la unica fuente consistente para ambas series.
Las paginas quedan cacheadas enteras, asi que el meta corto de Ash se
puede reextraer despues sin volver a pedir nada.

Salida: textos-en.json en la raiz del proyecto, con el orden y la
numeracion tal cual pokemon.com (puede omitir capitulos censurados o
solo en japones; NO se empareja con catalogo-completo.json, eso se hara
despues por titulo):

  {"temporadas": [{"serie": "ash|liko", "temporada": N,
                    "nombre_en": ..., "descripcion_en": ...,
                    "episodios": [{"titulo_en": ...,
                                   "descripcion_en": ...,
                                   "numero_pokemoncom": M}]}]}

Metodo amable: cache reanudable en tools/.cache/descripciones-en/
(reejecutar no repite peticiones), pausa entre peticiones nuevas,
User-Agent propio. Un 404 se registra como hueco y se sigue; un
302/429/503 o la pagina de interrupcion de Imperva (HTTP 200) se
reintenta con espera creciente; si persiste, o ante otro error, el
barrido para guardando el avance parcial (reejecutar reanuda desde la
cache). Sin tocar la app ni el catalogo.

Uso: python3 tools/barrido_descripciones_en.py [--solo-temporadas]
     [--pausa SEGUNDOS]
"""
import argparse
import html as htmlmod
import json
import pathlib
import re
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
CACHE = ROOT / "tools" / ".cache" / "descripciones-en"
SALIDA = ROOT / "textos-en.json"
UA = "PokeTV-BananaOS catalogo; uso personal"
BASE = "https://www.pokemon.com"

SERIES = [("ash", "seasons", range(1, 26)),
          ("liko", "horizons", range(1, 4))]

peticiones = 0
pausa = 1.2


class Parada(Exception):
    """Bloqueo o error transitorio: guardar avance y parar."""


def limpiar(fragmento):
    texto = re.sub(r"<br\s*/?>", " ", fragmento)
    texto = re.sub(r"<[^>]+>", " ", texto)
    return " ".join(htmlmod.unescape(texto).split())


def pedir(url, destino):
    """Devuelve (html, es_nueva). None si 404 (hueco registrado)."""
    global peticiones
    marca404 = destino.with_suffix(destino.suffix + ".404")
    if destino.exists() and destino.stat().st_size:
        return destino.read_text(encoding="utf-8", errors="ignore"), False
    if marca404.exists():
        return None, False
    # El CDN (Imperva) devuelve un 302 ocasional que al reintentar tras
    # una espera da 200 (visto en T21E30 y T22E51 el 2026-12-27); se
    # reintenta con espera creciente y solo se para si persiste.
    for intento in range(4):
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
        # Imperva tambien sirve su pagina de interrupcion con HTTP 200
        # ("Pardon Our Interruption", visto en Horizons T02E19/E23);
        # nunca se cachea: se trata como un 302 mas.
        if codigo == "200" and "Pardon Our Interruption" in cuerpo:
            codigo = "302-imperva"
        if codigo in ("302", "302-imperva", "429", "503") and intento < 3:
            espera = 20 * (intento + 1)
            print(f"  HTTP {codigo} en {url}; espero {espera}s y "
                  f"reintento ({intento + 1}/3)", flush=True)
            time.sleep(espera)
            continue
        break
    if r.returncode or not codigo.isdigit():
        raise Parada(f"error de red en {url}: "
                     f"{r.stderr.decode(errors='ignore')[:200]}")
    if codigo == "404":
        destino.parent.mkdir(parents=True, exist_ok=True)
        marca404.write_text(url + "\n", encoding="utf-8")
        print(f"  404 (hueco): {url}", flush=True)
        return None, True
    if codigo != "200":
        raise Parada(f"HTTP {codigo} en {url}")
    destino.parent.mkdir(parents=True, exist_ok=True)
    destino.write_text(cuerpo, encoding="utf-8")
    return cuerpo, True


def nombre_temporada(html_texto):
    m = re.search(r"<title>(.*?)</title>", html_texto, re.S)
    if not m:
        return ""
    nombre = limpiar(m.group(1))
    return re.sub(r"\s*\|\s*Pokemon\.com\s*$", "", nombre).strip()


def descripcion_temporada(html_texto):
    m = re.search(r'<div class="season-description">(.*?)'
                  r'(?:<div style=|Where to Watch)', html_texto, re.S)
    if not m:
        m = re.search(r'<div class="season-description">(.*?)</div>',
                      html_texto, re.S)
    if not m:
        return ""
    parrafos = [limpiar(p) for p in
                re.findall(r"<p[^>]*>(.*?)</p>", m.group(1), re.S)]
    return "\n\n".join(p for p in parrafos if p)


def listado_capitulos(html_texto, ruta, n):
    """[(numero, titulo, href)] en el orden de la pagina."""
    patron = (r'href="(/us/animation/' + ruta + r'/' + str(n) +
              r'/[^"]+)"[^>]*>.*?'
              r'<span class="season-info">Episode #(\d+)</span>\s*'
              r'<span class="us-title episode">(.*?)</span>')
    vistos, filas = set(), []
    for href, numero, titulo in re.findall(patron, html_texto, re.S):
        if href in vistos:
            continue
        vistos.add(href)
        filas.append((int(numero), limpiar(titulo), href))
    return filas


def datos_capitulo(html_texto):
    """(titulo, descripcion) de la ficha; '' si falta algo."""
    m = re.search(r'<h1 class="us-title">(.*?)</h1>', html_texto, re.S)
    titulo = limpiar(m.group(1)) if m else ""
    m = re.search(r'<div class="full-article-body">(.*?)</div>\s*</article>',
                  html_texto, re.S)
    if not m:
        m = re.search(r'<div class="full-article-body">(.*?)</div>',
                      html_texto, re.S)
    if not m:
        return titulo, ""
    parrafos = [limpiar(p) for p in
                re.findall(r"<p[^>]*>(.*?)</p>", m.group(1), re.S)]
    if not parrafos:  # cuerpo sin <p>: texto tal cual
        parrafos = [limpiar(m.group(1))]
    return titulo, "\n\n".join(p for p in parrafos if p)


def guardar(temporadas):
    SALIDA.write_text(json.dumps({"temporadas": temporadas},
                                 ensure_ascii=False, indent=1),
                      encoding="utf-8")


def main():
    global pausa
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--solo-temporadas", action="store_true",
                    help="solo paginas de temporada (sin fichas)")
    ap.add_argument("--pausa", type=float, default=1.2,
                    help="segundos entre peticiones nuevas (def. 1.2)")
    args = ap.parse_args()
    pausa = args.pausa
    CACHE.mkdir(parents=True, exist_ok=True)

    temporadas = []
    discrepancias = 0
    try:
        for serie, ruta, numeros in SERIES:
            for n in numeros:
                url = f"{BASE}/us/animation/{ruta}/{n}"
                html_texto, _ = pedir(
                    url, CACHE / f"{serie}-temporada-{n}.html")
                if html_texto is None:
                    temporadas.append({
                        "serie": serie, "temporada": n, "nombre_en": "",
                        "descripcion_en": "", "episodios": []})
                    print(f"{serie} T{n:02d}: 404, sin pagina", flush=True)
                    guardar(temporadas)
                    continue
                temp = {"serie": serie, "temporada": n,
                        "nombre_en": nombre_temporada(html_texto),
                        "descripcion_en": descripcion_temporada(html_texto),
                        "episodios": []}
                filas = listado_capitulos(html_texto, ruta, n)
                for numero, titulo, href in filas:
                    ep = {"titulo_en": titulo, "descripcion_en": "",
                          "numero_pokemoncom": numero}
                    if not args.solo_temporadas:
                        destino = (CACHE / "episodios" /
                                   (href.strip("/").replace("/", "_")
                                    + ".html"))
                        ficha, _ = pedir(BASE + href, destino)
                        if ficha is not None:
                            titulo_ficha, desc = datos_capitulo(ficha)
                            if titulo_ficha and titulo_ficha != titulo:
                                discrepancias += 1
                                print(f"  titulo distinto {serie} T{n:02d}"
                                      f"#{numero}: listado={titulo!r} "
                                      f"ficha={titulo_ficha!r}",
                                      flush=True)
                                ep["titulo_en"] = titulo_ficha
                            ep["descripcion_en"] = desc
                    temp["episodios"].append(ep)
                    if len(temp["episodios"]) % 50 == 0:
                        guardar(temporadas + [temp])
                temporadas.append(temp)
                guardar(temporadas)
                con = sum(1 for e in temp["episodios"]
                          if e["descripcion_en"])
                print(f"{serie} T{n:02d} {temp['nombre_en']!r}: "
                      f"{len(filas)} caps listados, {con} con descripcion, "
                      f"desc. temporada="
                      f"{'si' if temp['descripcion_en'] else 'NO'} "
                      f"({peticiones} peticiones)", flush=True)
    except Parada as err:
        guardar(temporadas)
        print(f"PARADA: {err}", flush=True)
        print(f"avance parcial guardado en {SALIDA.name}; "
              f"reejecutar reanuda desde la cache", flush=True)
        sys.exit(2)

    guardar(temporadas)
    print(f"\nlisto: {peticiones} peticiones nuevas, "
          f"{discrepancias} titulos listado/ficha distintos", flush=True)
    for serie, _, _ in SERIES:
        temps = [t for t in temporadas if t["serie"] == serie]
        con_nombre = sum(1 for t in temps if t["nombre_en"])
        con_desc_t = sum(1 for t in temps if t["descripcion_en"])
        caps = sum(len(t["episodios"]) for t in temps)
        con_desc = sum(1 for t in temps for e in t["episodios"]
                       if e["descripcion_en"])
        print(f"{serie}: {len(temps)} temporadas ({con_nombre} con nombre, "
              f"{con_desc_t} con descripcion), {caps} capitulos listados, "
              f"{con_desc} con descripcion")
        for t in temps:
            sin = [e["numero_pokemoncom"] for e in t["episodios"]
                   if not e["descripcion_en"]]
            if sin or not t["descripcion_en"] or not t["nombre_en"]:
                print(f"  T{t['temporada']:02d} huecos: "
                      f"nombre={'si' if t['nombre_en'] else 'NO'} "
                      f"desc_temp={'si' if t['descripcion_en'] else 'NO'} "
                      f"caps sin descripcion={sin}")


if __name__ == "__main__":
    main()
