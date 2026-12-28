/* PokeTV - BananaOS / RG DS Plus (version: POKETV_VERSION)
 * Catalogo completo de Pokemon Project: Ash 25 temporadas (1236
 * capitulos) y Liko/Horizons 3 (136), menu de series y rejillas por
 * serie en la pantalla inferior, bienvenida/superior de temporada
 * dibujadas en el momento arriba y reproduccion a pantalla completa
 * al elegir capitulo (HLS ~480p Ash T01-T10; MP4 es-la directo Ash
 * T11+ y Liko; panscan solo en el 4:3, sin recorte en 16:9).
 * Interfaz: fuente DejaVu Sans prerasterizada (20/26/34 px, Latin-1)
 * por textura SDL con reserva bitmap 5x7, atlas JPEG de 30 caratulas
 * en una textura (retenidos en RGB565 solo los 28 posters de
 * temporada para la superior dinamica), miniaturas de capitulo bajo
 * demanda con cache en tarjeta (EP#### Ash, EPI#### Liko), seguir
 * viendo, vistos persistentes, barra superior de notificaciones
 * en menus (wifi/reloj/bateria, nunca sobre el video) e inferior
 * de reproduccion tipo mando que se apaga tras 10 s. Iconos
 * Lucide prerasterizados offline (src/iconos.h, alfa4+RLE), papel
 * tapiz de pokeballs y guia de controles contextual abajo de la
 * superior en menus (0.53/0.54, nunca sobre el video).
 * Audio probado en hardware: ao=alsa, alsa/default en s16/48000 con
 * libasound y configuracion del sistema (banana_eq).
 * SDL2 y libmpv se cargan con dlopen en ejecucion: sin cabeceras de
 * desarrollo y el binario solo enlaza libc/libm.
 * El historial por version vive en README.md (changelog) y las
 * auditorias en AUDITORIA.md; aqui solo la arquitectura vigente.
 * 0.43: auditoria de la expansion 0.42 sin cambio de comportamiento
 * (salvo correcciones): catalogo en blob+offsets sin tablas de
 * punteros ni relocalizaciones, atlas retenido reducido a los
 * posters de temporada, logo retenido premezclado en RGB565, poda de
 * miniaturas sin re-escanear la cache y codigo/comentarios muertos
 * de la era T01-T10 fuera. Detalle y numeros en AUDITORIA.md.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>

#include "catalogo_completo.h" /* Ash 25 + Liko 3, 1372 capitulos */
#include "fuente.h" /* atlas DejaVu Sans alfa4 20/26/34, Latin-1 */
#include "iconos.h" /* atlas alfa4+RLE de iconos Lucide (0.52) */
#include "papel_tapiz.h" /* baldosa pokeball alfa4+RLE (0.53) */
/* 0.29: decodificador minimo para miniaturas (dominio publico).
 * Solo JPEG (miniaturas) y PNG (logo 0.40): el resto de formatos
 * queda fuera del binario. */
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG /* 0.40: logo de bienvenida */
#include "stb_image.h"

#define POKETV_VERSION "0.1"

static FILE *log_file;
static char log_path_buf[640] = "poke-tv.log";
static int debug_log = 0; /* produccion por defecto (0.58) */
static struct timespec t0;
static double elapsed_s(void) {
    struct timespec now; clock_gettime(CLOCK_MONOTONIC, &now);
    return (now.tv_sec - t0.tv_sec) + (now.tv_nsec - t0.tv_nsec) / 1e9;
}
#define LOG_MAX_BYTES (256L * 1024)
/* Rotacion tambien en sesion (0.58): al pasar de 256 KiB se
 * renombra a <log>.1 y se sigue en un archivo nuevo, sin esperar
 * al siguiente arranque. Se comprueba cada 64 lineas. */
static void log_rotate_if_needed(void) {
    static int lines_since_check = 0;
    if (!log_file || ++lines_since_check < 64) return;
    lines_since_check = 0;
    fflush(log_file);
    long sz = ftell(log_file);
    if (sz <= LOG_MAX_BYTES) return;
    fclose(log_file);
    char old[664];
    snprintf(old, sizeof old, "%s.1", log_path_buf);
    rename(log_path_buf, old);
    log_file = fopen(log_path_buf, "a");
    if (log_file)
        fprintf(log_file, "[%7.3f] log rotado en sesion (%ld bytes)\n",
                elapsed_s(), sz);
}
static void log_write(const char *fmt, va_list ap, int force_flush) {
    if (!log_file) return;
    fprintf(log_file, "[%7.3f] ", elapsed_s());
    vfprintf(log_file, fmt, ap); fputc('\n', log_file);
    if (force_flush) fflush(log_file);
    log_rotate_if_needed();
}
static void lg(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    /* Produccion: fflush solo en WARN/FATAL (y en debug, siempre);
     * el resto se agrupa en el buffer y sale al rotar/cerrar. */
    log_write(fmt, ap, debug_log || !strncmp(fmt, "WARN", 4) ||
              !strncmp(fmt, "FATAL", 5));
    va_end(ap);
}
/* Diagnostico detallado opt-in: POKE_TV_DEBUG=1 (0.58; antes era
 * el defecto de desarrollo y se apagaba con =0). */
static void dbg(const char *fmt, ...) {
    if (!debug_log) return;
    va_list ap; va_start(ap, fmt);
    log_write(fmt, ap, 1);
    va_end(ap);
}
static volatile sig_atomic_t got_signal = 0;
static void on_signal(int sig) { got_signal = sig; }

/* ---------- tiny 5x7 font (only glyphs we draw) ---------- */
/* r como array, no punteros: 46x7 punteros eran 322
 * relocalizaciones en el binario PIE (0.43). */
struct glyph { char c; char r[7][6]; };
static const struct glyph FONT[] = {
 {'A',{{"01110"},{"10001"},{"10001"},{"11111"},{"10001"},{"10001"},{"10001"}}},
 {'B',{{"11110"},{"10001"},{"10001"},{"11110"},{"10001"},{"10001"},{"11110"}}},
 {'C',{{"01110"},{"10001"},{"10000"},{"10000"},{"10000"},{"10001"},{"01110"}}},
 {'D',{{"11100"},{"10010"},{"10001"},{"10001"},{"10001"},{"10010"},{"11100"}}},
 {'E',{{"11111"},{"10000"},{"10000"},{"11110"},{"10000"},{"10000"},{"11111"}}},
 {'F',{{"11111"},{"10000"},{"10000"},{"11110"},{"10000"},{"10000"},{"10000"}}},
 {'G',{{"01110"},{"10001"},{"10000"},{"10111"},{"10001"},{"10001"},{"01111"}}},
 {'H',{{"10001"},{"10001"},{"10001"},{"11111"},{"10001"},{"10001"},{"10001"}}},
 {'I',{{"01110"},{"00100"},{"00100"},{"00100"},{"00100"},{"00100"},{"01110"}}},
 {'J',{{"00111"},{"00010"},{"00010"},{"00010"},{"00010"},{"10010"},{"01100"}}},
 {'K',{{"10001"},{"10010"},{"10100"},{"11000"},{"10100"},{"10010"},{"10001"}}},
 {'M',{{"10001"},{"11011"},{"10101"},{"10101"},{"10001"},{"10001"},{"10001"}}},
 {'Q',{{"01110"},{"10001"},{"10001"},{"10001"},{"10101"},{"10010"},{"01101"}}},
 {'W',{{"10001"},{"10001"},{"10001"},{"10101"},{"10101"},{"11011"},{"10001"}}},
 {'X',{{"10001"},{"01010"},{"00100"},{"00100"},{"00100"},{"01010"},{"10001"}}},
 {'Y',{{"10001"},{"10001"},{"01010"},{"00100"},{"00100"},{"00100"},{"00100"}}},
 {'L',{{"10000"},{"10000"},{"10000"},{"10000"},{"10000"},{"10000"},{"11111"}}},
 {'N',{{"10001"},{"11001"},{"10101"},{"10011"},{"10001"},{"10001"},{"10001"}}},
 {'O',{{"01110"},{"10001"},{"10001"},{"10001"},{"10001"},{"10001"},{"01110"}}},
 {'P',{{"11110"},{"10001"},{"10001"},{"11110"},{"10000"},{"10000"},{"10000"}}},
 {'R',{{"11110"},{"10001"},{"10001"},{"11110"},{"10100"},{"10010"},{"10001"}}},
 {'S',{{"01111"},{"10000"},{"10000"},{"01110"},{"00001"},{"00001"},{"11110"}}},
 {'T',{{"11111"},{"00100"},{"00100"},{"00100"},{"00100"},{"00100"},{"00100"}}},
 {'U',{{"10001"},{"10001"},{"10001"},{"10001"},{"10001"},{"10001"},{"01110"}}},
 {'V',{{"10001"},{"10001"},{"10001"},{"10001"},{"10001"},{"01010"},{"00100"}}},
 {'Z',{{"11111"},{"00001"},{"00010"},{"00100"},{"01000"},{"10000"},{"11111"}}},
 {'0',{{"01110"},{"10001"},{"10011"},{"10101"},{"11001"},{"10001"},{"01110"}}},
 {'1',{{"00100"},{"01100"},{"00100"},{"00100"},{"00100"},{"00100"},{"01110"}}},
 {'2',{{"01110"},{"10001"},{"00001"},{"00110"},{"01000"},{"10000"},{"11111"}}},
 {'3',{{"11110"},{"00001"},{"00001"},{"01110"},{"00001"},{"00001"},{"11110"}}},
 {'4',{{"00010"},{"00110"},{"01010"},{"10010"},{"11111"},{"00010"},{"00010"}}},
 {'5',{{"11111"},{"10000"},{"11110"},{"00001"},{"00001"},{"10001"},{"01110"}}},
 {'6',{{"01110"},{"10000"},{"10000"},{"11110"},{"10001"},{"10001"},{"01110"}}},
 {'7',{{"11111"},{"00001"},{"00010"},{"00100"},{"01000"},{"01000"},{"01000"}}},
 {'8',{{"01110"},{"10001"},{"10001"},{"01110"},{"10001"},{"10001"},{"01110"}}},
 {'9',{{"01110"},{"10001"},{"10001"},{"01111"},{"00001"},{"00001"},{"01110"}}},
 {':',{{"00000"},{"00100"},{"00100"},{"00000"},{"00100"},{"00100"},{"00000"}}},
 {'/',{{"00001"},{"00010"},{"00010"},{"00100"},{"01000"},{"01000"},{"10000"}}},
 {'-',{{"00000"},{"00000"},{"00000"},{"01110"},{"00000"},{"00000"},{"00000"}}},
 {'+',{{"00000"},{"00100"},{"00100"},{"01110"},{"00100"},{"00100"},{"00000"}}},
 {'.',{{"00000"},{"00000"},{"00000"},{"00000"},{"00000"},{"00110"},{"00110"}}},
 {'!',{{"00100"},{"00100"},{"00100"},{"00100"},{"00100"},{"00000"},{"00100"}}},
 {'?',{{"01110"},{"10001"},{"00001"},{"00110"},{"00100"},{"00000"},{"00100"}}},
 {'\'',{{"00100"},{"00100"},{"01000"},{"00000"},{"00000"},{"00000"},{"00000"}}},
 {'(',{{"00010"},{"00100"},{"01000"},{"01000"},{"01000"},{"00100"},{"00010"}}},
 {')',{{"01000"},{"00100"},{"00010"},{"00010"},{"00010"},{"00100"},{"01000"}}},
 {',',{{"00000"},{"00000"},{"00000"},{"00000"},{"00110"},{"00100"},{"01000"}}},
 {' ',{{"00000"},{"00000"},{"00000"},{"00000"},{"00000"},{"00000"},{"00000"}}},
 {0,{{0}}}
};

/* ---------- SDL2 minimal ABI ---------- */
typedef struct SDL_Window SDL_Window;
typedef struct SDL_Renderer SDL_Renderer;
typedef struct SDL_Texture SDL_Texture;
typedef void *SDL_GLContext;
typedef struct { int x, y, w, h; } SDL_Rect;
typedef union { uint32_t type; uint8_t raw[56]; } SDL_Event;

static int (*p_SDL_Init)(uint32_t);
static SDL_Window *(*p_SDL_CreateWindow)(const char*,int,int,int,int,uint32_t);
static SDL_GLContext (*p_SDL_GL_CreateContext)(SDL_Window*);
static int (*p_SDL_GL_MakeCurrent)(SDL_Window*, SDL_GLContext);
static void (*p_SDL_GL_SwapWindow)(SDL_Window*);
static void *(*p_SDL_GL_GetProcAddress)(const char*);
static SDL_Renderer *(*p_SDL_CreateRenderer)(SDL_Window*,int,uint32_t);
static int (*p_SDL_SetRenderDrawColor)(SDL_Renderer*,uint8_t,uint8_t,uint8_t,uint8_t);
static int (*p_SDL_RenderFillRect)(SDL_Renderer*,const SDL_Rect*);
static void (*p_SDL_RenderPresent)(SDL_Renderer*);
static int (*p_SDL_PollEvent)(SDL_Event*);
static const char *(*p_SDL_GetError)(void);
static void (*p_SDL_Delay)(uint32_t);
static void (*p_SDL_Quit)(void);
/* optional symbols (absence is not fatal): display naming + clean exit */
static int (*p_SDL_GetNumVideoDisplays)(void);
static const char *(*p_SDL_GetDisplayName)(int);
static int (*p_SDL_GL_SetAttribute)(int, int);
static void (*p_SDL_GL_DeleteContext)(SDL_GLContext);
static void (*p_SDL_DestroyRenderer)(SDL_Renderer*);
static void (*p_SDL_DestroyWindow)(SDL_Window*);
/* 0.25: atlas de fuente por textura (opcionales: sin ellos, reserva 5x7) */
static SDL_Texture *(*p_SDL_CreateTexture)(SDL_Renderer*,uint32_t,int,int,int);
static int (*p_SDL_UpdateTexture)(SDL_Texture*,const SDL_Rect*,const void*,int);
static int (*p_SDL_SetTextureBlendMode)(SDL_Texture*,int);
static int (*p_SDL_SetTextureColorMod)(SDL_Texture*,uint8_t,uint8_t,uint8_t);
static int (*p_SDL_SetRenderDrawBlendMode)(SDL_Renderer*,int);
static int (*p_SDL_RenderCopy)(SDL_Renderer*,SDL_Texture*,const SDL_Rect*,const SDL_Rect*);
static void (*p_SDL_DestroyTexture)(SDL_Texture*);

#define SDL_INIT_VIDEO 0x20u
#define SDL_WINDOW_FULLSCREEN 0x1u
#define SDL_WINDOW_OPENGL 0x2u
#define SDL_WINDOWPOS_UNDEFINED_DISPLAY(n) (0x1FFF0000u | (unsigned)(n))
#define SDL_RENDERER_SOFTWARE 0x1u
#define SDL_RENDERER_ACCELERATED 0x2u
#define SDL_GL_CONTEXT_MAJOR_VERSION 18
#define SDL_GL_CONTEXT_MINOR_VERSION 19
#define SDL_GL_CONTEXT_PROFILE_MASK 21
#define SDL_GL_CONTEXT_PROFILE_ES 0x0004
#define SDL_TEXTUREACCESS_STATIC 0
#define SDL_BLENDMODE_BLEND 1
#define SDL_PIXELFORMAT_ABGR8888 0x16762004u /* bytes R,G,B,A en LE */

static void *sym(void *h, const char *name) {
    void *p = dlsym(h, name);
    if (!p) lg("missing symbol %s: %s", name, dlerror());
    return p;
}
static void *open_lib(const char *env, const char *const *names, int lazy) {
    int mode = (lazy ? RTLD_LAZY : RTLD_NOW) | RTLD_GLOBAL;
    const char *dir = getenv(env);
    char buf[512];
    for (int i = 0; names[i]; i++) {
        if (dir && names[i][0] != '/') {
            snprintf(buf, sizeof buf, "%s/%s", dir, names[i]);
            void *h = dlopen(buf, mode);
            if (h) { dbg("loaded %s", buf); return h; }
            dbg("dlopen %s failed: %s", buf, dlerror());
        }
        void *h = dlopen(names[i], mode);
        if (h) { dbg("loaded %s", names[i]); return h; }
        dbg("dlopen %s failed: %s", names[i], dlerror());
    }
    return NULL;
}

/* ---------- libmpv minimal ABI ---------- */
typedef struct mpv_handle mpv_handle;
typedef struct mpv_render_context mpv_render_context;
typedef struct { int type; void *data; } mpv_render_param;
typedef struct { void *get_proc_address; void *get_proc_address_ctx; } mpv_opengl_init_params;
typedef struct { int fbo, w, h, internal_format; } mpv_opengl_fbo;
typedef struct { int event_id, error; uint64_t reply_userdata; void *data; } mpv_event;
typedef struct { const char *prefix, *level, *text; int log_level; } mpv_event_log_message;
typedef struct { int reason, error; } mpv_event_end_file;

static mpv_handle *(*p_mpv_create)(void);
static int (*p_mpv_initialize)(mpv_handle*);
static int (*p_mpv_set_option_string)(mpv_handle*,const char*,const char*);
static int (*p_mpv_command)(mpv_handle*,const char**);
static int (*p_mpv_set_property_string)(mpv_handle*,const char*,const char*);
static int (*p_mpv_get_property)(mpv_handle*,const char*,int,void*);
static mpv_event *(*p_mpv_wait_event)(mpv_handle*,double);
static const char *(*p_mpv_error_string)(int);
static int (*p_mpv_render_context_create)(mpv_render_context**,mpv_handle*,mpv_render_param*);
static int (*p_mpv_render_context_render)(mpv_render_context*,mpv_render_param*);
static uint64_t (*p_mpv_render_context_update)(mpv_render_context*);
static void (*p_mpv_render_context_free)(mpv_render_context*);
static void (*p_mpv_terminate_destroy)(mpv_handle*);
static int (*p_mpv_request_log_messages)(mpv_handle*, const char*);
static char *(*p_mpv_get_property_string)(mpv_handle*, const char*);
static void (*p_mpv_free)(void*);

#define MPV_FORMAT_DOUBLE 5
#define MPV_EVENT_LOG_MESSAGE 2
#define MPV_EVENT_END_FILE 7
#define MPV_EVENT_FILE_LOADED 8
#define MPV_END_FILE_REASON_EOF 0
#define MPV_END_FILE_REASON_STOP 2
#define MPV_END_FILE_REASON_QUIT 3
#define MPV_END_FILE_REASON_ERROR 4
#define MPV_END_FILE_REASON_REDIRECT 5
#define MPV_RENDER_PARAM_API_TYPE 1
#define MPV_RENDER_PARAM_OPENGL_INIT_PARAMS 2
#define MPV_RENDER_PARAM_OPENGL_FBO 3
#define MPV_RENDER_PARAM_FLIP_Y 4

static void *gl_proc(void *ctx, const char *name) {
    (void)ctx; return p_SDL_GL_GetProcAddress(name);
}

/* ---------- evdev joypad ---------- */
static int joy_fds[4];
static int joy_count = 0;
/* Rangos de ejes cacheados al abrir (0.23): axis_dir() hacia un ioctl
 * EVIOCGABS por cada evento de palanca, decenas por segundo al moverla. */
static struct { int code, min, max; } axis_range[4]; /* ABS_X/Y, HAT0X/Y */
static int axis_range_n = 0;
#define joy_fd (joy_count ? joy_fds[0] : -1)
static void open_joypad(void) {
    char path[64], name[256];
    for (int i = 0; i < 24; i++) {
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        name[0] = 0;
        if (ioctl(fd, EVIOCGNAME(sizeof name), name) >= 0)
            dbg("input %s: %s", path, name);
        if ((strcasestr(name, "joypad") || strcasestr(name, "retrogame") ||
             strcasestr(name, "gamepad")) && joy_count < 4) {
            /* Todos los nodos del mando: la palanca podria ir en otro. */
            joy_fds[joy_count++] = fd; lg("using joypad %s (%s)", path, name);
            /* Desarrollo: rangos reales de ejes para confirmar el mapeo. */
            static const int axes[] = {ABS_X, ABS_Y, ABS_HAT0X, ABS_HAT0Y};
            for (size_t a = 0; a < sizeof axes / sizeof axes[0]; a++) {
                struct input_absinfo ai;
                if (ioctl(fd, EVIOCGABS(axes[a]), &ai) < 0) continue;
                dbg("input axis code=%d min=%d max=%d flat=%d value=%d",
                    axes[a], ai.minimum, ai.maximum, ai.flat, ai.value);
                int known = 0;
                for (int k = 0; k < axis_range_n; k++)
                    if (axis_range[k].code == axes[a]) known = 1;
                if (!known && axis_range_n < 4 &&
                    ai.maximum > ai.minimum) {
                    axis_range[axis_range_n].code = axes[a];
                    axis_range[axis_range_n].min = ai.minimum;
                    axis_range[axis_range_n].max = ai.maximum;
                    axis_range_n++;
                }
            }
            continue;
        }
        close(fd);
    }
    if (!joy_count)
        lg("no joypad evdev found (SDL keyboard/touch still work)");
}

static mpv_handle *mpv;
static int paused = 0, quit = 0, loaded = 0, ended = 0;
static int load_retries = 0;
static double retry_at = -1, loaded_at = -1, last_frame_at = -1;
static long frames = 0;
static int warned_no_frame = 0, dumped_tracks_late = 0;
static const char *play_url = NULL;
static char play_url_buf[192];
/* 0.18: catalogo abajo, bienvenida arriba, reproduccion al elegir.
 * 0.42: menu de series -> rejilla de temporadas -> capitulos. */
enum { MODE_SERIES, MODE_SEASONS, MODE_EPISODES, MODE_FAVORITES,
       MODE_HISTORY, MODE_SETTINGS, MODE_INFO, MODE_PLAYING };
static int mode = MODE_SERIES;
static int sel_series = 0;             /* 0 = Ash, 1 = Liko */
/* Menu de inicio 0.50: 0/1 caratulas Ash/Liko, 2..7 tarjetas
 * Continuar/Favoritos/Historial/Aleatorio/Configuracion/Info. */
static int sel_home = 0;
static int sel_season = 0, sel_ep = 0, ep_scroll = 0;
static int cur_series = 0, cur_season = 1, cur_ep = 1;
/* Seleccion y desplazamiento de la rejilla recordados por serie:
 * volver de series a una rejilla no pierde donde estabas. */
static int grid_sel[2] = {0, 0};
static int grid_scroll[2] = {0, 0};
/* Temporada plana gsi (Ash 0..24, Liko 25..27) e indice global de
 * capitulo gi (Ash 0..1235, Liko 1236..1371) del header generado. */
static int season_gsi(int series, int season_idx) {
    return (series ? ASH_SEASONS : 0) + season_idx;
}
static int season_count(int series, int season_idx) {
    return SEASON_COUNT[season_gsi(series, season_idx)];
}
static int ep_gi(int series, int season_idx, int ep_idx) {
    return SEASON_START[season_gsi(series, season_idx)] + ep_idx;
}
static const char *series_short(int series) {
    return series ? "Liko" : "Ash";
}
/* Nombre de miniatura en la fuente: EP#### numeracion global Ash,
 * EPI#### numeracion propia de Liko (verificado 0.42: EP0522,
 * EP1236, EPI0001 y EPI0136 existen; EP1237/HZ0001 no). */
static void ep_stem(int gi, char *buf, size_t cap) {
    if (gi < ASH_EPISODES) snprintf(buf, cap, "EP%04d", gi + 1);
    else snprintf(buf, cap, "EPI%04d", gi - ASH_EPISODES + 1);
}
static int bottom_dirty = 1;
/* Rejilla de temporadas: 4 tarjetas por fila, 2 filas visibles y
 * desplazamiento por fila. Atlas caratulas.jpg 6x5 (poster 256x384
 * en el atlas, 216x324 en pantalla): indice 0 = serie Ash,
 * 1..25 = Ash S1..S25, 26 = serie Liko, 27..29 = Liko S1..S3.
 * 0.36: hueco = borde en cada eje, cierre exacto:
 *   horizontal 32 + 4*216 + 3*32 + 32 = 1024
 *   vertical   40 + 2*324 + 40 + 40   = 768
 * Fila unica (Liko, 3 temporadas o 4 con seguir viendo): centrada
 * con la misma regla margen = hueco, (1024 - n*216) / (n + 1), y
 * vertical (768 - 324) / 2 = 222 arriba y abajo.
 * Menu de inicio (0.42 caratulas; 0.50 tarjetas; 0.51 hueco
 * vertical igual): dos caratulas 272x408 centradas con margen =
 * hueco en horizontal (160 + 272 + 160 + 272 + 160 = 1024) y
 * fila de 6 tarjetas poster 152x240 con borde = hueco = 16 en
 * horizontal (16 + 6*152 + 5*16 + 16 = 1024). Vertical: hueco
 * igual arriba, entre filas y abajo, cierre exacto sin cambiar
 * tamanos: 40 + 408 + 40 + 240 + 40 = 768 (caratulas y=40,
 * tarjetas y=488; maqueta referencias/series-0.51-preview.jpg). */
#define GRID_COLS 4
#define COVER_W 256
#define COVER_H 384
#define COVER_COLS 6
#define COVER_ROWS 5
#define GRID_X 32
#define GRID_Y 40
#define GRID_GAP_X 32
#define GRID_GAP_Y 40
#define CARD_DST_W 216
#define CARD_DST_H 324
#define SERIES_CARD_W 272
#define SERIES_CARD_H 408
#define SERIES_X 160
#define SERIES_Y 40
#define HOME_CARDS_Y 488
#define SERIES_GAP_X 160
static int cover_idx_series(int series) { return series ? 26 : 0; }
static int cover_idx_season(int series, int season_idx) {
    return series ? 27 + season_idx : 1 + season_idx;
}
/* Geometria de la rejilla segun tarjetas totales (con seguir
 * viendo si toca): normal o fila unica centrada. La comparten el
 * dibujo y el tactil para que no se desalineen. */
static void grid_geom(int total, int *x0, int *y0, int *gap_x) {
    if (total <= GRID_COLS) {
        *gap_x = (1024 - total * CARD_DST_W) / (total + 1);
        *x0 = *gap_x;
        *y0 = (768 - CARD_DST_H) / 2;
    } else {
        *x0 = GRID_X; *y0 = GRID_Y; *gap_x = GRID_GAP_X;
    }
}
static SDL_Window *top_win = NULL;
static SDL_GLContext gl_ctx = NULL;
static void draw_welcome_top(void);
static void draw_season_top(int series, int season_idx);
static void top_clock_tick(void);
/* 0.32: atenuado inferior en reproduccion + vistos. */
static double last_input_at = 0;
static int bottom_is_off_or_dimmed(void);
static int wake_bottom_if_off(void);
static void bottom_screen_on(void);
static unsigned char watched[EPISODES_TOTAL];
static void mark_watched(int gi);
/* 0.44: velocidad, favoritos y audio con funcion. La velocidad se
 * recuerda entre capitulos y sesiones (6.o campo de estado.txt);
 * favoritos en favoritos.txt (mismo formato 0/1 que vistos); el
 * idioma de audio preferido se recuerda en sesion y se aplica al
 * siguiente capitulo si esa fuente lo tiene. */
static const double SPEEDS[4] = {1.0, 1.25, 1.5, 2.0};
static const char *SPEED_LABELS[4] = {"1×", "1,25×", "1,5×", "2×"};
static int speed_idx = 0;
static unsigned char favorites[EPISODES_TOTAL];
static int fav_count = 0;
static int fav_gis[EPISODES_TOTAL];
static int sel_fav = 0, fav_scroll = 0;
static int return_list_mode = 0; /* 0, MODE_FAVORITES o MODE_HISTORY */
/* Historial 0.50: ultimos 10 capitulos reproducidos, persistente
 * en historial.txt (POKE_TV_HISTORY), un gi por linea, el mas
 * reciente primero. */
#define HISTORY_MAX 10
static int hist_gis[HISTORY_MAX];
static int hist_count = 0;
static int sel_hist = 0, hist_scroll = 0;
/* Instalacion nueva / sin config (0.58): todo en ingles (app,
 * titulos, descripciones y audio preferido). Un config.txt
 * existente se respeta tal cual, clave a clave. */
static char audio_pref[8] = "en";
static char audio_label[32] = "English";
/* Idiomas de audio que la fuente puede servir en alguna parte
 * (HLS 8 pistas; MP4 Ash latino/castellano; Liko +ingles/japones).
 * El preferido se aplica si esa fuente lo tiene; si no, la mejor
 * reserva disponible y la etiqueta dice la pista real (0.58). */
static const char *AUDIO_PREFS[] = {
    "es-la", "es", "en", "it", "de", "fr", "nl", "pt", "ja",
};
#define AUDIO_PREFS_N ((int)(sizeof AUDIO_PREFS / sizeof AUDIO_PREFS[0]))
static int audio_pref_valid(const char *code) {
    for (int i = 0; i < AUDIO_PREFS_N; i++)
        if (!strcmp(AUDIO_PREFS[i], code)) return 1;
    return 0;
}
/* 0.44/0.52: la fuente no trae subtitulos reales (master HLS
 * sin pistas, MP4 sin .vtt); si algun dia los hay, este flag
 * enciende el boton y cambia captions-off por captions. */
static const int subs_available = 0;
static char cur_lang_code[8] = "en";
static int reload_paused = 0, lang_fallback_pending = 0;
/* 0.45: configuracion persistente (config.txt junto a la app,
 * POKE_TV_CONFIG). Menu accesible con el boton Anbernic de la consola
 * desde series/temporadas/capitulos/favoritos. Idiomas: app
 * espanol/ingles; titulos en los idiomas de Pokemon Project que
 * trae el header (TITLE_LANG_*); descripciones latino/ingles
 * (pokemon.com); audio preferido entre los de la fuente; apagado
 * de la inferior en reproduccion si/no; velocidad por defecto
 * (la misma que recuerda estado.txt). */
static int cfg_app_lang = 1;        /* 0 espanol, 1 english */
static int cfg_title_lang = 2;      /* indice TITLE_LANG_CODES: en */
static int cfg_desc_lang = 1;       /* 0 latino, 1 english */
static int cfg_speed_set = 0;       /* speed= presente en config */
static int cfg_panel_off = 1;       /* apagar inferior tras 10 s */
static int settings_return = MODE_SERIES;
static int sel_setting = 0;
#define SETTINGS_ROWS 6
/* Configuracion sin titulo (0.57, Uriel: solo las opciones):
 * 6 filas de 80 con hueco de 32, centradas con margen de 64
 * arriba y abajo (64 + 6*80 + 5*32 + 64 = 768). La comparten
 * dibujo y tactil. El valor va a la derecha con chevrones
 * Lucide de 32 px a los costados (antes signos < >): el derecho
 * centrado en x=920 (celda 904..936, 24 px del borde como la
 * etiqueta), el texto acaba en 896 y el izquierdo se centra
 * 24 px a la izquierda de donde empieza el valor. */
#define SETTINGS_ROW_Y0 64
#define SETTINGS_ROW_H 80
#define SETTINGS_ROW_STEP 112
#define SETTINGS_VALUE_RIGHT 896
#define SETTINGS_CHEVRON_R_CX 920
/* Info deslizable (0.57): titulo fijo y 15 lineas visibles de
 * 40 px desde y=128; con las licencias son 18, asi que se
 * desplaza con cruceta/joystick (arriba/abajo una linea,
 * izquierda/derecha o L/R una pagina) y arrastrando el dedo;
 * tocar sin arrastrar sale, como antes. Barra de desplazamiento
 * a la derecha solo si sobran lineas. */
#define INFO_LINES_VISIBLE 15
#define INFO_LINE_H 40
#define INFO_Y0 128
static int info_scroll = 0;
static int info_touch_active = 0, info_touch_moved = 0;
static float info_touch_last_y = 0, info_touch_start_y = 0;
static double info_drag_acc = 0;
/* Escritura atomica durable (0.58): temporal en el mismo
 * directorio, write completo, fsync del archivo, rename y fsync
 * del directorio. Cada paso se comprueba; si algo falla se borra
 * el temporal y el archivo anterior queda intacto. */
