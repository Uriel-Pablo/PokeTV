#!/usr/bin/env python3
"""Prerasteriza una TTF libre del sistema en un atlas bitmap embebido.

Genera src/fuente.h: 3 tamanos (20/26/34 px) con los glifos Latin-1
imprimibles completos (U+0020-U+007E y U+00A0-U+00FF: minusculas,
a e i o u con acento, ene, u con dieresis, signos de apertura, etc.),
alfa cuantizada a 4 bits por pixel (2 pixeles por byte) y metricas por
glifo (posicion en el atlas, ancho/alto, avance y offsets). Sin
freetype en tiempo de ejecucion: en la consola solo se dibuja el atlas
con SDL_Renderer (textura o tramos; ver la API documentada en el
propio fuente.h generado).

Uso:
    python3 tools/generar_fuente.py [--fuente RUTA.ttf]
                                    [--tamanos 20,26,34]
                                    [--salida src/fuente.h]

Sin --fuente busca, en este orden, DejaVu Sans, Liberation Sans y
Noto Sans en /usr/share/fonts. Requiere Pillow (PIL); si fontTools
esta disponible verifica que la TTF tenga todos los glifos Latin-1.
"""
import argparse
import math
import pathlib
import sys

from PIL import Image, ImageDraw, ImageFont

ROOT = pathlib.Path(__file__).resolve().parent.parent

