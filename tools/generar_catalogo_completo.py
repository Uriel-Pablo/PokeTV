#!/usr/bin/env python3
"""Base de datos adelantada PokeTV: Ash T01-T25 + Horizons (Liko) T01-T03.

No toca la app. Genera catalogo-completo.json y CATALOGO-COMPLETO.md.

Fuentes, peticiones amables (UA propio, pausa, cache en tools/.cache/completo):
  - Listados Pokemon Project por temporada (titulo latino + descripcion):
      Ash:     /episodios/latino/serie-ash/temporada-N   (N=11..25 nuevas;
               T01-T10 salen de catalogo-descripciones.json ya verificado)
      Horizons:/episodios/latino/serie-liko/temporada-N  (N=1..3)
  - Descripcion de temporada pokemon.com/el (latino):
    Ash /dibujos-animados/temporadas/N (N=11..25 nuevas; T01-T10 de
    referencias/descripciones-temporadas.json; 26+ devuelve 404) y
    Horizons /dibujos-animados/horizontes/N (N=1..3, verificado 2026-12-27).
  - Muestreo de patron de reproduccion, solo primer y ultimo capitulo de
    cada temporada nueva (HEAD, sin descargar video):
      Ash HLS:  /descargas/stream/serie-ash/tNN/eNN/tNN_eNN.master.m3u8
      Liko MP4: /descargas/epis/serie-liko/tNN/tNN_eNN.es-la.mp4
    Resultados cacheados en muestreo.json; repetir no genera trafico.
"""
import html as htmlmod
import json
import pathlib
import re
import shutil
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
CACHE = ROOT / "tools" / ".cache" / "completo"
UA = "PokeTV-BananaOS catalogo completo; uso personal"
PAUSA = 2.0
RE_CENSURA = re.compile(r"censurad|no se emiti|no fue emitido|fuera de jap[oó]n", re.I)
peticiones = 0


def pedir(url, destino, permitir_404=False):
    """GET con cache. Devuelve texto o None si 404 permitido."""
    global peticiones
    if destino.exists():
        return destino.read_text(encoding="utf-8", errors="ignore")
    if peticiones:
        time.sleep(PAUSA)
    peticiones += 1
    r = subprocess.run(
        ["curl", "-sS", "--compressed", "--max-time", "30", "-A", UA,
         "-H", "Accept: text/html", "-w", "\n%{http_code}", url],
        capture_output=True)
    salida = r.stdout.decode("utf-8", errors="ignore")
    cuerpo, _, codigo = salida.rpartition("\n")
    if codigo.strip() == "404" and permitir_404:
        destino.parent.mkdir(parents=True, exist_ok=True)
        destino.write_text("", encoding="utf-8")
        return None
    if r.returncode or codigo.strip() != "200":
        sys.exit(f"fallo {codigo.strip()} en {url}: {r.stderr.decode()[:200]}")
    destino.parent.mkdir(parents=True, exist_ok=True)
    destino.write_text(cuerpo, encoding="utf-8")
    return cuerpo


def limpiar(t):
    return " ".join(htmlmod.unescape(t).split())


def nombre_temporada(html_texto):
    m = re.search(r"<title[^>]*>Temporada \d+:\s*(.*?)\s*-\s*Serie de", html_texto)
    return limpiar(m.group(1)) if m else None


def parsear_listado(html_texto, temporada):
    """Mismo formato que generar_descripciones.py: filas con enlace,
    span 18px titulo y small>p descripcion."""
    import html.parser

    class Listado(html.parser.HTMLParser):
        def __init__(self):
            super().__init__(convert_charrefs=True)
            self.filas, self.fila, self.captura, self.en_small = [], None, None, False

        def handle_starttag(self, tag, attrs):
            a = dict(attrs)
            if tag == "tr":
                self.fila = {"numero": None, "titulo": "", "descripcion": ""}
            elif self.fila is None:
                return
            elif tag == "a":
                m = re.search(r"/temporada-(\d+)/episodio-(\d+)", a.get("href", ""))
                if m and int(m.group(1)) == temporada:
                    self.fila["numero"] = int(m.group(2))
            elif tag == "span" and "18px" in a.get("style", ""):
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

    p = Listado()
    p.feed(html_texto)
    filas = [{"numero": f["numero"], "titulo": limpiar(f["titulo"]),
              "descripcion": limpiar(f["descripcion"])} for f in p.filas]
    filas.sort(key=lambda e: e["numero"])
    return filas


def descripcion_pokemon_com(n, ruta="temporadas", cache_prefijo="pokemon-temporada"):
    texto = pedir(
        f"https://www.pokemon.com/el/dibujos-animados/{ruta}/{n}",
        CACHE / f"{cache_prefijo}-{n}.html", permitir_404=True)
    if not texto:
        return None
    cuerpo = re.sub(r"<script.*?</script>", " ", texto, flags=re.S | re.I)
    cuerpo = re.sub(r"<style.*?</style>", " ", cuerpo, flags=re.S | re.I)
    plano = limpiar(re.sub("<[^>]+>", " ", cuerpo))
    m = re.search(rf"TEMPORADA {n}\s+(.*?)\s+Dónde ver los episodios", plano)
    return m.group(1).strip() if m else None