static int write_atomic(const char *path, const char *data,
                        size_t len, const char *what) {
    char tmp[640];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) {
        lg("WARN %s: ruta demasiado larga: %s", what, path);
        return 0;
    }
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        lg("WARN %s: no se pudo crear %s: %s", what, tmp,
           strerror(errno));
        return 0;
    }
    size_t off = 0;
    int ok = 1;
    while (off < len) {
        ssize_t w = write(fd, data + off, len - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            ok = 0; break;
        }
        if (w == 0) { ok = 0; break; }
        off += (size_t)w;
    }
    if (ok && fsync(fd) != 0) ok = 0;
    if (close(fd) != 0) ok = 0;
    if (!ok) {
        lg("WARN %s: fallo escribiendo %s: %s", what, tmp,
           strerror(errno));
        unlink(tmp);
        return 0;
    }
    if (rename(tmp, path) != 0) {
        lg("WARN %s: no se pudo renombrar %s -> %s: %s", what, tmp,
           path, strerror(errno));
        unlink(tmp);
        return 0;
    }
    /* fsync del directorio para que el rename sobreviva a un corte. */
    char dir[640];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash == dir) slash[1] = 0;
    else if (slash) *slash = 0;
    else snprintf(dir, sizeof dir, ".");
    int dfd = open(dir, O_RDONLY | O_DIRECTORY);
    if (dfd >= 0) {
        if (fsync(dfd) != 0)
            dbg("%s: fsync de directorio %s fallo: %s", what, dir,
                strerror(errno));
        close(dfd);
    }
    return 1;
}
static const char *config_path(void) {
    const char *e = getenv("POKE_TV_CONFIG");
    return e && *e ? e : "poke-tv-config.txt";
}
static void save_config(void) {
    char buf[256];
    int n = snprintf(buf, sizeof buf,
                     "app_lang=%s\ntitle_lang=%s\ndesc_lang=%s\n"
                     "audio=%s\npanel_off=%d\nspeed=%.2f\n",
                     cfg_app_lang ? "en" : "es",
                     TITLE_LANG_CODES[cfg_title_lang],
                     cfg_desc_lang ? "en" : "es-la", audio_pref,
                     cfg_panel_off, SPEEDS[speed_idx]);
    if (n < 0 || n >= (int)sizeof buf) return;
    if (write_atomic(config_path(), buf, (size_t)n, "config"))
        cfg_speed_set = 1;
    dbg("config guardada app=%s titulos=%s desc=%s audio=%s panel=%d "
        "velocidad=%s",
        cfg_app_lang ? "en" : "es", TITLE_LANG_CODES[cfg_title_lang],
        cfg_desc_lang ? "en" : "es-la", audio_pref, cfg_panel_off,
        SPEED_LABELS[speed_idx]);
}
static void load_config(void) {
    FILE *f = fopen(config_path(), "r");
    if (!f) { dbg("config: ninguna (%s), valores por defecto",
                  config_path()); return; }
    char line[128];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *val = eq + 1;
        val[strcspn(val, "\r\n")] = 0;
        if (!strcmp(line, "app_lang")) {
            if (!strcmp(val, "en")) cfg_app_lang = 1;
            else if (!strcmp(val, "es")) cfg_app_lang = 0;
            else lg("WARN config: app_lang=%s desconocido, ignorado",
                    val);
        } else if (!strcmp(line, "title_lang")) {
            int known = 0;
            for (int i = 0; i < TITLE_LANG_COUNT; i++)
                if (!strcmp(val, TITLE_LANG_CODES[i])) {
                    cfg_title_lang = i; known = 1;
                }
            if (!known)
                lg("WARN config: title_lang=%s desconocido, ignorado",
                   val);
        } else if (!strcmp(line, "desc_lang")) {
            if (!strcmp(val, "en")) cfg_desc_lang = 1;
            else if (!strcmp(val, "es-la") || !strcmp(val, "es"))
                cfg_desc_lang = 0;
            else lg("WARN config: desc_lang=%s desconocido, ignorado",
                    val);
        } else if (!strcmp(line, "audio")) {
            /* Solo codigos que la fuente puede servir (0.58): un
             * valor corrupto no debe dejar el preferido imposible. */
            if (audio_pref_valid(val)) {
                snprintf(audio_pref, sizeof audio_pref, "%s", val);
                snprintf(cur_lang_code, sizeof cur_lang_code, "%s",
                         val);
            } else
                lg("WARN config: audio=%s no valido, se conserva %s",
                   val, audio_pref);
        } else if (!strcmp(line, "panel_off"))
            cfg_panel_off = atoi(val) ? 1 : 0;
        else if (!strcmp(line, "speed")) {
            double v = atof(val);
            int known = 0;
            for (int i = 0; i < 4; i++)
                if (fabs(v - SPEEDS[i]) < 0.01) {
                    speed_idx = i; known = 1;
                }
            if (known) cfg_speed_set = 1;
            else lg("WARN config: speed=%s desconocida, ignorada",
                    val);
        }
    }
    fclose(f);
    lg("config: app=%s titulos=%s desc=%s audio=%s panel_off=%d "
       "velocidad=%s",
       cfg_app_lang ? "en" : "es", TITLE_LANG_CODES[cfg_title_lang],
       cfg_desc_lang ? "en" : "es-la", audio_pref, cfg_panel_off,
       SPEED_LABELS[speed_idx]);
}
/* Textos de la interfaz espanol/ingles (0.45). */
enum { UI_SETTINGS, UI_APP_LANG, UI_TITLE_LANG, UI_DESC_LANG,
       UI_AUDIO_PREF, UI_PANEL_OFF, UI_SPEED, UI_YES, UI_NO,
       UI_FAVORITES, UI_EPISODES, UI_CONTINUE, UI_SERIES_ASH,
       UI_SERIES_LIKO, UI_JAPANESE, UI_NO_LATINO, UI_NO_DESC,
       UI_LOADING, UI_NEXT_IN, UI_END_EP, UI_NEXT, UI_LAST_EP,
       UI_PREVIOUS, UI_WATCH_AGAIN, UI_RESUME, UI_PAUSE,
       UI_SUBTITLES, UI_NONE, UI_FAVORITE, UI_MARKED, UI_EXIT,
       UI_NEXT_BTN, UI_WATCHED, UI_HISTORY, UI_RANDOM, UI_INFO,
       UI_COUNT };
static const char *UI_TEXTS[UI_COUNT][2] = {
    {"Configuración", "Settings"},
    {"Idioma de la app", "App language"},
    {"Idioma de los títulos", "Title language"},
    {"Idioma de las descripciones", "Description language"},
    {"Audio preferido", "Preferred audio"},
    {"Apagar pantalla inferior", "Turn off bottom screen"},
    {"Velocidad", "Speed"},
    {"Sí", "Yes"}, {"No", "No"},
    {"Favoritos", "Favorites"},
    {"capítulos", "episodes"},
    {"Continuar", "Continue"},
    {"Serie de Ash", "Ash series"},
    {"Serie de Liko", "Liko series"},
    {"Japonés (censurado)", "Japanese (censored)"},
    {" (sin latino)", " (no Latino audio)"},
    {"Sin descripción disponible.", "No description available."},
    {"Cargando…", "Loading…"},
    {"Siguiente en %d… Ep. %d · %s", "Next in %d… Ep. %d · %s"},
    {"Fin del capítulo", "End of episode"},
    {"Siguiente: Ep. %d · %s", "Next: Ep. %d · %s"},
    {"Último capítulo", "Last episode"},
    {"Anterior", "Previous"},
    {"Ver otra vez", "Watch again"},
    {"Reanudar", "Resume"},
    {"Pausa", "Pause"},
    {"Subtítulos", "Subtitles"},
    {"No hay", "None"},
    {"Favorito", "Favorite"},
    {"Marcado", "Marked"},
    {"Salir", "Exit"},
    {"Siguiente", "Next"},
    {"VISTO", "WATCHED"},
    {"Historial", "History"},
    {"Aleatorio", "Random"},
    {"Info", "Info"},
};
static const char *ui(int id) { return UI_TEXTS[id][cfg_app_lang]; }
static void refresh_top_after_config(void);

static void apply_speed(void);
static void cycle_speed(void);
static void cycle_audio(void);
static void toggle_favorite(void);
static int gi_to_ep(int gi, int *series, int *season_idx, int *ep_idx);
static void start_episode(int series, int season_idx, int ep_idx);
static void start_episode_at(int series, int season_idx, int ep_idx,
                             double resume);
static void back_to_catalog(void);
/* 0.24: continuar viendo + siguiente capitulo. 0.42: con serie;
 * la tarjeta de seguir viendo vive en la rejilla de su serie. */
static int cont_series = 0;
static int cont_season = 0, cont_ep = 0;      /* 1-based, 0 = sin estado */
static double cont_pos = 0, cont_dur = 0;
static double resume_pos = 0;                  /* salto al cargar */
static int ended_eof = 0;
static double next_deadline = -1;              /* cuenta atras 10 s */
static double last_state_save = 0;
static const char *state_path(void) {
    const char *e = getenv("POKE_TV_STATE");
    return e && *e ? e : "poke-tv-estado.txt";
}
/* Estado v2 (0.42): "serie temporada capitulo pos dur" con serie
 * 0 = Ash, 1 = Liko. El formato anterior de 4 campos (sin serie,
 * Ash T01-T10) se sigue leyendo como Ash en load_state. */
static void save_state(int series, int season, int ep,
                       double pos, double dur) {
    char buf[128];
    int n = snprintf(buf, sizeof buf, "%d %d %d %.1f %.1f %d\n",
                     series, season, ep, pos, dur, speed_idx);
    if (n < 0 || n >= (int)sizeof buf) return;
    if (!write_atomic(state_path(), buf, (size_t)n, "estado"))
        return;
    cont_series = series; cont_season = season; cont_ep = ep;
    cont_pos = pos; cont_dur = dur;
    dbg("estado guardado %s T%02dE%02d pos=%.1f dur=%.1f",
        series_short(series), season, ep, pos, dur);
}
static const char *watched_path(void) {
    const char *e = getenv("POKE_TV_WATCHED");
    return e && *e ? e : "poke-tv-vistos.txt";
}
static void save_flags(const char *path, const unsigned char *flags,
                       const char *what) {
    char buf[EPISODES_TOTAL + 1];
    for (int i = 0; i < EPISODES_TOTAL; i++)
        buf[i] = flags[i] ? '1' : '0';
    buf[EPISODES_TOTAL] = '\n';
    write_atomic(path, buf, EPISODES_TOTAL + 1, what);
}
/* Lee un archivo de marcas 0/1 validando su longitud exacta
 * (0.58): solo se acepta el total del catalogo o, para vistos,
 * el legado de 521 (Ash T01-T10, prefijo exacto). Cualquier otra
 * longitud o caracter extrano = archivo corrupto: se ignora
 * entero en vez de desplazar marcas a capitulos que no son. */
static int load_flags(const char *path, unsigned char *flags,
                      int allow_legacy_521, const char *what) {
    FILE *f = fopen(path, "r");
    if (!f) { dbg("%s: ninguno (%s)", what, path); return 0; }
    static unsigned char tmp[EPISODES_TOTAL];
    memset(tmp, 0, sizeof tmp);
    int n = 0, c, bad = 0;
    while ((c = fgetc(f)) != EOF) {
        if (c == '0' || c == '1') {
            if (n < EPISODES_TOTAL) tmp[n] = (c == '1');
            n++;
        } else if (c != '\n' && c != '\r' && c != ' ' && c != '\t')
            bad = 1;
    }
    fclose(f);
    if (bad || (n != EPISODES_TOTAL &&
                !(allow_legacy_521 && n == 521))) {
        lg("WARN %s: %s con longitud %d%s, ignorado (esperado %d%s)",
           what, path, n, bad ? " y caracteres extranos" : "",
           EPISODES_TOTAL, allow_legacy_521 ? " o 521" : "");
        return 0;
    }
    memcpy(flags, tmp, EPISODES_TOTAL);
    return n;
}
static void save_watched(void) {
    save_flags(watched_path(), watched, "vistos");
}
static void load_watched(void) {
    /* El vistos.txt de la 0.41 trae 521 caracteres (Ash T01-T10):
     * son el prefijo exacto del nuevo de 1372. */
    int n = load_flags(watched_path(), watched, 1, "vistos");
    int total = 0;
    for (int i = 0; i < EPISODES_TOTAL; i++) total += watched[i];
    lg("vistos: %d/%d marcados (%d leidos)", total, EPISODES_TOTAL, n);
}
static void mark_watched(int gi) {
    if (gi < 0 || gi >= EPISODES_TOTAL || watched[gi]) return;
    watched[gi] = 1;
    save_watched();
    char stem[16]; ep_stem(gi, stem, sizeof stem);
    lg("visto: %s marcado", stem);
    bottom_dirty = 1;
}
static const char *favorites_path(void) {
    const char *e = getenv("POKE_TV_FAVORITES");
    return e && *e ? e : "poke-tv-favoritos.txt";
}
static void rebuild_favorites(void) {
    fav_count = 0;
    for (int i = 0; i < EPISODES_TOTAL; i++)
        if (favorites[i]) fav_gis[fav_count++] = i;
    if (sel_fav >= fav_count) sel_fav = fav_count ? fav_count - 1 : 0;
    if (sel_fav < 0) sel_fav = 0;
}
static void save_favorites(void) {
    save_flags(favorites_path(), favorites, "favoritos");
}
static void load_favorites(void) {
    load_flags(favorites_path(), favorites, 0, "favoritos");
    rebuild_favorites();
    lg("favoritos: %d marcados", fav_count);
}
static const char *history_path(void) {
    const char *e = getenv("POKE_TV_HISTORY");
    return e && *e ? e : "poke-tv-historial.txt";
}
static void save_history(void) {
    char buf[HISTORY_MAX * 8];
    int n = 0;
    for (int i = 0; i < hist_count; i++)
        n += snprintf(buf + n, sizeof buf - (size_t)n, "%d\n",
                      hist_gis[i]);
    write_atomic(history_path(), buf, (size_t)n, "historial");
}
static void load_history(void) {
    hist_count = 0;
    FILE *f = fopen(history_path(), "r");
    if (f) {
        int gi;
        while (hist_count < HISTORY_MAX && fscanf(f, "%d", &gi) == 1)
            if (gi >= 0 && gi < EPISODES_TOTAL)
                hist_gis[hist_count++] = gi;
        fclose(f);
    }
    lg("historial: %d capitulos", hist_count);
}
static void history_push(int gi) {
    if (gi < 0 || gi >= EPISODES_TOTAL) return;
    int at = -1;
    for (int i = 0; i < hist_count; i++)
        if (hist_gis[i] == gi) at = i;
    if (at == 0) return;
    int top = at > 0 ? at : (hist_count < HISTORY_MAX ? hist_count++
                                                      : HISTORY_MAX - 1);
    for (int i = top; i > 0; i--) hist_gis[i] = hist_gis[i - 1];
    hist_gis[0] = gi;
    sel_hist = 0; hist_scroll = 0;
    save_history();
}
static int gi_to_ep(int gi, int *series, int *season_idx, int *ep_idx) {
    if (gi < 0 || gi >= EPISODES_TOTAL) return 0;
    *series = gi >= ASH_EPISODES ? 1 : 0;
    int base = *series ? ASH_SEASONS : 0;
    for (int i = 0; i < SERIES_SEASONS[*series]; i++) {
        int gsi = base + i;
        if (gi >= SEASON_START[gsi] &&
            gi < SEASON_START[gsi] + SEASON_COUNT[gsi]) {
            *season_idx = i;
            *ep_idx = gi - SEASON_START[gsi];
            return 1;
        }
    }
    return 0;
}
static void load_state(void) {
    FILE *f = fopen(state_path(), "r");
    if (!f) { dbg("estado: ninguno (%s)", state_path()); return; }
    char line[256] = "";
    if (!fgets(line, sizeof line, f)) line[0] = 0;
    fclose(f);
    /* Contar campos como texto: con sscanf numerico el formato
     * antiguo "10 52 100.0 1200.0" se parsearia como v2 basura
     * (el 100 de 100.0 haria de capitulo). 4 campos = v1 Ash,
     * 5 campos = v2 con serie. */
    char f1[32], f2[32], f3[32], f4[32], f5[32], f6[32];
    int n = sscanf(line, "%31s %31s %31s %31s %31s %31s",
                   f1, f2, f3, f4, f5, f6);
    int series = 0, se = 0, ep = 0;
    double pos = 0, dur = 0;
    if (n == 5 || n == 6) {
        series = atoi(f1); se = atoi(f2); ep = atoi(f3);
        pos = atof(f4); dur = atof(f5);
        if (n == 6 && !cfg_speed_set) {
            /* 0.44: velocidad recordada; desde 0.58 manda speed=
             * de config.txt si esta presente. */
            int si = atoi(f6);
            if (si >= 0 && si < 4) speed_idx = si;
        }
    } else if (n == 4) {
        series = 0; se = atoi(f1); ep = atoi(f2);
        pos = atof(f3); dur = atof(f4);
    }
    if ((n == 4 || n == 5 || n == 6) && (series == 0 || series == 1) &&
        se >= 1 && se <= SERIES_SEASONS[series] && ep >= 1 &&
        ep <= season_count(series, se - 1) && pos >= 0) {
        cont_series = series; cont_season = se; cont_ep = ep;
        cont_pos = pos; cont_dur = dur;
        lg("estado: continuar %s T%02dE%02d pos=%.1f dur=%.1f%s",
           series_short(series), se, ep, pos, cont_dur,
           n == 4 ? " (formato anterior, Ash)" : "");
        /* Menu de inicio con su serie preseleccionada; seguir
         * viendo es tarjeta de ese menu (0.50). */
        sel_series = series;
        sel_home = series;
    } else lg("WARN estado invalido en %s, ignorado", state_path());
}
/* Siguiente dentro de la misma serie (cruza de temporada; al final
 * de Ash T25 o Liko T03 no hay siguiente). */
static int next_episode(int series, int season_idx, int ep_idx,
                        int *ns, int *ne) {
    if (ep_idx + 1 < season_count(series, season_idx)) {
        *ns = season_idx; *ne = ep_idx + 1; return 1;
    }
    if (season_idx + 1 < SERIES_SEASONS[series]) {
        *ns = season_idx + 1; *ne = 0; return 1;
    }
    return 0;
}
static void save_current(void) {
    if (mode != MODE_PLAYING || !loaded || ended) return;
    double pos = 0, dur = 0;
    p_mpv_get_property(mpv, "time-pos", MPV_FORMAT_DOUBLE, &pos);
    p_mpv_get_property(mpv, "duration", MPV_FORMAT_DOUBLE, &dur);
    if (dur > 0 && pos / dur > 0.90)
        mark_watched(ep_gi(cur_series, cur_season - 1, cur_ep - 1));
    if (pos > 0) save_state(cur_series, cur_season, cur_ep, pos, dur);
    last_state_save = elapsed_s();
}
static void start_continue(void) {
    if (!cont_season) return;
    int ns, ne;
    /* A <60 s del final: se considera visto, siguiente desde el inicio. */
    if (cont_dur > 0 && cont_dur - cont_pos < 60 &&
        next_episode(cont_series, cont_season - 1, cont_ep - 1, &ns, &ne)) {
        lg("continuar: %s T%02dE%02d casi al final, siguiente T%02dE%02d",
           series_short(cont_series), cont_season, cont_ep, ns + 1, ne + 1);
        start_episode_at(cont_series, ns, ne, 0);
    } else {
        lg("continuar %s T%02dE%02d desde %.1fs",
           series_short(cont_series), cont_season, cont_ep, cont_pos);
        start_episode_at(cont_series, cont_season - 1, cont_ep - 1,
                         cont_pos);
    }
}
static void start_next(void) {
    int ns, ne;
    if (!next_episode(cur_series, cur_season - 1, cur_ep - 1, &ns, &ne)) {
        lg("sin siguiente (fin de %s): al catalogo",
           series_short(cur_series));
        back_to_catalog();
        return;
    }
    lg("siguiente %s T%02dE%02d", series_short(cur_series),
       ns + 1, ne + 1);
    save_state(cur_series, ns + 1, ne + 1, 0, 0);
    start_episode_at(cur_series, ns, ne, 0);
}

static int prev_episode(int series, int season_idx, int ep_idx,
                        int *ps, int *pe) {
    if (ep_idx > 0) { *ps = season_idx; *pe = ep_idx - 1; return 1; }
    if (season_idx > 0) {
        *ps = season_idx - 1;
        *pe = season_count(series, season_idx - 1) - 1;
        return 1;
    }
    return 0;
}
static void start_prev(void) {
    int ps, pe;
    if (!prev_episode(cur_series, cur_season - 1, cur_ep - 1, &ps, &pe)) {
        /* Primer capitulo de la serie: anterior reinicia este. */
        lg("anterior: primer capitulo, reiniciar %s T%02dE%02d",
           series_short(cur_series), cur_season, cur_ep);
        start_episode_at(cur_series, cur_season - 1, cur_ep - 1, 0);
        return;
    }
    lg("anterior %s T%02dE%02d", series_short(cur_series),
       ps + 1, pe + 1);
    save_state(cur_series, ps + 1, pe + 1, 0, 0);
    start_episode_at(cur_series, ps, pe, 0);
}
static void seek_abs_fraction(double frac) {
    if (!loaded) return;
    double dur = 0;
    p_mpv_get_property(mpv, "duration", MPV_FORMAT_DOUBLE, &dur);
    if (dur <= 0) return;
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    double target = dur * frac;
    char buf[32];
    snprintf(buf, sizeof buf, "%.1f", target);
    const char *cmd[] = {"seek", buf, "absolute", NULL};
    int e = p_mpv_command(mpv, cmd);
    lg("seek tactil a %.1fs (%.0f%%) -> %s", target, frac * 100,
       e < 0 ? p_mpv_error_string(e) : "ok");
    if (e >= 0 && ended) {
        /* Saltar atras desde el fin reanuda la reproduccion. */
        ended = 0; ended_eof = 0; next_deadline = -1; paused = 0;
        p_mpv_set_property_string(mpv, "pause", "no");
    }
    bottom_dirty = 1;
}

static void log_prop(const char *name) {
    if (!p_mpv_get_property_string) return;
    char *v = p_mpv_get_property_string(mpv, name);
    lg("prop %s = %s", name, v ? v : "(null)");
    if (v && p_mpv_free) p_mpv_free(v);
}
/* Verify in the log which variant/track mpv actually picked (480p? latino?). */
static void dump_tracks(const char *when) {
    if (!debug_log) {
        char *w = p_mpv_get_property_string ? p_mpv_get_property_string(mpv, "width") : NULL;
        char *h = p_mpv_get_property_string ? p_mpv_get_property_string(mpv, "height") : NULL;
        char *lang = p_mpv_get_property_string ? p_mpv_get_property_string(mpv, "current-tracks/audio/lang") : NULL;
        lg("tracks (%s): %sx%s audio=%s", when, w ?: "?", h ?: "?", lang ?: "?");
        if (w && p_mpv_free) p_mpv_free(w);
        if (h && p_mpv_free) p_mpv_free(h);
        if (lang && p_mpv_free) p_mpv_free(lang);
        return;
    }
    lg("--- track dump (%s) ---", when);
    log_prop("width"); log_prop("height");
    log_prop("video-format"); log_prop("audio-format");
    log_prop("current-tracks/video/id"); log_prop("current-tracks/audio/id");
    log_prop("current-tracks/audio/lang"); log_prop("current-tracks/audio/title");
    log_prop("audio-device"); log_prop("ao");
    /* 0.35: sin track-list completo (varios KB de JSON por capitulo,
     * dos veces): ancho/alto/idioma ya dicen 480p y latino. */
    lg("--- end track dump ---");
}

/* Audio (proven on hardware in 0.16): ao=alsa, device alsa/default,
 * s16/48000, system libasound + system ALSA config (banana_eq route).
 * Success is detected from mpv log lines "AO: [alsa]" vs "AO: [null]". */
static int ao_ok = 0;
static double ao_next_try = -1;
static int ao_done = 0;
static void ao_note_log(const char *text) {
    if (!text) return;
    if (strstr(text, "AO: [alsa]")) ao_ok = 1;
    if (strstr(text, "AO: [null]")) ao_ok = 0;
}

static const char *end_reason_name(int r) {
    switch (r) {
        case MPV_END_FILE_REASON_EOF: return "EOF";
        case MPV_END_FILE_REASON_STOP: return "STOP";
        case MPV_END_FILE_REASON_QUIT: return "QUIT";
        case MPV_END_FILE_REASON_ERROR: return "ERROR";
        case MPV_END_FILE_REASON_REDIRECT: return "REDIRECT";
        default: return "?";
    }
}

static void toggle_pause(void) {
    paused = !paused;
    int e = p_mpv_set_property_string(mpv, "pause", paused ? "yes" : "no");
    lg("pause=%d -> %s", paused, e < 0 ? p_mpv_error_string(e) : "ok");
    save_current();
}
static void seek_rel(int secs) {
    if (!loaded) return;
    if (ended) {
        /* Como el salto tactil (seek_abs_fraction): desde el fin,
         * -10 s reanuda antes del final en vez de no hacer nada
         * (keep-open deja el seek relativo sin efecto en EOF). */
        double dur = 0, pos = 0;
        p_mpv_get_property(mpv, "duration", MPV_FORMAT_DOUBLE, &dur);
        p_mpv_get_property(mpv, "time-pos", MPV_FORMAT_DOUBLE, &pos);
        double base = ended_eof && dur > 0 ? dur : pos;
        double target = base + secs;
        if (dur <= 0 || target >= dur) {
            lg("seek %+d en el fin: sin efecto", secs);
            return;
        }
        if (target < 0) target = 0;
        char buf[32]; snprintf(buf, sizeof buf, "%.1f", target);
        const char *cmd[] = {"seek", buf, "absolute", NULL};
        int e = p_mpv_command(mpv, cmd);
        lg("seek %+d desde el fin a %.1fs -> %s", secs, target,
           e < 0 ? p_mpv_error_string(e) : "ok");
        if (e >= 0) {
            ended = 0; ended_eof = 0; next_deadline = -1; paused = 0;
            p_mpv_set_property_string(mpv, "pause", "no");
            bottom_dirty = 1;
        }
        return;
    }
    char buf[32]; snprintf(buf, sizeof buf, "%d", secs);
    const char *cmd[] = {"seek", buf, "relative", NULL};
    int e = p_mpv_command(mpv, cmd);
    lg("seek %+d -> %s", secs, e < 0 ? p_mpv_error_string(e) : "ok");
}

/* 0.44: idiomas reales de la fuente (muestreado 2026-12-27).
 * HLS Ash T01-T10: 8 pistas de audio en el master (es, en, it, de,
 * fr, nl, pt, es-la), sin pistas de subtitulos; el ch/es-la.vtt de
 * algunas temporadas son marcadores de capitulo, no subtitulos.
 * MP4 Ash T11+: latino .es-la.mp4 y castellano sin sufijo .mp4
 * (archivos distintos; .en/.ja/.it... dan 404). MP4 Liko: latino,
 * castellano sin sufijo, .en.mp4 y .ja.mp4 (206 en T01 y T03). */
struct lang_def { const char *code, *label, *suffix; };
static const struct lang_def LANGS_HLS[] = {
    {"es-la", "Latino", NULL}, {"es", "Castellano", NULL},
    {"en", "English", NULL}, {"it", "Italiano", NULL},
    {"de", "Deutsch", NULL}, {"fr", "Français", NULL},
    {"nl", "Nederlands", NULL}, {"pt", "Portugués", NULL},
};
static const struct lang_def LANGS_MP4_ASH[] = {
    {"es-la", "Latino", ".es-la"}, {"es", "Castellano", ""},
};
static const struct lang_def LANGS_MP4_LIKO[] = {
    {"es-la", "Latino", ".es-la"}, {"es", "Castellano", ""},
    {"en", "English", ".en"}, {"ja", "Japonés", ".ja"},
};
static const char *lang_label(const char *code) {
    for (unsigned i = 0; i < sizeof LANGS_HLS / sizeof LANGS_HLS[0]; i++)
        if (!strcmp(LANGS_HLS[i].code, code)) return LANGS_HLS[i].label;
    if (!strcmp(code, "ja")) return "Japonés";
    return code;
}
static int cur_is_hls(void) {
    return cur_series == 0 && cur_season <= 10;
}
static void apply_speed(void) {
    char buf[16];
    snprintf(buf, sizeof buf, "%.2f", SPEEDS[speed_idx]);
    int e = p_mpv_set_property_string(mpv, "speed", buf);
    lg("velocidad %s -> %s", SPEED_LABELS[speed_idx],
       e < 0 ? p_mpv_error_string(e) : "ok");
    bottom_dirty = 1;
}
static void cycle_speed(void) {
    speed_idx = (speed_idx + 1) % 4;
    apply_speed();
    save_config(); /* speed= en config.txt (0.58) */
    /* Persiste la velocidad en estado.txt (6.o campo). */
    if (loaded && !ended) save_current();
    else if (cont_season)
        save_state(cont_series, cont_season, cont_ep, cont_pos, cont_dur);
}
static void toggle_favorite(void) {
    int gi = ep_gi(cur_series, cur_season - 1, cur_ep - 1);
    favorites[gi] = !favorites[gi];
    rebuild_favorites();
    save_favorites();
    char stem[16]; ep_stem(gi, stem, sizeof stem);
    lg("favorito %s %s (%d en total)", stem,
       favorites[gi] ? "marcado" : "desmarcado", fav_count);
    bottom_dirty = 1;
}
/* Pistas de audio reales que mpv ve (HLS): id + codigo de idioma
 * tal cual lo declara la fuente. Codigos reales del master
 * (verificado 2026-12-28 en T01E01): es (DEFAULT=YES, la
 * primera), en, it, de, fr, nl, pt y es-la (la ultima). Ojo:
 * mpv casa alang por igualdad exacta de codigo (match_lang en
 * loadfile.c), sin prefijos: "es" no casa con la pista "es-la"
 * ni al reves, asi que el orden de alang manda. */
static int scan_audio_tracks(int ids[], char codes[][8], int max) {
    char *cnt_s = p_mpv_get_property_string(mpv, "track-list/count");
    int cnt = cnt_s ? atoi(cnt_s) : 0;
    if (cnt_s) p_mpv_free(cnt_s);
    int n = 0;
    for (int i = 0; i < cnt && n < max; i++) {
        char prop[64];
        snprintf(prop, sizeof prop, "track-list/%d/type", i);
        char *type = p_mpv_get_property_string(mpv, prop);
        int is_audio = type && !strcmp(type, "audio");
        if (type) p_mpv_free(type);
        if (!is_audio) continue;
        snprintf(prop, sizeof prop, "track-list/%d/id", i);
        char *id_s = p_mpv_get_property_string(mpv, prop);
        snprintf(prop, sizeof prop, "track-list/%d/lang", i);
        char *lang = p_mpv_get_property_string(mpv, prop);
        ids[n] = id_s ? atoi(id_s) : -1;
        snprintf(codes[n], 8, "%s", lang ? lang : "?");
        if (id_s) p_mpv_free(id_s);
        if (lang) p_mpv_free(lang);
        n++;
    }
    return n;
}
/* Tras FILE_LOADED (y de nuevo a los 3 s si algo no cuadra):
 * comprueba la pista real contra el preferido. Si el HLS trae el
 * preferido y mpv eligio otra (p. ej. un aid persistido de un
 * ciclado anterior, que en mpv gana a alang entre archivos con
 * la misma disposicion de pistas), se corrige por aid y se
 * relee. La etiqueta del boton refleja siempre el idioma real,
 * no el pedido; el log dice preferido vs real. En MP4 el idioma
 * real es la variante de archivo cargada (Ash T11+ solo tiene
 * es-la/es: un preferido "en" ahi suena latino y se dice). */
static void verify_audio_track(const char *when, int quiet_if_ok) {
    if (!mpv || !p_mpv_get_property_string) return;
    char *lang = p_mpv_get_property_string(
        mpv, "current-tracks/audio/lang");
    char real[8] = "";
    if (lang) snprintf(real, sizeof real, "%s", lang);
    if (lang) p_mpv_free(lang);
    if (cur_is_hls()) {
        int corrected = 0;
        if (strcmp(real, audio_pref)) {
            int ids[16]; char codes[16][8];
            int n = scan_audio_tracks(ids, codes, 16);
            for (int i = 0; i < n; i++) {
                if (strcmp(codes[i], audio_pref) || ids[i] < 0)
                    continue;
                char idbuf[16];
                snprintf(idbuf, sizeof idbuf, "%d", ids[i]);
                int e = p_mpv_set_property_string(mpv, "aid", idbuf);
                if (e >= 0) {
                    corrected = 1;
                    char *now = p_mpv_get_property_string(
                        mpv, "current-tracks/audio/lang");
                    if (now && now[0])
                        snprintf(real, sizeof real, "%s", now);
                    if (now) p_mpv_free(now);
                }
                break;
            }
        }
        if (real[0]) {
            snprintf(cur_lang_code, sizeof cur_lang_code, "%s", real);
            snprintf(audio_label, sizeof audio_label, "%s",
                     lang_label(real));
        }
        int ok = !strcmp(real, audio_pref);
        if (!quiet_if_ok || !ok || corrected)
            lg("audio (%s): preferido=%s real=%s (%s)%s", when,
               audio_pref, real[0] ? real : "?",
               real[0] ? lang_label(real) : "sin pista",
               corrected ? " [corregido por aid]"
                         : ok ? "" : " [la fuente no tiene el "
                                     "preferido o no se pudo]");
    } else {
        snprintf(audio_label, sizeof audio_label, "%s",
                 lang_label(cur_lang_code));
        int ok = !strcmp(cur_lang_code, audio_pref);
        if (!quiet_if_ok || !ok)
            lg("audio (%s): preferido=%s real=%s (%s) etiqueta "
               "interna=%s%s", when, audio_pref, cur_lang_code,
               lang_label(cur_lang_code), real[0] ? real : "?",
               ok ? "" : " [esta fuente no tiene el preferido]");
    }
    bottom_dirty = 1;
}
/* Recarga el capitulo actual en otro idioma MP4 en la misma
 * posicion. Si esa variante no existe para este capitulo (404),
 * el error de carga cae a latino en el manejador de END_FILE. */
