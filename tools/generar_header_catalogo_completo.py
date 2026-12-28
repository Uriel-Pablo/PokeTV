#!/usr/bin/env python3
"""Genera src/catalogo_completo.h desde catalogo-completo.json (0.45).

0.45: suma textos-en.json (descripciones ingles pokemon.com,
emparejadas por titulo ingles, nunca por numero) y
titulos-idiomas.json (titulos Pokemon Project por idioma).

Catalogo completo embebido y ligero: Ash 25 temporadas/1236 capitulos
+ Liko (Horizons) 3/136 = 1372 capitulos, 28 temporadas. Sin parser
ni archivo de datos en la consola; la URL se construye por patron en
src/main.c (HLS Ash T01-T10, MP4 es-la Ash T11+ y Liko).

Orden plano (indice global de capitulo, gi):
  Ash T01E01 = 0 ... Ash T25E58 = 1235, Liko T01E01 = 1236 ...
  Liko T03E47 = 1371.
Los primeros 521 coinciden con el catalogo 0.41 (Ash T01-T10), asi
que vistos.txt antiguo (521 caracteres) se lee tal cual como prefijo
del nuevo (1372) sin migracion.

Temporadas planas (gsi): Ash 0..24, Liko 25..27.
Flags por capitulo: 1 = titulo japones (solo japones/censurado, la UI
muestra "Japones (censurado)"), 2 = sin audio latino con titulo
legible (solo Ash T01E18, como en la 0.41).

Verifica antes de escribir: conteos por temporada, numeros
correlativos, descripciones de temporada presentes y el total
1236 + 136 = 1372 con 1362 descripciones de capitulo (10 japoneses
sin descripcion, ver CATALOGO-COMPLETO.md/FALTANTES.md).

Formato de textos (0.43): blob concatenado + offsets, sin tablas de
punteros. Con 2800 textos, los punteros costaban 22,4 KB de tabla y
2800 relocalizaciones (67,2 KB de .rela.dyn en el binario PIE); los
offsets (uint16 salvo descripciones de capitulo, uint32) ocupan
~8,3 KB y no relocalizan. Textos repetidos comparten offset.
"""
import json
import pathlib
import re
import unicodedata

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "catalogo-completo.json"
OUT = ROOT / "src" / "catalogo_completo.h"

# Sin audio latino pero con titulo legible (flag 2), como en 0.41.
SIN_LATINO = {("ash", 1, 18)}

# Orden fijo de idiomas de titulo (indice 2 = ingles, reserva en
# main.c). Etiquetas en su propio idioma. Sin japones: Pokemon
# Project no tiene seccion de listados en japones (verificado
# 2026-12-27, solo en la ficha de cada capitulo).
TITLE_LANGS = [
    ("es-la", "Latino"), ("es", "Castellano"), ("en", "English"),
    ("it", "Italiano"), ("de", "Deutsch"), ("fr", "Français"),
    ("nl", "Nederlands"), ("pt", "Portugués"),
]


def desc_en_corta(texto):
    """pokemon.com en ingles trae sinopsis larga multiparrafo
    (media ~966 caracteres); la lista solo muestra 2 lineas y la
    filosofia es ligera: primer parrafo, tope 300 caracteres en
    limite de palabra. El texto completo queda en textos-en.json."""
    t = texto.split("\n\n")[0].replace("\n", " ").strip()
    if len(t) > 300:
        t = t[:300].rsplit(" ", 1)[0].rstrip(",;:") + "…"
    return t


def norm(titulo):
    t = unicodedata.normalize("NFKD", titulo.lower())
    t = "".join(c for c in t if not unicodedata.combining(c))
    return re.sub(r"[^a-z0-9]+", " ", t).strip()



def cstr(texto):
    salida = []
    for c in texto:
        if c in '"\\':
            salida.append("\\" + c)
        elif ord(c) < 0x20 or ord(c) == 0x7F:
            salida.append("\\%03o" % ord(c))
        else:
            salida.append(c)
    return '"' + "".join(salida) + '"'


