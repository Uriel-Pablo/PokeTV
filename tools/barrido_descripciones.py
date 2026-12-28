#!/usr/bin/env python3
"""Barrido descripciones de capitulo Ash T12-T25 desde pokemon.com/el.

Empareja por titulo normalizado (sin acentos/puntuacion) contra los
listados de temporada ya cacheados en tools/.cache/completo/, con la
temporada como desempate (misma o adyacente, por el corrimiento
T17/T18 y titulos repetidos entre temporadas lejanas). Nunca por numero.
Descarga la ficha de cada capitulo emparejado con pausa amable y cache
reanudable en tools/.cache/descripciones-capitulos/; la descripcion sale
del meta description. Actualiza catalogo-completo.json al terminar o al
parar por bloqueo. Sin tocar la app.
"""
import collections
import html as htmlmod
import json
import pathlib
import re
import subprocess
import sys
import time
import unicodedata

ROOT = pathlib.Path(__file__).resolve().parent.parent
CACHE_TEMP = ROOT / "tools" / ".cache" / "completo"
CACHE_EP = ROOT / "tools" / ".cache" / "descripciones-capitulos"
UA = "PokeTV-BananaOS catalogo; uso personal"
PAUSA = 1.2


def norm(t):
    t = unicodedata.normalize("NFKD", t.lower())
    t = "".join(c for c in t if not unicodedata.combining(c))
    return re.sub(r"[^a-z0-9]+", " ", t).strip()


def pool_titulos():
    pool = collections.defaultdict(list)
    for n in range(12, 26):
        h = (CACHE_TEMP / f"pokemon-temporada-{n}.html").read_text(
            encoding="utf-8", errors="ignore")
        for href, titulo in re.findall(
                r'href="(/el/dibujos-animados/temporadas/\d+/episodio-[^"]+)"'
                r'.*?<span class="el-title episode">(.*?)</span>', h, re.S):
            titulo = htmlmod.unescape(re.sub("<[^>]+>", "", titulo)).strip()
            pool[norm(titulo)].append((n, titulo, href))
    return pool


def pedir(href):
    destino = CACHE_EP / (href.strip("/").replace("/", "_") + ".html")
    if destino.exists() and destino.stat().st_size:
        return destino.read_text(encoding="utf-8", errors="ignore"), False
    r = subprocess.run(
        ["curl", "-sS", "--compressed", "--max-time", "30", "-A", UA,
         "-H", "Accept: text/html", "-w", "\n%{http_code}",
         "https://www.pokemon.com" + href],
        capture_output=True)
    salida = r.stdout.decode("utf-8", errors="ignore")
    cuerpo, _, codigo = salida.rpartition("\n")
    if r.returncode or codigo.strip() != "200":
        raise RuntimeError(f"HTTP {codigo.strip()} en {href}: "
                           f"{r.stderr.decode()[:200]}")
    destino.parent.mkdir(parents=True, exist_ok=True)
    destino.write_text(cuerpo, encoding="utf-8")
    return cuerpo, True


def descripcion_de(html_texto):
    m = re.search(r'<meta name="description" content="(.*?)"\s*/>',
                  html_texto, re.S)
    if not m:
        return ""
    return " ".join(htmlmod.unescape(m.group(1)).split())


def main():
    cat_path = ROOT / "catalogo-completo.json"
    cat = json.loads(cat_path.read_text(encoding="utf-8"))
    ash = next(s for s in cat["series"] if s["serie"] == "ash")
    pool = pool_titulos()

    trabajo = []  # (temporada, episodio, href)
    for t in ash["temporadas"]:
        if not 12 <= t["temporada"] <= 25:
            continue
        for e in t["episodios"]:
            if e.get("descripcion"):
                continue
            cands = [x for x in pool.get(norm(e["titulo"]), [])
                     if abs(x[0] - t["temporada"]) <= 1]
            if cands:
                cands.sort(key=lambda x: abs(x[0] - t["temporada"]))
                trabajo.append((t["temporada"], e, cands[0][2]))
    print(f"emparejados por titulo: {len(trabajo)}", flush=True)

    hechas = nuevas = 0
    try:
        for temp, e, href in trabajo:
            html_texto, nueva = pedir(href)
            desc = descripcion_de(html_texto)
            if desc:
                e["descripcion"] = desc
                hechas += 1
            if nueva:
                nuevas += 1
                time.sleep(PAUSA)
            if (hechas + nuevas) % 50 == 0:
                print(f"  {hechas} descripciones, {nuevas} peticiones",
                      flush=True)
                cat_path.write_text(json.dumps(cat, ensure_ascii=False,
                                               indent=1), encoding="utf-8")
    except RuntimeError as err:
        print(f"PARADA: {err}", flush=True)
        print(f"avance parcial guardado: {hechas} descripciones", flush=True)
        cat_path.write_text(json.dumps(cat, ensure_ascii=False, indent=1),
                            encoding="utf-8")
        sys.exit(2)

    fuente = "pokemon.com/el fichas por capitulo (descripcion, T12-T25)"
    if fuente not in cat["fuentes"]:
        cat["fuentes"].append(fuente)
    cat_path.write_text(json.dumps(cat, ensure_ascii=False, indent=1),
                        encoding="utf-8")
    print(f"listo: {hechas} descripciones nuevas, {nuevas} peticiones",
          flush=True)
    for t in ash["temporadas"]:
        if 12 <= t["temporada"] <= 25:
            con = sum(1 for e in t["episodios"] if e.get("descripcion"))
            sin = [e["numero"] for e in t["episodios"]
                   if not e.get("descripcion")]
            print(f"T{t['temporada']:02d}: {con}/{t['conteo']} con "
                  f"descripcion; sin: {sin}")


if __name__ == "__main__":
    main()