static void reload_mp4_lang(const struct lang_def *lang) {
    double pos = 0;
    if (loaded) p_mpv_get_property(mpv, "time-pos",
                                   MPV_FORMAT_DOUBLE, &pos);
    snprintf(play_url_buf, sizeof play_url_buf,
             "https://pkproject.net/descargas/epis/%s/"
             "t%02d/t%02d_e%02d%s.mp4",
             cur_series ? "serie-liko" : "serie-ash",
             cur_season, cur_season, cur_ep, lang->suffix);
    play_url = play_url_buf;
    snprintf(cur_lang_code, sizeof cur_lang_code, "%s", lang->code);
    /* audio_pref no se toca aqui: la reserva a latino tras un 404
     * no debe borrar la preferencia del usuario (0.58); quien
     * cicla a proposito lo actualiza y lo guarda en cycle_audio. */
    snprintf(audio_label, sizeof audio_label, "%s", lang->label);
    resume_pos = pos;
    reload_paused = paused;
    lang_fallback_pending = strcmp(lang->code, "es-la") != 0;
    loaded = 0; ended = 0; ended_eof = 0; next_deadline = -1;
    ao_ok = 0; ao_done = 0; ao_next_try = -1;
    load_retries = 0; retry_at = -1; loaded_at = -1;
    dumped_tracks_late = 0; warned_no_frame = 0; frames = 0;
    bottom_dirty = 1;
    last_input_at = elapsed_s();
    /* aid=auto: un aid fijado ciclando HLS persiste entre
     * archivos en mpv y ganaria a alang (o dejaria el MP4, de
     * una sola pista, sin audio si ese id no existe). */
    p_mpv_set_property_string(mpv, "aid", "auto");
    const char *cmd[] = {"loadfile", play_url, NULL};
    int e = p_mpv_command(mpv, cmd);
    lg("audio MP4 -> %s en %.1fs -> %s", lang->label, pos,
       e < 0 ? p_mpv_error_string(e) : "ok");
    dbg("url %s", play_url);
}
static void cycle_audio_hls(void) {
    /* Pistas reales que mpv ve en el master HLS: se cicla entre
     * las de audio presentes, en el orden de LANGS_HLS. */
    int ids[16]; char codes[16][8];
    int n = scan_audio_tracks(ids, codes, 16);
    if (n < 2) {
        lg("audio HLS: %d pista(s), nada que ciclar", n);
        return;
    }
    int cur = 0;
    for (int i = 0; i < n; i++)
        if (!strcmp(codes[i], cur_lang_code)) cur = i;
    /* Siguiente segun el orden preferido, saltando ausentes. */
    int next = (cur + 1) % n;
    for (unsigned k = 0; k < sizeof LANGS_HLS / sizeof LANGS_HLS[0]; k++) {
        int want = -1;
        for (unsigned m = 1; m <= sizeof LANGS_HLS / sizeof LANGS_HLS[0]; m++) {
            const char *code =
                LANGS_HLS[(k + m) % (sizeof LANGS_HLS / sizeof LANGS_HLS[0])].code;
            for (int i = 0; i < n; i++)
                if (!strcmp(codes[i], code)) { want = i; break; }
            if (want >= 0) break;
        }
        if (!strcmp(LANGS_HLS[k].code, cur_lang_code) && want >= 0) {
            next = want;
            break;
        }
    }
    char idbuf[16];
    snprintf(idbuf, sizeof idbuf, "%d", ids[next]);
    int e = p_mpv_set_property_string(mpv, "aid", idbuf);
    snprintf(cur_lang_code, sizeof cur_lang_code, "%s", codes[next]);
    snprintf(audio_pref, sizeof audio_pref, "%s", codes[next]);
    snprintf(audio_label, sizeof audio_label, "%s",
             lang_label(codes[next]));
    lg("audio HLS -> %s (aid=%s) -> %s", audio_label, idbuf,
       e < 0 ? p_mpv_error_string(e) : "ok");
    bottom_dirty = 1;
}
static void cycle_audio(void) {
    if (ended) {
        lg("audio: capitulo terminado, sin ciclar");
        return;
    }
    if (!loaded) {
        lg("audio: aun cargando, sin ciclar");
        return;
    }
    if (cur_is_hls()) {
        cycle_audio_hls();
        save_config(); /* el preferido ciclado persiste (0.58) */
        return;
    }
    const struct lang_def *langs = cur_series ? LANGS_MP4_LIKO
                                              : LANGS_MP4_ASH;
    int n = cur_series ? 4 : 2, cur = 0;
    for (int i = 0; i < n; i++)
        if (!strcmp(langs[i].code, cur_lang_code)) cur = i;
    const struct lang_def *next = &langs[(cur + 1) % n];
    snprintf(audio_pref, sizeof audio_pref, "%s", next->code);
    save_config();
    reload_mp4_lang(next);
}

/* Rejilla de temporadas (0.50): solo temporadas, sin tarjetas
 * anadidas; Continuar/Favoritos viven en el menu de inicio. */
static int grid_total(int series) { return SERIES_SEASONS[series]; }
static int grid_idx_of(int series, int sel) {
    (void)series;
    return sel < 0 ? 0 : sel;
}
static int grid_sel_of(int series, int idx) {
    (void)series;
    return idx;
}

enum { ACT_NONE, ACT_UP, ACT_DOWN, ACT_LEFT, ACT_RIGHT, ACT_L, ACT_R,
       ACT_A, ACT_B, ACT_START, ACT_SELECT, ACT_NEXT, ACT_CONFIG,
       ACT_MENU };

static const char *lang_label(const char *code);
static void cycle_setting(int row, int dir) {
    switch (row) {
    case 0: cfg_app_lang = !cfg_app_lang; break;
    case 1:
        cfg_title_lang = (cfg_title_lang + dir + TITLE_LANG_COUNT) %
                         TITLE_LANG_COUNT;
        break;
    case 2: cfg_desc_lang = !cfg_desc_lang; break;
    case 3: {
        int cur = 0;
        for (int i = 0; i < AUDIO_PREFS_N; i++)
            if (!strcmp(AUDIO_PREFS[i], audio_pref)) cur = i;
        cur = (cur + dir + AUDIO_PREFS_N) % AUDIO_PREFS_N;
        snprintf(audio_pref, sizeof audio_pref, "%s", AUDIO_PREFS[cur]);
        /* audio_label no se toca: es el idioma real en reproduccion
         * y se fija al cargar el capitulo (verify_audio_track). */
        break;
    }
    case 4: cfg_panel_off = !cfg_panel_off; break;
    case 5:
        speed_idx = (speed_idx + dir + 4) % 4;
        if (cont_season)
            save_state(cont_series, cont_season, cont_ep,
                       cont_pos, cont_dur);
        break;
    }
    save_config();
    bottom_dirty = 1;
    refresh_top_after_config();
    lg("config: fila %d -> app=%s titulos=%s desc=%s audio=%s "
       "panel=%d velocidad=%s", row, cfg_app_lang ? "en" : "es",
       TITLE_LANG_CODES[cfg_title_lang],
       cfg_desc_lang ? "en" : "es-la", audio_pref, cfg_panel_off,
       SPEED_LABELS[speed_idx]);
}
/* ---------- reconstruido 0.50 ----------
 * Un corte por indices al editar borro el tramo entrada/fuente/
 * miniaturas/catalogo de main.c; este bloque lo reconstruye con
 * el mismo comportamiento documentado en ESTADO.md/README.md
 * (0.18-0.49) y las firmas que el resto del archivo espera. */

/* Interfaz limpia 0.49: titulos blanco pleno, secundario blanco
 * al 60% mezclado sobre el fondo, amarillo solo acento, verde
 * solo visto. Sin fundido entre pantallas (doble present KMS). */
#define UI_BG_R 10
#define UI_BG_G 52
#define UI_BG_B 110
#define UI_SEC_R 157
#define UI_SEC_G 172
#define UI_SEC_B 197
#define UI_SEC_SEL_R 161
#define UI_SEC_SEL_G 183
#define UI_SEC_SEL_B 212
#define UI_ACCENT_R 255
#define UI_ACCENT_G 213
#define UI_ACCENT_B 0

/* Geometria de capitulos: borde uniforme 18, ficha 988x120,
 * 5 completas y sexta cortada a la mitad (0.37). */
#define CAT_Y 18
#define EP_ROW_X 18
#define EP_ROW_W 988
#define EP_ROW_H 120
#define EP_ROW_GAP 18
#define EP_ROWS_VISIBLE 5
#define EP_ROWS_DRAWN 6
#define EP_THUMB_W 160
#define EP_THUMB_H 90

static SDL_Renderer *bottom_renderer = NULL;
static SDL_Texture *covers_tex = NULL;
static uint16_t *covers_565 = NULL; /* 28 posters de temporada */
static SDL_Texture *ep_fade_tex[2] = {NULL, NULL};

static void fill_rect(SDL_Renderer *r, int x, int y, int w, int h,
                      int cr, int cg, int cb);
static void draw_polygon(SDL_Renderer *r, const int pts[][2], int n,
                         int cr, int cg, int cb);

/* Titulo/descripcion segun configuracion de idiomas (0.45/0.46). */
static const char *ep_title(int gi) {
    switch (cfg_title_lang) {
    case 0: return ep_title_l0(gi);
    case 1: return ep_title_l1(gi);
    case 2: return ep_title_l2(gi);
    case 3: return ep_title_l3(gi);
    case 4: return ep_title_l4(gi);
    case 5: return ep_title_l5(gi);
    case 6: return ep_title_l6(gi);
    default: return ep_title_l7(gi);
    }
}
static const char *ep_desc_cfg(int gi) {
    const char *d = cfg_desc_lang ? ep_desc_en(gi) : ep_desc(gi);
    if (!d[0]) d = cfg_desc_lang ? ep_desc(gi) : ep_desc_en(gi);
    return d;
}
static void season_label(int series, int season_idx, char *buf,
                         size_t cap) {
    int gsi = season_gsi(series, season_idx);
    const char *name = season_name_lang(cfg_title_lang, gsi);
    if (!name[0]) name = season_name_en(gsi);
    if (!name[0]) name = season_name(gsi);
    snprintf(buf, cap, "S%d - %s", season_idx + 1, name);
}
static const char *season_desc_cfg(int series, int season_idx) {
    int gsi = season_gsi(series, season_idx);
    const char *d = cfg_desc_lang ? season_desc_en(gsi)
                                  : season_desc(gsi);
    if (!d[0]) d = cfg_desc_lang ? season_desc(gsi)
                                 : season_desc_en(gsi);
    return d;
}

/* ---------- texto UI: DejaVu por textura, reserva 5x7 ----------
 * Escala homogenea (0.57, auditada por seccion; tambien en
 * README): 34 = titulos de pantalla (Info, titulo de capitulo en
 * lista y en reproduccion, nombre de temporada arriba, serie en
 * la caratula de reserva); 26 = cuerpo y listas (descripcion de
 * capitulo y de temporada, filas de configuracion, sub-menus,
 * cuerpo de Info, etiqueta de boton del reproductor, tiempos,
 * reloj); 20 = secundario/meta (conteo de temporada, siguiente
 * capitulo, estado de boton, bateria, guia de controles, VISTO,
 * Ep. de la miniatura en reserva). Exentas por pequenas: las
 * tarjetitas del inicio (152 px: titulo y subtitulo a 20) y la
 * caratula de temporada de reserva (nombre a 26 en 216 px). */
static SDL_Texture *font_tex[FUENTE_N_TAMANOS];
static int font_ok = 0;
static void free_font_textures(void) {
    for (int i = 0; i < FUENTE_N_TAMANOS; i++) {
        if (font_tex[i] && p_SDL_DestroyTexture)
            p_SDL_DestroyTexture(font_tex[i]);
        font_tex[i] = NULL;
    }
    font_ok = 0;
}
static void init_font_textures(SDL_Renderer *r) {
    if (!p_SDL_CreateTexture || !p_SDL_UpdateTexture ||
        !p_SDL_RenderCopy || !p_SDL_SetTextureColorMod) {
        lg("WARN fuente: sin simbolos SDL de textura; reserva 5x7");
        return;
    }
    for (int t = 0; t < FUENTE_N_TAMANOS; t++) {
        const struct fuente_tamano *ft = &fuente_tamanos[t];
        int w = ft->atlas_ancho, h = ft->atlas_alto;
        uint32_t *px = malloc((size_t)w * h * 4);
        if (!px) { lg("WARN fuente: sin memoria"); return; }
        for (int i = 0; i < w * h; i++) {
            int nivel = (i & 1) ? (ft->alfa4[i >> 1] & 15)
                                : (ft->alfa4[i >> 1] >> 4);
            px[i] = 0x00FFFFFFu | ((uint32_t)(nivel * 17) << 24);
        }
        SDL_Texture *tex = p_SDL_CreateTexture(
            r, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, w, h);
        if (!tex) {
            lg("WARN fuente: CreateTexture %dpx: %s", ft->px,
               p_SDL_GetError());
            free(px);
            free_font_textures();
            return;
        }
        p_SDL_UpdateTexture(tex, NULL, px, w * 4);
        if (p_SDL_SetTextureBlendMode)
            p_SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        free(px);
        font_tex[t] = tex;
    }
    font_ok = 1;
    lg("fuente DejaVu 20/26/34 lista");
}
/* Codepoint de dibujo: signos no Latin-1 de los datos.
 * 0x2026 devuelve -1: se dibuja como tres '.'. */
static int map_cp(int cp) {
    switch (cp) {
    case 0x2026: return -1;
    case 0x2018: case 0x2019: return '\'';
    case 0x201C: case 0x201D: case 0x201E: return '"';
    case 0x2011: case 0x2013: case 0x2014: case 0x2212: return '-';
    case 0xFF01: return '!';
    case 0x00D7: return 'x';
    case 0x2192: return '>';
    default: return cp;
    }
}
static int fallback_cp(int cp) {
    if (cp >= 'a' && cp <= 'z') return cp - 32;
    if (cp >= 0xC0 && cp <= 0xC5) return 'A';
    if (cp >= 0xC8 && cp <= 0xCB) return 'E';
    if (cp >= 0xCC && cp <= 0xCF) return 'I';
    if (cp == 0xD1) return 'N';
    if (cp >= 0xD2 && cp <= 0xD6) return 'O';
    if (cp >= 0xD9 && cp <= 0xDC) return 'U';
    if (cp >= 0xE0 && cp <= 0xE5) return 'A';
    if (cp >= 0xE8 && cp <= 0xEB) return 'E';
    if (cp >= 0xEC && cp <= 0xEF) return 'I';
    if (cp == 0xF1) return 'N';
    if (cp >= 0xF2 && cp <= 0xF6) return 'O';
    if (cp >= 0xF9 && cp <= 0xFC) return 'U';
    if (cp == 0xA1 || cp == 0xBF) return '!';
    return cp;
}
static int fallback_scale(int tam) {
    return tam == FUENTE_TAM_34 ? 4 : tam == FUENTE_TAM_26 ? 3 : 2;
}
static void draw_text_5x7(SDL_Renderer *r, int x, int y, int scale,
                          const char *s) {
    const char *p = s;
    int cp, pen_x = x;
    while ((cp = fuente_siguiente_utf8(&p)) != 0) {
        int mc = map_cp(cp);
        int reps = mc < 0 ? 3 : 1;
        if (mc < 0) mc = '.';
        mc = fallback_cp(mc);
        const struct glyph *g = NULL;
        for (int i = 0; FONT[i].c; i++)
            if (FONT[i].c == mc) { g = &FONT[i]; break; }
        if (!g)
            for (int i = 0; FONT[i].c; i++)
                if (FONT[i].c == '?') { g = &FONT[i]; break; }
        for (int k = 0; k < reps; k++) {
            if (g)
                for (int row = 0; row < 7; row++)
                    for (int col = 0; col < 5; col++)
                        if (g->r[row][col] == '1') {
                            SDL_Rect rc = {pen_x + col * scale,
                                           y + row * scale,
                                           scale, scale};
                            p_SDL_RenderFillRect(r, &rc);
                        }
            pen_x += 6 * scale;
        }
    }
}
static int ui_text_w_n(int tam, const char *s, int len) {
    if (!font_ok) {
        int n = 0;
        const char *p = s, *end = len < 0 ? NULL : s + len;
        while ((!end || p < end) && *p) {
            int cp = fuente_siguiente_utf8(&p);
            if (end && p > end) break;
            n += map_cp(cp) < 0 ? 3 : 1;
        }
        return n * 6 * fallback_scale(tam);
    }
    int ancho = 0;
    const char *p = s, *end = len < 0 ? NULL : s + len;
    while ((!end || p < end) && *p) {
        int cp = fuente_siguiente_utf8(&p);
        if (end && p > end) break;
        int mc = map_cp(cp);
        ancho += mc < 0 ? 3 * fuente_glifo(tam, '.')->avance
                        : fuente_glifo(tam, mc)->avance;
    }
    return ancho;
}
static int ui_text_w(int tam, const char *s) {
    return ui_text_w_n(tam, s, -1);
}
static void draw_ui_text_tracked(SDL_Renderer *r, int tam, int x, int y,
                                 int cr, int cg, int cb, const char *s,
                                 int tracking) {
    if (!font_ok) {
        p_SDL_SetRenderDrawColor(r, (uint8_t)cr, (uint8_t)cg,
                                 (uint8_t)cb, 255);
        draw_text_5x7(r, x, y, fallback_scale(tam), s);
        return;
    }
    SDL_Texture *tex = font_tex[tam];
    p_SDL_SetTextureColorMod(tex, (uint8_t)cr, (uint8_t)cg, (uint8_t)cb);
    const char *p = s;
    int cp, pen_x = x;
    while ((cp = fuente_siguiente_utf8(&p)) != 0) {
        int mc = map_cp(cp);
        int reps = mc < 0 ? 3 : 1;
        if (mc < 0) mc = '.';
        for (int k = 0; k < reps; k++) {
            const struct fuente_glifo *g = fuente_glifo(tam, mc);
            if (g->w && g->h) {
                SDL_Rect src = {g->x, g->y, g->w, g->h};
                SDL_Rect dst = {pen_x + g->dx, y + g->dy, g->w, g->h};
                p_SDL_RenderCopy(r, tex, &src, &dst);
            }
            pen_x += g->avance + tracking;
        }
    }
}
static void draw_ui_text(SDL_Renderer *r, int tam, int x, int y,
                         int cr, int cg, int cb, const char *s) {
    draw_ui_text_tracked(r, tam, x, y, cr, cg, cb, s, 0);
}
static void trunc_width(char *dst, size_t cap, int tam, const char *src,
                        int max_w) {
    if (ui_text_w(tam, src) <= max_w) {
        snprintf(dst, cap, "%s", src);
        return;
    }
    int ell_w = ui_text_w(tam, "…");
    size_t out = 0;
    const char *p = src;
    while (*p) {
        const char *antes = p;
        fuente_siguiente_utf8(&p);
        int w = ui_text_w_n(tam, src, (int)(p - src));
        if (w + ell_w > max_w || out + (size_t)(p - antes) + 4 >= cap) {
            p = antes;
            break;
        }
        out += (size_t)(p - antes);
    }
    if (out + 4 > cap) out = cap > 4 ? cap - 4 : 0;
    memcpy(dst, src, out);
    memcpy(dst + out, "…", 4);
}
static void wrap_2lines(const char *src, int tam, int max_w,
                        char *l1, size_t cap1, char *l2, size_t cap2) {
    l1[0] = 0; l2[0] = 0;
    char *lines[2] = {l1, l2};
    size_t caps[2] = {cap1, cap2};
    const char *p = src;
    for (int li = 0; li < 2 && *p; li++) {
        while (*p) {
            while (*p == ' ') p++;
            if (!*p) break;
            const char *word = p;
            while (*p && *p != ' ') p++;
            int wlen = (int)(p - word);
            int cur_w = ui_text_w(tam, lines[li]);
            int sep_w = lines[li][0] ? ui_text_w(tam, " ") : 0;
            int word_w = ui_text_w_n(tam, word, wlen);
            if (cur_w + sep_w + word_w > max_w && lines[li][0]) {
                p = word;
                break;
            }
            size_t used = strlen(lines[li]);
            if (used + (sep_w ? 1 : 0) + (size_t)wlen + 1 > caps[li])
                break;
            if (sep_w) lines[li][used++] = ' ';
            memcpy(lines[li] + used, word, (size_t)wlen);
            lines[li][used + wlen] = 0;
            if (word_w > max_w) break;
        }
    }
    while (*p == ' ') p++;
    if (*p && l2[0]) {
        char tmp[256];
        trunc_width(tmp, sizeof tmp, tam, l2, max_w);
        /* Forzar puntos suspensivos si quedo texto fuera. */
        if (!strstr(tmp, "…")) {
            char tmp2[256];
            snprintf(tmp2, sizeof tmp2, "%.200s…", tmp);
            trunc_width(tmp, sizeof tmp, tam, tmp2, max_w);
        }
        snprintf(l2, cap2, "%s", tmp);
    }
}

/* ---------- iconos 0.52: atlas alfa4 prerasterizado ----------
 * Los SVG Lucide de referencias/iconos/ se rasterizan offline con
 * tools/generar_iconos.py a celdas del tamano exacto de uso (menu
 * 96, reproductor 88, barra superior 40) en alfa4 comprimido con
 * RLE trivial (src/iconos.h, ~32 KB en el binario). Aqui solo se
 * descomprime una vez: textura SDL blanca con color mod para la
 * inferior y mezcla directa en el buffer RGB de la superior. Sin
 * parser SVG ni escalado en consola. */
static uint8_t *icono_alfa4 = NULL; /* ICONO_ATLAS_W*H/2 bytes */
static SDL_Texture *icono_tex = NULL;
static const uint8_t *icono_descomprime(void) {
    if (icono_alfa4) return icono_alfa4;
    size_t total = (size_t)ICONO_ATLAS_W * ICONO_ATLAS_H / 2;
    icono_alfa4 = malloc(total);
    if (!icono_alfa4) { lg("WARN iconos: sin memoria"); return NULL; }
    size_t out = 0;
    for (size_t i = 0; i < sizeof icono_rle && out < total; ) {
        unsigned b = icono_rle[i++];
        if (b < 128) {
            size_t n = b + 1;
            if (n > total - out) n = total - out;
            memset(icono_alfa4 + out, 0, n);
            out += n;
        } else {
            size_t n = b - 127;
            if (n > total - out) n = total - out;
            memcpy(icono_alfa4 + out, icono_rle + i, n);
            i += n;
            out += n;
        }
    }
    if (out != total) {
        lg("WARN iconos: RLE corto (%zu/%zu)", out, total);
        free(icono_alfa4);
        icono_alfa4 = NULL;
    }
    return icono_alfa4;
}
static int icono_nivel(int icono, int x, int y) {
    const uint8_t *a = icono_descomprime();
    if (!a) return 0;
    int px = icono_celda[icono].x + x;
    int py = icono_celda[icono].y + y;
    int i = py * ICONO_ATLAS_W + px;
    return (i & 1) ? (a[i >> 1] & 15) : (a[i >> 1] >> 4);
}
static void init_iconos_texture(SDL_Renderer *r) {
    if (!p_SDL_CreateTexture || !p_SDL_UpdateTexture ||
        !p_SDL_RenderCopy || !p_SDL_SetTextureColorMod) {
        lg("WARN iconos: sin simbolos SDL de textura");
        return;
    }
    if (!icono_descomprime()) return;
    uint32_t *px = malloc((size_t)ICONO_ATLAS_W * ICONO_ATLAS_H * 4);
    if (!px) { lg("WARN iconos: sin memoria para textura"); return; }
    for (int i = 0; i < ICONO_ATLAS_W * ICONO_ATLAS_H; i++) {
        int nivel = (i & 1) ? (icono_alfa4[i >> 1] & 15)
                            : (icono_alfa4[i >> 1] >> 4);
        px[i] = 0x00FFFFFFu | ((uint32_t)(nivel * 17) << 24);
    }
    icono_tex = p_SDL_CreateTexture(
        r, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC,
        ICONO_ATLAS_W, ICONO_ATLAS_H);
    if (!icono_tex) {
        lg("WARN iconos: CreateTexture: %s", p_SDL_GetError());
        free(px);
        return;
    }
    p_SDL_UpdateTexture(icono_tex, NULL, px, ICONO_ATLAS_W * 4);
    if (p_SDL_SetTextureBlendMode)
        p_SDL_SetTextureBlendMode(icono_tex, SDL_BLENDMODE_BLEND);
    free(px);
    lg("iconos Lucide listos (%d celdas, atlas %dx%d)",
       ICONO_N, ICONO_ATLAS_W, ICONO_ATLAS_H);
}
static void free_iconos_texture(void) {
    if (icono_tex && p_SDL_DestroyTexture)
        p_SDL_DestroyTexture(icono_tex);
    icono_tex = NULL;
    free(icono_alfa4);
    icono_alfa4 = NULL;
}
/* Icono centrado en (cx, cy) a su tamano exacto, tintado. */
static void draw_icono(SDL_Renderer *r, int icono, int cx, int cy,
                       int cr, int cg, int cb) {
    if (!icono_tex || !p_SDL_RenderCopy) return;
    int lado = icono_celda[icono].lado;
    SDL_Rect src = {icono_celda[icono].x, icono_celda[icono].y,
                    lado, lado};
    SDL_Rect dst = {cx - lado / 2, cy - lado / 2, lado, lado};
    p_SDL_SetTextureColorMod(icono_tex, (uint8_t)cr, (uint8_t)cg,
                             (uint8_t)cb);
    p_SDL_RenderCopy(r, icono_tex, &src, &dst);
}

/* ---------- atlas de caratulas ---------- */
static void init_covers_texture(SDL_Renderer *r) {
    const char *env = getenv("POKE_TV_COVERS");
    const char *libdir = getenv("POKE_TV_LIBDIR");
    char path[640];
    const char *cands[3];
    char cand2[640], cand3[640];
    int nc = 0;
    if (env && *env) cands[nc++] = env;
    if (libdir && *libdir) {
        snprintf(cand2, sizeof cand2, "%s/../caratulas.jpg", libdir);
        cands[nc++] = cand2;
    }
    snprintf(cand3, sizeof cand3, "caratulas.jpg");
    cands[nc++] = cand3;
    int w = 0, h = 0, comp = 0;
    unsigned char *px = NULL;
    for (int i = 0; i < nc && !px; i++) {
        snprintf(path, sizeof path, "%s", cands[i]);
        /* stbi_info primero (0.58): un atlas corrupto o gigante
         * se rechaza sin decodificarlo entero en RAM. */
        if (!stbi_info(path, &w, &h, &comp) ||
            w != COVER_COLS * COVER_W || h != COVER_ROWS * COVER_H) {
            if (w || h)
                lg("WARN caratulas.jpg %dx%d inesperado en %s",
                   w, h, path);
            w = h = 0;
            continue;
        }
        px = stbi_load(path, &w, &h, &comp, 3);
    }
    if (!px) {
        lg("WARN caratulas.jpg no encontrado; rejilla sin posters");
        return;
    }
    if (w != COVER_COLS * COVER_W || h != COVER_ROWS * COVER_H) {
        lg("WARN caratulas.jpg %dx%d inesperado", w, h);
        stbi_image_free(px);
        return;
    }
    /* Retener solo los 28 posters de temporada en RGB565 (0.43):
     * la superior de temporada se recompone desde ellos. */
    covers_565 = malloc((size_t)SEASONS_TOTAL * COVER_W * COVER_H * 2);
    if (covers_565) {
        for (int gsi = 0; gsi < SEASONS_TOTAL; gsi++) {
            int idx = gsi < ASH_SEASONS ? 1 + gsi
                                        : 27 + (gsi - ASH_SEASONS);
            int ox = (idx % COVER_COLS) * COVER_W;
            int oy = (idx / COVER_COLS) * COVER_H;
            uint16_t *dst = covers_565 +
                (size_t)gsi * COVER_W * COVER_H;
            for (int y = 0; y < COVER_H; y++)
                for (int x = 0; x < COVER_W; x++) {
                    const unsigned char *src = px +
                        ((size_t)(oy + y) * w + ox + x) * 3;
                    dst[y * COVER_W + x] = (uint16_t)(
                        ((src[0] >> 3) << 11) | ((src[1] >> 2) << 5) |
                        (src[2] >> 3));
                }
        }
    }
    if (r && p_SDL_CreateTexture && p_SDL_UpdateTexture) {
        uint32_t *rgba = malloc((size_t)w * h * 4);
        if (rgba) {
            for (int i = 0; i < w * h; i++)
                rgba[i] = px[i * 3] | (px[i * 3 + 1] << 8) |
                          (px[i * 3 + 2] << 16) | 0xFF000000u;
            covers_tex = p_SDL_CreateTexture(
                r, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC,
                w, h);
            if (covers_tex)
                p_SDL_UpdateTexture(covers_tex, NULL, rgba, w * 4);
            else
                lg("WARN caratulas textura: %s", p_SDL_GetError());
            free(rgba);
        }
    }
    stbi_image_free(px);
    lg("caratulas: atlas %dx%d listo%s", w, h,
       covers_tex ? "" : " (sin textura inferior)");
}
static int draw_cover(SDL_Renderer *r, int cover_idx,
                      int x, int y, int w, int h) {
    if (!covers_tex || !p_SDL_RenderCopy) return 0;
    SDL_Rect src = {(cover_idx % COVER_COLS) * COVER_W,
                    (cover_idx / COVER_COLS) * COVER_H,
                    COVER_W, COVER_H};
    SDL_Rect dst = {x, y, w, h};
    p_SDL_RenderCopy(r, covers_tex, &src, &dst);
    return 1;
}

/* ---------- miniaturas bajo demanda (0.29) ----------
 * EP####/EPI#### de Pokemon Project via wsrv.nl ya recortada a
 * 192x108 JPEG; visibles + cercanas, max 2 descargas con curl o
 * wget del sistema, cache en tarjeta con tope 20 MB, LRU 28. */
#define THUMB_SLOTS 28
#define THUMB_CACHE_MAX (20L * 1024 * 1024)
/* Una miniatura 192x108 JPEG ronda 7 KB; 256 KiB es techo de
 * sobra y corta descargas absurdas o respuestas de error. */
