#!/bin/sh
# PokeTV 0.1 - BananaOS port launcher (copy PokeTV.sh + PokeTV/ + media/ to roms/ports)
# Audio: system libasound + system ALSA config; the app asks
# ao=alsa default in s16/48000, the fixed banana_eq slave format.
# No bundled libasound (too old for banana_eq, diagnosed in 0.15).
APP_ROOT="$(cd "$(dirname "$0")" && pwd)/PokeTV"
export POKE_TV_LOG="$APP_ROOT/poke-tv.log"
export POKE_TV_LIBDIR="$APP_ROOT/lib"
export POKE_TV_LOGO="$APP_ROOT/logo.png"
export POKE_TV_COVERS="$APP_ROOT/caratulas.jpg"
export POKE_TV_STATE="$APP_ROOT/estado.txt"
export POKE_TV_WATCHED="$APP_ROOT/vistos.txt"
export POKE_TV_FAVORITES="$APP_ROOT/favoritos.txt"
export POKE_TV_HISTORY="$APP_ROOT/historial.txt"
export POKE_TV_CONFIG="$APP_ROOT/config.txt"
export POKE_TV_CACHE="$APP_ROOT/cache/miniaturas"
export LD_LIBRARY_PATH="$APP_ROOT/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export SDL_VIDEODRIVER=kmsdrm
export SDL_KMSDRM_FIRST=DSI-2

# Validate the install before launching (0.58): a half-copied
# package should say so in the log instead of dying silently.
if [ ! -d "$APP_ROOT" ] || [ ! -x "$APP_ROOT/bin/poke-tv" ] ||
   [ ! -f "$APP_ROOT/lib/libmpv.so.2" ]; then
    echo "launcher FATAL: instalacion incompleta en $APP_ROOT" \
        >> "$POKE_TV_LOG" 2>/dev/null
    echo "PokeTV: instalacion incompleta en $APP_ROOT" >&2
    exit 1
fi

echo "=== launcher PokeTV 0.1 $(date '+%Y-%m-%d %H:%M:%S' 2>/dev/null) ===" >> "$POKE_TV_LOG"

# Like 0.6 (which sounded): no ALSA variables at all; system config.
unset ALSA_CONFIG_PATH ALSA_PLUGIN_DIR ALSA_CONFIG_DIR

# BananaOS turns the bottom panel backlight off when launching a port;
# restore it and keep asserting while the app runs. During playback
# the app itself turns the bottom backlight OFF after 10 s idle to
# save battery. Coordination: while the flag file exists the loop
# asserts bl_power=1 (off) instead of fighting the app with 0; the
# app removes the flag before turning it back on. Cleanup always
# removes the flag and restores bl_power=0, even if the app died.
# The path from /run/banana is validated (0.58): only a real
# /sys/class/backlight/* with bl_power is trusted; anything else
# falls back to backlight1, and if that is absent too the loop is
# skipped and the app uses its dimmed fallback.
BL=""
if [ -f /run/banana/backlight-bottom ]; then
    BL="$(cat /run/banana/backlight-bottom 2>/dev/null)"
fi
case "$BL" in
    /sys/class/backlight/*) [ -e "$BL/bl_power" ] || BL="" ;;
    *) BL="" ;;
esac
if [ -z "$BL" ] && [ -e /sys/class/backlight/backlight1/bl_power ]; then
    BL=/sys/class/backlight/backlight1
fi
echo "launcher backlight-bottom=${BL:-ninguno}" >> "$POKE_TV_LOG"
export POKE_TV_BACKLIGHT_BOTTOM="$BL"
export POKE_TV_PANEL_OFF_FILE="$APP_ROOT/.panel-off"
rm -f "$POKE_TV_PANEL_OFF_FILE" 2>/dev/null
rm -f /run/banana/panel-off 2>/dev/null
BL_PID=""
if [ -n "$BL" ]; then
    ( while kill -0 $$ 2>/dev/null; do
          if [ -f "$POKE_TV_PANEL_OFF_FILE" ]; then
              [ -w "$BL/bl_power" ] && echo 1 > "$BL/bl_power" 2>/dev/null
          else
              [ -w "$BL/bl_power" ] && echo 0 > "$BL/bl_power" 2>/dev/null
          fi
          sleep 5
      done ) &
    BL_PID=$!
fi

cleanup() {
    [ -n "$BL_PID" ] && kill $BL_PID 2>/dev/null
    rm -f "$POKE_TV_PANEL_OFF_FILE" 2>/dev/null
    [ -n "$BL" ] && [ -w "$BL/bl_power" ] && echo 0 > "$BL/bl_power" 2>/dev/null
}

# Run the app as a child and wait for it (0.58): signals to the
# launcher are forwarded to the app, and cleanup runs only after
# the app has really exited (wait loop: a trapped signal makes
# wait return early while the app is still shutting down).
APP_PID=""
forward_signal() {
    [ -n "$APP_PID" ] && kill -TERM "$APP_PID" 2>/dev/null
}
trap forward_signal INT TERM
"$APP_ROOT/bin/poke-tv" >> "$POKE_TV_LOG" 2>&1 &
APP_PID=$!
RC=0
while kill -0 "$APP_PID" 2>/dev/null; do
    wait "$APP_PID"
    RC=$?
done
trap - INT TERM
echo "launcher poke-tv exited rc=$RC" >> "$POKE_TV_LOG"
cleanup
exit $RC