def blob_lines(nombre, textos, tipo_off, macro_n, accesor):
    """Blob de textos concatenados (deduplicados) + tabla de offsets."""
    unicos, offsets, visto, total = [], [], {}, 0
    for t in textos:
        if t not in visto:
            visto[t] = total
            unicos.append(t)
            total += len(t.encode("utf-8")) + 1
        offsets.append(visto[t])
    limite = 65536 if tipo_off == "uint16_t" else 1 << 32
    assert total < limite, (nombre, total, tipo_off)
    lines = [f"static const char {nombre}_BLOB[] ="]
    # Ojo: literales adyacentes se concatenan SIN terminador; el
    # \0 explicito de cada texto es el separador que cuentan los offsets.
    lines += [f'    {cstr(t)[:-1]}\\0"' for t in unicos]
    lines.append(";")
    lines.append(f"static const {tipo_off} {nombre}_OFF[{macro_n}] = {{")
    for i in range(0, len(offsets), 16):
        lines.append("    " + ",".join(map(str, offsets[i:i + 16])) + ",")
    lines.append("};")
    lines.append(f"static inline const char *{accesor}(int i) "
                 f"{{ return {nombre}_BLOB + {nombre}_OFF[i]; }}")
    return lines, total


def main():
    data = json.loads(SRC.read_text(encoding="utf-8"))
    textos_en_path = ROOT / "textos-en.json"
    textos_en = (json.loads(textos_en_path.read_text(encoding="utf-8"))
                 if textos_en_path.exists() else {"temporadas": []})
    titulos_path = ROOT / "titulos-idiomas.json"
    titulos_idiomas = (json.loads(titulos_path.read_text(encoding="utf-8"))
                       if titulos_path.exists() else {"idiomas": {}})
    series = data["series"]
    assert [s["serie"] for s in series] == ["ash", "liko"], series
    assert [len(s["temporadas"]) for s in series] == [25, 3]

    season_count, season_start = [], []
    season_names, season_descs = [], []
    season_names_en, season_descs_en = [], []
    titles, descs, flags = [], [], []
    descs_en = []
    titles_lang = {code: [] for code, _ in TITLE_LANGS}
    season_names_lang = {code: [] for code, _ in TITLE_LANGS}
    en_seasons = {(t["serie"], t["temporada"]): t
                  for t in textos_en.get("temporadas", [])}
    # Descripciones EN por titulo normalizado (temporada propia o
    # adyacente por corrimientos, como el barrido latino).
    en_desc_by_title = {}
    for t in textos_en.get("temporadas", []):
        for e in t.get("episodios", []):
            if e.get("descripcion_en"):
                en_desc_by_title.setdefault(
                    norm(e.get("titulo_en", "")), []).append(
                    (t["serie"], t["temporada"],
                     desc_en_corta(e["descripcion_en"])))
    for s in series:
        for t in s["temporadas"]:
            eps = t["episodios"]
            assert t["conteo"] == len(eps), (s["serie"], t["temporada"])
            assert [e["numero"] for e in eps] == list(range(1, len(eps) + 1))
            assert t["nombre"].strip() and t["descripcion_temporada"].strip()
            season_start.append(len(titles))
            season_count.append(len(eps))
            season_names.append(t["nombre"])
            season_descs.append(t["descripcion_temporada"])
            en_t = en_seasons.get((s["serie"], t["temporada"]), {})
            season_names_en.append(en_t.get("nombre_en", "") or "")
            for code, _ in TITLE_LANGS:
                nombre_temp = (titulos_idiomas.get("nombres_temporada", {})
                               .get(code, {}).get(s["serie"], {})
                               .get(str(t["temporada"]), ""))
                if code == "es-la" and not nombre_temp:
                    nombre_temp = t["nombre"]
                if code == "en" and not nombre_temp:
                    nombre_temp = en_t.get("nombre_en", "") or ""
                season_names_lang[code].append(nombre_temp)
            season_descs_en.append(en_t.get("descripcion_en", "") or "")
            titulos_temp = {}
            for code, _ in TITLE_LANGS:
                lista = (titulos_idiomas.get("idiomas", {})
                         .get(code, {}).get(s["serie"], {})
                         .get(str(t["temporada"]), []))
                # Solo se alinea por posicion si el conteo coincide
                # con el catalogo latino; si no, hueco (reserva
                # ingles/latino en la app) antes que cruzar mal.
                titulos_temp[code] = lista if len(lista) == len(eps) else []
                if lista and len(lista) != len(eps):
                    print(f"WARN titulos {code} {s['serie']} "
                          f"T{t['temporada']}: {len(lista)} != {len(eps)}, "
                          "temporada sin titulos en ese idioma")
            japones = set(t["excepciones"].get("japones", []))
            for e in eps:
                assert e["titulo"].strip(), (s["serie"], t["temporada"], e)
                titles.append(e["titulo"])
                descs.append(e["descripcion"])
                for code, _ in TITLE_LANGS:
                    if code == "es-la":
                        titles_lang[code].append(e["titulo"])
                    else:
                        lista = titulos_temp[code]
                        titles_lang[code].append(
                            lista[e["numero"] - 1] if lista else "")
                en_title = titles_lang["en"][-1]
                desc_en = ""
                for serie2, temp2, texto in en_desc_by_title.get(
                        norm(en_title), []):
                    if serie2 == s["serie"] and \
                            abs(temp2 - t["temporada"]) <= 1:
                        desc_en = texto
                        break
                descs_en.append(desc_en)
                if e["numero"] in japones:
                    flags.append(1)
                elif (s["serie"], t["temporada"], e["numero"]) in SIN_LATINO:
                    flags.append(2)
                else:
                    flags.append(0)
    # Alias EN verificables: dentro de una temporada, si los
    # capitulos sin emparejar (no japoneses) y las fichas EN sin
    # usar son el mismo numero, se emparejan en orden (titulos
    # variantes tipo Centre/Center). Si difieren, no se toca.
    gi = 0
    for s in series:
        for t in s["temporadas"]:
            n = len(t["episodios"])
            sin = [gi + i for i in range(n)
                   if not descs_en[gi + i] and flags[gi + i] != 1]
            usados = {norm(titles_lang["en"][gi + i])
                      for i in range(n) if descs_en[gi + i]}
            en_t = en_seasons.get((s["serie"], t["temporada"]), {})
            libres = [e for e in en_t.get("episodios", [])
                      if e.get("descripcion_en")
                      and norm(e.get("titulo_en", "")) not in usados]
            if sin and len(sin) == len(libres):
                for g, e in zip(sin, libres):
                    descs_en[g] = desc_en_corta(e["descripcion_en"])
                    print(f"alias EN {s['serie']} T{t['temporada']} "
                          f"gi={g}: {titles_lang['en'][g]!r} = "
                          f"{e['titulo_en']!r}")
            gi += n
    assert len(titles) == 1372, len(titles)
    assert sum(season_count[:25]) == 1236
    assert sum(season_count[25:]) == 136
    con_desc = sum(1 for d in descs if d)
    assert con_desc == 1362, con_desc

    lines = [
        "/* Generado por tools/generar_header_catalogo_completo.py desde",
        " * catalogo-completo.json. No editar a mano.",
        " * Ash 25 temporadas/1236 capitulos + Liko (Horizons) 3/136",
        " * = 1372 capitulos, 28 temporadas planas (gsi: Ash 0..24,",
        " * Liko 25..27). Indice global gi: Ash 0..1235, Liko",
        " * 1236..1371; los primeros 521 son Ash T01-T10 como en la",
        " * 0.41 (vistos.txt antiguo = prefijo del nuevo).",
        " * URL por patron en main.c: HLS Ash T01-T10; MP4 es-la",
        " * Ash T11+ (serie-ash) y Liko (serie-liko).",
        " * Flags: 1 = titulo japones (censurado/solo japones),",
        " * 2 = sin audio latino (Ash T01E18).",
        " * Descripciones: 1362/1372 (10 japoneses sin texto).",
        " * Textos de temporada: pokemon.com/el (atribucion en README);",
        " * titulos/descripciones de capitulo: Pokemon Project y",
        " * pokemon.com/el, ver CATALOGO-COMPLETO.md. UTF-8 literal.",
        " * Textos en blob+offsets (0.43), sin tablas de punteros:",
        " * 2800 punteros costaban 22,4 KB + 67,2 KB de relocalizaciones",
        " * en el binario; los offsets ocupan ~8,3 KB y no relocalizan.",
        " * Acceso: season_name/season_desc(gsi), ep_title_utf8/ep_desc(gi). */",
        "#include <stdint.h>",
        "#define SERIES_COUNT 2",
        "#define ASH_SEASONS 25",
        "#define LIKO_SEASONS 3",
        "#define SEASONS_TOTAL 28",
        "#define EPISODES_TOTAL 1372",
        "#define ASH_EPISODES 1236",
        "static const int SERIES_SEASONS[SERIES_COUNT] = {25, 3};",
        "static const uint16_t SEASON_COUNT[SEASONS_TOTAL] = {"
        + ",".join(map(str, season_count)) + "};",
        "static const uint16_t SEASON_START[SEASONS_TOTAL] = {"
        + ",".join(map(str, season_start)) + "};",
    ]
    blobs = {}
    for nombre, textos, tipo, macro, accesor in [
            ("SEASON_NAMES", season_names, "uint16_t",
             "SEASONS_TOTAL", "season_name"),
            ("SEASON_DESCS", season_descs, "uint16_t",
             "SEASONS_TOTAL", "season_desc")]:
        bl, total = blob_lines(nombre, textos, tipo, macro, accesor)
        lines += bl
        blobs[nombre] = total
    for nombre, textos, tipo, macro, accesor in [
            ("SEASON_NAMES_EN", season_names_en, "uint16_t",
             "SEASONS_TOTAL", "season_name_en"),
            ("SEASON_DESCS_EN", season_descs_en, "uint16_t",
             "SEASONS_TOTAL", "season_desc_en")]:
        bl, total = blob_lines(nombre, textos, tipo, macro, accesor)
        lines += bl
        blobs[nombre] = total
    lines.append("static const unsigned char EP_FLAGS[EPISODES_TOTAL] = {")
    for i in range(0, len(flags), 40):
        lines.append("    " + ",".join(map(str, flags[i:i + 40])) + ",")
    lines.append("};")
    for nombre, textos, tipo, macro, accesor in [
            ("EP_TITLES", titles, "uint16_t",
             "EPISODES_TOTAL", "ep_title_utf8"),
            ("EP_DESCS", descs, "uint32_t",
             "EPISODES_TOTAL", "ep_desc")]:
        bl, total = blob_lines(nombre, textos, tipo, macro, accesor)
        lines += bl
        blobs[nombre] = total
    bl, total = blob_lines("EP_DESCS_EN", descs_en, "uint32_t",
                           "EPISODES_TOTAL", "ep_desc_en")
    lines += bl
    blobs["EP_DESCS_EN"] = total
    # Titulos por idioma: un blob por idioma, offsets uint16 si
    # caben (uint32 si no, p.ej. kana), accesor unico por indice.
    lines.append(f"#define TITLE_LANG_COUNT {len(TITLE_LANGS)}")
    lines.append("static const char *const TITLE_LANG_CODES"
                 "[TITLE_LANG_COUNT] = {"
                 + ", ".join(cstr(c) for c, _ in TITLE_LANGS) + "};")
    lines.append("static const char *const TITLE_LANG_LABELS"
                 "[TITLE_LANG_COUNT] = {"
                 + ", ".join(cstr(l) for _, l in TITLE_LANGS) + "};")
    for i, (code, _) in enumerate(TITLE_LANGS):
        textos = titles_lang[code]
        size = sum(len(t.encode("utf-8")) + 1
                   for t in set(textos))
        tipo = "uint16_t" if size < 65536 else "uint32_t"
        bl, total = blob_lines(f"EP_TITLES_L{i}", textos, tipo,
                               "EPISODES_TOTAL", f"ep_title_l{i}")
        lines += bl
        blobs[f"EP_TITLES_{code}"] = total
    # Nombres de temporada por idioma de titulos (0.46): del h1
    # de los mismos listados Pokemon Project (cache, sin trafico
    # extra); reserva ingles en main.c si falta alguno.
    for i, (code, _) in enumerate(TITLE_LANGS):
        bl, total = blob_lines(f"SEASON_NAMES_L{i}",
                               season_names_lang[code], "uint16_t",
                               "SEASONS_TOTAL", f"season_name_l{i}")
        lines += bl
        blobs[f"SEASON_NAMES_{code}"] = total
    lines.append("static inline const char *season_name_lang(int lang, "
                 "int gsi) {")
    lines.append("    switch (lang) {")
    for i in range(len(TITLE_LANGS)):
        lines.append(f"    case {i}: return season_name_l{i}(gsi);")
    lines.append("    default: return season_name_l0(gsi);")
    lines.append("    }")
    lines.append("}")
    lines.append("static inline const char *ep_title_lang(int lang, "
                 "int gi) {")
    lines.append("    switch (lang) {")
    for i in range(len(TITLE_LANGS)):
        lines.append(f"    case {i}: return ep_title_l{i}(gi);")
    lines.append("    default: return ep_title_l0(gi);")
    lines.append("    }")
    lines.append("}")
    OUT.write_text("\n".join(lines) + "\n", encoding="utf-8")
    for code, _ in TITLE_LANGS:
        n = sum(1 for t in titles_lang[code] if t)
        n_temp = sum(1 for t in season_names_lang[code] if t)
        print(f"titulos {code}: {n}/1372, temporadas {n_temp}/28")
    print(f"descripciones EN: {sum(1 for d in descs_en if d)}/1372, "
          f"temporadas EN nombre "
          f"{sum(1 for t in season_names_en if t)}/28 desc "
          f"{sum(1 for t in season_descs_en if t)}/28")
    print(f"{OUT.name}: 28 temporadas, {len(titles)} capitulos "
          f"({con_desc} con descripcion), japoneses={flags.count(1)}, "
          f"sin latino={flags.count(2)}, {OUT.stat().st_size} bytes, "
          f"blobs={blobs}")


if __name__ == "__main__":
    main()