#define THUMB_MAX_BYTES (256L * 1024)
#define THUMB_MAX_DIM 512
struct thumb_slot {
    int gi;
    SDL_Texture *tex;
    pid_t pid;
    int tool; /* 0 curl, 1 wget */
    char tmp[640];
    char dst[640];
    double failed_at;
    double last_use;
};
static struct thumb_slot thumbs[THUMB_SLOTS];
static int thumb_ensure_needed = 1;
static long thumb_cache_bytes = -1;
static int thumb_downloads_since_prune = 0;
static int thumb_mkdir_done = 0;
static const char *thumb_cache_dir(void) {
    const char *e = getenv("POKE_TV_CACHE");
    return e && *e ? e : "cache/miniaturas";
}
static void thumb_paths(int gi, char *dst, size_t cap) {
    char stem[16];
    ep_stem(gi, stem, sizeof stem);
    snprintf(dst, cap, "%s/%s.jpg", thumb_cache_dir(), stem);
}
static struct thumb_slot *thumb_slot_for(int gi, int create) {
    struct thumb_slot *free_slot = NULL, *lru = NULL;
    for (int i = 0; i < THUMB_SLOTS; i++) {
        if (thumbs[i].gi == gi && (thumbs[i].tex || thumbs[i].pid ||
                                   thumbs[i].failed_at > 0))
            return &thumbs[i];
        if (!thumbs[i].tex && !thumbs[i].pid && !free_slot)
            free_slot = &thumbs[i];
        if (thumbs[i].tex && !thumbs[i].pid &&
            (!lru || thumbs[i].last_use < lru->last_use))
            lru = &thumbs[i];
    }
    if (!create) return NULL;
    struct thumb_slot *sl = free_slot ? free_slot : lru;
    if (!sl) return NULL;
    if (sl->tex && p_SDL_DestroyTexture)
        p_SDL_DestroyTexture(sl->tex);
    memset(sl, 0, sizeof *sl);
    sl->gi = gi;
    sl->last_use = elapsed_s();
    return sl;
}
static int thumb_decode(struct thumb_slot *sl) {
    int w = 0, h = 0, comp = 0;
    /* stbi_info antes de decodificar (0.58): dimensiones y
     * formato se validan sin reservar el bitmap entero. */
    struct stat st;
    if (stat(sl->dst, &st) != 0 || st.st_size <= 0 ||
        st.st_size > THUMB_MAX_BYTES ||
        !stbi_info(sl->dst, &w, &h, &comp) ||
        w <= 0 || h <= 0 || w > THUMB_MAX_DIM || h > THUMB_MAX_DIM) {
        unlink(sl->dst); /* corrupta o gigante: re-descargar */
        return 0;
    }
    unsigned char *px = stbi_load(sl->dst, &w, &h, &comp, 3);
    if (!px || w <= 0 || h <= 0 || w > THUMB_MAX_DIM ||
        h > THUMB_MAX_DIM) {
        if (px) stbi_image_free(px);
        unlink(sl->dst); /* corrupta: borrar y re-descargar */
        return 0;
    }
    if (!bottom_renderer || !p_SDL_CreateTexture ||
        !p_SDL_UpdateTexture) {
        stbi_image_free(px);
        return 0;
    }
    uint32_t *rgba = malloc((size_t)w * h * 4);
    if (!rgba) { stbi_image_free(px); return 0; }
    for (int i = 0; i < w * h; i++)
        rgba[i] = px[i * 3] | (px[i * 3 + 1] << 8) |
                  (px[i * 3 + 2] << 16) | 0xFF000000u;
    stbi_image_free(px);
    sl->tex = p_SDL_CreateTexture(bottom_renderer,
                                  SDL_PIXELFORMAT_ABGR8888,
                                  SDL_TEXTUREACCESS_STATIC, w, h);
    if (sl->tex) p_SDL_UpdateTexture(sl->tex, NULL, rgba, w * 4);
    free(rgba);
    return sl->tex != NULL;
}
static void thumb_prune_cache(void) {
    DIR *d = opendir(thumb_cache_dir());
    if (!d) return;
    struct { char name[64]; long size; time_t mtime; } *files = NULL;
    int n = 0, cap = 0;
    long total = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        /* Solo sufijo exacto .jpg (0.58): un "x.jpg.tmp" o un
         * "notas.jpg.txt" ajeno no entra en la poda. */
        size_t nl = strlen(de->d_name);
        if (nl <= 4 || strcmp(de->d_name + nl - 4, ".jpg")) continue;
        char path[768];
        snprintf(path, sizeof path, "%s/%s", thumb_cache_dir(),
                 de->d_name);
        struct stat st;
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        if (n == cap) {
            cap = cap ? cap * 2 : 64;
            files = realloc(files, (size_t)cap * sizeof *files);
            if (!files) { closedir(d); return; }
        }
        snprintf(files[n].name, sizeof files[n].name, "%.63s", de->d_name);
        files[n].size = (long)st.st_size;
        files[n].mtime = st.st_mtime;
        total += (long)st.st_size;
        n++;
    }
    closedir(d);
    while (total > THUMB_CACHE_MAX && n > 0) {
        int oldest = 0;
        for (int i = 1; i < n; i++)
            if (files[i].mtime < files[oldest].mtime) oldest = i;
        char path[768];
        snprintf(path, sizeof path, "%s/%s", thumb_cache_dir(),
                 files[oldest].name);
        lg("miniaturas: cache llena, borrada %s", files[oldest].name);
        unlink(path);
        total -= files[oldest].size;
        files[oldest] = files[--n];
    }
    thumb_cache_bytes = total;
    free(files);
}
static void thumb_request(int gi) {
    struct thumb_slot *sl = thumb_slot_for(gi, 0);
    if (sl && (sl->tex || sl->pid)) return;
    if (sl && sl->failed_at > elapsed_s()) return;
    if (!thumb_mkdir_done) {
        /* mkdir -p sin shell (0.58): la ruta viene del entorno y
         * no debe interpretarse como comando. */
        char dir[640];
        snprintf(dir, sizeof dir, "%s", thumb_cache_dir());
        for (char *q = dir + 1; *q; q++) {
            if (*q != '/') continue;
            *q = 0;
            if (mkdir(dir, 0755) != 0 && errno != EEXIST)
                dbg("miniaturas: mkdir %s: %s", dir,
                    strerror(errno));
            *q = '/';
        }
        if (mkdir(dir, 0755) != 0 && errno != EEXIST)
            lg("WARN miniaturas: mkdir %s: %s", dir,
               strerror(errno));
        thumb_mkdir_done = 1;
    }
    char dst[640];
    thumb_paths(gi, dst, sizeof dst);
    struct stat st;
    sl = thumb_slot_for(gi, 1);
    if (!sl) return;
    snprintf(sl->dst, sizeof sl->dst, "%s", dst);
    if (stat(dst, &st) == 0 && st.st_size > 0) {
        if (thumb_decode(sl)) { bottom_dirty = 1; return; }
    }
    int downloading = 0;
    for (int i = 0; i < THUMB_SLOTS; i++)
        if (thumbs[i].pid) downloading++;
    if (downloading >= 2) return;
    char stem[16], url[256];
    ep_stem(gi, stem, sizeof stem);
    snprintf(url, sizeof url,
             "https://wsrv.nl/?url=pkproject.net/pokemon_anime/main/"
             "400/%s.webp&w=192&h=108&fit=cover&output=jpg", stem);
    snprintf(sl->tmp, sizeof sl->tmp, "%.635s.tmp", dst);
    pid_t pid = fork();
    if (pid == 0) {
        /* -f: un 404 no se guarda como si fuera la miniatura;
         * --max-filesize corta la descarga al pasar el techo.
         * wget no tiene techo propio: -t 1 (un intento) y el
         * tamano se valida al terminar, antes de renombrar. */
        char *curl_argv[] = {"curl", "-fsL", "--max-time", "20",
                             "--max-filesize", "262144",
                             "-A", "PokeTV/" POKETV_VERSION
                             " (BananaOS; RG DS Plus)",
                             "-o", sl->tmp, url, NULL};
        execvp("curl", curl_argv);
        char *wget_argv[] = {"wget", "-q", "-t", "1", "-T", "20",
                             "-U", "PokeTV/" POKETV_VERSION
                             " (BananaOS; RG DS Plus)",
                             "-O", sl->tmp, url, NULL};
        execvp("wget", wget_argv);
        _exit(127);
    }
    if (pid < 0) {
        sl->failed_at = elapsed_s() + 60;
        return;
    }
    sl->pid = pid;
    sl->tool = 0;
    dbg("miniatura %s: descargando con %s", stem, "curl/wget");
}
static void thumb_poll(void) {
    for (int i = 0; i < THUMB_SLOTS; i++) {
        struct thumb_slot *sl = &thumbs[i];
        if (!sl->pid) continue;
        int status = 0;
        pid_t done = waitpid(sl->pid, &status, WNOHANG);
        if (done == 0) continue;
        sl->pid = 0;
        thumb_ensure_needed = 1;
        int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        struct stat st;
        if (code == 0 && stat(sl->tmp, &st) == 0 && st.st_size > 0 &&
            st.st_size <= THUMB_MAX_BYTES &&
            rename(sl->tmp, sl->dst) == 0) {
            char stem[16];
            ep_stem(sl->gi, stem, sizeof stem);
            dbg("miniatura %s lista (%ld bytes)", stem,
                (long)st.st_size);
            if (thumb_decode(sl)) bottom_dirty = 1;
            else sl->failed_at = elapsed_s() + 60;
            if (thumb_cache_bytes >= 0)
                thumb_cache_bytes += (long)st.st_size;
            if ((++thumb_downloads_since_prune >= 32 &&
                 thumb_cache_bytes < 0) ||
                thumb_cache_bytes > THUMB_CACHE_MAX) {
                thumb_downloads_since_prune = 0;
                thumb_prune_cache();
            }
        } else {
            unlink(sl->tmp);
            sl->failed_at = elapsed_s() + 60;
            char stem[16];
            ep_stem(sl->gi, stem, sizeof stem);
            if (code == 127)
                lg("WARN miniaturas: ni curl ni wget en el sistema; "
                   "quedan los huecos");
            else
                dbg("miniatura %s fallo (codigo %d), reintento en 60s",
                    stem, code);
        }
    }
}
static void thumb_ensure_visible(void) {
    if ((mode != MODE_EPISODES && mode != MODE_FAVORITES &&
         mode != MODE_HISTORY) || !bottom_renderer) return;
    static int last_series = -1, last_season = -1, last_scroll = -1;
    static int last_mode = -1, last_fav_count = -1;
    static double next_retry_check = 0;
    double now = elapsed_s();
    int scroll = mode == MODE_HISTORY ? hist_scroll
                 : mode == MODE_FAVORITES ? fav_scroll : ep_scroll;
    if (!thumb_ensure_needed && mode == last_mode &&
        sel_series == last_series && sel_season == last_season &&
        scroll == last_scroll && fav_count == last_fav_count &&
        now < next_retry_check)
        return;
    thumb_ensure_needed = 0;
    last_mode = mode;
    last_series = sel_series; last_season = sel_season;
    last_scroll = scroll; last_fav_count = fav_count;
    next_retry_check = now + 1;
    if (mode == MODE_FAVORITES || mode == MODE_HISTORY) {
        int is_hist = mode == MODE_HISTORY;
        int n = is_hist ? hist_count : fav_count;
        for (int idx = scroll - 2; idx < scroll + 7; idx++)
            if (idx >= 0 && idx < n)
                thumb_request(is_hist ? hist_gis[idx] : fav_gis[idx]);
        return;
    }
    int total = season_count(sel_series, sel_season);
    for (int idx = ep_scroll - 2; idx < ep_scroll + 7; idx++)
        if (idx >= 0 && idx < total)
            thumb_request(ep_gi(sel_series, sel_season, idx));
}
static SDL_Texture *thumb_texture(int gi) {
    struct thumb_slot *sl = thumb_slot_for(gi, 0);
    if (sl) sl->last_use = elapsed_s();
    return sl ? sl->tex : NULL;
}
static void thumbs_free(void) {
    for (int i = 0; i < THUMB_SLOTS; i++) {
        if (thumbs[i].pid) {
            kill(thumbs[i].pid, SIGTERM);
            int status;
            while (waitpid(thumbs[i].pid, &status, 0) < 0 &&
                   errno == EINTR) { }
            if (thumbs[i].tmp[0]) unlink(thumbs[i].tmp);
        }
        if (thumbs[i].tex && p_SDL_DestroyTexture)
            p_SDL_DestroyTexture(thumbs[i].tex);
        thumbs[i].tex = NULL;
        thumbs[i].pid = 0;
    }
}

/* ---------- sub-menu de capitulo con X (0.50) ---------- */
static int menu_open = 0;
static int menu_gi = -1;
static int menu_sel = 0;
/* Confirmacion de cierre (0.56): sub-menu como el de capitulo al
 * salir desde el inicio; por defecto Cancelar, B cancela. */
static int exit_open = 0;
static int exit_sel = 1; /* 0 cerrar, 1 cancelar */
#define MENU_ROWS 4
static void menu_close(void) {
    menu_open = 0;
    bottom_dirty = 1;
}
static void menu_execute(void) {
    int gi = menu_gi;
    int series, season_idx, ep_idx;
    if (gi < 0 || !gi_to_ep(gi, &series, &season_idx, &ep_idx)) {
        menu_close();
        return;
    }
    char stem[16];
    ep_stem(gi, stem, sizeof stem);
    if (menu_sel == 0) {                    /* reproducir */
        return_list_mode = (mode == MODE_FAVORITES ||
                            mode == MODE_HISTORY) ? mode : 0;
        menu_open = 0;
        start_episode(series, season_idx, ep_idx);
    } else if (menu_sel == 1) {             /* favorito si/no */
        favorites[gi] = !favorites[gi];
        rebuild_favorites();
        save_favorites();
        lg("favorito %s %s (%d en total)", stem,
           favorites[gi] ? "marcado" : "desmarcado", fav_count);
        menu_close();
        if (mode == MODE_FAVORITES && !fav_count) mode = MODE_SERIES;
    } else if (menu_sel == 2) {             /* visto si/no */
        watched[gi] = !watched[gi];
        save_watched();
        lg("visto %s %s", stem,
           watched[gi] ? "marcado" : "desmarcado");
        menu_close();
    } else {                                /* ir a su temporada */
        menu_open = 0;
        sel_series = series;
        sel_season = season_idx;
        sel_ep = ep_idx;
        ep_scroll = ep_idx;
        grid_sel[series] = season_idx;
        mode = MODE_EPISODES;
        bottom_dirty = 1;
        draw_season_top(sel_series, sel_season);
        lg("catalogo: %s temporada %d desde sub-menu",
           series_short(series), season_idx + 1);
    }
}

/* Lineas de Info (0.57): cuerpo a 26 en secundario, encabezado
 * de licencias a 26 en blanco. Sin el texto de como abrir la
 * configuracion (Uriel: fuera; ya lo dice la guia superior).
 * Licencias: pokeball SoyGalem/Noun Project CC BY 3.0, posters
 * theposterdb (luiszalazar93, sin licencia libre conocida),
 * iconos Lucide ISC (derivados de Feather, MIT) y botones
 * Kenney Input Prompts CC0 1.0. */
static const struct { const char *es, *en; int heading; }
INFO_LINES[] = {
    {"Reproductor de capítulos de Pokémon para BananaOS",
     "Pokemon episode player for BananaOS", 0},
    {"(RG DS Plus): ligero, minimalista, sin marcos,",
     "(RG DS Plus): light, minimalist, no frames,", 0},
    {"centrado en rendimiento y ahorro de batería.",
     "focused on performance and battery saving.", 0},
    {"", "", 0},
    {"Catálogo: serie de Ash, 25 temporadas (1236",
     "Catalog: Ash series, 25 seasons (1236", 0},
    {"capítulos) y serie de Liko, 3 temporadas (136).",
     "episodes) and Liko series, 3 seasons (136).", 0},
    {"1372 capítulos en total, audio latino y más.",
     "1372 episodes in total, Latino audio and more.", 0},
    {"", "", 0},
    {"Capítulos y títulos: Pokémon Project",
     "Episodes and titles: Pokemon Project", 0},
    {"(pkproject.net). Descripciones: pokemon.com.",
     "(pkproject.net). Descriptions: pokemon.com.", 0},
    {"Proyecto sin ánimo de lucro.",
     "Non-profit project.", 0},
    {"Sin afiliación con Nintendo, Game Freak,",
     "Not affiliated with Nintendo, Game Freak,", 0},
    {"The Pokémon Company ni Pokémon Project.",
     "The Pokemon Company or Pokemon Project.", 0},
    {"", "", 0},
    {"Licencias y créditos", "Licenses and credits", 1},
    {"Pokeball del papel tapiz: SoyGalem, Noun Project, CC BY 3.0.",
     "Wallpaper pokeball: SoyGalem, Noun Project, CC BY 3.0.", 0},
    {"Posters: theposterdb, usuario luiszalazar93 (sin licencia",
     "Posters: theposterdb, user luiszalazar93 (no known free", 0},
    {"libre conocida; se acredita la fuente).",
     "license; source credited here).", 0},
    {"Iconos: Lucide, licencia ISC (derivados de Feather, MIT).",
     "Icons: Lucide, ISC license (derived from Feather, MIT).", 0},
    {"Botones de mando: Kenney Input Prompts, CC0 1.0.",
     "Controller buttons: Kenney Input Prompts, CC0 1.0.", 0},
    {"Código propio de PokeTV: licencia MIT (LICENSE).",
     "PokeTV's own code: MIT license (LICENSE).", 0},
    {"libmpv es GPL: fuente y cómo se compiló en",
     "libmpv is GPL: source and build notes in", 0},
    {"licenses/SOURCE.txt y docs/BUILD-LIBMPV.md.",
     "licenses/SOURCE.txt and docs/BUILD-LIBMPV.md.", 0},
    {"Software de terceros (libmpv, FFmpeg y más):",
     "Third-party software (libmpv, FFmpeg and more):", 0},
    {"textos de licencia en la carpeta licenses/.",
     "license texts in the licenses/ folder.", 0},
    {"", "", 0},
    {"Uso justo, sin ánimo de lucro", "Fair use, non-profit", 1},
    {"Posters, logo y nombres pertenecen a sus dueños;",
     "Posters, logo and names belong to their owners;", 0},
    {"se muestran solo para identificar cada serie y",
     "shown only to identify each series and season,", 0},
    {"temporada, acreditados arriba. Descripciones de",
     "credited above. Descriptions from pokemon.com,", 0},
    {"pokemon.com con atribución. Capítulos en streaming",
     "with attribution. Episodes streamed from Pokemon", 0},
    {"desde Pokémon Project, sin redistribuir y con",
     "Project, not redistributed, with kind, non-massive", 0},
    {"peticiones amables, no masivas.",
     "requests.", 0},
};
#define INFO_LINES_N ((int)(sizeof INFO_LINES / sizeof INFO_LINES[0]))
static int info_max_scroll(void) {
    int m = INFO_LINES_N - INFO_LINES_VISIBLE;
    return m > 0 ? m : 0;
}
static void info_scroll_by(int delta) {
    int v = info_scroll + delta;
    if (v < 0) v = 0;
    if (v > info_max_scroll()) v = info_max_scroll();
    if (v != info_scroll) {
        info_scroll = v;
        bottom_dirty = 1;
    }
}

static void handle_action(int act) {
    last_input_at = elapsed_s();
    if (exit_open) {
        if (act == ACT_UP || act == ACT_DOWN) {
            exit_sel = !exit_sel;
            bottom_dirty = 1;
        } else if (act == ACT_A || act == ACT_START) {
            if (exit_sel == 0) {
                lg("cierre confirmado desde inicio");
                quit = 1;
            } else {
                exit_open = 0;
                bottom_dirty = 1;
                lg("cierre cancelado");
            }
        } else if (act == ACT_B || act == ACT_SELECT) {
            exit_open = 0;
            bottom_dirty = 1;
            lg("cierre cancelado con B");
        }
        return;
    }
    if (menu_open) {
        if (act == ACT_UP) {
            menu_sel = (menu_sel + MENU_ROWS - 1) % MENU_ROWS;
            bottom_dirty = 1;
        } else if (act == ACT_DOWN) {
            menu_sel = (menu_sel + 1) % MENU_ROWS;
            bottom_dirty = 1;
        } else if (act == ACT_A || act == ACT_START)
            menu_execute();
        else if (act == ACT_B || act == ACT_SELECT ||
                 act == ACT_MENU)
            menu_close();
        return;
    }
    if (act == ACT_MENU && (mode == MODE_EPISODES ||
                            mode == MODE_FAVORITES ||
                            mode == MODE_HISTORY)) {
        int gi = mode == MODE_HISTORY ? hist_gis[sel_hist]
                 : mode == MODE_FAVORITES ? fav_gis[sel_fav]
                 : ep_gi(sel_series, sel_season, sel_ep);
        menu_gi = gi;
        menu_sel = 0;
        menu_open = 1;
        bottom_dirty = 1;
        char stem[16];
        ep_stem(gi, stem, sizeof stem);
        lg("sub-menu capitulo %s abierto", stem);
        return;
    }
    if (act == ACT_CONFIG && mode != MODE_PLAYING &&
        mode != MODE_SETTINGS) {
        settings_return = mode;
        mode = MODE_SETTINGS;
        bottom_dirty = 1;
        lg("configuracion abierta desde modo %d", settings_return);
        return;
    }
    if (mode == MODE_SETTINGS) {
        if (act == ACT_UP) {
            sel_setting = (sel_setting + SETTINGS_ROWS - 1) %
                          SETTINGS_ROWS;
            bottom_dirty = 1;
        } else if (act == ACT_DOWN) {
            sel_setting = (sel_setting + 1) % SETTINGS_ROWS;
            bottom_dirty = 1;
        } else if (act == ACT_LEFT || act == ACT_L)
            cycle_setting(sel_setting, -1);
        else if (act == ACT_RIGHT || act == ACT_R ||
                 act == ACT_A || act == ACT_START)
            cycle_setting(sel_setting, 1);
        else if (act == ACT_B || act == ACT_SELECT ||
                 act == ACT_CONFIG) {
            mode = settings_return;
            bottom_dirty = 1;
            refresh_top_after_config();
            lg("configuracion cerrada, vuelta a modo %d", mode);
        }
        return;
    }
    if (mode == MODE_SERIES) {
        /* Menu de inicio (0.50): caratulas Ash/Liko arriba y fila
         * de tarjetas poster Continuar/Favoritos/Historial/
         * Aleatorio/Configuracion/Info abajo. Izquierda/derecha
         * (y L/R) dentro de la fila, arriba/abajo entre filas sin
         * vuelta; A entra, B sale. Tarjetas sin contenido
         * atenuadas y A sin efecto en ellas. */
        if (act == ACT_LEFT || act == ACT_L) {
            if (sel_home == 1) sel_home = 0;
            else if (sel_home > 2) sel_home--;
            bottom_dirty = 1;
        } else if (act == ACT_RIGHT || act == ACT_R) {
            if (sel_home == 0) sel_home = 1;
            else if (sel_home >= 2 && sel_home < 7) sel_home++;
            bottom_dirty = 1;
        } else if (act == ACT_DOWN) {
            if (sel_home == 0) sel_home = 2;
            else if (sel_home == 1) sel_home = 5;
            bottom_dirty = 1;
        } else if (act == ACT_UP) {
            if (sel_home >= 2) sel_home = sel_home <= 4 ? 0 : 1;
            bottom_dirty = 1;
        }
        if (sel_home < 2) sel_series = sel_home;
        if (act == ACT_A || act == ACT_START) {
            if (sel_home < 2) {
                mode = MODE_SEASONS;
                sel_season = grid_sel[sel_series];
                if (sel_season < 0 ||
                    sel_season >= SERIES_SEASONS[sel_series])
                    sel_season = 0;
                bottom_dirty = 1;
                lg("catalogo: serie %s (%d temporadas)",
                   series_short(sel_series),
                   SERIES_SEASONS[sel_series]);
            } else if (sel_home == 2) {
                if (cont_season) {
                    return_list_mode = 0;
                    start_continue();
                } else lg("continuar: sin estado guardado");
            } else if (sel_home == 3) {
                if (fav_count) {
                    mode = MODE_FAVORITES;
                    rebuild_favorites();
                    fav_scroll = 0;
                    bottom_dirty = 1;
                    lg("catalogo: favoritos (%d capitulos)",
                       fav_count);
                } else lg("favoritos: ninguno marcado");
            } else if (sel_home == 4) {
                if (hist_count) {
                    mode = MODE_HISTORY;
                    sel_hist = 0; hist_scroll = 0;
                    bottom_dirty = 1;
                    lg("catalogo: historial (%d capitulos)",
                       hist_count);
                } else lg("historial: vacio");
            } else if (sel_home == 5) {
                int gi = (int)(rand() % EPISODES_TOTAL);
                int series, season_idx, ep_idx;
                if (gi_to_ep(gi, &series, &season_idx, &ep_idx)) {
                    return_list_mode = 0;
                    lg("aleatorio: %s T%02dE%02d de %d capitulos",
                       series_short(series), season_idx + 1,
                       ep_idx + 1, EPISODES_TOTAL);
                    start_episode(series, season_idx, ep_idx);
                }
            } else if (sel_home == 6) {
                settings_return = MODE_SERIES;
                mode = MODE_SETTINGS;
                bottom_dirty = 1;
                lg("configuracion abierta desde tarjeta de inicio");
            } else {
                mode = MODE_INFO;
                info_scroll = 0;
                bottom_dirty = 1;
                lg("info abierta");
            }
        } else if (act == ACT_B || act == ACT_SELECT) {
            exit_sel = 1;
            exit_open = 1;
            bottom_dirty = 1;
            lg("confirmacion de cierre abierta");
        }
    } else if (mode == MODE_INFO) {
        if (act == ACT_UP) info_scroll_by(-1);
        else if (act == ACT_DOWN) info_scroll_by(1);
        else if (act == ACT_LEFT || act == ACT_L)
            info_scroll_by(-(INFO_LINES_VISIBLE - 1));
        else if (act == ACT_RIGHT || act == ACT_R)
            info_scroll_by(INFO_LINES_VISIBLE - 1);
        else if (act == ACT_B || act == ACT_SELECT) {
            mode = MODE_SERIES; bottom_dirty = 1;
        }
    } else if (mode == MODE_SEASONS) {
        /* Rejilla 2D de temporadas, 4 por fila, solo temporadas
         * (0.50), sin vuelta infinita (0.28). */
        int total = grid_total(sel_series);
        int idx = grid_idx_of(sel_series, sel_season);
        if (act == ACT_LEFT) { if (idx > 0) idx--; }
        else if (act == ACT_RIGHT) { if (idx < total - 1) idx++; }
        else if (act == ACT_UP || act == ACT_L) {
            if (idx >= GRID_COLS) idx -= GRID_COLS;
        } else if (act == ACT_DOWN || act == ACT_R) {
            if (idx + GRID_COLS < total) idx += GRID_COLS;
            else if (idx / GRID_COLS < (total - 1) / GRID_COLS)
                idx = total - 1;
        }
        if (act == ACT_LEFT || act == ACT_RIGHT || act == ACT_UP ||
            act == ACT_DOWN || act == ACT_L || act == ACT_R) {
            sel_season = grid_sel_of(sel_series, idx);
            grid_sel[sel_series] = sel_season;
            bottom_dirty = 1;
        } else if (act == ACT_A || act == ACT_START) {
            mode = MODE_EPISODES; sel_ep = 0; ep_scroll = 0;
            bottom_dirty = 1;
            draw_season_top(sel_series, sel_season);
            lg("catalogo: %s temporada %d (%d capitulos)",
               series_short(sel_series), sel_season + 1,
               season_count(sel_series, sel_season));
        } else if (act == ACT_B || act == ACT_SELECT) {
            grid_sel[sel_series] = sel_season;
            sel_home = sel_series;
            mode = MODE_SERIES; bottom_dirty = 1;
            draw_welcome_top();
        }
    } else if (mode == MODE_FAVORITES || mode == MODE_HISTORY) {
        int is_hist = mode == MODE_HISTORY;
        int n = is_hist ? hist_count : fav_count;
        int *sel_p = is_hist ? &sel_hist : &sel_fav;
        if (!n) { mode = MODE_SERIES; bottom_dirty = 1; return; }
        if (act == ACT_UP) {
            *sel_p = (*sel_p + n - 1) % n; bottom_dirty = 1;
        } else if (act == ACT_DOWN) {
            *sel_p = (*sel_p + 1) % n; bottom_dirty = 1;
        } else if (act == ACT_LEFT || act == ACT_L) {
            *sel_p = (*sel_p - 5 + n) % n; bottom_dirty = 1;
        } else if (act == ACT_RIGHT || act == ACT_R) {
            *sel_p = (*sel_p + 5) % n; bottom_dirty = 1;
        } else if (act == ACT_A || act == ACT_START) {
            int series, season_idx, ep_idx;
            int gi = is_hist ? hist_gis[*sel_p] : fav_gis[*sel_p];
            if (gi_to_ep(gi, &series, &season_idx, &ep_idx)) {
                return_list_mode = mode;
                start_episode(series, season_idx, ep_idx);
            }
        } else if (act == ACT_B || act == ACT_SELECT) {
            mode = MODE_SERIES; bottom_dirty = 1;
            draw_welcome_top();
        }
    } else if (mode == MODE_EPISODES) {
        int n = season_count(sel_series, sel_season);
        if (act == ACT_UP) {
            sel_ep = (sel_ep + n - 1) % n; bottom_dirty = 1;
        } else if (act == ACT_DOWN) {
            sel_ep = (sel_ep + 1) % n; bottom_dirty = 1;
        } else if (act == ACT_LEFT || act == ACT_L) {
            sel_ep = (sel_ep - 5 + n) % n; bottom_dirty = 1;
        } else if (act == ACT_RIGHT || act == ACT_R) {
            sel_ep = (sel_ep + 5) % n; bottom_dirty = 1;
        } else if (act == ACT_A || act == ACT_START) {
            return_list_mode = 0;
            start_episode(sel_series, sel_season, sel_ep);
        } else if (act == ACT_B || act == ACT_SELECT) {
            mode = MODE_SEASONS; bottom_dirty = 1;
            draw_welcome_top();
        }
    } else { /* MODE_PLAYING */
        if (act == ACT_A || act == ACT_START) {
            if (ended_eof) start_next();
            else if (ended)
                start_episode(cur_series, cur_season - 1, cur_ep - 1);
            else toggle_pause();
        } else if (act == ACT_NEXT || act == ACT_MENU) start_next();
        else if (act == ACT_B || act == ACT_SELECT) back_to_catalog();
        else if (act == ACT_LEFT || act == ACT_L) seek_rel(-10);
        else if (act == ACT_RIGHT || act == ACT_R) seek_rel(10);
    }
}

/* Entrada unificada: una tabla codigo->accion. Cruceta como
 * BTN_DPAD_*, teclas KEY_* o ejes; palanca izquierda 2D en
 * rejillas/inicio y solo vertical en listas (0.20-0.27). */
static const struct { int code; int act; } KEY_MAP[] = {
    {305, ACT_A}, {304, ACT_B},
    {307, ACT_MENU},            /* X: sub-menu / siguiente */
    {306, ACT_NEXT},            /* Y: siguiente en reproduccion */
    {310, ACT_L}, {311, ACT_R}, {312, ACT_L}, {313, ACT_NEXT},
    {314, ACT_SELECT}, {315, ACT_START},
    {316, ACT_CONFIG},          /* boton Anbernic (BTN_MODE) */
    {544, ACT_UP}, {545, ACT_DOWN},
    {546, ACT_LEFT}, {547, ACT_RIGHT},
    {103, ACT_UP}, {108, ACT_DOWN},
    {105, ACT_LEFT}, {106, ACT_RIGHT},
    {164, ACT_CONFIG}, {207, ACT_CONFIG},
};
static int map_key(int code) {
    for (size_t i = 0; i < sizeof KEY_MAP / sizeof KEY_MAP[0]; i++)
        if (KEY_MAP[i].code == code) return KEY_MAP[i].act;
    return ACT_NONE;
}
static int held_act = ACT_NONE;
static int held_mode = -1, held_menu = 0, held_exit = 0;
static int held_stick = 0;
static double held_next = 0;
static int axis_x = 0, axis_y = 0;
static int src_x[2] = {0, 0}, src_y[2] = {0, 0};
static int src_mag_x[2] = {0, 0}, src_mag_y[2] = {0, 0};
static int stick_mag = 0;
static void log_raw_once(struct input_event *ev, int act) {
    /* EV_KEY=1 (codigos hasta 767) y EV_ABS=3 (hasta 63): la
     * tabla anterior (type*512 + code&511 en 1024) dejaba fuera
     * todos los ejes y colisionaba BTN_DPAD 544-547 con teclas. */
    static unsigned char seen[4][768];
    if (!debug_log) return;
    if (ev->type >= 4 || ev->code >= 768 || seen[ev->type][ev->code])
        return;
    seen[ev->type][ev->code] = 1;
    dbg("input crudo type=%d code=%d value=%d -> accion %d",
        ev->type, ev->code, ev->value, act);
}
static int axis_dir(int code, int value, int dead_pct, int *mag) {
    int min = -32768, max = 32767;
    for (int i = 0; i < axis_range_n; i++)
        if (axis_range[i].code == code) {
            min = axis_range[i].min;
            max = axis_range[i].max;
        }
    int center = (min + max) / 2;
    int range = (max - min) / 2;
    if (range <= 0) { *mag = 0; return 0; }
    int v = value - center;
    *mag = abs(v) * 1000 / range;
    if (*mag < dead_pct * 10) return 0;
    return v < 0 ? -1 : 1;
}
static void press_action(int act, int from_stick) {
    if (mode == MODE_PLAYING && wake_bottom_if_off()) return;
    int mode_before = mode, menu_before = menu_open;
    int exit_before = exit_open;
    handle_action(act);
    if (mode != mode_before || menu_open != menu_before ||
        exit_open != exit_before) {
        /* La pulsacion cambio de pantalla: no repetir en la nueva. */
        held_act = ACT_NONE;
        return;
    }
    if (act == ACT_UP || act == ACT_DOWN || act == ACT_LEFT ||
        act == ACT_RIGHT || act == ACT_L || act == ACT_R) {
        held_act = act;
        held_mode = mode; held_menu = menu_open; held_exit = exit_open;
        held_stick = from_stick;
        held_next = elapsed_s() + (from_stick ? 0.5 : 0.4);
    }
}
static void poll_joypad(void) {
    for (int jf = 0; jf < joy_count; jf++) {
        struct input_event ev;
        while (read(joy_fds[jf], &ev, sizeof ev) == (ssize_t)sizeof ev) {
            if (ev.type == EV_KEY) {
                int act = map_key(ev.code);
                log_raw_once(&ev, act);
                if (act == ACT_NONE) continue;
                if (ev.value == 1) press_action(act, 0);
                else if (ev.value == 0 && held_act == act &&
                         !axis_x && !axis_y)
                    held_act = ACT_NONE;
            } else if (ev.type == EV_ABS) {
                int src = -1, is_y = 0, is_stick = 0;
                switch (ev.code) {
                case ABS_HAT0X: src = 0; break;
                case ABS_HAT0Y: src = 0; is_y = 1; break;
                case ABS_X:     src = 1; is_stick = 1; break;
                case ABS_Y:     src = 1; is_y = 1; is_stick = 1; break;
                }
                int mag = 0;
                int dir = src >= 0
                    ? axis_dir(ev.code, ev.value,
                               is_stick ? 50 : 35, &mag) : 0;
                int list_mode = mode == MODE_EPISODES ||
                    mode == MODE_FAVORITES || mode == MODE_HISTORY ||
                    mode == MODE_SETTINGS || mode == MODE_INFO ||
                    menu_open || exit_open;
                int act = ACT_NONE;
                if (src >= 0 && dir &&
                    !(is_stick && !is_y && list_mode))
                    act = is_y ? (dir < 0 ? ACT_UP : ACT_DOWN)
                               : (dir < 0 ? ACT_LEFT : ACT_RIGHT);
                log_raw_once(&ev, act);
                if (src < 0) continue;
                if (is_y) { src_y[src] = dir; src_mag_y[src] = mag; }
                else { src_x[src] = dir; src_mag_x[src] = mag; }
                int nx = 0, ny = 0, from_stick = 0;
                for (int i = 0; i < 2; i++) {
                    if (i == 1 && list_mode) {
                        if (src_y[i]) {
                            ny = src_y[i]; nx = 0; from_stick = 1;
                            stick_mag = src_mag_y[i];
                        } else stick_mag = 0;
                    } else if (i == 1) {
                        if (src_x[i] && src_mag_x[i] >= src_mag_y[i]) {
                            nx = src_x[i]; ny = 0; from_stick = 1;
                            stick_mag = src_mag_x[i];
                        } else if (src_y[i]) {
                            ny = src_y[i]; nx = 0; from_stick = 1;
                            stick_mag = src_mag_y[i];
                        } else stick_mag = 0;
                    } else {
                        if (src_x[i]) { nx = src_x[i]; from_stick = 0; }
                        if (src_y[i]) { ny = src_y[i]; from_stick = 0; }
                    }
                }
                if (nx != axis_x || ny != axis_y) {
                    axis_x = nx; axis_y = ny;
                    if (ny)
                        press_action(ny < 0 ? ACT_UP : ACT_DOWN,
                                     from_stick);
                    else if (nx)
                        press_action(nx < 0 ? ACT_LEFT : ACT_RIGHT,
                                     from_stick);
                    else if (held_act == ACT_UP ||
                             held_act == ACT_DOWN ||
                             held_act == ACT_LEFT ||
                             held_act == ACT_RIGHT)
                        held_act = ACT_NONE;
                }
            } else {
                log_raw_once(&ev, ACT_NONE);
            }
        }
    }
    int list_mode = mode == MODE_EPISODES || mode == MODE_FAVORITES ||
        mode == MODE_HISTORY || mode == MODE_SETTINGS ||
        mode == MODE_INFO || menu_open || exit_open;
    if (held_stick && list_mode &&
        (held_act == ACT_LEFT || held_act == ACT_RIGHT))
        held_act = ACT_NONE;
    if (held_act != ACT_NONE &&
        (mode != held_mode || menu_open != held_menu ||
         exit_open != held_exit))
        held_act = ACT_NONE; /* cambio de modo: no arrastrar */
    if (held_act != ACT_NONE && elapsed_s() >= held_next) {
        if (held_stick && stick_mag < 850) {
            held_next = elapsed_s() + 0.05;
        } else if (wake_bottom_if_off()) {
            held_act = ACT_NONE;
        } else {
            handle_action(held_act);
            held_next = elapsed_s() + (held_stick ? 0.25 : 0.12);
        }
    }
}

/* ---------- dibujo inferior: catalogo ---------- */
static void solid_bg(SDL_Renderer *r) {
    fill_rect(r, 0, 0, 1024, 768, UI_BG_R, UI_BG_G, UI_BG_B);
}
static void draw_row_selector(SDL_Renderer *r, int y, int h) {
    fill_rect(r, 0, y, 1024, h, 21, 75, 147);
}
static void draw_white_frame(SDL_Renderer *r, int x, int y, int w,
                             int h) {
    int t = 6;
    fill_rect(r, x - t, y - t, w + 2 * t, t, 255, 255, 255);
    fill_rect(r, x - t, y + h, w + 2 * t, t, 255, 255, 255);
    fill_rect(r, x - t, y - t, t, h + 2 * t, 255, 255, 255);
    fill_rect(r, x + w, y - t, t, h + 2 * t, 255, 255, 255);
}
/* Degradado negro de borde en capitulos (0.38): textura 1x120
 * alfa reutilizada por sentido, reserva a franjas 1px. */