CANDIDATAS = [
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
    "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
]
LICENCIAS = {
    "DejaVuSans.ttf": "DejaVu (licencia permisiva tipo Bitstream Vera)",
    "LiberationSans-Regular.ttf": "Liberation (SIL Open Font License)",
    "NotoSans-Regular.ttf": "Noto (SIL Open Font License)",
}
# Latin-1 imprimible completo: ASCII imprimible + suplemento Latin-1.
CODEPOINTS = list(range(0x20, 0x7F)) + list(range(0xA0, 0x100))
# Cuantizacion alfa 8 -> 4 bits con redondeo.
A4 = bytes((a * 15 + 127) // 255 for a in range(256))


def buscar_fuente(explicita):
    if explicita:
        p = pathlib.Path(explicita)
        if not p.is_file():
            sys.exit(f"fuente no encontrada: {p}")
        return p
    for cand in CANDIDATAS:
        if pathlib.Path(cand).is_file():
            return pathlib.Path(cand)
    # Ultimo recurso: cualquier TTF con esos nombres bajo /usr/share/fonts.
    for patron in ("DejaVuSans.ttf", "LiberationSans-Regular.ttf",
                   "NotoSans-Regular.ttf"):
        hits = sorted(pathlib.Path("/usr/share/fonts").rglob(patron))
        if hits:
            return hits[0]
    sys.exit("ninguna TTF libre encontrada en /usr/share/fonts "
             "(DejaVu Sans / Liberation Sans / Noto Sans); usa --fuente")


def verificar_cobertura(ruta):
    """Falla si la TTF no tiene algun glifo Latin-1 (si hay fontTools)."""
    try:
        from fontTools.ttLib import TTFont
    except ImportError:
        print("aviso: sin fontTools, no se verifica la cobertura Latin-1")
        return
    cmap = TTFont(str(ruta), fontNumber=0, lazy=True).getBestCmap()
    faltan = [cp for cp in CODEPOINTS if cp not in cmap]
    if faltan:
        sys.exit("la fuente no tiene estos glifos Latin-1: "
                 + ", ".join(f"U+{cp:04X}" for cp in faltan))


def rasterizar(ruta, px):
    """Devuelve (ascenso, descenso, [glifo...]) en orden CODEPOINTS.

    Cada glifo: dict con w, h, avance, dx, dy y alfa4 (bytes de
    niveles 0-15, fila a fila, sin empaquetar). dx/dy son el offset
    de la tinta respecto al origen de pluma (pen x, borde superior
    de la linea = parte alta del ascender); la linea base queda en
    y + ascenso y la siguiente linea en y + ascenso + descenso.
    """
    font = ImageFont.truetype(str(ruta), px)
    ascenso, descenso = font.getmetrics()
    margen = px  # holgura para tinta fuera de la caja nominal
    glifos = []
    for cp in CODEPOINTS:
        ch = chr(cp)
        avance = int(round(font.getlength(ch)))
        ancho = avance + 2 * margen + 4
        alto = ascenso + descenso + 2 * margen
        img = Image.new("L", (ancho, alto), 0)
        # anchor "la": x = origen de pluma, y = parte alta del ascender.
        ImageDraw.Draw(img).text((margen, margen), ch, font=font,
                                 fill=255, anchor="la")
        caja = img.getbbox()  # tinta real; None en espacio/NBSP
        if caja is None:
            glifos.append(dict(cp=cp, w=0, h=0, avance=avance,
                               dx=0, dy=0, alfa4=b""))
            continue
        tinta = img.crop(caja)
        glifos.append(dict(
            cp=cp, w=tinta.width, h=tinta.height, avance=avance,
            dx=caja[0] - margen, dy=caja[1] - margen,
            alfa4=tinta.tobytes().translate(A4)))
    return ascenso, descenso, glifos


def empaquetar(glifos):
    """Shelf packing con 1 px de separacion; elige el ancho (256/512)
    que da el atlas potencia-de-2 de menor area. Rellena x/y en cada
    glifo y devuelve (ancho, alto, alfa4_empaquetada)."""
    orden = sorted((g for g in glifos if g["w"]),
                   key=lambda g: (-g["h"], -g["w"], g["cp"]))
    mejor = None
    for ancho in (256, 512):
        x = y = alto_fila = 0
        pos = {}
        for g in orden:
            if x + g["w"] > ancho:
                x, y, alto_fila = 0, y + alto_fila + 1, 0
            pos[g["cp"]] = (x, y)
            x += g["w"] + 1
            alto_fila = max(alto_fila, g["h"])
        usado = y + alto_fila
        alto = max(64, 1 << math.ceil(math.log2(max(usado, 1))))
        if mejor is None or ancho * alto < mejor[0] * mejor[1]:
            mejor = (ancho, alto, pos)
    ancho, alto, pos = mejor
    niveles = bytearray(ancho * alto)  # un nivel 0-15 por pixel
    for g in glifos:
        if not g["w"]:
            g["x"] = g["y"] = 0
            continue
        g["x"], g["y"] = pos[g["cp"]]
        for fila in range(g["h"]):
            ini = (g["y"] + fila) * ancho + g["x"]
            niveles[ini:ini + g["w"]] = \
                g["alfa4"][fila * g["w"]:(fila + 1) * g["w"]]
    # 2 pixeles por byte: pixel par en el nibble alto, impar en el bajo.
    alfa4 = bytes((niveles[i] << 4) | niveles[i + 1]
                  for i in range(0, len(niveles), 2))
    return ancho, alto, alfa4


def lineas_alfa4(datos):
    """Literal C de cadena con escapes \\xNN, 32 bytes por linea."""
    out = []
    for i in range(0, len(datos), 32):
        trozo = "".join(f"\\x{b:02x}" for b in datos[i:i + 32])
        out.append(f'    "{trozo}"')
    return out


DOC = """\
/* fuente.h - atlas bitmap prerasterizado, generado por
 * tools/generar_fuente.py desde {fuente} ({familia}, {licencia}).
 * NO editar a mano; regenerar con: python3 tools/generar_fuente.py
 *
 * Tamanos: {tamanos} px, pensados para la pantalla 1024x768
 * (20 = descripcion/cuerpo, 26 = lista/titulos, 34 = encabezado).
 * Glifos: Latin-1 imprimible completo, {nglifos} por tamano:
 * U+0020-U+007E y U+00A0-U+00FF (minusculas, vocales acentuadas,
 * ene, u con dieresis, signos de apertura, puntuacion, digitos).
 * Sin freetype en ejecucion: esto es solo datos + 3 ayudantes.
 *
 * Formato del atlas (uno por tamano, ver struct fuente_tamano):
 * - alfa4: alfa de 4 bits por pixel, 2 pixeles por byte, fila a
 *   fila sobre atlas_ancho x atlas_alto. Para el pixel (x,y):
 *     i = y*atlas_ancho + x;  byte = alfa4[i >> 1];
 *     nivel = (i & 1) ? (byte & 15) : (byte >> 4);  alfa = nivel*17
 * - glifos[]: metricas indexadas por fuente_indice(codepoint).
 *   x,y,w,h = rectangulo de tinta en el atlas (w=h=0 en espacio).
 *   avance = lo que avanza la pluma tras el glifo (sin kerning).
 *   dx,dy = offset de la tinta desde el origen de pluma: se dibuja
 *   en (pen_x + dx, y_linea + dy), donde y_linea es el borde
 *   superior de la linea; la linea base es y_linea + ascenso y la
 *   siguiente linea y_linea + alto_linea.
 * - El texto de entrada es UTF-8: fuente_siguiente_utf8() lo
 *   decodifica y fuente_glifo() da el glifo ('?' si el codepoint
 *   no es Latin-1, p. ej. guion largo o emoji; interceptar '\\n' y
 *   '\\t' antes, no son glifos). fuente_ancho_utf8() mide en px
 *   sumando avances (incluye espacios finales: recortar si se
 *   centra texto con espacios al final).
 *
 * Como dibujar con SDL_Renderer (main.c carga SDL por dlopen):
 *
 * 1) Textura, recomendado: una por tamano, creada una vez.
 *    Simbolos extra a cargar: SDL_CreateTexture, SDL_UpdateTexture,
 *    SDL_SetTextureBlendMode, SDL_SetTextureColorMod, SDL_RenderCopy,
 *    SDL_DestroyTexture. Constantes: SDL_TEXTUREACCESS_STATIC=0,
 *    SDL_BLENDMODE_BLEND=1,
 *    SDL_PIXELFORMAT_ABGR8888=0x16762004u (bytes R,G,B,A en LE).
 *    Expandir alfa4 a RGBA blanco en un buffer temporal W*H*4
 *    (R=G=B=255, A=nivel*17), crear la textura, SDL_UpdateTexture
 *    con pitch W*4, liberar el buffer y fijar blend mode BLEND.
 *    Por texto: SDL_SetTextureColorMod(tex,R,G,B) y por glifo
 *      src = {{g->x, g->y, g->w, g->h}}
 *      dst = {{pen_x + g->dx, y_linea + g->dy, g->w, g->h}}
 *      SDL_RenderCopy(r, tex, &src, &dst);  pen_x += g->avance;
 *    (saltar el RenderCopy si g->w==0). El color sale del color mod,
 *    asi que una sola textura sirve para todos los colores.
 *
 * 2) Tramos sin textura, con lo que main.c ya carga
 *    (SDL_RenderFillRect + SDL_SetRenderDrawColor) mas
 *    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND) una vez:
 *    por glifo y fila del atlas, agrupar pixeles seguidos del mismo
 *    nivel > 0 y hacer un FillRect de 1 px de alto por tramo con
 *    SDL_SetRenderDrawColor(r,R,G,B,nivel*17), en
 *    (pen_x + g->dx + col, y_linea + g->dy + fila). Ojo: son miles
 *    de llamadas por linea (medido: ~2000-6000 segun tamano y largo,
 *    el antialias fragmenta los tramos), asi que esto es solo una
 *    reserva si no se quiere cargar SDL_RenderCopy; para la UI de
 *    verdad, textura. Restaurar color y blend mode al terminar.
 */
"""


def generar(ruta_fuente, tamanos, salida):
    verificar_cobertura(ruta_fuente)
    familia = ImageFont.truetype(str(ruta_fuente), 20).getname()
    licencia = LICENCIAS.get(ruta_fuente.name,
                             "fuente libre del sistema; revisar su licencia")
    datos = []
    for px in tamanos:
        ascenso, descenso, glifos = rasterizar(ruta_fuente, px)
        ancho, alto, alfa4 = empaquetar(glifos)
        datos.append(dict(px=px, ascenso=ascenso, descenso=descenso,
                          glifos=glifos, ancho=ancho, alto=alto,
                          alfa4=alfa4))
        assert all(0 <= g["avance"] < 256 and g["w"] < 256 and g["h"] < 256
                   and -128 <= g["dx"] < 128 and -128 <= g["dy"] < 128
                   for g in glifos)

    out = [DOC.format(fuente=ruta_fuente.name,
                      familia=" ".join(familia), licencia=licencia,
                      tamanos="/".join(map(str, tamanos)),
                      nglifos=len(CODEPOINTS))]
    out.append("#ifndef FUENTE_H\n#define FUENTE_H\n")
    out.append("#include <stdint.h>\n")
    out.append(f"#define FUENTE_N_TAMANOS {len(tamanos)}")
    out.append(f"#define FUENTE_N_GLIFOS {len(CODEPOINTS)}")
    for i, px in enumerate(tamanos):
        out.append(f"#define FUENTE_TAM_{px} {i} /* indice en fuente_tamanos */")
    out.append("""
struct fuente_glifo {
    uint16_t x, y;   /* esquina de la tinta en el atlas */
    uint8_t w, h;    /* tamano de la tinta (0 en espacio/NBSP) */
    uint8_t avance;  /* avance de pluma tras el glifo, en px */
    int8_t dx, dy;   /* offset de la tinta desde el origen de pluma */
};
struct fuente_tamano {
    uint8_t px;            /* tamano nominal de la TTF */
    uint16_t atlas_ancho, atlas_alto;
    uint8_t alto_linea;    /* ascenso + descenso */
    uint8_t ascenso, descenso;
    const unsigned char *alfa4;        /* atlas_ancho*atlas_alto/2 bytes */
    const struct fuente_glifo *glifos; /* FUENTE_N_GLIFOS entradas */
};
""")
    for d in datos:
        px = d["px"]
        out.append(f"/* {px} px: atlas {d['ancho']}x{d['alto']}, "
                   f"alfa4 {len(d['alfa4'])} bytes, ascenso {d['ascenso']}, "
                   f"descenso {d['descenso']} */")
        out.append(f"static const unsigned char fuente_alfa_{px}[] =")
        out.extend(lineas_alfa4(d["alfa4"]))
        out[-1] += ";"
        out.append(f"static const struct fuente_glifo fuente_glifos_{px}"
                   f"[FUENTE_N_GLIFOS] = {{")
        filas = [f"{{{g['x']},{g['y']},{g['w']},{g['h']},"
                 f"{g['avance']},{g['dx']},{g['dy']}}}" for g in d["glifos"]]
        for i in range(0, len(filas), 4):
            out.append("    " + ",".join(filas[i:i + 4]) + ",")
        out.append("};\n")
    out.append("static const struct fuente_tamano "
               "fuente_tamanos[FUENTE_N_TAMANOS] = {")
    for d in datos:
        out.append(f"    {{{d['px']}, {d['ancho']}, {d['alto']}, "
                   f"{d['ascenso'] + d['descenso']}, {d['ascenso']}, "
                   f"{d['descenso']}, fuente_alfa_{d['px']}, "
                   f"fuente_glifos_{d['px']}}},")
    out.append("};\n")
    out.append("""\
/* Indice en glifos[] de un codepoint Latin-1 imprimible, o -1. */
static inline int fuente_indice(int cp) {
    if (cp >= 0x20 && cp <= 0x7E) return cp - 0x20;
    if (cp >= 0xA0 && cp <= 0xFF) return 95 + (cp - 0xA0);
    return -1;
}
/* Glifo de un codepoint; '?' si no es Latin-1 imprimible. */
static inline const struct fuente_glifo *fuente_glifo(int tam, int cp) {
    int i = fuente_indice(cp);
    if (i < 0) i = fuente_indice('?');
    return &fuente_tamanos[tam].glifos[i];
}
/* Siguiente codepoint UTF-8 de *s (avanza el puntero); 0 al final.
 * Byte invalido: devuelve '?' y consume 1 byte. */
static inline int fuente_siguiente_utf8(const char **s) {
    const unsigned char *p = (const unsigned char *)*s;
    int cp, extra;
    if (!*p) return 0;
    if (*p < 0x80) { *s += 1; return *p; }
    if ((*p & 0xE0) == 0xC0) { cp = *p & 0x1F; extra = 1; }
    else if ((*p & 0xF0) == 0xE0) { cp = *p & 0x0F; extra = 2; }
    else if ((*p & 0xF8) == 0xF0) { cp = *p & 0x07; extra = 3; }
    else { *s += 1; return '?'; }
    for (int i = 1; i <= extra; i++) {
        if ((p[i] & 0xC0) != 0x80) { *s += 1; return '?'; }
        cp = (cp << 6) | (p[i] & 0x3F);
    }
    *s += extra + 1;
    return cp;
}
/* Ancho en px de un texto UTF-8 de una linea (suma de avances). */
static inline int fuente_ancho_utf8(int tam, const char *s) {
    int ancho = 0, cp;
    while ((cp = fuente_siguiente_utf8(&s)) != 0)
        ancho += fuente_glifo(tam, cp)->avance;
    return ancho;
}

#endif /* FUENTE_H */""")
    texto = "\n".join(out) + "\n"
    salida.parent.mkdir(parents=True, exist_ok=True)
    salida.write_text(texto)

    # Informe: peso del header y memoria estimada en ejecucion.
    alfa_total = sum(len(d["alfa4"]) for d in datos)
    glifos_bytes = len(CODEPOINTS) * len(datos) * 10  # sizeof con padding
    print(f"fuente: {ruta_fuente} ({' '.join(familia)}, {licencia})")
    for d in datos:
        print(f"  {d['px']} px: atlas {d['ancho']}x{d['alto']}, "
              f"alfa4 {len(d['alfa4'])} B, alto_linea "
              f"{d['ascenso'] + d['descenso']} (asc {d['ascenso']} + "
              f"desc {d['descenso']}), textura RGBA expandida "
              f"{d['ancho'] * d['alto'] * 4} B")
    print(f"glifos por tamano: {len(CODEPOINTS)} "
          f"(U+0020-U+007E + U+00A0-U+00FF)")
    print(f"header: {salida} ({len(texto.encode())} B)")
    print(f"memoria estimada: datos embebidos {alfa_total + glifos_bytes} B "
          f"(alfa4 {alfa_total} B + metricas ~{glifos_bytes} B); "
          f"texturas RGBA si se crean los {len(datos)} tamanos: "
          f"{sum(d['ancho'] * d['alto'] * 4 for d in datos)} B en GPU/RAM")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--fuente", help="ruta a la TTF (defecto: buscar "
                    "DejaVu Sans / Liberation Sans / Noto Sans)")
    ap.add_argument("--tamanos", default="20,26,34",
                    help="tamanos en px separados por comas (defecto 20,26,34)")
    ap.add_argument("--salida", default=str(ROOT / "src" / "fuente.h"),
                    help="header de salida (defecto src/fuente.h)")
    args = ap.parse_args()
    tamanos = [int(t) for t in args.tamanos.split(",") if t.strip()]
    if not tamanos or any(t < 8 or t > 96 for t in tamanos):
        sys.exit("--tamanos: lista de px entre 8 y 96, p. ej. 20,26,34")
    generar(buscar_fuente(args.fuente), tamanos, pathlib.Path(args.salida))


if __name__ == "__main__":
    main()