def muestrear(url, cache):
    """HEAD cacheado: devuelve codigo HTTP."""
    global peticiones
    if url in cache:
        return cache[url]
    if peticiones:
        time.sleep(1.0)
    peticiones += 1
    r = subprocess.run(
        ["curl", "-sS", "-I", "--max-time", "30", "-A", UA,
         "-o", "/dev/null", "-w", "%{http_code}", url],
        capture_output=True, text=True)
    codigo = int(r.stdout.strip() or 0)
    cache[url] = codigo
    (CACHE / "muestreo.json").write_text(
        json.dumps(cache, indent=1), encoding="utf-8")
    return codigo


def excepciones(episodios):
    ex = {"japones": [], "sin_descripcion": [], "nota_censura": []}
    for e in episodios:
        if any(ord(c) > 0x2FFF for c in e["titulo"]):
            ex["japones"].append(e["numero"])
        if not e["descripcion"]:
            ex["sin_descripcion"].append(e["numero"])
        elif RE_CENSURA.search(e["descripcion"]):
            ex["nota_censura"].append(e["numero"])
    return ex


def main():
    if not shutil.which("curl"):
        sys.exit("hace falta curl")
    CACHE.mkdir(parents=True, exist_ok=True)
    cache_muestreo = {}
    if (CACHE / "muestreo.json").exists():
        cache_muestreo = json.loads((CACHE / "muestreo.json").read_text())

    series = []

    # --- Ash T01-T10 desde datos ya verificados ---
    desc_t = json.loads((ROOT / "referencias" / "descripciones-temporadas.json")
                        .read_text(encoding="utf-8"))
    eps_1_10 = json.loads((ROOT / "catalogo-descripciones.json")
                          .read_text(encoding="utf-8"))
    nombres_1_10 = {1: "¡Atrápalos ya!", 2: "Aventuras en las Islas Naranja",
                    3: "Los Viajes Johto", 4: "Los Campeones de la Liga Johto",
                    5: "La Búsqueda del Maestro", 6: "Fuerza Máxima",
                    7: "Reto Máximo", 8: "Batalla Avanzada",
                    9: "Batalla de la Frontera", 10: "Diamante y Perla"}
    temporadas_ash = []
    for n in range(1, 11):
        eps = [{"numero": e["numero"], "titulo": e["titulo"],
                "descripcion": e["descripcion"]}
               for e in eps_1_10 if e["temporada"] == n]
        temporadas_ash.append({
            "temporada": n, "nombre": nombres_1_10[n],
            "descripcion_temporada": desc_t.get(str(n)),
            "conteo": len(eps), "episodios": eps,
            "excepciones": excepciones(eps),
            "muestreo": {"patron": "hls", "nota": "verificado hasta T10 (catalogo-4x3.md)"}})

    # --- Ash T11-T25 + Horizons T01-T03 desde listados ---
    def temporada_nueva(serie, slug, n, con_desc_pokemon):
        html_texto = pedir(
            f"https://pkproject.net/episodios/latino/{slug}/temporada-{n}",
            CACHE / f"{serie}-temporada-{n}.html")
        eps = parsear_listado(html_texto, n)
        numeros = [e["numero"] for e in eps]
        correlativo = numeros == list(range(1, len(eps) + 1))
        if serie == "ash":
            # T11+ no usa el HLS de T01-T10 (404 muestreado): la ficha de
            # T11E01 sirve MP4 directo es-la y subtitulos .vtt en
            # /descargas/stream/serie-ash/tNN/eNN/ch/es-la.vtt
            patron = "https://pkproject.net/descargas/epis/serie-ash/t{nn:02d}/t{nn:02d}_e{ee:02d}.es-la.mp4"
            tipo = "mp4-es-la"
        else:
            patron = "https://pkproject.net/descargas/epis/serie-liko/t{nn:02d}/t{nn:02d}_e{ee:02d}.es-la.mp4"
            tipo = "mp4-es-la"
        muestras = {}
        if eps:
            for etiqueta, ee in (("primero", eps[0]["numero"]),
                                 ("ultimo", eps[-1]["numero"])):
                url = patron.format(nn=n, ee=ee)
                muestras[etiqueta] = {"episodio": ee, "url": url,
                                      "http": muestrear(url, cache_muestreo)}
        return {
            "temporada": n, "nombre": nombre_temporada(html_texto),
            "descripcion_temporada": (descripcion_pokemon_com(n)
                                      if con_desc_pokemon else
                                      descripcion_pokemon_com(
                                          n, "horizontes", "pokemon-horizontes")),
            **({} if con_desc_pokemon else {
                "descripcion_temporada_fuente":
                f"https://www.pokemon.com/el/dibujos-animados/horizontes/{n}"}),
            "conteo": len(eps), "correlativo": correlativo,
            "episodios": eps, "excepciones": excepciones(eps),
            "muestreo": {"patron": tipo, "muestras": muestras}}

    for n in range(11, 26):
        t = temporada_nueva("ash", "serie-ash", n, True)
        temporadas_ash.append(t)
        print(f"Ash T{n:02d} {t['nombre']!r}: {t['conteo']} caps, "
              f"desc_temp={'si' if t['descripcion_temporada'] else 'NO'}, "
              f"muestreo={[m['http'] for m in t['muestreo']['muestras'].values()]}")
    series.append({"serie": "ash", "nombre": "Serie de Ash",
                   "temporadas": temporadas_ash})

    temporadas_liko = []
    for n in range(1, 4):
        t = temporada_nueva("liko", "serie-liko", n, False)
        temporadas_liko.append(t)
        print(f"Horizons T{n:02d} {t['nombre']!r}: {t['conteo']} caps, "
              f"muestreo={[m['http'] for m in t['muestreo']['muestras'].values()]}")
    series.append({"serie": "liko", "nombre": "Horizontes Pokémon (Serie de Liko)",
                   "temporadas": temporadas_liko})

    datos = {"generado": "2026-12-27", "fuentes": [
        "pkproject.net listados latino por temporada",
        "pokemon.com/el descripciones de temporada Ash",
        "pokemon.com/el descripciones de temporada Horizons "
        "(/dibujos-animados/horizontes/N)"],
        "series": series}
    ruta = ROOT / "catalogo-completo.json"
    ruta.write_text(json.dumps(datos, ensure_ascii=False, indent=1) + "\n",
                    encoding="utf-8")

    # --- Reporte ---
    lineas = ["# Catálogo completo adelantado — PokeTV", "",
              "Generado el 2026-12-27 sin tocar la app. Datos en "
              "`catalogo-completo.json` (script: "
              "`tools/generar_catalogo_completo.py`, caché en "
              "`tools/.cache/completo/`).", ""]
    for s in series:
        total = sum(t["conteo"] for t in s["temporadas"])
        con_desc = sum(1 for t in s["temporadas"] for e in t["episodios"]
                       if e["descripcion"])
        lineas += [f"## {s['nombre']}: {len(s['temporadas'])} temporadas, "
                   f"{total} capítulos, {con_desc} con descripción", "",
                   "| Temp. | Nombre | Caps | Desc. temporada | Muestreo primero/último | Excepciones |",
                   "|---|---|---|---|---|---|"]
        for t in s["temporadas"]:
            m = t["muestreo"].get("muestras")
            muestreo = ("/".join(str(x["http"]) for x in m.values())
                        if m else t["muestreo"]["nota"])
            ex = t["excepciones"]
            def rangos(nums):
                if not nums:
                    return ""
                grupos, ini, prev = [], nums[0], nums[0]
                for x in nums[1:] + [None]:
                    if x is None or x != prev + 1:
                        grupos.append(str(ini) if ini == prev else f"{ini}-{prev}")
                        ini = x
                    prev = x
                return ",".join(grupos)

            partes = []
            if ex["japones"]:
                partes.append("japonés: " + rangos(ex["japones"]))
            if ex["nota_censura"]:
                partes.append("censura: " + rangos(ex["nota_censura"]))
            if ex["sin_descripcion"]:
                partes.append("sin desc.: " + rangos(ex["sin_descripcion"]))
            if t.get("correlativo") is False:
                partes.append("NUMERACIÓN NO CORRELATIVA")
            lineas.append(
                f"| T{t['temporada']:02d} | {t['nombre']} | {t['conteo']} | "
                f"{'sí' if t['descripcion_temporada'] else 'NO'} | {muestreo} | "
                f"{'; '.join(partes) or '—'} |")
        lineas.append("")
    lineas += ["## Huecos y qué falta", "",
               "- Patrón de reproducción muestreado solo primer/último capítulo "
               "de cada temporada nueva (HEAD); no es barrido completo.",
               "- MP4 es-la verificado por metadatos el 2026-12-27 (tabla "
               "completa en la sección manual de verificación de este "
               "archivo; ojo: regenerar con este script la borra): "
               "T11 640x480, T17/T19 y Horizons 1280x720, "
               "T25 640x360, H.264+AAC, una sola pista de audio y sin "
               "subtítulos dentro del MP4.",
               "- Descripciones de temporada de Horizons: cerradas el "
               "2026-12-27 desde pokemon.com/el/dibujos-animados/horizontes/N.",
               "- Carátulas Ash S25 y Horizons ya en referencias/caratulas/ "
               "(Ash hasta S24; S25 sin carátula en el set aportado).",
               "- Especiales/películas fuera, como hasta ahora.", ""]
    (ROOT / "CATALOGO-COMPLETO.md").write_text("\n".join(lineas), encoding="utf-8")
    print(f"catalogo-completo.json: {ruta.stat().st_size} bytes")
    print(f"peticiones de red esta ejecucion: {peticiones}")


if __name__ == "__main__":
    main()