static void draw_ep_fade(SDL_Renderer *r, int top) {
    int idx = top ? 1 : 0;
    if (!ep_fade_tex[idx] && p_SDL_CreateTexture &&
        p_SDL_UpdateTexture) {
        uint32_t px[120];
        for (int i = 0; i < 120; i++) {
            double t = top ? (119 - i) / 119.0 : i / 119.0;
            double a = t * t * (3 - 2 * t);
            px[i] = (uint32_t)(a * 255) << 24;
        }
        ep_fade_tex[idx] = p_SDL_CreateTexture(
            r, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC,
            1, 120);
        if (ep_fade_tex[idx]) {
            p_SDL_UpdateTexture(ep_fade_tex[idx], NULL, px, 4);
            if (p_SDL_SetTextureBlendMode)
                p_SDL_SetTextureBlendMode(ep_fade_tex[idx],
                                          SDL_BLENDMODE_BLEND);
        }
    }
    int y = top ? 0 : 768 - 120;
    if (ep_fade_tex[idx] && p_SDL_RenderCopy) {
        SDL_Rect dst = {0, y, 1024, 120};
        if (p_SDL_SetRenderDrawBlendMode)
            p_SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
        p_SDL_RenderCopy(r, ep_fade_tex[idx], NULL, &dst);
        return;
    }
    for (int i = 0; i < 120; i += 4) {
        double t = top ? (119 - i) / 119.0 : i / 119.0;
        int v = (int)((1 - t * t * (3 - 2 * t)) * 255);
        fill_rect(r, 0, y + i, 1024, 4, v, v, v);
    }
}

/* Tarjeta de inicio (0.52): solo el rectangulo de su color con el
 * icono Lucide nuevo encima (sin degradado, anillos ni icono viejo
 * dibujado a mano de la 0.50) y la banda de titulo oscura como las
 * caratulas (maqueta referencias/series-0.52-preview.jpg). */
static void draw_home_card(SDL_Renderer *r, int i, int x, int y,
                           int avail, int selected) {
    static const int color[6][3] = {
        {13, 71, 161},   /* Continuar */
        {74, 20, 140},   /* Favoritos */
        {0, 105, 92},    /* Historial */
        {183, 28, 28},   /* Aleatorio */
        {55, 71, 79},    /* Configuracion */
        {21, 101, 192},  /* Info */
    };
    static const int iconos[6] = {
        ICONO_CONTINUAR, ICONO_FAVORITOS, ICONO_HISTORIAL,
        ICONO_ALEATORIO, ICONO_CONFIG, ICONO_INFO,
    };
    static const int labels[6] = {
        UI_CONTINUE, UI_FAVORITES, UI_HISTORY,
        UI_RANDOM, UI_SETTINGS, UI_INFO,
    };
    const int w = 152, h = 240;
    int cr = color[i][0], cg = color[i][1], cb = color[i][2];
    if (!avail) { cr = cr / 2 + 20; cg = cg / 2 + 26; cb = cb / 2 + 40; }
    fill_rect(r, x, y, w, h, cr, cg, cb);
    int cx = x + w / 2;
    int ir = avail ? 255 : UI_SEC_R;
    int ig = avail ? 255 : UI_SEC_G;
    int ib = avail ? 255 : UI_SEC_B;
    /* Icono 96 centrado en el area sobre la banda (168 px). */
    if (avail && i == 1)
        draw_icono(r, iconos[i], cx, y + 84,
                   UI_ACCENT_R, UI_ACCENT_G, UI_ACCENT_B);
    else
        draw_icono(r, iconos[i], cx, y + 84, ir, ig, ib);
    /* Banda de titulo como las caratulas. */
    fill_rect(r, x, y + h - 72, w, 72, 4, 24, 66);
    const char *label = ui(labels[i]);
    draw_ui_text(r, FUENTE_TAM_20,
                 cx - ui_text_w(FUENTE_TAM_20, label) / 2, y + h - 62,
                 ir, ig, ib, label);
    char sub[48] = "";
    if (i == 0 && cont_season)
        snprintf(sub, sizeof sub, "%s S%d · Ep. %d",
                 series_short(cont_series), cont_season, cont_ep);
    else if (i == 1 && fav_count)
        snprintf(sub, sizeof sub, "%d %s", fav_count, ui(UI_EPISODES));
    else if (i == 2 && hist_count)
        snprintf(sub, sizeof sub, "%s",
                 cfg_app_lang ? "last 10" : "últimos 10");
    else if (i == 3)
        snprintf(sub, sizeof sub, "%d %s", EPISODES_TOTAL,
                 cfg_app_lang ? "eps." : "caps.");
    else if (i == 5)
        snprintf(sub, sizeof sub, "v%s", POKETV_VERSION);
    if (sub[0]) {
        char tbuf[48];
        trunc_width(tbuf, sizeof tbuf, FUENTE_TAM_20, sub, w - 12);
        draw_ui_text(r, FUENTE_TAM_20,
                     cx - ui_text_w(FUENTE_TAM_20, tbuf) / 2,
                     y + h - 34, UI_SEC_R, UI_SEC_G, UI_SEC_B, tbuf);
    }
    if (selected) draw_white_frame(r, x, y, w, h);
}

/* Sub-menu de capitulo (0.50): overlay centrado, selector limpio
 * borde a borde del panel. B/X cierra, A ejecuta. */
#define MENU_PANEL_X 192
#define MENU_PANEL_W 640
#define MENU_ROW_H 64
static int menu_panel_y(void) {
    return (768 - (88 + MENU_ROWS * MENU_ROW_H + 24)) / 2;
}
static void draw_episode_menu(SDL_Renderer *r) {
    int gi = menu_gi;
    int series, season_idx, ep_idx;
    if (!gi_to_ep(gi, &series, &season_idx, &ep_idx)) return;
    /* Velo oscuro sobre la lista. */
    if (p_SDL_SetRenderDrawBlendMode)
        p_SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    p_SDL_SetRenderDrawColor(r, 0, 0, 0, 150);
    SDL_Rect veil = {0, 0, 1024, 768};
    p_SDL_RenderFillRect(r, &veil);
    int x = MENU_PANEL_X, w = MENU_PANEL_W;
    int y = menu_panel_y();
    int h = 88 + MENU_ROWS * MENU_ROW_H + 24;
    fill_rect(r, x, y, w, h, 8, 40, 86);
    char line[192], tbuf[160];
    snprintf(line, sizeof line, "%s S%d · Ep. %d - %s",
             series_short(series), season_idx + 1, ep_idx + 1,
             ep_title(gi));
    trunc_width(tbuf, sizeof tbuf, FUENTE_TAM_26, line, w - 48);
    draw_ui_text(r, FUENTE_TAM_26, x + 24, y + 24, 255, 255, 255,
                 tbuf);
    const char *opts[MENU_ROWS];
    opts[0] = cfg_app_lang ? "Play" : "Reproducir";
    opts[1] = favorites[gi]
        ? (cfg_app_lang ? "Remove favorite" : "Quitar favorito")
        : (cfg_app_lang ? "Mark favorite" : "Marcar favorito");
    opts[2] = watched[gi]
        ? (cfg_app_lang ? "Mark unwatched" : "Quitar visto")
        : (cfg_app_lang ? "Mark watched" : "Marcar visto");
    opts[3] = cfg_app_lang ? "Go to season" : "Ir a su temporada";
    for (int i = 0; i < MENU_ROWS; i++) {
        int ry = y + 88 + i * MENU_ROW_H;
        if (i == menu_sel) fill_rect(r, x, ry, w, MENU_ROW_H,
                                     21, 75, 147);
        /* 0.51: sin marcas en el sub-menu; el texto
         * marcar/quitar favorito/visto basta. */
        draw_ui_text(r, FUENTE_TAM_26, x + 24, ry + 16,
                     255, 255, 255, opts[i]);
    }
}

/* Confirmacion de cierre (0.56): mismo panel que el sub-menu de
 * capitulo, selector limpio borde a borde del panel. 0.57: el
 * panel termina justo debajo de Cancelar, sin la fila de 24 px
 * que sobraba abajo (88 de cabecera + 2 filas de 64 = 216,
 * centrado en y=276; maqueta referencias/cierre-0.57-preview.jpg). */
#define EXIT_PANEL_H (88 + 2 * MENU_ROW_H)
static int exit_panel_y(void) {
    return (768 - EXIT_PANEL_H) / 2;
}
static void draw_exit_menu(SDL_Renderer *r) {
    if (p_SDL_SetRenderDrawBlendMode)
        p_SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    p_SDL_SetRenderDrawColor(r, 0, 0, 0, 150);
    SDL_Rect veil = {0, 0, 1024, 768};
    p_SDL_RenderFillRect(r, &veil);
    int x = MENU_PANEL_X, w = MENU_PANEL_W;
    int y = exit_panel_y();
    fill_rect(r, x, y, w, EXIT_PANEL_H, 8, 40, 86);
    draw_ui_text(r, FUENTE_TAM_26, x + 24, y + 24, 255, 255, 255,
                 cfg_app_lang ? "Close PokeTV?"
                              : "¿Cerrar PokeTV?");
    const char *opts[2] = {
        cfg_app_lang ? "Close" : "Cerrar",
        cfg_app_lang ? "Cancel" : "Cancelar",
    };
    for (int i = 0; i < 2; i++) {
        int ry = y + 88 + i * MENU_ROW_H;
        if (i == exit_sel) fill_rect(r, x, ry, w, MENU_ROW_H,
                                     21, 75, 147);
        draw_ui_text(r, FUENTE_TAM_26, x + 24, ry + 16,
                     255, 255, 255, opts[i]);
    }
}

/* Valor actual de cada fila de configuracion; lo comparten el
 * dibujo (chevrones a los costados) y el tactil (direccion segun
 * el lado del valor que se toque). */
static void setting_value(int i, char *buf, size_t cap) {
    switch (i) {
    case 0:
        snprintf(buf, cap, "%s", cfg_app_lang ? "English" : "Español");
        break;
    case 1:
        snprintf(buf, cap, "%s", TITLE_LANG_LABELS[cfg_title_lang]);
        break;
    case 2:
        snprintf(buf, cap, "%s", cfg_desc_lang ? "English" : "Latino");
        break;
    case 3:
        snprintf(buf, cap, "%s", lang_label(audio_pref));
        break;
    case 4:
        snprintf(buf, cap, "%s", ui(cfg_panel_off ? UI_YES : UI_NO));
        break;
    default:
        snprintf(buf, cap, "%s", SPEED_LABELS[speed_idx]);
        break;
    }
}

static void draw_catalog(SDL_Renderer *r) {
    solid_bg(r);
    if (mode == MODE_SETTINGS) {
        /* Sin titulo arriba (0.57): solo las opciones, centradas
         * (geometria en SETTINGS_ROW_*; maqueta
         * referencias/configuracion-0.57-preview.jpg). Chevrones
         * Lucide de 32 px a los costados del valor en vez de
         * < >, tintados como el valor. */
        static const int labels[SETTINGS_ROWS] = {
            UI_APP_LANG, UI_TITLE_LANG, UI_DESC_LANG,
            UI_AUDIO_PREF, UI_PANEL_OFF, UI_SPEED,
        };
        for (int i = 0; i < SETTINGS_ROWS; i++) {
            int y = SETTINGS_ROW_Y0 + i * SETTINGS_ROW_STEP;
            char value[64];
            setting_value(i, value, sizeof value);
            if (i == sel_setting)
                draw_row_selector(r, y, SETTINGS_ROW_H);
            draw_ui_text(r, FUENTE_TAM_26, 88, y + 24,
                         255, 255, 255, ui(labels[i]));
            int vr = i == sel_setting ? UI_SEC_SEL_R : UI_SEC_R;
            int vg = i == sel_setting ? UI_SEC_SEL_G : UI_SEC_G;
            int vb = i == sel_setting ? UI_SEC_SEL_B : UI_SEC_B;
            int vw = ui_text_w(FUENTE_TAM_26, value);
            int vleft = SETTINGS_VALUE_RIGHT - vw;
            draw_ui_text(r, FUENTE_TAM_26, vleft, y + 24,
                         vr, vg, vb, value);
            draw_icono(r, ICONO_CHEVRON_IZQ, vleft - 24,
                       y + SETTINGS_ROW_H / 2, vr, vg, vb);
            draw_icono(r, ICONO_CHEVRON_DER, SETTINGS_CHEVRON_R_CX,
                       y + SETTINGS_ROW_H / 2, vr, vg, vb);
        }
        p_SDL_RenderPresent(r);
        return;
    }
    if (mode == MODE_INFO) {
        /* Titulo fijo a 34 y cuerpo a 26 deslizable (0.57):
         * 15 lineas visibles, barra a la derecha si sobran
         * (maquetas referencias/info-0.57-preview.jpg y
         * -final-preview.jpg). */
        draw_ui_text(r, FUENTE_TAM_34, 64, 48, 255, 255, 255,
                     "PokeTV " POKETV_VERSION);
        if (info_scroll > info_max_scroll())
            info_scroll = info_max_scroll();
        if (info_scroll < 0) info_scroll = 0;
        for (int i = 0; i < INFO_LINES_VISIBLE; i++) {
            int idx = info_scroll + i;
            if (idx >= INFO_LINES_N) break;
            const char *line = cfg_app_lang ? INFO_LINES[idx].en
                                            : INFO_LINES[idx].es;
            if (!line[0]) continue;
            if (INFO_LINES[idx].heading)
                draw_ui_text(r, FUENTE_TAM_26, 64,
                             INFO_Y0 + i * INFO_LINE_H,
                             255, 255, 255, line);
            else
                draw_ui_text(r, FUENTE_TAM_26, 64,
                             INFO_Y0 + i * INFO_LINE_H,
                             UI_SEC_R, UI_SEC_G, UI_SEC_B, line);
        }
        if (info_max_scroll() > 0) {
            int track_y = INFO_Y0;
            int track_h = INFO_LINES_VISIBLE * INFO_LINE_H - 16;
            int thumb_h = track_h * INFO_LINES_VISIBLE / INFO_LINES_N;
            int thumb_y = track_y + (track_h - thumb_h) *
                          info_scroll / info_max_scroll();
            fill_rect(r, 984, track_y, 6, track_h, 21, 75, 147);
            fill_rect(r, 984, thumb_y, 6, thumb_h, 255, 255, 255);
        }
        p_SDL_RenderPresent(r);
        return;
    }
    if (mode == MODE_SERIES) {
        /* Inicio 0.50: caratulas arriba, tarjetas poster abajo. */
        for (int i = 0; i < SERIES_COUNT; i++) {
            int x = SERIES_X + i * (SERIES_CARD_W + SERIES_GAP_X);
            int y = SERIES_Y;
            if (!draw_cover(r, cover_idx_series(i), x, y,
                            SERIES_CARD_W, SERIES_CARD_H)) {
                p_SDL_SetRenderDrawColor(r, 70, 130, 190, 255);
                SDL_Rect fr2[4] = {
                    {x, y, SERIES_CARD_W, 2},
                    {x, y + SERIES_CARD_H - 2, SERIES_CARD_W, 2},
                    {x, y, 2, SERIES_CARD_H},
                    {x + SERIES_CARD_W - 2, y, 2, SERIES_CARD_H},
                };
                for (int k = 0; k < 4; k++)
                    p_SDL_RenderFillRect(r, &fr2[k]);
                const char *label = ui(i ? UI_SERIES_LIKO
                                          : UI_SERIES_ASH);
                draw_ui_text(r, FUENTE_TAM_34,
                             x + (SERIES_CARD_W -
                                  ui_text_w(FUENTE_TAM_34, label)) / 2,
                             y + 180, 255, 255, 255, label);
            }
            if (sel_home == i)
                draw_white_frame(r, x, y, SERIES_CARD_W,
                                 SERIES_CARD_H);
        }
        for (int i = 0; i < 6; i++) {
            int avail = i == 0 ? cont_season != 0
                        : i == 1 ? fav_count > 0
                        : i == 2 ? hist_count > 0 : 1;
            draw_home_card(r, i, 16 + i * (152 + 16), HOME_CARDS_Y, avail,
                           sel_home == i + 2);
        }
        if (exit_open) draw_exit_menu(r);
        p_SDL_RenderPresent(r);
        return;
    }
    if (mode == MODE_SEASONS) {
        if (sel_season < 0) sel_season = 0;
        int total = grid_total(sel_series);
        int sel = grid_idx_of(sel_series, sel_season);
        int sel_row = sel / GRID_COLS;
        int rows_total = (total + GRID_COLS - 1) / GRID_COLS;
        int *scroll = &grid_scroll[sel_series];
        if (sel_row < *scroll) *scroll = sel_row;
        if (sel_row > *scroll + 1) *scroll = sel_row - 1;
        if (*scroll > rows_total - 2)
            *scroll = rows_total > 2 ? rows_total - 2 : 0;
        if (*scroll < 0) *scroll = 0;
        int gx, gy, ggap;
        grid_geom(total, &gx, &gy, &ggap);
        for (int idx = 0; idx < total; idx++) {
            int row = idx / GRID_COLS - *scroll;
            if (row < 0 || row > 1) continue;
            int x = gx + (idx % GRID_COLS) * (CARD_DST_W + ggap);
            int y = gy + row * (CARD_DST_H + GRID_GAP_Y);
            if (!draw_cover(r, cover_idx_season(sel_series, idx),
                            x, y, CARD_DST_W, CARD_DST_H)) {
                p_SDL_SetRenderDrawColor(r, 70, 130, 190, 255);
                SDL_Rect fr2[4] = {
                    {x, y, CARD_DST_W, 2},
                    {x, y + CARD_DST_H - 2, CARD_DST_W, 2},
                    {x, y, 2, CARD_DST_H},
                    {x + CARD_DST_W - 2, y, 2, CARD_DST_H},
                };
                for (int k = 0; k < 4; k++)
                    p_SDL_RenderFillRect(r, &fr2[k]);
                char line[96], l1[128], l2[128];
                season_label(sel_series, idx, line, sizeof line);
                wrap_2lines(line, FUENTE_TAM_26, CARD_DST_W - 24,
                            l1, sizeof l1, l2, sizeof l2);
                draw_ui_text(r, FUENTE_TAM_26,
                             x + (CARD_DST_W -
                                  ui_text_w(FUENTE_TAM_26, l1)) / 2,
                             y + 120, 255, 255, 255, l1);
                if (l2[0])
                    draw_ui_text(r, FUENTE_TAM_26,
                                 x + (CARD_DST_W -
                                      ui_text_w(FUENTE_TAM_26, l2)) / 2,
                                 y + 152, 255, 255, 255, l2);
                char count[32];
                snprintf(count, sizeof count, "%d %s",
                         season_count(sel_series, idx),
                         ui(UI_EPISODES));
                draw_ui_text(r, FUENTE_TAM_20,
                             x + (CARD_DST_W -
                                  ui_text_w(FUENTE_TAM_20, count)) / 2,
                             y + 200, UI_SEC_R, UI_SEC_G, UI_SEC_B,
                             count);
            }
            if (idx == sel)
                draw_white_frame(r, x, y, CARD_DST_W, CARD_DST_H);
        }
        p_SDL_RenderPresent(r);
        return;
    }
    /* Capitulos / Favoritos / Historial: misma tira. */
    int is_fav = mode == MODE_FAVORITES;
    int is_hist = mode == MODE_HISTORY;
    int is_list = is_fav || is_hist;
    int total = is_hist ? hist_count
                : is_fav ? fav_count
                         : season_count(sel_series, sel_season);
    int *scroll_p = is_hist ? &hist_scroll
                    : is_fav ? &fav_scroll : &ep_scroll;
    int sel_row = is_hist ? sel_hist : is_fav ? sel_fav : sel_ep;
    if (sel_row < *scroll_p) *scroll_p = sel_row;
    if (sel_row >= *scroll_p + EP_ROWS_VISIBLE)
        *scroll_p = sel_row - EP_ROWS_VISIBLE + 1;
    if (*scroll_p > total - EP_ROWS_VISIBLE)
        *scroll_p = total > EP_ROWS_VISIBLE
                        ? total - EP_ROWS_VISIBLE : 0;
    if (*scroll_p < 0) *scroll_p = 0;
    for (int i = 0; i < EP_ROWS_DRAWN && *scroll_p + i < total; i++) {
        int idx = *scroll_p + i;
        int gi = is_hist ? hist_gis[idx]
                 : is_fav ? fav_gis[idx]
                          : ep_gi(sel_series, sel_season, idx);
        int y = CAT_Y + i * (EP_ROW_H + EP_ROW_GAP);
        int selected = idx == sel_row;
        if (selected) draw_row_selector(r, y, EP_ROW_H);
        int dr = selected ? UI_SEC_SEL_R : UI_SEC_R;
        int dg = selected ? UI_SEC_SEL_G : UI_SEC_G;
        int db = selected ? UI_SEC_SEL_B : UI_SEC_B;
        int thumb_x = EP_ROW_X + 18, thumb_y = y + 15;
        SDL_Texture *tt = thumb_texture(gi);
        if (tt && p_SDL_RenderCopy) {
            SDL_Rect dst = {thumb_x, thumb_y, EP_THUMB_W, EP_THUMB_H};
            p_SDL_RenderCopy(r, tt, NULL, &dst);
        } else {
            for (int i2 = 0; i2 < 8; i2++) {
                int g2 = 70 - i2 * 5;
                p_SDL_SetRenderDrawColor(r, 8, (uint8_t)g2,
                                         (uint8_t)(120 + i2 * 10),
                                         255);
                SDL_Rect strip = {thumb_x,
                                  thumb_y + i2 * EP_THUMB_H / 8,
                                  EP_THUMB_W, EP_THUMB_H / 8 + 1};
                p_SDL_RenderFillRect(r, &strip);
            }
            char epn[16];
            int e_series, e_season, e_ep;
            gi_to_ep(gi, &e_series, &e_season, &e_ep);
            snprintf(epn, sizeof epn, "Ep. %d", e_ep + 1);
            draw_ui_text(r, FUENTE_TAM_20,
                         thumb_x + (EP_THUMB_W -
                                    ui_text_w(FUENTE_TAM_20, epn)) / 2,
                         thumb_y + 36, 255, 255, 255, epn);
        }
        int text_x = EP_ROW_X + 194, text_w = EP_ROW_W - 222;
        char line[192], tbuf[160];
        if (is_list) {
            int e_series, e_season, e_ep;
            gi_to_ep(gi, &e_series, &e_season, &e_ep);
            snprintf(line, sizeof line, "%s S%d · Ep. %d - %s%s",
                     series_short(e_series), e_season + 1, e_ep + 1,
                     ep_title(gi),
                     EP_FLAGS[gi] == 2 ? ui(UI_NO_LATINO) : "");
        } else
            snprintf(line, sizeof line, "Ep. %d - %s%s", idx + 1,
                     ep_title(gi),
                     EP_FLAGS[gi] == 2 ? ui(UI_NO_LATINO) : "");
        trunc_width(tbuf, sizeof tbuf, FUENTE_TAM_34, line, text_w);
        draw_ui_text(r, FUENTE_TAM_34, text_x, y + 8,
                     255, 255, 255, tbuf);
        const char *desc0 = ep_desc_cfg(gi);
        const char *desc = desc0[0] ? desc0 : ui(UI_NO_DESC);
        char l1[256], l2[256];
        wrap_2lines(desc, FUENTE_TAM_26, text_w,
                    l1, sizeof l1, l2, sizeof l2);
        draw_ui_text(r, FUENTE_TAM_26, text_x, y + 50, dr, dg, db, l1);
        if (l2[0])
            draw_ui_text(r, FUENTE_TAM_26, text_x, y + 80, dr, dg, db,
                         l2);
        /* Marcas 0.48: banda verde VISTO sin tracking (0.50,
         * Uriel prefirio esa etiqueta) y triangulito amarillo. */
        if (watched[gi]) {
            int band_h = 24, band_w = 88;
            int pts[4][2] = {
                {thumb_x, thumb_y + EP_THUMB_H - band_h},
                {thumb_x + band_w, thumb_y + EP_THUMB_H - band_h},
                {thumb_x + band_w + band_h, thumb_y + EP_THUMB_H},
                {thumb_x, thumb_y + EP_THUMB_H},
            };
            draw_polygon(r, (const int (*)[2])pts, 4, 62, 230, 110);
            draw_ui_text(r, FUENTE_TAM_20, thumb_x + 10,
                         thumb_y + EP_THUMB_H - band_h + 2,
                         6, 42, 24, ui(UI_WATCHED));
        }
        if (favorites[gi]) {
            int leg = 30;
            int pts[3][2] = {{1024 - leg, y}, {1024, y},
                             {1024, y + leg}};
            draw_polygon(r, (const int (*)[2])pts, 3,
                         UI_ACCENT_R, UI_ACCENT_G, UI_ACCENT_B);
        }
    }
    if (total > EP_ROWS_VISIBLE) {
        if (*scroll_p >= total - EP_ROWS_VISIBLE)
            draw_ep_fade(r, 1);
        else
            draw_ep_fade(r, 0);
    }
    if (menu_open) draw_episode_menu(r);
    p_SDL_RenderPresent(r);
}

/* ---------- inferior de reproduccion 0.41 + apagado ----------
 * Dos filas tipo mando de botones cuadrados tactiles sin marcos
 * sobre fondo solido #0A346E, texto blanco y sin guia abajo
 * (maqueta referencias/reproduccion-0.41-preview.jpg). Funcionan
 * anterior, -10 s, pausa/reanudar, +10 s, siguiente y salir;
 * desde 0.44 tambien velocidad (cicla 1/1,25/1,5/2), audio
 * (pistas HLS o variantes MP4 por idioma) y favorito; subtitulos
 * atenuado porque la fuente no trae ninguno real. La barra se
 * toca para saltar a esa
 * posicion. Tras 10 s sin uso en reproduccion se apaga el
 * backlight inferior para ahorrar bateria de verdad: el
 * lanzador ya conoce la ruta (/run/banana/backlight-bottom,
 * con /sys/class/backlight/backlight1 de reserva) y la pasa en
 * POKE_TV_BACKLIGHT_BOTTOM; su bucle de 5 s reassertaba
 * bl_power=0, asi que la app crea antes el archivo bandera
 * POKE_TV_PANEL_OFF_FILE y el bucle pasa a assertar bl_power=1
 * mientras exista. Al encender se borra la bandera antes de
 * escribir 0. El lanzador limpia bandera y restaura bl_power=0
 * al salir, tambien si la app muere. Si algo no se puede
 * escribir, reserva al atenuado de la 0.32 y aviso en el log. */
static int bottom_screen_off = 0;
static int bottom_off_failed = 0;   /* reserva: atenuado 0.32 */
static double bottom_off_check_at = 0;
static int bottom_should_be_off(void) {
    return cfg_panel_off && mode == MODE_PLAYING && loaded &&
           !paused && !ended && elapsed_s() - last_input_at >= 10;
}
static int bottom_is_off_or_dimmed(void) {
    return bottom_screen_off ||
           (bottom_off_failed && bottom_should_be_off());
}
static int write_bl_power(int v) {
    const char *dir = getenv("POKE_TV_BACKLIGHT_BOTTOM");
    if (!dir || !*dir) return 0;
    char path[640];
    snprintf(path, sizeof path, "%s/bl_power", dir);
    FILE *f = fopen(path, "w");
    if (!f) return 0;
    int ok = fprintf(f, "%d\n", v) >= 0;
    if (fclose(f) != 0) ok = 0;
    return ok;
}
static int read_bl_power(void) {
    const char *dir = getenv("POKE_TV_BACKLIGHT_BOTTOM");
    if (!dir || !*dir) return -1;
    char path[640];
    snprintf(path, sizeof path, "%s/bl_power", dir);
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    int v = -1;
    if (fscanf(f, "%d", &v) != 1) v = -1;
    fclose(f);
    return v;
}
static void bottom_screen_off_now(void) {
    if (bottom_screen_off) return;
    const char *flag = getenv("POKE_TV_PANEL_OFF_FILE");
    const char *dir = getenv("POKE_TV_BACKLIGHT_BOTTOM");
    FILE *f = flag && *flag ? fopen(flag, "w") : NULL;
    if (!f || !dir || !*dir) {
        if (f) fclose(f);
        if (!bottom_off_failed)
            lg("WARN backlight inferior: sin ruta/bandera "
               "(POKE_TV_BACKLIGHT_BOTTOM=%s); atenuado de reserva",
               dir && *dir ? dir : "(sin definir)");
        bottom_off_failed = 1;
        bottom_dirty = 1;
        return;
    }
    fclose(f);
    if (!write_bl_power(1)) {
        unlink(flag);
        if (!bottom_off_failed)
            lg("WARN backlight inferior: no se pudo escribir "
               "%s/bl_power; atenuado de reserva", dir);
        bottom_off_failed = 1;
        bottom_dirty = 1;
        return;
    }
    bottom_screen_off = 1;
    bottom_off_check_at = elapsed_s() + 1;
    bottom_dirty = 1;
    lg("inferior apagada (backlight bl_power=1) tras 10 s sin uso");
}
static void bottom_screen_on(void) {
    const char *flag = getenv("POKE_TV_PANEL_OFF_FILE");
    if (flag && *flag) unlink(flag);
    if (!bottom_screen_off) return;
    bottom_screen_off = 0;
    if (!write_bl_power(0))
        lg("WARN backlight inferior: no se pudo reencender; "
           "el lanzador lo restaura en su bucle");
    else
        lg("inferior encendida (backlight bl_power=0)");
    bottom_dirty = 1;
}
static int wake_bottom_if_off(void) {
    if (!bottom_is_off_or_dimmed()) return 0;
    bottom_screen_on();
    last_input_at = elapsed_s();
    bottom_dirty = 1;
    dbg("inferior despertada (primera pulsacion sin accion)");
    return 1;
}
/* En cada vuelta del bucle: apaga al cumplirse los 10 s, enciende
 * si ya no toca (pausa, fin, carga, catalogo) y, apagada,
 * comprueba 1/s que sigue apagada por si el sistema la reenciende. */
static void bottom_power_tick(void) {
    if (bottom_should_be_off()) {
        if (!bottom_screen_off && !bottom_off_failed)
            bottom_screen_off_now();
        else if (bottom_screen_off && elapsed_s() >= bottom_off_check_at) {
            bottom_off_check_at = elapsed_s() + 1;
            if (read_bl_power() == 0) {
                dbg("backlight inferior reencendido por el sistema; "
                    "apagando de nuevo");
                write_bl_power(1);
            }
        }
    } else if (bottom_screen_off) {
        bottom_screen_on();
    }
}

/* Geometria compartida dibujo/tactil de la inferior 0.41. */
#define PLAY_BAR_X 36
#define PLAY_BAR_Y 128
#define PLAY_BAR_W 952
#define PLAY_BAR_H 10
#define PLAY_BTN_X 28
/* Filas centradas entre el texto superior (acaba en y=208:
 * meta, titulo, barra de progreso, tiempos y siguiente) y el
 * borde inferior: margen = (768 - 208 - 464) / 2 = 48 arriba
 * (desde 208) y 48 abajo; antes y=232 dejaba 24/72 (0.52). */
#define PLAY_BTN_Y 256
#define PLAY_BTN_W 184
#define PLAY_BTN_H 224
#define PLAY_BTN_GAP 12
#define PLAY_BTN_ROW_GAP 16
static void fill_rect(SDL_Renderer *r, int x, int y, int w, int h,
                      int cr, int cg, int cb) {
    if (w <= 0 || h <= 0) return;
    p_SDL_SetRenderDrawColor(r, (uint8_t)cr, (uint8_t)cg, (uint8_t)cb, 255);
    SDL_Rect rc = {x, y, w, h};
    p_SDL_RenderFillRect(r, &rc);
}
static void draw_polygon(SDL_Renderer *r, const int pts[][2], int n,
                         int cr, int cg, int cb) {
    int ymin = pts[0][1], ymax = pts[0][1];
    for (int i = 1; i < n; i++) {
        if (pts[i][1] < ymin) ymin = pts[i][1];
        if (pts[i][1] > ymax) ymax = pts[i][1];
    }
    for (int y = ymin; y <= ymax; y++) {
        int xs[16], nx = 0;
        for (int i = 0, j = n - 1; i < n; j = i++) {
            int x1 = pts[j][0], y1 = pts[j][1];
            int x2 = pts[i][0], y2 = pts[i][1];
            if ((y1 <= y && y2 > y) || (y2 <= y && y1 > y)) {
                if (nx < 16)
                    xs[nx++] = x1 + (y - y1) * (x2 - x1) / (y2 - y1);
            }
        }
        for (int a = 0; a < nx; a++)
            for (int b = a + 1; b < nx; b++)
                if (xs[b] < xs[a]) { int t = xs[a]; xs[a] = xs[b]; xs[b] = t; }
        for (int a = 0; a + 1 < nx; a += 2)
            fill_rect(r, xs[a], y, xs[a + 1] - xs[a] + 1, 1, cr, cg, cb);
    }
}
static void draw_circle(SDL_Renderer *r, int cx, int cy, int radius,
                        int cr, int cg, int cb) {
    for (int dy = -radius; dy <= radius; dy++) {
        int dx = (int)sqrt((double)(radius * radius - dy * dy));
        fill_rect(r, cx - dx, cy + dy, 2 * dx + 1, 1, cr, cg, cb);
    }
}
/* Boton cuadrado sin marco: relleno algo mas claro que el fondo;
 * el principal (pausa) mas vivo; los aun sin funcion, atenuados.
 * 0.52: icono Lucide nuevo centrado (88 px) sobre la tarjeta de
 * siempre, estado arriba si lo hay y etiqueta abajo. */
static void draw_play_button(SDL_Renderer *r, int row, int col,
                             int icono, const char *label,
                             const char *state, int inactive,
                             int primary, int icono_acento) {
    int x = PLAY_BTN_X + col * (PLAY_BTN_W + PLAY_BTN_GAP);
    int y = PLAY_BTN_Y + row * (PLAY_BTN_H + PLAY_BTN_ROW_GAP);
    if (inactive) fill_rect(r, x, y, PLAY_BTN_W, PLAY_BTN_H, 13, 45, 87);
    else if (primary) fill_rect(r, x, y, PLAY_BTN_W, PLAY_BTN_H, 27, 102, 201);
    else fill_rect(r, x, y, PLAY_BTN_W, PLAY_BTN_H, 18, 76, 145);
    int cr = inactive ? 132 : 255;
    int cg = inactive ? 158 : 255;
    int cb = inactive ? 190 : 255;
    int cx = x + PLAY_BTN_W / 2;
    if (state && state[0])
        draw_ui_text(r, FUENTE_TAM_20,
                     cx - ui_text_w(FUENTE_TAM_20, state) / 2, y + 24,
                     cr, cg, cb, state);
    /* Centro del hueco entre el estado (y+44) y la etiqueta
     * (y+PLAY_BTN_H-48): y+110. */
    if (icono_acento && !inactive)
        draw_icono(r, icono, cx, y + 110,
                   UI_ACCENT_R, UI_ACCENT_G, UI_ACCENT_B);
    else
        draw_icono(r, icono, cx, y + 110, cr, cg, cb);
    draw_ui_text(r, FUENTE_TAM_26,
                 cx - ui_text_w(FUENTE_TAM_26, label) / 2,
                 y + PLAY_BTN_H - 48, cr, cg, cb, label);
}
static void draw_bottom(SDL_Renderer *r) {
    if (mode != MODE_PLAYING) { draw_catalog(r); return; }
    if (bottom_screen_off) {
        /* Apagada de verdad; negro por si el sistema la reenciende
         * antes de la comprobacion de 1/s. Sin barra ni nada. */
        fill_rect(r, 0, 0, 1024, 768, 0, 0, 0);
        p_SDL_RenderPresent(r);
        return;
    }
    if (bottom_is_off_or_dimmed()) {
        /* Reserva si el backlight no se pudo apagar: casi negra,
         * solo progreso minimo abajo (0.32). */
        fill_rect(r, 0, 0, 1024, 768, 0, 0, 0);
        double pos = 0, dur = 0;
        p_mpv_get_property(mpv, "time-pos", MPV_FORMAT_DOUBLE, &pos);
        p_mpv_get_property(mpv, "duration", MPV_FORMAT_DOUBLE, &dur);
        fill_rect(r, 112, 738, 800, 4, 40, 40, 40);
        if (dur > 0) {
            int fw = (int)(800.0 * pos / dur);
            if (fw > 800) fw = 800;
            fill_rect(r, 112, 738, fw, 4, 120, 100, 20);
        }
        p_SDL_RenderPresent(r);
        return;
    }
    solid_bg(r);
    char line[192], tbuf[160];
    snprintf(line, sizeof line, "%s · S%d · Ep. %d",
             series_short(cur_series), cur_season, cur_ep);
    /* Serie/temporada/capitulo = meta secundario a 20 (0.57). */
    draw_ui_text(r, FUENTE_TAM_20, PLAY_BAR_X, 32,
                 UI_SEC_R, UI_SEC_G, UI_SEC_B, line);
    int gi = ep_gi(cur_series, cur_season - 1, cur_ep - 1);
    snprintf(line, sizeof line, "%s%s", ep_title(gi),
             EP_FLAGS[gi] == 2 ? ui(UI_NO_LATINO) : "");
    trunc_width(tbuf, sizeof tbuf, FUENTE_TAM_34, line, PLAY_BAR_W);
    draw_ui_text(r, FUENTE_TAM_34, PLAY_BAR_X, 62, 255, 255, 255, tbuf);

    double pos = 0, dur = 0;
    if (loaded) {
        p_mpv_get_property(mpv, "time-pos", MPV_FORMAT_DOUBLE, &pos);
        p_mpv_get_property(mpv, "duration", MPV_FORMAT_DOUBLE, &dur);
    }
    /* Barra funcional: tocarla salta a esa posicion. */
    fill_rect(r, PLAY_BAR_X, PLAY_BAR_Y, PLAY_BAR_W, PLAY_BAR_H,
              255, 255, 255);
    double frac = dur > 0 ? pos / dur : 0;
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    fill_rect(r, PLAY_BAR_X, PLAY_BAR_Y, (int)(PLAY_BAR_W * frac),
              PLAY_BAR_H, UI_ACCENT_R, UI_ACCENT_G, UI_ACCENT_B);
    int knob_x = PLAY_BAR_X + (int)(PLAY_BAR_W * frac);
    draw_circle(r, knob_x, PLAY_BAR_Y + PLAY_BAR_H / 2, 12, 255, 255, 255);
    draw_circle(r, knob_x, PLAY_BAR_Y + PLAY_BAR_H / 2, 8,
                UI_ACCENT_R, UI_ACCENT_G, UI_ACCENT_B);
    char timebuf[32];
    snprintf(timebuf, sizeof timebuf, "%02d:%02d",
             (int)pos / 60, (int)pos % 60);
    draw_ui_text(r, FUENTE_TAM_26, PLAY_BAR_X, 150, 255, 255, 255, timebuf);
    snprintf(timebuf, sizeof timebuf, "%02d:%02d",
             (int)dur / 60, (int)dur % 60);
    draw_ui_text(r, FUENTE_TAM_26,
                 PLAY_BAR_X + PLAY_BAR_W - ui_text_w(FUENTE_TAM_26, timebuf),
                 150, UI_SEC_R, UI_SEC_G, UI_SEC_B, timebuf);

    int ns = -1, ne = -1;
    int has_next = next_episode(cur_series, cur_season - 1,
                                cur_ep - 1, &ns, &ne);
    if (!loaded)
        snprintf(line, sizeof line, "%s", ui(UI_LOADING));
    else if (ended_eof && has_next && next_deadline > 0) {
        int left = (int)(next_deadline - elapsed_s() + 0.999);
        if (left < 0) left = 0;
        snprintf(line, sizeof line, ui(UI_NEXT_IN),
                 left, ne + 1, ep_title(ep_gi(cur_series, ns, ne)));
    } else if (ended)
        snprintf(line, sizeof line, "%s", ui(UI_END_EP));
    else if (has_next)
        snprintf(line, sizeof line, ui(UI_NEXT),
                 ne + 1, ep_title(ep_gi(cur_series, ns, ne)));
    else
        snprintf(line, sizeof line, "%s", ui(UI_LAST_EP));
    trunc_width(tbuf, sizeof tbuf, FUENTE_TAM_20, line, PLAY_BAR_W);
    draw_ui_text(r, FUENTE_TAM_20, PLAY_BAR_X, 188, UI_SEC_R, UI_SEC_G, UI_SEC_B, tbuf);

    /* 0.52: iconos Lucide por boton; variantes segun estado:
     * play/pausa, star-plus sin favorito y star-minus con el,
     * captions/captions-off segun haya subtitulos (hoy no hay). */
    draw_play_button(r, 0, 0, ICONO_ANTERIOR, ui(UI_PREVIOUS),
                     NULL, 0, 0, 0);
    draw_play_button(r, 0, 1, ICONO_MENOS10, "-10 s", NULL, 0, 0, 0);
    draw_play_button(r, 0, 2,
                     (paused || ended) ? ICONO_PLAY : ICONO_PAUSA,
                     ended ? ui(UI_WATCH_AGAIN)
                           : paused ? ui(UI_RESUME) : ui(UI_PAUSE),
                     NULL, 0, 1, 0);
    draw_play_button(r, 0, 3, ICONO_MAS10, "+10 s", NULL, 0, 0, 0);
    draw_play_button(r, 0, 4, ICONO_SIGUIENTE, ui(UI_NEXT_BTN),
                     NULL, 0, 0, 0);
    draw_play_button(r, 1, 0, ICONO_VELOCIDAD, ui(UI_SPEED),
                     SPEED_LABELS[speed_idx], 0, speed_idx != 0, 0);
    draw_play_button(r, 1, 1, ICONO_AUDIO, "Audio", audio_label, 0,
                     strcmp(cur_lang_code, "es-la") != 0, 0);
    /* Sin subtitulos reales en la fuente (ver LANGS_HLS): el
     * boton lo dice, queda atenuado y lleva captions-off. */
    draw_play_button(r, 1, 2,
                     subs_available ? ICONO_SUBS : ICONO_SUBS_OFF,
                     ui(UI_SUBTITLES), ui(UI_NONE),
                     !subs_available, 0, 0);
    {
        int gi = ep_gi(cur_series, cur_season - 1, cur_ep - 1);
        draw_play_button(r, 1, 3,
                         favorites[gi] ? ICONO_FAV_MENOS
                                       : ICONO_FAV_MAS,
                         ui(UI_FAVORITE),
                         favorites[gi] ? ui(UI_MARKED) : ui(UI_NO),
                         0, favorites[gi], favorites[gi]);
    }
    draw_play_button(r, 1, 4, ICONO_SALIR, ui(UI_EXIT),
                     NULL, 0, 0, 0);
    p_SDL_RenderPresent(r);
}

/* ---------- pantalla superior: bienvenida y temporada (GL) ---------- */
typedef unsigned int GLuint; typedef unsigned int GLenum;
typedef int GLint; typedef int GLsizei; typedef float GLfloat;
static void (*g_glViewport)(GLint,GLint,GLsizei,GLsizei);
static void (*g_glClearColor)(GLfloat,GLfloat,GLfloat,GLfloat);
static void (*g_glClear)(GLenum);
static void (*g_glGenTextures)(GLsizei,GLuint*);
static void (*g_glBindTexture)(GLenum,GLuint);
static void (*g_glTexParameteri)(GLenum,GLenum,GLint);
static void (*g_glTexImage2D)(GLenum,GLint,GLint,GLsizei,GLsizei,GLint,GLenum,GLenum,const void*);
static GLuint (*g_glCreateShader)(GLenum);
static void (*g_glShaderSource)(GLuint,GLsizei,const char*const*,const GLint*);
static void (*g_glCompileShader)(GLuint);
static void (*g_glGetShaderiv)(GLuint,GLenum,GLint*);
static GLuint (*g_glCreateProgram)(void);
static void (*g_glAttachShader)(GLuint,GLuint);
static void (*g_glLinkProgram)(GLuint);
static void (*g_glGetProgramiv)(GLuint,GLenum,GLint*);
static void (*g_glUseProgram)(GLuint);
static GLint (*g_glGetAttribLocation)(GLuint,const char*);
static GLint (*g_glGetUniformLocation)(GLuint,const char*);
static void (*g_glEnableVertexAttribArray)(GLuint);
static void (*g_glDisableVertexAttribArray)(GLuint);
static void (*g_glVertexAttribPointer)(GLuint,GLint,GLenum,unsigned char,GLsizei,const void*);
static void (*g_glDrawArrays)(GLenum,GLint,GLsizei);
static void (*g_glActiveTexture)(GLenum);
static void (*g_glUniform1i)(GLint,GLint);
static void (*g_glDeleteShader)(GLuint);
static GLuint top_prog = 0;
static uint8_t *logo_rgba = NULL; /* logo RGBA retenido (0.53) */
static int logo_w = 0, logo_h = 0;
static GLuint season_tex = 0; static int season_tex_idx = -1;
static GLint top_apos = -1, top_auv = -1, top_utex = -1;
#define GL_TEXTURE_2D 0x0DE1
#define GL_RGB 0x1907
#define GL_UNSIGNED_SHORT_5_6_5 0x8363
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_LINEAR 0x2601
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_VERTEX_SHADER 0x8B31
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_FLOAT 0x1406
#define GL_TRIANGLE_STRIP 0x0005
#define GL_COLOR_BUFFER_BIT 0x4000
#define GL_TEXTURE0 0x84C0

/* 0.40: logo de bienvenida desde logo.png (320x320, paleta con
 * alfa, ~12 KB en el paquete; tools/preparar_logo.py). Se decodifica
 * una vez al arrancar para componer la bienvenida en RAM sobre el
 * fondo solido, como la superior de temporada. 0.43: queda retenido
 * ya premezclado sobre ese fondo y en RGB565 (204.800 B en vez de
 * 409.600 RGBA): la textura superior final es RGB565, asi que el
 * resultado en pantalla es identico pixel a pixel. */
static void load_logo(void) {
    const char *cands[4]; int nc = 0;
    const char *env = getenv("POKE_TV_LOGO");
    const char *libdir = getenv("POKE_TV_LIBDIR");
    static char libpath[640];
    if (env) cands[nc++] = env;
    if (libdir) { snprintf(libpath, sizeof libpath, "%s/../logo.png", libdir);
                  cands[nc++] = libpath; }
    cands[nc++] = "PokeTV/logo.png";
    cands[nc++] = "logo.png";
    for (int i = 0; i < nc && !logo_rgba; i++) {
        FILE *f = fopen(cands[i], "rb");
        if (!f) { dbg("logo not at %s", cands[i]); continue; }
        fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
        uint8_t *buf = sz > 0 ? malloc(sz) : NULL;
        if (!buf || fread(buf, 1, sz, f) != (size_t)sz) {
            fclose(f); free(buf); continue;
        }
        fclose(f);
        int w = 0, h = 0, comp = 0;
        if (!stbi_info_from_memory(buf, (int)sz, &w, &h, &comp) ||
            w <= 0 || h <= 0 || w > 512 || h > 512) {
            lg("WARN logo invalido en %s (%dx%d)", cands[i], w, h);
            free(buf);
            continue;
        }
        uint8_t *px = stbi_load_from_memory(buf, (int)sz, &w, &h, &comp, 4);
        free(buf);
        if (!px || w <= 0 || h <= 0 || w > 512 || h > 512) {
            lg("WARN logo invalido en %s (%dx%d)", cands[i], w, h);
            if (px) stbi_image_free(px);
            continue;
        }
        /* 0.53: retenido en RGBA (409.600 B) en vez de premezclado
         * en RGB565 sobre el fondo solido (0.43): la bienvenida se
         * compone sobre el papel tapiz de pokeballs y el cuadrado
         * del logo dejaria ver la costura. Se mezcla al componer,
         * una vez por minuto como mucho; en reposo, cero coste. */
        logo_rgba = malloc((size_t)w * h * 4);
        if (!logo_rgba) {
            lg("WARN logo: sin memoria; bienvenida solo fondo");
            stbi_image_free(px);
            return;
        }
        memcpy(logo_rgba, px, (size_t)w * h * 4);
        stbi_image_free(px);
        logo_w = w; logo_h = h;
        lg("logo loaded: %s (%dx%d)", cands[i], w, h);
    }
    if (!logo_rgba) lg("WARN logo.png not found; bienvenida solo fondo");
}
static void init_top(void) {
#define GLSYM(dst, name) do { *(void**)&dst = p_SDL_GL_GetProcAddress(name);     if (!dst) { lg("WARN top: no %s, top stays black in catalog", name); return; } } while (0)
    GLSYM(g_glViewport, "glViewport"); GLSYM(g_glClearColor, "glClearColor");
    GLSYM(g_glClear, "glClear"); GLSYM(g_glGenTextures, "glGenTextures");
    GLSYM(g_glBindTexture, "glBindTexture");
    GLSYM(g_glTexParameteri, "glTexParameteri");
    GLSYM(g_glTexImage2D, "glTexImage2D");
    GLSYM(g_glCreateShader, "glCreateShader");
    GLSYM(g_glShaderSource, "glShaderSource");
    GLSYM(g_glCompileShader, "glCompileShader");
    GLSYM(g_glGetShaderiv, "glGetShaderiv");
    GLSYM(g_glCreateProgram, "glCreateProgram");
    GLSYM(g_glAttachShader, "glAttachShader");
    GLSYM(g_glLinkProgram, "glLinkProgram");
    GLSYM(g_glGetProgramiv, "glGetProgramiv");
    GLSYM(g_glUseProgram, "glUseProgram");
    GLSYM(g_glGetAttribLocation, "glGetAttribLocation");
    GLSYM(g_glGetUniformLocation, "glGetUniformLocation");
    GLSYM(g_glEnableVertexAttribArray, "glEnableVertexAttribArray");
    GLSYM(g_glDisableVertexAttribArray, "glDisableVertexAttribArray");
    GLSYM(g_glVertexAttribPointer, "glVertexAttribPointer");
    GLSYM(g_glDrawArrays, "glDrawArrays");
    GLSYM(g_glActiveTexture, "glActiveTexture");
    GLSYM(g_glUniform1i, "glUniform1i");
    GLSYM(g_glDeleteShader, "glDeleteShader");
#undef GLSYM
    load_logo();
    const char *vs_src =
        "attribute vec2 pos; attribute vec2 uv; varying vec2 v_uv;"
        "void main(){ v_uv=uv; gl_Position=vec4(pos,0.0,1.0); }";
    const char *fs_src =
        "precision mediump float; varying vec2 v_uv; uniform sampler2D tex;"
        "void main(){ gl_FragColor=texture2D(tex,v_uv); }";
    GLuint vs = g_glCreateShader(GL_VERTEX_SHADER);
    g_glShaderSource(vs, 1, &vs_src, NULL); g_glCompileShader(vs);
    GLuint fs = g_glCreateShader(GL_FRAGMENT_SHADER);
    g_glShaderSource(fs, 1, &fs_src, NULL); g_glCompileShader(fs);
    GLint ok = 0;
    g_glGetShaderiv(vs, GL_COMPILE_STATUS, &ok);
    if (!ok) { lg("WARN top vertex shader failed"); return; }
    g_glGetShaderiv(fs, GL_COMPILE_STATUS, &ok);
    if (!ok) { lg("WARN top fragment shader failed"); return; }
    top_prog = g_glCreateProgram();
    g_glAttachShader(top_prog, vs);
    g_glAttachShader(top_prog, fs);
    g_glLinkProgram(top_prog);
    g_glGetProgramiv(top_prog, GL_LINK_STATUS, &ok);
    if (!ok) { lg("WARN top program link failed"); top_prog = 0; return; }
    g_glDeleteShader(vs); g_glDeleteShader(fs);
    top_apos = g_glGetAttribLocation(top_prog, "pos");
    top_auv = g_glGetAttribLocation(top_prog, "uv");
    top_utex = g_glGetUniformLocation(top_prog, "tex");
    lg("top ready (texture program + logo)");
}
static void draw_top_texture(GLuint tex) {
    if (!tex || !top_prog || !top_win || !gl_ctx) return;
    p_SDL_GL_MakeCurrent(top_win, gl_ctx);
    static const GLfloat quad[] = {
        -1,-1, 0,0,   1,-1, 1,0,   -1,1, 0,1,   1,1, 1,1
    };
    /* Dos pasadas: llenar ambos buffers del doble buffer KMS, luego
     * la imagen queda quieta sin redibujado ni animacion. */
    for (int pass = 0; pass < 2; pass++) {
        g_glViewport(0, 0, 1024, 768);
        g_glClearColor(UI_BG_R / 255.0f, UI_BG_G / 255.0f,
                       UI_BG_B / 255.0f, 1.0f);
        g_glClear(GL_COLOR_BUFFER_BIT);
        g_glUseProgram(top_prog);
        g_glActiveTexture(GL_TEXTURE0);
        g_glBindTexture(GL_TEXTURE_2D, tex);
        g_glUniform1i(top_utex, 0);
        GLint apos = top_apos, auv = top_auv;
        g_glEnableVertexAttribArray(apos);
        g_glEnableVertexAttribArray(auv);
        g_glVertexAttribPointer(apos, 2, GL_FLOAT, 0, 16, quad);
        g_glVertexAttribPointer(auv, 2, GL_FLOAT, 0, 16, quad + 2);
        g_glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        /* No dejar estado GL que pueda molestar al render de mpv. */
        g_glDisableVertexAttribArray(apos);
        g_glDisableVertexAttribArray(auv);
        g_glUseProgram(0);
        p_SDL_GL_SwapWindow(top_win);
    }
    dbg("top image drawn on top panel");
}
/* Pantalla superior de temporada dibujada en el momento (0.31):
 * fondo solido + caratula retenida a la izquierda con marco +
 * nombre Sx + conteo + descripcion oficial con la DejaVu embebida,
 * compuesta en RAM y subida a una textura GL reutilizada. Sin BMP
 * por temporada. Se compone al cambiar de temporada y 1/min por el
 * reloj; en reposo, cero coste. Si faltan los posters, hueco de
 * color con el nombre; si no hay programa GL, se queda la
 * bienvenida y el log lo avisa. */
#define TOP_W 1024
#define TOP_H 768
static void top_blend(uint8_t *buf, int x, int y,
                      int cr, int cg, int cb, int alpha) {
    if (x < 0 || x >= TOP_W || y < 0 || y >= TOP_H || alpha <= 0) return;
    uint8_t *px = buf + ((size_t)y * TOP_W + x) * 3;
    if (alpha >= 255) { px[0] = cr; px[1] = cg; px[2] = cb; return; }
    px[0] = (uint8_t)((cr * alpha + px[0] * (255 - alpha)) / 255);
    px[1] = (uint8_t)((cg * alpha + px[1] * (255 - alpha)) / 255);
    px[2] = (uint8_t)((cb * alpha + px[2] * (255 - alpha)) / 255);
}
static void top_fill(uint8_t *buf, int x, int y, int w, int h,
                     int cr, int cg, int cb, int alpha) {
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++)
            top_blend(buf, xx, yy, cr, cg, cb, alpha);
}
static int top_text_w_n(int tam, const char *s, int len) {
    int ancho = 0;
    const char *p = s, *end = len < 0 ? NULL : s + len;
    while ((!end || p < end) && *p) {
        const char *antes = p;
        int cp = fuente_siguiente_utf8(&p);
        if (end && p > end) break;
        (void)antes;
        int mc = map_cp(cp);
        ancho += mc < 0 ? 3 * fuente_glifo(tam, '.')->avance
                        : fuente_glifo(tam, mc)->avance;
    }
    return ancho;
}
static void top_draw_text(uint8_t *buf, int tam, int x, int y,
                          int cr, int cg, int cb, const char *s) {
    const struct fuente_tamano *ft = &fuente_tamanos[tam];
    const char *p = s;
    int cp, pen_x = x;
    while ((cp = fuente_siguiente_utf8(&p)) != 0) {
        int mc = map_cp(cp);
        int reps = mc < 0 ? 3 : 1;
        if (mc < 0) mc = '.';
        for (int k = 0; k < reps; k++) {
            const struct fuente_glifo *g = fuente_glifo(tam, mc);
            for (int row = 0; row < g->h; row++)
                for (int col = 0; col < g->w; col++) {
                    int i = (g->y + row) * ft->atlas_ancho + g->x + col;
                    int nivel = (i & 1) ? (ft->alfa4[i >> 1] & 15)
                                        : (ft->alfa4[i >> 1] >> 4);
                    if (nivel)
                        top_blend(buf, pen_x + g->dx + col,
                                  y + g->dy + row, cr, cg, cb, nivel * 17);
                }
            pen_x += g->avance;
        }
    }
}
/* Envuelve por palabras y dibuja hasta max_lines lineas; si sobra
 * texto, la ultima linea termina en "...". Devuelve la y siguiente.
 * Con justify (descripcion de temporada, 0.57) cada linea salvo la
 * ultima reparte el hueco sobrante entre palabras y llega a ambos
 * margenes; la ultima (y la cortada con "...") va a la izquierda. */
static int top_wrap_draw(uint8_t *buf, int tam, int x, int y, int max_w,
                         int line_h, int max_lines, int justify,
                         int cr, int cg, int cb, const char *src) {
    char line[512];
    int li = 0;
    const char *p = src;
    while (*p && li < max_lines) {
        line[0] = 0;
        while (*p) {
            while (*p == ' ') p++;
            if (!*p) break;
            const char *word = p;
            while (*p && *p != ' ') p++;
            int wlen = (int)(p - word);
            int cur_w = top_text_w_n(tam, line, -1);
            int sep_w = line[0] ? top_text_w_n(tam, " ", -1) : 0;
            int word_w = top_text_w_n(tam, word, wlen);
            if (cur_w + sep_w + word_w > max_w && line[0]) {
                p = word; /* la palabra va a la siguiente linea */
                break;
            }
            size_t used = strlen(line);
            if (used + (sep_w ? 1 : 0) + (size_t)wlen + 1 > sizeof line)
                break;
            if (sep_w) line[used++] = ' ';
            memcpy(line + used, word, (size_t)wlen);
            line[used + wlen] = 0;
            if (word_w > max_w) break; /* palabra sola mas ancha: se corta */
        }
        if (!line[0]) break;
        /* Ultima linea permitida y queda texto: cerrar con "...". */
        const char *rest = p;
        while (*rest == ' ') rest++;
        if (li == max_lines - 1 && *rest) {
            int ell_w = top_text_w_n(tam, "...", -1);
            while (line[0] && top_text_w_n(tam, line, -1) + ell_w > max_w) {
                char *sp = strrchr(line, ' ');
                if (!sp) { line[0] = 0; break; }
                *sp = 0;
            }
            strncat(line, "...", sizeof line - strlen(line) - 1);
        }
        if (justify && *rest && li < max_lines - 1) {
            /* Justificada: palabras repartidas hasta el margen
             * derecho exacto. */
            const char *words[64];
            int widths[64], nw = 0, sum_w = 0;
            const char *wp = line;
            while (*wp && nw < 64) {
                while (*wp == ' ') wp++;
                if (!*wp) break;
                words[nw] = wp;
                while (*wp && *wp != ' ') wp++;
                widths[nw] = top_text_w_n(tam, words[nw],
                                          (int)(wp - words[nw]));
                sum_w += widths[nw];
                nw++;
            }
            if (nw > 1 && sum_w < max_w) {
                double gap = (double)(max_w - sum_w) / (nw - 1);
                int pen = x;
                for (int k = 0; k < nw; k++) {
                    char word[128];
                    int wlen = 0;
                    while (words[k][wlen] && words[k][wlen] != ' ' &&
                           wlen < (int)sizeof word - 1) {
                        word[wlen] = words[k][wlen];
                        wlen++;
                    }
                    word[wlen] = 0;
                    int wx = k == nw - 1 ? x + max_w - widths[k]
                                         : pen;
                    top_draw_text(buf, tam, wx, y, cr, cg, cb, word);
                    pen = wx + widths[k] + (int)(gap + 0.5);
                }
            } else
                top_draw_text(buf, tam, x, y, cr, cg, cb, line);
        } else
            top_draw_text(buf, tam, x, y, cr, cg, cb, line);
        y += line_h;
        li++;
    }
    return y;
}

/* 0.52: barra superior de notificaciones en los menus (nunca
 * sobre el video): franja larga y delgada borde a borde pegada
 * arriba, del color oscuro que ya tenia el fondo del reloj/bateria
 * (#011957), wifi a la izquierda solo con icono, reloj centrado
 * solo con numeros y bateria a la derecha con porcentaje e icono
 * segun nivel/carga (maqueta referencias/superior-0.52-preview.jpg).
 * Lecturas: bateria de /sys/class/power_supply/<bat>/capacity y
 * .../status (ruta cacheada tras el primer escaneo, como en 0.43);
 * wifi de /sys/class/net/<iface>/wireless (existe = interfaz wifi),
 * operstate y carrier de la misma carpeta y calidad de enlace de
 * /proc/net/wireless. Sin interfaz wifi, apagada o sin asociar
 * (carrier 0): wifi-off. Actualizacion eficiente: el reloj se
 * recompone 1/min y bateria/wifi se releen cada 45 s o al cambiar
 * de pantalla (con freno de 5 s entre lecturas); la superior solo
 * se recompone si algo cambio. Sin polling continuo. */
static int top_kind = 0; /* 0 bienvenida, 1 temporada */
static int top_series_idx = 0, top_season_idx = 0;
static long top_minute = -1;
static int batt_pct = -1, batt_charging = 0;
static int wifi_icono = ICONO_WIFI_OFF;
static int top_status_ver = 1;     /* sube si bateria/wifi cambia */
static int top_tex_status_ver = 0; /* version ya dibujada arriba */
static int top_tex_guia = -1;      /* guia de controles dibujada */
static int top_tex_lang = -1;      /* idioma de esa guia */
static double status_last_read = -100;
static double status_next_read = 0;
static int read_int_file(const char *path, int *out) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    int ok = fscanf(f, "%d", out) == 1;
    fclose(f);
    return ok;
}
static int read_str_file(const char *path, char *buf, size_t cap) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    int ok = fgets(buf, (int)cap, f) != NULL;
    fclose(f);
    if (ok) buf[strcspn(buf, "\r\n")] = 0;
    return ok;
}
static void read_battery(int *pct, int *charging) {
    *pct = -1;
    *charging = 0;
    /* La carpeta de la bateria se cachea tras el primer escaneo;
     * cada lectura solo abre capacity/status. Si deja de leerse,
     * se olvida y se vuelve a escanear una vez. */
    static char batt_dir[512] = "";
    for (int intento = 0; intento < 2; intento++) {
        if (!batt_dir[0]) {
            DIR *d = opendir("/sys/class/power_supply");
            if (!d) return;
            struct dirent *de;
            while ((de = readdir(d)) != NULL) {
                char path[512], val[64];
                snprintf(path, sizeof path,
                         "/sys/class/power_supply/%s/type", de->d_name);
                if (!read_str_file(path, val, sizeof val)) continue;
                if (strncmp(val, "Battery", 7) != 0) continue;
                snprintf(batt_dir, sizeof batt_dir,
                         "/sys/class/power_supply/%s", de->d_name);
                break;
            }
            closedir(d);
            if (!batt_dir[0]) return;
        }
        char path[640], val[64];
        snprintf(path, sizeof path, "%s/capacity", batt_dir);
        if (read_int_file(path, pct) && *pct >= 0 && *pct <= 100) {
            snprintf(path, sizeof path, "%s/status", batt_dir);
            if (read_str_file(path, val, sizeof val))
                *charging = strcmp(val, "Charging") == 0;
            return;
        }
        *pct = -1;
        batt_dir[0] = 0;
    }
}
static int read_wifi_icono(void) {
    /* Interfaz wifi cacheada; se valida que sigue existiendo. */
    static char iface[64] = "";
    char path[512];
    struct stat st;
    if (iface[0]) {
        snprintf(path, sizeof path, "/sys/class/net/%s/wireless",
                 iface);
        if (stat(path, &st) != 0) iface[0] = 0;
    }
    if (!iface[0]) {
        DIR *d = opendir("/sys/class/net");
        if (!d) return ICONO_WIFI_OFF;
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (de->d_name[0] == '.') continue;
            snprintf(path, sizeof path,
                     "/sys/class/net/%s/wireless", de->d_name);
            if (stat(path, &st) == 0 &&
                strlen(de->d_name) < sizeof iface) {
                snprintf(iface, sizeof iface, "%s", de->d_name);
                break;
            }
        }
        closedir(d);
        if (!iface[0]) return ICONO_WIFI_OFF;
    }
    char val[64];
    snprintf(path, sizeof path, "/sys/class/net/%s/operstate", iface);
    if (read_str_file(path, val, sizeof val) &&
        strcmp(val, "down") == 0)
        return ICONO_WIFI_OFF;
    int carrier = -1;
    snprintf(path, sizeof path, "/sys/class/net/%s/carrier", iface);
    if (read_int_file(path, &carrier) && carrier == 0)
        return ICONO_WIFI_OFF; /* sin asociar a ninguna red */
    /* Calidad de enlace de /proc/net/wireless:
     * "iface: status link level noise ..." (link 0-70 tipico;
     * la escala depende del driver, umbrales orientativos). */
    FILE *f = fopen("/proc/net/wireless", "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof line, f)) {
            char name[64];
            double status, link;
            if (sscanf(line, " %63[^:]: %lf %lf", name, &status,
                       &link) == 3 && strcmp(name, iface) == 0) {
                fclose(f);
                if (link >= 55) return ICONO_WIFI;
                if (link >= 40) return ICONO_WIFI_ALTO;
                if (link >= 25) return ICONO_WIFI_BAJO;
                return ICONO_WIFI_CERO;
            }
        }
        fclose(f);
    }
    /* Asociada pero sin dato de senal: nivel medio-alto. */
    return ICONO_WIFI_ALTO;
}
/* Relee bateria/wifi si toca (45 s) o al cambiar de pantalla
 * (force=0 con freno de 5 s); sube la version si algo cambio. */
static void refresh_top_status(int force) {
    double now = elapsed_s();
    if (!force && now - status_last_read < 5) return;
    status_last_read = now;
    status_next_read = now + 45;
    int pct, charging;
    read_battery(&pct, &charging);
    int wifi = read_wifi_icono();
    if (pct != batt_pct || charging != batt_charging ||
        wifi != wifi_icono) {
        batt_pct = pct;
        batt_charging = charging;
        wifi_icono = wifi;
        top_status_ver++;
        dbg("barra superior: bateria %d%%%s wifi icono %d",
            batt_pct, batt_charging ? " cargando" : "", wifi_icono);
    }
}
static int battery_icono(void) {
    if (batt_pct < 0) return ICONO_BAT_AVISO;
    if (batt_charging) return ICONO_BAT_CARGANDO;
    if (batt_pct >= 70) return ICONO_BAT_LLENA;
    if (batt_pct >= 35) return ICONO_BAT_MEDIA;
    if (batt_pct > 15) return ICONO_BAT_BAJA;
    return ICONO_BAT_AVISO;
}
static void top_draw_icono(uint8_t *buf, int icono, int x, int y,
                           int cr, int cg, int cb) {
    int lado = icono_celda[icono].lado;
    for (int yy = 0; yy < lado; yy++)
        for (int xx = 0; xx < lado; xx++) {
            int nivel = icono_nivel(icono, xx, yy);
            if (nivel)
                top_blend(buf, x + xx, y + yy, cr, cg, cb,
                          nivel * 17);
        }
}
#define TOP_BAR_H 48
static void top_overlay_bar(uint8_t *buf) {
    top_fill(buf, 0, 0, TOP_W, TOP_BAR_H, 0x01, 0x19, 0x57, 255);
    /* Wifi a la izquierda, solo icono (40 px). */
    top_draw_icono(buf, wifi_icono, 16, (TOP_BAR_H - 40) / 2,
                   255, 255, 255);
    /* Reloj centrado, solo numeros. */
    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    char txt[32];
    snprintf(txt, sizeof txt, "%02d:%02d", tmv.tm_hour, tmv.tm_min);
    int tw = top_text_w_n(FUENTE_TAM_26, txt, -1);
    top_draw_text(buf, FUENTE_TAM_26, (TOP_W - tw) / 2, 10,
                  255, 255, 255, txt);
    /* Bateria a la derecha: porcentaje + icono segun nivel/carga. */
    top_draw_icono(buf, battery_icono(), TOP_W - 16 - 40,
                   (TOP_BAR_H - 40) / 2, 255, 255, 255);
    if (batt_pct >= 0) {
        snprintf(txt, sizeof txt, "%d%%", batt_pct);
        tw = top_text_w_n(FUENTE_TAM_20, txt, -1);
        top_draw_text(buf, FUENTE_TAM_20, TOP_W - 16 - 40 - 8 - tw,
                      13, 255, 255, 255, txt);
    }
    top_minute = (long)(now / 60);
    top_tex_status_ver = top_status_ver;
}

/* 0.54: guia de controles contextual, fila pequena pegada abajo de
 * la pantalla superior en menus (nunca sobre el video): franja de
 * 56 px borde a borde del mismo #011957 que la barra superior, con
 * linea de 1 px #154B93 encima, iconos de boton de 36 px (atlas
 * alfa4 de tools/generar_iconos.py, relleno even-odd offline; sin
 * parser SVG en consola) + accion breve en el idioma de la app,
 * grupo centrado. Contenido segun la pantalla inferior y acciones
 * reales de handle_action: A entrar-ver-confirmar-cambiar,
 * B atras-salir-cerrar, X sub-menu, cruceta/joystick
 * navegar-elegir, L/R fila-pagina-cambiar, Home (boton Anbernic)
 * configuracion. Sin Start/Select en la guia (0.56, Uriel: solo
 * A y B para entrar y salir; sus iconos salen del atlas).
 * Y no se muestra: en menus no hace nada y en reproduccion la guia
 * no va sobre el video. La composicion superior recentra logo y
 * caratula en el area entre barras (48..712) para que la franja no
 * tape nada. Solo se recompone al cambiar de pantalla (o 1/min por
 * el reloj, como hasta ahora): en reposo, coste cero. Maquetas
 * referencias/guia-0.54-*.jpg. */
#define TOP_GUIDE_H 56
enum { GUIA_SERIES, GUIA_SEASONS, GUIA_LIST, GUIA_SETTINGS,
       GUIA_SUBMENU, GUIA_INFO, GUIA_EXIT, GUIA_N };
struct guia_item { int iconos[3]; int n; const char *es, *en; };
#define GUIA_NAV { {ICONO_BTN_CRUCETA, ICONO_BTN_JOYSTICK, -1}, 2, \
                   "Navegar", "Navigate" }
#define GUIA_CHOOSE { {ICONO_BTN_CRUCETA, ICONO_BTN_JOYSTICK, -1}, 2, \
                      "Elegir", "Choose" }
#define GUIA_HOME { {ICONO_BTN_HOME, -1, -1}, 1, "Ajustes", "Settings" }
static const struct guia_item GUIA_SERIES_ITEMS[] = {
    GUIA_NAV,
    { {ICONO_BTN_A, -1, -1}, 1, "Entrar", "Enter" },
    { {ICONO_BTN_B, -1, -1}, 1, "Salir", "Exit" },
    GUIA_HOME,
};
static const struct guia_item GUIA_SEASONS_ITEMS[] = {
    GUIA_NAV,
    { {ICONO_BTN_L, ICONO_BTN_R, -1}, 2, "Fila", "Row" },
    { {ICONO_BTN_A, -1, -1}, 1, "Entrar", "Enter" },
    { {ICONO_BTN_B, -1, -1}, 1, "Atrás", "Back" },
    GUIA_HOME,
};
static const struct guia_item GUIA_LIST_ITEMS[] = {
    GUIA_NAV,
    { {ICONO_BTN_L, ICONO_BTN_R, -1}, 2, "Página", "Page" },
    { {ICONO_BTN_A, -1, -1}, 1, "Ver", "Watch" },
    { {ICONO_BTN_X, -1, -1}, 1, "Opciones", "Options" },
    { {ICONO_BTN_B, -1, -1}, 1, "Atrás", "Back" },
    GUIA_HOME,
};
static const struct guia_item GUIA_SETTINGS_ITEMS[] = {
    GUIA_CHOOSE,
    { {ICONO_BTN_L, ICONO_BTN_R, -1}, 2, "Cambiar", "Change" },
    { {ICONO_BTN_A, -1, -1}, 1, "Cambiar", "Change" },
    { {ICONO_BTN_B, ICONO_BTN_HOME, -1}, 2,
      "Atrás", "Back" },
};
static const struct guia_item GUIA_SUBMENU_ITEMS[] = {
    GUIA_CHOOSE,
    { {ICONO_BTN_A, -1, -1}, 1, "Confirmar", "Confirm" },
    { {ICONO_BTN_B, ICONO_BTN_X, -1}, 2,
      "Cerrar", "Close" },
};
static const struct guia_item GUIA_INFO_ITEMS[] = {
    { {ICONO_BTN_CRUCETA, ICONO_BTN_JOYSTICK, -1}, 2,
      "Desplazar", "Scroll" },
    { {ICONO_BTN_B, -1, -1}, 1, "Atrás", "Back" },
    GUIA_HOME,
};
static const struct guia_item GUIA_EXIT_ITEMS[] = {
    GUIA_CHOOSE,
    { {ICONO_BTN_A, -1, -1}, 1, "Confirmar", "Confirm" },
    { {ICONO_BTN_B, -1, -1}, 1, "Cancelar", "Cancel" },
};
static const struct { const struct guia_item *items; int n; }
GUIAS[GUIA_N] = {
    { GUIA_SERIES_ITEMS,
      (int)(sizeof GUIA_SERIES_ITEMS / sizeof GUIA_SERIES_ITEMS[0]) },
    { GUIA_SEASONS_ITEMS,
      (int)(sizeof GUIA_SEASONS_ITEMS / sizeof GUIA_SEASONS_ITEMS[0]) },
    { GUIA_LIST_ITEMS,
      (int)(sizeof GUIA_LIST_ITEMS / sizeof GUIA_LIST_ITEMS[0]) },
    { GUIA_SETTINGS_ITEMS,
      (int)(sizeof GUIA_SETTINGS_ITEMS / sizeof GUIA_SETTINGS_ITEMS[0]) },
    { GUIA_SUBMENU_ITEMS,
      (int)(sizeof GUIA_SUBMENU_ITEMS / sizeof GUIA_SUBMENU_ITEMS[0]) },
    { GUIA_INFO_ITEMS,
      (int)(sizeof GUIA_INFO_ITEMS / sizeof GUIA_INFO_ITEMS[0]) },
    { GUIA_EXIT_ITEMS,
      (int)(sizeof GUIA_EXIT_ITEMS / sizeof GUIA_EXIT_ITEMS[0]) },
};
static int current_guia(void) {
    if (exit_open) return GUIA_EXIT;
    if (menu_open) return GUIA_SUBMENU;
    switch (mode) {
    case MODE_SEASONS: return GUIA_SEASONS;
    case MODE_EPISODES: case MODE_FAVORITES: case MODE_HISTORY:
        return GUIA_LIST;
    case MODE_SETTINGS: return GUIA_SETTINGS;
    case MODE_INFO: return GUIA_INFO;
    default: return GUIA_SERIES;
    }
}
static void top_guia_bar(uint8_t *buf) {
    int guia = current_guia();
    top_tex_guia = guia;
    top_tex_lang = cfg_app_lang;
    int y0 = TOP_H - TOP_GUIDE_H;
    top_fill(buf, 0, y0, TOP_W, TOP_GUIDE_H, 0x01, 0x19, 0x57, 255);
    top_fill(buf, 0, y0, TOP_W, 1, 21, 75, 147, 255);
    const struct guia_item *items = GUIAS[guia].items;
    int n = GUIAS[guia].n;
    int widths[6], total = 0;
    for (int i = 0; i < n; i++) {
        const char *label = cfg_app_lang ? items[i].en : items[i].es;
        widths[i] = items[i].n * 36 + (items[i].n - 1) * 4 + 8 +
                    top_text_w_n(FUENTE_TAM_20, label, -1);
        total += widths[i];
    }
    int gap = 26;
    if (n > 1 && total + gap * (n - 1) > TOP_W - 32) {
        gap = (TOP_W - 32 - total) / (n - 1);
        if (gap < 10) gap = 10;
    }
    int x = (TOP_W - (total + gap * (n - 1))) / 2;
    if (x < 8) x = 8;
    for (int i = 0; i < n; i++) {
        int ix = x;
        for (int k = 0; k < items[i].n; k++) {
            top_draw_icono(buf, items[i].iconos[k], ix, y0 + 10,
                           255, 255, 255);
            ix += 36 + 4;
        }
        top_draw_text(buf, FUENTE_TAM_20, ix + 4, y0 + 17,
                      255, 255, 255,
                      cfg_app_lang ? items[i].en : items[i].es);
        x += widths[i] + gap;
    }
}
static uint16_t *top_buf_to_565(uint8_t *buf) {
    uint16_t *px = malloc((size_t)TOP_W * TOP_H * 2);
    if (!px) return NULL;
    for (int yy = 0; yy < TOP_H; yy++) {
        const uint8_t *row = buf + (size_t)(TOP_H - 1 - yy) * TOP_W * 3;
        for (int x = 0; x < TOP_W; x++) {
            const uint8_t *c = row + x * 3;
            px[yy * TOP_W + x] = (uint16_t)(((c[0] >> 3) << 11) |
                                            ((c[1] >> 2) << 5) | (c[2] >> 3));
        }
    }
    return px;
}
static void upload_and_draw_top(uint16_t *px, int tex_key) {
    if (!px) return;
    p_SDL_GL_MakeCurrent(top_win, gl_ctx);
    if (!season_tex) {
        g_glGenTextures(1, &season_tex);
        g_glBindTexture(GL_TEXTURE_2D, season_tex);
        g_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        g_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        g_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        g_glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    } else g_glBindTexture(GL_TEXTURE_2D, season_tex);
    g_glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 1024, 768, 0,
                   GL_RGB, GL_UNSIGNED_SHORT_5_6_5, px);
    free(px);
    season_tex_idx = tex_key;
    draw_top_texture(season_tex);
}
/* 0.40: bienvenida dibujada en el momento, como la superior de
 * temporada: fondo solido #0A346E + logo centrado (320 px)
 * + barra superior de notificaciones (0.52). Sin splash
 * collage ni seguir
 * viendo arriba. Solo se compone al entrar y 1/min por el reloj;
 * en reposo, cero coste. */
/* 0.53/0.54: papel tapiz de pokeballs en la superior de menus (nunca
 * sobre el video): baldosa alfa4 de tools/generar_papel_tapiz.py
 * repetida con desplazamiento de media baldosa en filas alternas,
 * tintada solo un poco mas oscura que el fondo #0A346E para que se
 * mezcle como papel tapiz (maqueta
 * referencias/superior-0.53-preview.jpg; 0.54 variante B de Uriel:
 * pokeball de 160 px en la misma baldosa de 192,
 * referencias/papel-tapiz-b.jpg). Se descomprime una vez y
 * solo se compone al cambiar de pantalla o 1/min por el reloj;
 * en reposo, cero coste. La barra de notificaciones y el contenido
 * (logo, caratula, textos) van encima y quedan legibles. */
#define PAPEL_R 8
#define PAPEL_G 44
#define PAPEL_B 96
static uint8_t *papel_alfa4 = NULL;
static const uint8_t *papel_descomprime(void) {
    if (papel_alfa4) return papel_alfa4;
    size_t total = (size_t)PAPEL_TILE * PAPEL_TILE / 2;
    papel_alfa4 = malloc(total);
    if (!papel_alfa4) { lg("WARN papel tapiz: sin memoria"); return NULL; }
    size_t out = 0;
    for (size_t i = 0; i < sizeof papel_rle && out < total; ) {
        unsigned b = papel_rle[i++];
        if (b < 128) {
            size_t n = b + 1;
            if (n > total - out) n = total - out;
            memset(papel_alfa4 + out, 0, n);
            out += n;
        } else {
            size_t n = b - 127;
            if (n > total - out) n = total - out;
            memcpy(papel_alfa4 + out, papel_rle + i, n);
            i += n;
            out += n;
        }
    }
    if (out != total) {
        lg("WARN papel tapiz: RLE corto (%zu/%zu)", out, total);
        free(papel_alfa4);
        papel_alfa4 = NULL;
    }
    return papel_alfa4;
}
static void top_solid_bg(uint8_t *buf) {
    /* 0.39: fondo #0A346E como los menus de abajo; 0.53: con el
     * patron de pokeballs apenas mas oscuro encima. */
    for (int i = 0; i < TOP_W * TOP_H; i++) {
        buf[i * 3 + 0] = UI_BG_R;
        buf[i * 3 + 1] = UI_BG_G;
        buf[i * 3 + 2] = UI_BG_B;
    }
    const uint8_t *a = papel_descomprime();
    if (!a) return; /* sin baldosa, fondo solido como hasta 0.52 */
    for (int y = 0; y < TOP_H; y++) {
        int ty = y % PAPEL_TILE;
        int shift = ((y / PAPEL_TILE) & 1) ? PAPEL_TILE / 2 : 0;
        for (int x = 0; x < TOP_W; x++) {
            int i = ty * PAPEL_TILE + ((x + shift) % PAPEL_TILE);
            int nivel = (i & 1) ? (a[i >> 1] & 15) : (a[i >> 1] >> 4);
            if (nivel)
                top_blend(buf, x, y, PAPEL_R, PAPEL_G, PAPEL_B,
                          nivel * 17);
        }
    }
}
static void draw_welcome_top(void) {
    top_kind = 0;
    if (!top_prog || !top_win || !gl_ctx) return;
    refresh_top_status(0); /* cambio de pantalla */
    if (season_tex && season_tex_idx == -1 &&
        top_minute == (long)(time(NULL) / 60) &&
        top_tex_status_ver == top_status_ver &&
        top_tex_guia == current_guia() &&
        top_tex_lang == cfg_app_lang) {
        draw_top_texture(season_tex);
        return;
    }
    uint8_t *buf = malloc((size_t)TOP_W * TOP_H * 3);
    if (!buf) return;
    top_solid_bg(buf);
    if (logo_rgba) {
        /* Mezclado sobre el papel tapiz (0.53), sin costura. */
        /* Centrado entre barra superior y guia (0.54). */
        int lx = (TOP_W - logo_w) / 2;
        int ly = TOP_BAR_H +
                 (TOP_H - TOP_BAR_H - TOP_GUIDE_H - logo_h) / 2;
        for (int y = 0; y < logo_h; y++)
            for (int x = 0; x < logo_w; x++) {
                const uint8_t *c = logo_rgba +
                    ((size_t)y * logo_w + x) * 4;
                if (c[3])
                    top_blend(buf, lx + x, ly + y, c[0], c[1], c[2],
                              c[3]);
            }
    }
    top_overlay_bar(buf);
    top_guia_bar(buf);
    uint16_t *px = top_buf_to_565(buf);
    free(buf);
    if (px) upload_and_draw_top(px, -1);
}
static void top_clock_tick(void) {
    if (mode == MODE_PLAYING) return; /* nunca sobre el video */
    /* Comprobar 1 vez/s (0.35), sin polling continuo: se relee
     * bateria/wifi cada 45 s y el reloj manda recomponer 1/min;
     * la superior solo se recompone si algo cambio. */
    static double next_check = 0;
    if (elapsed_s() < next_check) return;
    next_check = elapsed_s() + 1;
    int minute_changed = top_minute != (long)(time(NULL) / 60);
    if (!minute_changed && elapsed_s() < status_next_read) return;
    refresh_top_status(1);
    if (!minute_changed && top_tex_status_ver == top_status_ver)
        return;
    if (top_kind == 1) draw_season_top(top_series_idx, top_season_idx);
    else draw_welcome_top();
}
/* 0.54: si la pantalla inferior cambio de contexto (inicio,
 * temporadas, lista, configuracion, sub-menu, info) la guia de
 * abajo de la superior se recompone una vez; comparacion barata
 * por vuelta, sin polling ni coste en reposo. Nunca en
 * reproduccion: ahi manda el video. */
static void top_guia_tick(void) {
    if (mode == MODE_PLAYING || !top_prog || !top_win || !gl_ctx)
        return;
    if (current_guia() == top_tex_guia &&
        cfg_app_lang == top_tex_lang) return;
    if (top_kind == 1) draw_season_top(top_series_idx, top_season_idx);
    else draw_welcome_top();
}

static uint16_t *compose_season_top(int series, int season_idx) {
    uint8_t *buf = malloc((size_t)TOP_W * TOP_H * 3);
    if (!buf) return NULL;
    top_solid_bg(buf);
    /* Caratula a la izquierda con sombra y marco blanco. Del atlas
     * ya cargado (poster 256x384) escalada bilineal a 300x450. */
    /* Centrada entre barra superior y guia (0.54): 48..712. */
    const int cov_x = 40, cov_y = 155, cov_w = 300, cov_h = 450;
    top_fill(buf, cov_x + 6, cov_y + 6, cov_w, cov_h, 0, 0, 0, 110);
    if (covers_565) {
        const uint16_t *poster = covers_565 +
            (size_t)season_gsi(series, season_idx) * COVER_W * COVER_H;
        for (int y = 0; y < cov_h; y++) {
            double sy = (y + 0.5) * COVER_H / cov_h - 0.5;
            int y0 = (int)floor(sy); double fy = sy - y0;
            if (y0 < 0) { y0 = 0; fy = 0; }
            if (y0 > COVER_H - 2) { y0 = COVER_H - 2; fy = 1; }
            for (int x = 0; x < cov_w; x++) {
                double sx = (x + 0.5) * COVER_W / cov_w - 0.5;
                int x0 = (int)floor(sx); double fx = sx - x0;
                if (x0 < 0) { x0 = 0; fx = 0; }
                if (x0 > COVER_W - 2) { x0 = COVER_W - 2; fx = 1; }
                uint16_t v00 = poster[(size_t)y0 * COVER_W + x0];
                uint16_t v10 = poster[(size_t)y0 * COVER_W + x0 + 1];
                uint16_t v01 = poster[(size_t)(y0 + 1) * COVER_W + x0];
                uint16_t v11 = poster[(size_t)(y0 + 1) * COVER_W + x0 + 1];
                int c00[3] = {(v00 >> 11) << 3, ((v00 >> 5) & 63) << 2,
                              (v00 & 31) << 3};
                int c10[3] = {(v10 >> 11) << 3, ((v10 >> 5) & 63) << 2,
                              (v10 & 31) << 3};
                int c01[3] = {(v01 >> 11) << 3, ((v01 >> 5) & 63) << 2,
                              (v01 & 31) << 3};
                int c11[3] = {(v11 >> 11) << 3, ((v11 >> 5) & 63) << 2,
                              (v11 & 31) << 3};
                uint8_t *px = buf + ((size_t)(cov_y + y) * TOP_W +
                                     cov_x + x) * 3;
                for (int ch = 0; ch < 3; ch++)
                    px[ch] = (uint8_t)(
                        (c00[ch] * (1 - fx) + c10[ch] * fx) * (1 - fy) +
                        (c01[ch] * (1 - fx) + c11[ch] * fx) * fy + 0.5);
            }
        }
    } else {
        top_fill(buf, cov_x, cov_y, cov_w, cov_h, 4, 24, 66, 255);
        char label[96];
        season_label(series, season_idx, label, sizeof label);
        top_wrap_draw(buf, FUENTE_TAM_26, cov_x + 20, cov_y + 190,
                      cov_w - 40, 32, 4, 0, 255, 255, 255, label);
    }
    top_fill(buf, cov_x - 4, cov_y - 4, cov_w + 8, 4, 255, 255, 255, 255);
    top_fill(buf, cov_x - 4, cov_y + cov_h, cov_w + 8, 4, 255, 255, 255, 255);
    top_fill(buf, cov_x - 4, cov_y, 4, cov_h, 255, 255, 255, 255);
    top_fill(buf, cov_x + cov_w, cov_y, 4, cov_h, 255, 255, 255, 255);
    /* 0.39: sin panel; el texto va directo sobre el fondo solido. */
    const int tx = 404, tw = 548;
    char title[96], meta[64];
    season_label(series, season_idx, title, sizeof title);
    int y = top_wrap_draw(buf, FUENTE_TAM_34, tx, 72, tw, 42, 2, 0,
                          255, 255, 255, title);
    snprintf(meta, sizeof meta, "%d %s",
             season_count(series, season_idx), ui(UI_EPISODES));
    /* Conteo = meta secundario a 20 (escala 0.57). */
    top_draw_text(buf, FUENTE_TAM_20, tx, y + 8,
                  UI_SEC_R, UI_SEC_G, UI_SEC_B, meta);
    /* 15 lineas: la descripcion no entra en la guia (0.54).
     * Justificada a ambos margenes (0.57, maqueta
     * referencias/temporada-0.57-justificada-preview.jpg). */
    top_wrap_draw(buf, FUENTE_TAM_26, tx, y + 48, tw, 31, 15, 1,
                  UI_SEC_R, UI_SEC_G, UI_SEC_B,
                  season_desc_cfg(series, season_idx));
    top_overlay_bar(buf);
    top_guia_bar(buf);
    uint16_t *px = top_buf_to_565(buf);
    free(buf);
    return px;
}
static void draw_season_top(int series, int season_idx) {
    if (!top_prog || !top_win || !gl_ctx) return;
    top_kind = 1; top_series_idx = series; top_season_idx = season_idx;
    int gsi = season_gsi(series, season_idx);
    refresh_top_status(0); /* cambio de pantalla */
    if (season_tex && season_tex_idx == gsi &&
        top_minute == (long)(time(NULL) / 60) &&
        top_tex_status_ver == top_status_ver &&
        top_tex_guia == current_guia() &&
        top_tex_lang == cfg_app_lang) {
        draw_top_texture(season_tex);
        return;
    }
    uint16_t *px = compose_season_top(series, season_idx);
    if (!px) {
        lg("WARN temporada %s S%d arriba: sin memoria; bienvenida arriba",
           series_short(series), season_idx + 1);
        draw_welcome_top();
        return;
    }
    lg("temporada %s S%d arriba: dibujada en el momento (sin BMP)",
       series_short(series), season_idx + 1);
    upload_and_draw_top(px, gsi);
}

/* Al cambiar idioma de textos/app, la superior de temporada se
 * recompone (sin cache de textura) y la bienvenida se redibuja. */
static void refresh_top_after_config(void) {
    season_tex_idx = -1;
    top_tex_guia = -1; /* la guia sigue el idioma de la app (0.54) */
    if (mode == MODE_EPISODES ||
        (mode == MODE_SETTINGS && settings_return == MODE_EPISODES))
        draw_season_top(sel_series, sel_season);
    else if (mode != MODE_PLAYING)
        draw_welcome_top();
}
/* Recorte panscan solo para 4:3 con bandas laterales quemadas en
 * lienzo 16:9 (HLS Ash T01-T10) o 4:3 puro (MP4 Ash T11 y T12
 * hasta E16, donde panscan no recorta nada en pantalla 4:3): llena
 * la superior. El 16:9 de verdad (Ash desde T12E17 = DP121, el
 * salto a 16:9 de la serie, y todo Liko) va sin recorte, con
 * bandas arriba/abajo: panscan=1 le comeria los lados. */
static int ep_panscan(int series, int season, int ep) {
    if (series != 0) return 0;              /* Liko: 16:9 */
    if (season <= 11) return 1;             /* Ash T01-T11: 4:3 */
    if (season == 12 && ep <= 16) return 1; /* T12 mixta */
    return 0;                               /* Ash T12E17+: 16:9 */
}
static void start_episode_at(int series, int season_idx, int ep_idx,
                             double resume) {
    cur_series = series;
    cur_season = season_idx + 1;
    cur_ep = ep_idx + 1;
    /* Patrones verificados (CATALOGO-COMPLETO.md): HLS Ash T01-T10;
     * MP4 directo Ash T11+ y Liko (serie-liko). 0.44: se aplica el
     * idioma preferido si esta fuente lo tiene (HLS por alang,
     * MP4 por sufijo); si no, latino sin perder la preferencia. */
    if (series == 0 && cur_season <= 10) {
        snprintf(play_url_buf, sizeof play_url_buf,
                 "https://pkproject.net/descargas/stream/serie-ash/"
                 "t%02d/e%02d/t%02d_e%02d.master.m3u8",
                 cur_season, cur_ep, cur_season, cur_ep);
        char alang[32];
        snprintf(alang, sizeof alang, "%s,es-la,es", audio_pref);
        p_mpv_set_property_string(mpv, "alang", alang);
        p_mpv_set_property_string(mpv, "aid", "auto");
        snprintf(cur_lang_code, sizeof cur_lang_code, "%s", audio_pref);
        snprintf(audio_label, sizeof audio_label, "%s",
                 lang_label(audio_pref));
        lang_fallback_pending = 0;
    } else {
        const struct lang_def *langs = series ? LANGS_MP4_LIKO
                                              : LANGS_MP4_ASH;
        int n = series ? 4 : 2;
        const struct lang_def *lang = &langs[0];
        for (int i = 0; i < n; i++)
            if (!strcmp(langs[i].code, audio_pref)) lang = &langs[i];
        snprintf(play_url_buf, sizeof play_url_buf,
                 "https://pkproject.net/descargas/epis/%s/"
                 "t%02d/t%02d_e%02d%s.mp4",
                 series ? "serie-liko" : "serie-ash",
                 cur_season, cur_season, cur_ep, lang->suffix);
        snprintf(cur_lang_code, sizeof cur_lang_code, "%s", lang->code);
        snprintf(audio_label, sizeof audio_label, "%s", lang->label);
        lang_fallback_pending = strcmp(lang->code, "es-la") != 0;
        p_mpv_set_property_string(mpv, "aid", "auto");
    }
    play_url = play_url_buf;
    history_push(ep_gi(series, season_idx, ep_idx));
    mode = MODE_PLAYING;
    loaded = 0; paused = 0; ended = 0; ended_eof = 0; next_deadline = -1;
    resume_pos = resume;
    ao_ok = 0; ao_done = 0; ao_next_try = -1;
    load_retries = 0; retry_at = -1; loaded_at = -1;
    dumped_tracks_late = 0; warned_no_frame = 0; frames = 0;
    bottom_dirty = 1;
    last_input_at = elapsed_s();
    bottom_off_failed = 0; /* reintentar apagado en cada capitulo */
    bottom_screen_on();
    p_mpv_set_property_string(mpv, "pause", "no");
    paused = 0;
    apply_speed(); /* velocidad recordada entre capitulos */
    int pan = ep_panscan(series, cur_season, cur_ep);
    p_mpv_set_property_string(mpv, "panscan", pan ? "1.0" : "0");
    const char *cmd[] = {"loadfile", play_url, NULL};
    int e = p_mpv_command(mpv, cmd);
    lg("play %s T%02dE%02d panscan=%d %s -> %s",
       series_short(series), cur_season, cur_ep, pan,
       ep_title(ep_gi(series, season_idx, ep_idx)),
       e < 0 ? p_mpv_error_string(e) : "ok");
    dbg("url %s", play_url);
    if (e < 0) { load_retries = 1; retry_at = elapsed_s() + 3; }
}
static void start_episode(int series, int season_idx, int ep_idx) {
    start_episode_at(series, season_idx, ep_idx, 0);
}
static void back_to_catalog(void) {
    if (!ended_eof) save_current(); /* al salir del capitulo */
    next_deadline = -1; ended_eof = 0;
    const char *cmd[] = {"stop", NULL};
    int e = p_mpv_command(mpv, cmd);
    lg("back to catalog (stop -> %s)", e < 0 ? p_mpv_error_string(e) : "ok");
    bottom_screen_on();
    loaded = 0; paused = 0; ended = 0; retry_at = -1;
    bottom_dirty = 1;
    rebuild_favorites();
    if ((return_list_mode == MODE_FAVORITES && fav_count) ||
        (return_list_mode == MODE_HISTORY && hist_count)) {
        mode = return_list_mode;
        int gi = ep_gi(cur_series, cur_season - 1, cur_ep - 1);
        int n = mode == MODE_HISTORY ? hist_count : fav_count;
        for (int i = 0; i < n; i++)
            if ((mode == MODE_HISTORY ? hist_gis[i] : fav_gis[i]) == gi) {
                if (mode == MODE_HISTORY) sel_hist = i;
                else sel_fav = i;
            }
        draw_welcome_top();
        return;
    }
    return_list_mode = 0;
    mode = MODE_EPISODES;
    sel_series = cur_series;
    sel_season = cur_season - 1; sel_ep = cur_ep - 1;
    grid_sel[cur_series] = sel_season;
    draw_season_top(sel_series, sel_season);
}

int main(int argc, char **argv) {
    clock_gettime(CLOCK_MONOTONIC, &t0);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    /* Log de produccion por defecto (0.58): el detallado es
     * opt-in con POKE_TV_DEBUG=1. */
    const char *dbg_env = getenv("POKE_TV_DEBUG");
    debug_log = dbg_env && !strcmp(dbg_env, "1");
    const char *logpath = getenv("POKE_TV_LOG");
    if (!logpath || !*logpath) logpath = "poke-tv.log";
    snprintf(log_path_buf, sizeof log_path_buf, "%s", logpath);
    /* Rotar al arrancar si la sesion anterior paso de 256 KiB
     * (en sesion rota log_rotate_if_needed). */
    {
        struct stat st;
        if (stat(log_path_buf, &st) == 0 &&
            st.st_size > LOG_MAX_BYTES) {
            char old[664];
            snprintf(old, sizeof old, "%s.1", log_path_buf);
            rename(log_path_buf, old);
        }
    }
    log_file = fopen(log_path_buf, "a");
    lg("=== PokeTV %s start%s ===", POKETV_VERSION,
       debug_log ? " (debug)" : "");
    dbg("env SDL_VIDEODRIVER=%s SDL_KMSDRM_FIRST=%s POKE_TV_LIBDIR=%s",
       getenv("SDL_VIDEODRIVER") ?: "(unset)",
       getenv("SDL_KMSDRM_FIRST") ?: "(unset)",
       getenv("POKE_TV_LIBDIR") ?: "(unset)");
    /* Sin modo URL por argv (0.58): reproducir una URL suelta
     * dejaba el estado (cur_series/temporada/capitulo por
     * defecto) mintiendo sobre lo que sonaba. Se ignora. */
    if (argc > 1)
        lg("WARN argumentos ignorados (%s): PokeTV arranca en el "
           "catalogo", argv[1]);
    lg("catalogo completo: Ash 25 temporadas/1236 capitulos, "
       "Liko 3/136 (1372)");
    for (int i = 0; i < THUMB_SLOTS; i++) thumbs[i].gi = -1;
    load_config();
    snprintf(audio_label, sizeof audio_label, "%s",
             lang_label(audio_pref));
    load_state();
    load_watched();
    load_favorites();
    load_history();
    srand((unsigned)(time(NULL) ^ getpid()));
    last_input_at = elapsed_s();

    /* SDL2 from the system, libmpv from the package (POKE_TV_LIBDIR
     * first, system as fallback). No generic path probing. */
    static const char *sdl_names[] = { "libSDL2-2.0.so.0", NULL };
    static const char *mpv_names[] = { "libmpv.so.2", NULL };
    void *sdl = open_lib("POKE_TV_LIBDIR", sdl_names, 0);
    if (!sdl) { lg("FATAL: SDL2 not found"); return 2; }
    /* libmpv references egl* symbols; preload system EGL/GLES globally so
     * they resolve even if DT_NEEDED were missing (0.11 died on
     * eglInitialize). libmpv also links libEGL.so.1 directly since 0.12. */
    {
        static const char *egl_names[] = { "libEGL.so.1", "libGLESv2.so.2", NULL };
        for (int i = 0; egl_names[i]; i++) {
            void *h = dlopen(egl_names[i], RTLD_NOW | RTLD_GLOBAL);
            if (h) dbg("preloaded %s", egl_names[i]);
            else lg("WARN preload %s failed: %s", egl_names[i], dlerror());
        }
    }
    void *mpvl = open_lib("POKE_TV_LIBDIR", mpv_names, 0);
    if (!mpvl) { lg("FATAL: libmpv not found"); return 3; }

#define LOAD(dst, lib, name) do { *(void**)&dst = sym(lib, name); if (!dst) return 4; } while (0)
    LOAD(p_SDL_Init, sdl, "SDL_Init");
    LOAD(p_SDL_CreateWindow, sdl, "SDL_CreateWindow");
    LOAD(p_SDL_GL_CreateContext, sdl, "SDL_GL_CreateContext");
    LOAD(p_SDL_GL_MakeCurrent, sdl, "SDL_GL_MakeCurrent");
    LOAD(p_SDL_GL_SwapWindow, sdl, "SDL_GL_SwapWindow");
    LOAD(p_SDL_GL_GetProcAddress, sdl, "SDL_GL_GetProcAddress");
    LOAD(p_SDL_CreateRenderer, sdl, "SDL_CreateRenderer");
    LOAD(p_SDL_SetRenderDrawColor, sdl, "SDL_SetRenderDrawColor");
    LOAD(p_SDL_RenderFillRect, sdl, "SDL_RenderFillRect");
    LOAD(p_SDL_RenderPresent, sdl, "SDL_RenderPresent");
    LOAD(p_SDL_PollEvent, sdl, "SDL_PollEvent");
    LOAD(p_SDL_GetError, sdl, "SDL_GetError");
    LOAD(p_SDL_Delay, sdl, "SDL_Delay");
    LOAD(p_SDL_Quit, sdl, "SDL_Quit");
    LOAD(p_mpv_create, mpvl, "mpv_create");
    LOAD(p_mpv_initialize, mpvl, "mpv_initialize");
    LOAD(p_mpv_set_option_string, mpvl, "mpv_set_option_string");
    LOAD(p_mpv_command, mpvl, "mpv_command");
    LOAD(p_mpv_set_property_string, mpvl, "mpv_set_property_string");
    LOAD(p_mpv_get_property, mpvl, "mpv_get_property");
    LOAD(p_mpv_wait_event, mpvl, "mpv_wait_event");
    LOAD(p_mpv_error_string, mpvl, "mpv_error_string");
    LOAD(p_mpv_render_context_create, mpvl, "mpv_render_context_create");
    LOAD(p_mpv_render_context_render, mpvl, "mpv_render_context_render");
    LOAD(p_mpv_render_context_update, mpvl, "mpv_render_context_update");
    LOAD(p_mpv_render_context_free, mpvl, "mpv_render_context_free");
    LOAD(p_mpv_terminate_destroy, mpvl, "mpv_terminate_destroy");
#define LOAD_OPT(dst, lib, name) do { *(void**)&dst = sym(lib, name); \
    dbg("optional %s: %s", name, dst ? "ok" : "MISSING"); } while (0)
    LOAD_OPT(p_SDL_GetNumVideoDisplays, sdl, "SDL_GetNumVideoDisplays");
    LOAD_OPT(p_SDL_GetDisplayName, sdl, "SDL_GetDisplayName");
    LOAD_OPT(p_SDL_GL_SetAttribute, sdl, "SDL_GL_SetAttribute");
    LOAD_OPT(p_SDL_GL_DeleteContext, sdl, "SDL_GL_DeleteContext");
    LOAD_OPT(p_SDL_DestroyRenderer, sdl, "SDL_DestroyRenderer");
    LOAD_OPT(p_SDL_DestroyWindow, sdl, "SDL_DestroyWindow");
    LOAD_OPT(p_SDL_CreateTexture, sdl, "SDL_CreateTexture");
    LOAD_OPT(p_SDL_UpdateTexture, sdl, "SDL_UpdateTexture");
    LOAD_OPT(p_SDL_SetTextureBlendMode, sdl, "SDL_SetTextureBlendMode");
    LOAD_OPT(p_SDL_SetTextureColorMod, sdl, "SDL_SetTextureColorMod");
    LOAD_OPT(p_SDL_SetRenderDrawBlendMode, sdl,
             "SDL_SetRenderDrawBlendMode");
    LOAD_OPT(p_SDL_RenderCopy, sdl, "SDL_RenderCopy");
    LOAD_OPT(p_SDL_DestroyTexture, sdl, "SDL_DestroyTexture");
    /* mpv: obligatorios (0.58). Sin ellos no hay log de mpv ni
     * verificacion de pista real; mejor no arrancar que a medias.
     * Los de SDL siguen opcionales: tienen reserva real. */
    LOAD(p_mpv_request_log_messages, mpvl, "mpv_request_log_messages");
    LOAD(p_mpv_get_property_string, mpvl, "mpv_get_property_string");
    LOAD(p_mpv_free, mpvl, "mpv_free");
    dbg("step: libraries and symbols loaded");

    dbg("step: SDL_Init(video)");
    if (p_SDL_Init(SDL_INIT_VIDEO) != 0) {
        lg("FATAL SDL_Init: %s", p_SDL_GetError()); return 5;
    }
    dbg("step: SDL_Init ok");

    /* Identify panels by name so top/bottom are never swapped:
     * DSI-2 = top, DSI-1 = bottom (confirmed on hardware). */
    int ndisplays = p_SDL_GetNumVideoDisplays ? p_SDL_GetNumVideoDisplays() : -1;
    int top_display = 0, bottom_display = 1;
    for (int i = 0; i < ndisplays && i < 4; i++) {
        const char *name = p_SDL_GetDisplayName ? p_SDL_GetDisplayName(i) : NULL;
        dbg("display %d: %s", i, name ?: "(null)");
        if (name && strstr(name, "DSI-2")) top_display = i;
        if (name && strstr(name, "DSI-1")) bottom_display = i;
    }
    if (ndisplays == 1 || top_display == bottom_display) bottom_display = -1;
    dbg("chosen top_display=%d bottom_display=%d%s", top_display, bottom_display,
       bottom_display < 0 ? " (single-window mode)" : "");

    /* Top window + GL context: fullscreen as proven on hardware, with
     * one explicit-GLES2 fallback. */
    SDL_Window *top = NULL;
    SDL_GLContext gl = NULL;
    struct { int display; uint32_t flags; int gles; const char *what; } tries[] = {
        {top_display, SDL_WINDOW_FULLSCREEN | SDL_WINDOW_OPENGL, 0, "top display fullscreen"},
        {top_display, SDL_WINDOW_FULLSCREEN | SDL_WINDOW_OPENGL, 1, "top display fullscreen GLES2"},
    };
    for (size_t t = 0; t < sizeof tries / sizeof tries[0] && !gl; t++) {
        if (tries[t].gles && p_SDL_GL_SetAttribute) {
            p_SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
            p_SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
            p_SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
        }
        int pos = tries[t].display >= 0
            ? (int)SDL_WINDOWPOS_UNDEFINED_DISPLAY(tries[t].display)
            : (int)0x1FFF0000u;
        dbg("step: create top window try %zu (%s)", t, tries[t].what);
        top = p_SDL_CreateWindow("PokeTV", pos, pos, 1024, 768, tries[t].flags);
        if (!top) { dbg("top window try %zu failed: %s", t, p_SDL_GetError()); continue; }
        gl = p_SDL_GL_CreateContext(top);
        if (!gl) {
            dbg("GL context try %zu failed: %s", t, p_SDL_GetError());
            if (p_SDL_DestroyWindow) p_SDL_DestroyWindow(top);
            top = NULL;
            continue;
        }
        dbg("step: top window + GL context ok (try %zu)", t);
    }
    if (!top || !gl) { lg("FATAL: no top window/GL context in any mode"); return 6; }
    top_win = top; gl_ctx = gl;
    if (p_SDL_GL_MakeCurrent(top, gl) != 0)
        lg("WARN GL_MakeCurrent(top): %s", p_SDL_GetError());

    /* Bottom window is best-effort: any failure -> single-window mode,
     * video keeps playing on top. */
    SDL_Window *bottom = NULL;
    SDL_Renderer *br = NULL;
    if (bottom_display >= 0) {
        int pos = (int)SDL_WINDOWPOS_UNDEFINED_DISPLAY(bottom_display);
        dbg("step: create bottom window on display %d", bottom_display);
        bottom = p_SDL_CreateWindow("PokeTV controls", pos, pos,
                                     1024, 768, SDL_WINDOW_FULLSCREEN);
        if (!bottom) {
            lg("bottom window failed: %s (single-window mode)", p_SDL_GetError());
        } else {
            br = p_SDL_CreateRenderer(bottom, -1, SDL_RENDERER_ACCELERATED);
            if (br) dbg("step: bottom renderer ok (accelerated)");
            else {
                lg("bottom accelerated renderer failed: %s; trying software",
                   p_SDL_GetError());
                br = p_SDL_CreateRenderer(bottom, -1, SDL_RENDERER_SOFTWARE);
                if (br) dbg("step: bottom renderer ok (software)");
            }
            if (!br) {
                lg("bottom renderer failed: %s (single-window mode)", p_SDL_GetError());
                if (p_SDL_DestroyWindow) p_SDL_DestroyWindow(bottom);
                bottom = NULL;
            }
        }
    } else {
        dbg("single-window mode: no bottom display");
    }
    /* Renderer creation may have stolen the GL context; take it back. */
    if (p_SDL_GL_MakeCurrent(top, gl) != 0)
        lg("WARN GL_MakeCurrent(top) after bottom: %s", p_SDL_GetError());
    /* Bottom panel active from startup while the episode loads over the
     * network (top stays black until the first frame, as before).
     * Draw twice: a single present can be lost with KMS double buffering,
     * which left both panels black during load in 0.12. */
    init_top();
    if (mode != MODE_PLAYING) draw_welcome_top();
    /* Texturas de fuente una sola vez, sobre el renderer inferior;
     * si fallan, init_font_textures registra y queda la reserva 5x7. */
    bottom_renderer = br;
    if (br) init_font_textures(br);
    if (br) init_iconos_texture(br);
    init_covers_texture(br); /* tambien sin renderer inferior:
                              * los posters retenidos alimentan la
                              * superior de temporada */
    if (br) { draw_bottom(br); draw_bottom(br); bottom_dirty = 0; }

    dbg("step: mpv_create");
    mpv = p_mpv_create();
    if (!mpv) { lg("FATAL mpv_create"); return 8; }
    {
        /* Se pide "info" siempre para no perder las lineas AO que
         * detectan si el audio abrio; el filtro de produccion
         * (log_level<=30 o linea ao) decide que llega al archivo. */
        int le = p_mpv_request_log_messages(mpv, "info");
        dbg("mpv_request_log_messages(info) -> %s",
           le < 0 ? p_mpv_error_string(le) : "ok");
    }
    char alang_opt[32];
    snprintf(alang_opt, sizeof alang_opt, "%s,es-la,es", audio_pref);
    struct { const char *k, *v; } opts[] = {
        {"vo", "libmpv"}, {"ao", "alsa"}, {"hwdec", "no"},
        /* 0.16: BananaOS default = plug -> banana_eq -> hw:1 with a
           fixed slave S16_LE 2ch 48000 (/etc/asound.conf). Asking for
           floatp 44100 made AO fail "Device buffer size not set"
           (0.7-0.9); the bundled Debian libasound was too old for
           banana_eq (needs ALSA_1.2.15, 0.15 diagnosis), so libasound
           now comes from the system, as in 0.6 which sounded. */
        {"audio-device", "alsa/default"},
        {"audio-format", "s16"}, {"audio-samplerate", "48000"},
        /* Produccion: ao=info (la linea AO: dice si el audio
         * abrio; el 0.13 decia FAILED sin razon), cplayer=warn.
         * Debug: ao=debug,cplayer=info como en desarrollo. */
        {"msg-level", debug_log ? "ao=debug,cplayer=info"
                                : "ao=info,cplayer=warn"},
        /* If ALSA fails, keep the video and log it instead of dying. */
        {"audio-fallback-to-null", "yes"},
        {"alang", alang_opt}, /* preferido de config (def. en) */
        {"audio-pitch-correction", "yes"}, /* 0.44 velocidad */
        {"hls-bitrate", "400000"},      /* force ~480p variant */
        {"user-agent", "PokeTV/" POKETV_VERSION " (BananaOS; RG DS Plus)"},
        {"ytdl", "no"}, {"osc", "no"}, {"input-default-bindings", "no"},
        {"terminal", "no"}, {"cache", "yes"},
        {"demuxer-max-bytes", "8MiB"}, {"network-timeout", "15"},
        {"keep-open", "yes"},
        /* Panscan inicial 1 (4:3 Ash con bandas quemadas llena la
           superior); start_episode_at lo ajusta por capitulo: 0 en
           16:9 (Ash T12E17+ y Liko) para no recortar lados. */
        {"panscan", "1.0"}, {NULL, NULL}
    };
    for (int i = 0; opts[i].k; i++) {
        int e = p_mpv_set_option_string(mpv, opts[i].k, opts[i].v);
        dbg("option %s=%s -> %s", opts[i].k, opts[i].v,
           e < 0 ? p_mpv_error_string(e) : "ok");
    }
    dbg("step: mpv_initialize");
    int e = p_mpv_initialize(mpv);
    if (e < 0) { lg("FATAL mpv_initialize: %s", p_mpv_error_string(e)); return 9; }
    dbg("step: mpv_initialize ok");
    if (debug_log) { log_prop("audio-device-list"); log_prop("ao"); }

    p_SDL_GL_MakeCurrent(top, gl);
    mpv_opengl_init_params glp = { (void*)gl_proc, NULL };
    mpv_render_param rp[] = {
        {MPV_RENDER_PARAM_API_TYPE, (void*)"opengl"},
        {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &glp},
        {0, NULL}
    };
    mpv_render_context *rctx = NULL;
    dbg("step: mpv_render_context_create");
    e = p_mpv_render_context_create(&rctx, mpv, rp);
    if (e < 0) { lg("FATAL render_context_create: %s", p_mpv_error_string(e)); return 10; }
    dbg("step: render context ok");

    open_joypad();
    dbg("step: entering main loop (joypad=%s, bottom=%s)",
       joy_fd >= 0 ? "evdev" : "none, touch/keyboard only",
       br ? "yes" : "single-window");
    struct timespec last_draw = {0, 0};
    double last_joy_retry = elapsed_s(), last_stats = elapsed_s();
    int joy_retries = 0;
    while (!quit) {
        if (got_signal) { lg("signal %d received, exiting cleanly", got_signal); break; }
        mpv_event *ev;
        while ((ev = p_mpv_wait_event(mpv, 0)) && ev->event_id != 0) {
            if (ev->event_id == MPV_EVENT_LOG_MESSAGE && ev->data) {
                mpv_event_log_message *lm = ev->data;
                char txt[512];
                snprintf(txt, sizeof txt, "%s", lm->text ? lm->text : "");
                size_t n = strlen(txt);
                while (n && (txt[n-1] == '\n' || txt[n-1] == '\r')) txt[--n] = 0;
                ao_note_log(txt);
                /* Produccion: log_level<=30 (10 fatal, 20 error,
                 * 30 warn; info=40) mas siempre las lineas ao/AO:,
                 * para que un fallo de apertura de audio deje su
                 * razon exacta. El <=2 anterior no casaba nunca
                 * con la escala real de mpv y se perdian warn. */
                int ao_line = (lm->prefix && strncmp(lm->prefix, "ao", 2) == 0)
                              || strstr(txt, "AO:") != NULL;
                if (n && (debug_log || lm->log_level <= 30 || ao_line))
                    lg("mpv[%s/%s] %s", lm->prefix ?: "?", lm->level ?: "?", txt);
                continue;
            }
            dbg("mpv event %d%s%s", ev->event_id,
               ev->error < 0 ? " error=" : "",
               ev->error < 0 ? p_mpv_error_string(ev->error) : "");
            if (ev->event_id == MPV_EVENT_FILE_LOADED) {
                loaded = 1; ended = 0; loaded_at = elapsed_s();
                lang_fallback_pending = 0;
                apply_speed();
                if (reload_paused) {
                    paused = 1; reload_paused = 0;
                    p_mpv_set_property_string(mpv, "pause", "yes");
                }
                verify_audio_track("file-loaded", 0);
                if (resume_pos > 0.5) {
                    char sb[32];
                    snprintf(sb, sizeof sb, "%.1f", resume_pos);
                    const char *sc[] = {"seek", sb, "absolute", NULL};
                    int se2 = p_mpv_command(mpv, sc);
                    lg("continuar: seek a %.1fs -> %s", resume_pos,
                       se2 < 0 ? p_mpv_error_string(se2) : "ok");
                }
                resume_pos = 0;
                last_state_save = elapsed_s();
                if (!ao_done && ao_next_try < 0) ao_next_try = elapsed_s() + 2.0;
                lg("file loaded");
                dump_tracks("file-loaded");
            }
            if (ev->event_id == MPV_EVENT_END_FILE) {
                mpv_event_end_file *ef = ev->data;
                int reason = ef ? ef->reason : -1;
                int ferr = ef ? ef->error : 0;
                lg("end of file reason=%s error=%s", end_reason_name(reason),
                   ferr < 0 ? p_mpv_error_string(ferr) : "none");
                if (mode != MODE_PLAYING) { /* stop al volver al catalogo */ }
                else if (reason == MPV_END_FILE_REASON_ERROR &&
                         lang_fallback_pending) {
                    /* Esa variante de idioma no existe para este
                     * capitulo: volver a latino en la misma
                     * posicion en vez de reintentar el 404. */
                    lang_fallback_pending = 0;
                    lg("audio: variante %s no disponible, a Latino",
                       cur_lang_code);
                    double pos = resume_pos;
                    reload_mp4_lang(cur_series ? &LANGS_MP4_LIKO[0]
                                               : &LANGS_MP4_ASH[0]);
                    resume_pos = pos;
                }
                else if (reason == MPV_END_FILE_REASON_ERROR && load_retries < 2) {
                    load_retries++;
                    retry_at = elapsed_s() + 3;
                    lg("network/load error: retry %d in 3s", load_retries);
                } else {
                    ended = 1;
                    bottom_screen_on();
                    last_input_at = elapsed_s();
                    if (reason == MPV_END_FILE_REASON_EOF &&
                        mode == MODE_PLAYING) {
                        int ns, ne;
                        ended_eof = 1;
                        mark_watched(ep_gi(cur_series, cur_season - 1,
                                           cur_ep - 1));
                        if (next_episode(cur_series, cur_season - 1,
                                         cur_ep - 1, &ns, &ne)) {
                            next_deadline = elapsed_s() + 10;
                            save_state(cur_series, ns + 1, ne + 1, 0, 0);
                            lg("fin: siguiente %s T%02dE%02d en 10s "
                               "(A ya, B catalogo)",
                               series_short(cur_series), ns + 1, ne + 1);
                        } else {
                            lg("fin de %s: sin siguiente",
                               series_short(cur_series));
                        }
                        bottom_dirty = 1;
                    }
                }
            }
        }
        if (!ao_done && loaded && ao_next_try > 0 && elapsed_s() >= ao_next_try) {
            /* 0.16: single attempt, NO retry. */
            ao_done = 1;
            if (ao_ok) {
                lg("audio OK: AO open (alsa)");
            } else {
                lg("audio FAILED: alsa AO did not open (diagnostic, no retry)");
            }
            /* 0.35: si el audio abrio, estos props (con la lista de
             * dispositivos entera) solo van al log detallado; si
             * fallo, quedan en el log normal con la razon. */
            if (ao_ok) {
                if (debug_log) {
                    log_prop("audio-device"); log_prop("audio-format");
                    log_prop("audio-samplerate"); log_prop("ao");
                }
            } else {
                log_prop("audio-device"); log_prop("audio-format");
                log_prop("audio-samplerate"); log_prop("ao");
                log_prop("audio-device-list");
            }
        }
        if (retry_at > 0 && elapsed_s() >= retry_at) {
            retry_at = -1;
            const char *rcmd[] = {"loadfile", play_url, NULL};
            int re = p_mpv_command(mpv, rcmd);
            lg("retry loadfile -> %s", re < 0 ? p_mpv_error_string(re) : "ok");
        }
        if (loaded && !dumped_tracks_late && loaded_at > 0 &&
            elapsed_s() - loaded_at > 3) {
            /* 0.35: el segundo volcado era identico al de file-loaded;
             * queda una linea resumen por si el track cambio al cargar. */
            dumped_tracks_late = 1;
            verify_audio_track("3s", 1);
            int was_debug = debug_log; debug_log = 0;
            dump_tracks("3s after load");
            debug_log = was_debug;
        }
        if (loaded && !ended && !paused && !warned_no_frame &&
            loaded_at > 0 && elapsed_s() - loaded_at > 10 && frames == 0) {
            warned_no_frame = 1;
            lg("WARN: file loaded 10s ago but no frame rendered yet");
            dump_tracks("no-frame watchdog");
        }
        if (debug_log && elapsed_s() - last_stats >= 30) {
            last_stats = elapsed_s();
            double pos = 0;
            if (loaded) p_mpv_get_property(mpv, "time-pos", MPV_FORMAT_DOUBLE, &pos);
            dbg("stats frames=%ld pos=%.1fs loaded=%d paused=%d ended=%d",
               frames, pos, loaded, paused, ended);
        }
        if (mode == MODE_PLAYING && loaded && !ended &&
            elapsed_s() - last_state_save >= 10)
            save_current(); /* cada ~10 s en reproduccion */
        if (ended_eof && next_deadline > 0 &&
            elapsed_s() >= next_deadline) {
            next_deadline = -1;
            lg("cuenta atras terminada: siguiente capitulo");
            start_next();
        }
        if (joy_fd < 0 && joy_retries < 3 &&
            elapsed_s() - last_joy_retry >= 5) {
            last_joy_retry = elapsed_s(); joy_retries++;
            open_joypad(); /* may appear late; touch works meanwhile */
            if (joy_fd < 0 && joy_retries == 3)
                lg("joypad not found after retries; touch/keyboard only");
        }
        thumb_poll();
        bottom_power_tick();
        top_clock_tick();
        top_guia_tick(); /* guia contextual si cambio la pantalla */
        thumb_ensure_visible();
        poll_joypad();
        SDL_Event sev;
        while (p_SDL_PollEvent(&sev)) {
            if (sev.type == 0x100) quit = 1;                       /* SDL_QUIT */
            else if (sev.type == 0x300) {                          /* KEYDOWN */
                if (mode == MODE_PLAYING && wake_bottom_if_off()) continue;
                int32_t symv; memcpy(&symv, sev.raw + 20, 4);
                if (symv == 'q') quit = 1;
                else if (symv == 'c') handle_action(ACT_CONFIG);
                else if (symv == 27 || symv == 8) handle_action(ACT_B);
                else if (symv == 13 || symv == ' ') handle_action(ACT_A);
                else if (symv == 1073741906) handle_action(ACT_UP);
                else if (symv == 1073741905) handle_action(ACT_DOWN);
                else if (symv == 1073741904) handle_action(ACT_LEFT);
                else if (symv == 1073741903) handle_action(ACT_RIGHT);
            } else if (sev.type == 0x700) {                        /* FINGERDOWN */
                if (mode == MODE_PLAYING && wake_bottom_if_off()) continue;
                float fx, fy;
                memcpy(&fx, sev.raw + 24, 4);
                memcpy(&fy, sev.raw + 28, 4);
                if (mode == MODE_PLAYING) {
                    int px = (int)(fx * 1024), py = (int)(fy * 768);
                    last_input_at = elapsed_s();
                    if (py >= PLAY_BAR_Y - 24 && py < PLAY_BAR_Y + 44 &&
                        px >= PLAY_BAR_X && px < PLAY_BAR_X + PLAY_BAR_W) {
                        /* Barra funcional: saltar a esa posicion. */
                        seek_abs_fraction((double)(px - PLAY_BAR_X) /
                                          PLAY_BAR_W);
                    } else {
                        int col = px >= PLAY_BTN_X
                            ? (px - PLAY_BTN_X) / (PLAY_BTN_W + PLAY_BTN_GAP)
                            : -1;
                        int row = py >= PLAY_BTN_Y
                            ? (py - PLAY_BTN_Y) /
                                  (PLAY_BTN_H + PLAY_BTN_ROW_GAP)
                            : -1;
                        int in_btn = col >= 0 && col < 5 && row >= 0 &&
                            row < 2 &&
                            (px - PLAY_BTN_X) %
                                    (PLAY_BTN_W + PLAY_BTN_GAP) < PLAY_BTN_W &&
                            (py - PLAY_BTN_Y) %
                                    (PLAY_BTN_H + PLAY_BTN_ROW_GAP) <
                                PLAY_BTN_H;
                        if (in_btn && row == 0 && col == 0) start_prev();
                        else if (in_btn && row == 0 && col == 1)
                            seek_rel(-10);
                        else if (in_btn && row == 0 && col == 2)
                            handle_action(ACT_A);
                        else if (in_btn && row == 0 && col == 3)
                            seek_rel(10);
                        else if (in_btn && row == 0 && col == 4)
                            start_next();
                        else if (in_btn && row == 1 && col == 0)
                            cycle_speed();
                        else if (in_btn && row == 1 && col == 1)
                            cycle_audio();
                        else if (in_btn && row == 1 && col == 2)
                            lg("subtitulos: la fuente no trae "
                               "ninguno real");
                        else if (in_btn && row == 1 && col == 3)
                            toggle_favorite();
                        else if (in_btn && row == 1 && col == 4)
                            back_to_catalog();
                    }
                } else if (exit_open) {
                    int px = (int)(fx * 1024), py = (int)(fy * 768);
                    int ey = exit_panel_y();
                    int row = py >= ey + 88 ? (py - ey - 88) / MENU_ROW_H
                                            : -1;
                    if (px >= MENU_PANEL_X &&
                        px < MENU_PANEL_X + MENU_PANEL_W &&
                        row >= 0 && row < 2) {
                        if (row == exit_sel) handle_action(ACT_A);
                        else { exit_sel = row; bottom_dirty = 1; }
                    } else {
                        exit_open = 0;
                        bottom_dirty = 1;
                        lg("cierre cancelado tocando fuera");
                    }
                } else if (menu_open) {
                    int px = (int)(fx * 1024), py = (int)(fy * 768);
                    int my = menu_panel_y();
                    int row = py >= my + 88 ? (py - my - 88) / MENU_ROW_H
                                            : -1;
                    if (px >= MENU_PANEL_X &&
                        px < MENU_PANEL_X + MENU_PANEL_W &&
                        row >= 0 && row < MENU_ROWS) {
                        if (row == menu_sel) menu_execute();
                        else { menu_sel = row; bottom_dirty = 1; }
                    } else menu_close();
                } else {
                    if (mode == MODE_SETTINGS) {
                        int px = (int)(fx * 1024), py = (int)(fy * 768);
                        int rel = py - SETTINGS_ROW_Y0;
                        int row = rel >= 0 ? rel / SETTINGS_ROW_STEP
                                           : -1;
                        if (row >= 0 && row < SETTINGS_ROWS &&
                            px >= 64 && px < 960 &&
                            rel % SETTINGS_ROW_STEP < SETTINGS_ROW_H) {
                            if (row == sel_setting) {
                                /* En la zona del valor manda el
                                 * chevron tocado; en la etiqueta,
                                 * mitad izquierda/derecha como
                                 * hasta ahora. */
                                char value[64];
                                setting_value(row, value,
                                              sizeof value);
                                int vleft = SETTINGS_VALUE_RIGHT -
                                    ui_text_w(FUENTE_TAM_26, value);
                                int dir;
                                if (px >= vleft - 40)
                                    dir = px < (vleft - 24 +
                                                SETTINGS_CHEVRON_R_CX)
                                              / 2 ? -1 : 1;
                                else
                                    dir = px < 512 ? -1 : 1;
                                cycle_setting(row, dir);
                            } else {
                                sel_setting = row;
                                bottom_dirty = 1;
                            }
                        }
                    } else if (mode == MODE_SERIES) {
                        /* Tactil inicio 0.50: tocar caratula o
                         * tarjeta la selecciona, otra vez entra. */
                        int px = (int)(fx * 1024), py = (int)(fy * 768);
                        for (int i = 0; i < SERIES_COUNT; i++) {
                            int x = SERIES_X +
                                    i * (SERIES_CARD_W + SERIES_GAP_X);
                            if (px >= x && px < x + SERIES_CARD_W &&
                                py >= SERIES_Y &&
                                py < SERIES_Y + SERIES_CARD_H) {
                                if (sel_home == i) handle_action(ACT_A);
                                else {
                                    sel_home = i;
                                    sel_series = i;
                                    bottom_dirty = 1;
                                }
                            }
                        }
                        for (int i = 0; i < 6; i++) {
                            int x = 16 + i * (152 + 16);
                            if (px >= x && px < x + 152 &&
                                py >= HOME_CARDS_Y && py < HOME_CARDS_Y + 240) {
                                if (sel_home == i + 2)
                                    handle_action(ACT_A);
                                else {
                                    sel_home = i + 2;
                                    bottom_dirty = 1;
                                }
                            }
                        }
                    } else if (mode == MODE_INFO) {
                        info_touch_active = 1;
                        info_touch_moved = 0;
                        info_touch_start_y = fy;
                        info_touch_last_y = fy;
                        info_drag_acc = 0;
                        last_input_at = elapsed_s();
                    } else if (mode == MODE_SEASONS) {
                        /* Tactil rejilla 0.26: tocar tarjeta la
                         * selecciona, tocarla otra vez entra.
                         * Geometria grid_geom, la misma del dibujo
                         * (fila unica de Liko centrada incluida). */
                        int total = grid_total(sel_series);
                        int gx, gy, ggap;
                        grid_geom(total, &gx, &gy, &ggap);
                        int px = (int)(fx * 1024) - gx;
                        int py = (int)(fy * 768) - gy;
                        int col = px >= 0 ? px / (CARD_DST_W + ggap) : -1;
                        int row = py >= 0 ? py / (CARD_DST_H + GRID_GAP_Y) : -1;
                        if (col >= 0 && col < GRID_COLS && row >= 0 &&
                            row < 2 &&
                            px % (CARD_DST_W + ggap) < CARD_DST_W &&
                            py % (CARD_DST_H + GRID_GAP_Y) < CARD_DST_H) {
                            int idx = (grid_scroll[sel_series] + row) *
                                      GRID_COLS + col;
                            if (idx < total) {
                                if (idx == grid_idx_of(sel_series,
                                                       sel_season))
                                    handle_action(ACT_A);
                                else {
                                    sel_season = grid_sel_of(
                                        sel_series, idx);
                                    grid_sel[sel_series] = sel_season;
                                    bottom_dirty = 1;
                                }
                            }
                        }
                    } else {
                        /* Capitulos/Favoritos: fichas de 120+18, 5
                         * completas y la sexta cortada a la mitad
                         * (tambien tocable); el hueco no selecciona. */
                        int is_fav = mode == MODE_FAVORITES;
                        int is_hist = mode == MODE_HISTORY;
                        int rel = (int)(fy * 768) - CAT_Y;
                        int row = rel >= 0 ? rel / (EP_ROW_H + EP_ROW_GAP)
                                           : -1;
                        if (row >= 0 && row < EP_ROWS_DRAWN &&
                            rel % (EP_ROW_H + EP_ROW_GAP) < EP_ROW_H) {
                            int idx = (is_hist ? hist_scroll
                                       : is_fav ? fav_scroll
                                                : ep_scroll) + row;
                            int total = is_hist ? hist_count
                                        : is_fav ? fav_count
                                        : season_count(sel_series,
                                                       sel_season);
                            int sel = is_hist ? sel_hist
                                      : is_fav ? sel_fav : sel_ep;
                            if (idx < total) {
                                if (idx == sel) handle_action(ACT_A);
                                else if (is_hist) {
                                    sel_hist = idx; bottom_dirty = 1;
                                } else if (is_fav) {
                                    sel_fav = idx; bottom_dirty = 1;
                                } else {
                                    sel_ep = idx; bottom_dirty = 1;
                                }
                            }
                        }
                    }
                }
            } else if (sev.type == 0x701) {   /* FINGERMOTION */
                if (mode == MODE_INFO && info_touch_active) {
                    float fy;
                    memcpy(&fy, sev.raw + 28, 4);
                    if (fabs((double)(fy - info_touch_start_y)) *
                            768 > 12)
                        info_touch_moved = 1;
                    /* Arrastrar hacia arriba desplaza el texto
                     * hacia abajo (scroll crece), linea a linea. */
                    info_drag_acc += (double)(info_touch_last_y - fy)
                                     * 768;
                    info_touch_last_y = fy;
                    while (info_drag_acc >= INFO_LINE_H) {
                        info_scroll_by(1);
                        info_drag_acc -= INFO_LINE_H;
                    }
                    while (info_drag_acc <= -INFO_LINE_H) {
                        info_scroll_by(-1);
                        info_drag_acc += INFO_LINE_H;
                    }
                    last_input_at = elapsed_s();
                }
            } else if (sev.type == 0x702) {   /* FINGERUP */
                if (mode == MODE_INFO && info_touch_active) {
                    info_touch_active = 0;
                    if (!info_touch_moved) handle_action(ACT_B);
                }
            }
        }
        uint64_t upd = p_mpv_render_context_update(rctx);
        if ((upd & 1) && mode == MODE_PLAYING && loaded) {
            p_SDL_GL_MakeCurrent(top, gl);
            mpv_opengl_fbo fbo = {0, 1024, 768, 0};
            int flip = 1;
            mpv_render_param frp[] = {
                {MPV_RENDER_PARAM_OPENGL_FBO, &fbo},
                {MPV_RENDER_PARAM_FLIP_Y, &flip},
                {0, NULL}
            };
            int re = p_mpv_render_context_render(rctx, frp);
            if (re < 0 && frames < 5)
                lg("render_context_render -> %s", p_mpv_error_string(re));
            p_SDL_GL_SwapWindow(top);
            if (frames == 0) dbg("step: first frame rendered");
            frames++;
            last_frame_at = elapsed_s();
        }
        struct timespec now; clock_gettime(CLOCK_MONOTONIC, &now);
        long ms = (now.tv_sec - last_draw.tv_sec) * 1000 +
                  (now.tv_nsec - last_draw.tv_nsec) / 1000000;
        if (br && mode != MODE_PLAYING && bottom_dirty) {
            /* Catalogo: redibujar solo al navegar (doble present KMS). */
            draw_bottom(br); draw_bottom(br);
            bottom_dirty = 0;
            last_draw = now;
        } else if (br && mode == MODE_PLAYING && ms >= 200) {
            /* While loading, keep redrawing so the bottom panel stays
             * alive (change-only redraw suppressed it in 0.12); once
             * loaded, redraw only when the second or state changes. */
            static int last_sec = -1, last_state = -1;
            double pos = 0;
            if (loaded) p_mpv_get_property(mpv, "time-pos", MPV_FORMAT_DOUBLE, &pos);
            int sec = (int)pos;
            int cd = ended_eof && next_deadline > 0
                         ? (int)(next_deadline - elapsed_s()) : 0;
            int state = (loaded ? 1 : 0) | (paused ? 2 : 0) | (ended ? 4 : 0) |
                        (bottom_is_off_or_dimmed() ? 8 : 0) |
                        (bottom_screen_off ? (1 << 27) : 0) |
                        (cur_series << 9) | (cur_season << 4) |
                        (cur_ep << 10) | (cd << 20);
            if (bottom_dirty ||
                (!bottom_screen_off &&
                 (!loaded || sec != last_sec || state != last_state))) {
                draw_bottom(br);
                bottom_dirty = 0;
                last_sec = sec; last_state = state;
            }
            last_draw = now;
        }
        p_SDL_Delay(16); /* ~60 Hz poll: frame is 24 fps, input stays snappy */
    }
    if (!ended_eof) save_current();
    bottom_screen_on();
    lg("exiting cleanly: frames=%ld last_frame=%.1fs ago",
       frames, last_frame_at > 0 ? elapsed_s() - last_frame_at : -1);
    for (int i = 0; i < joy_count; i++) close(joy_fds[i]);
    p_SDL_GL_MakeCurrent(top, gl);
    p_mpv_render_context_free(rctx);
    dbg("step: render context freed");
    p_mpv_terminate_destroy(mpv);
    dbg("step: mpv destroyed");
    thumbs_free();
    free_font_textures();
    free_iconos_texture();
    if (covers_tex && p_SDL_DestroyTexture)
        p_SDL_DestroyTexture(covers_tex);
    for (int i = 0; i < 2; i++)
        if (ep_fade_tex[i] && p_SDL_DestroyTexture)
            p_SDL_DestroyTexture(ep_fade_tex[i]);
    free(covers_565);
    free(logo_rgba); free(papel_alfa4);
    if (br && p_SDL_DestroyRenderer) p_SDL_DestroyRenderer(br);
    if (bottom && p_SDL_DestroyWindow) p_SDL_DestroyWindow(bottom);
    if (p_SDL_GL_DeleteContext) p_SDL_GL_DeleteContext(gl);
    if (top && p_SDL_DestroyWindow) p_SDL_DestroyWindow(top);
    dbg("step: windows destroyed, SDL_Quit");
    p_SDL_Quit();
    lg("=== PokeTV %s exit ok ===", POKETV_VERSION);
    if (log_file) fclose(log_file);
    return 0;
}
