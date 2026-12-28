# Cómo se compiló libmpv (oferta de fuente GPL/LGPL)

El paquete de PokeTV incluye `PokeTV/lib/libmpv.so.2`, un libmpv
mínimo compilado a medida para la RG DS Plus (BananaOS, aarch64).
mpv se compiló con su opción `gpl=true` (la de por defecto), así
que ese binario queda bajo **GPLv2 o posterior**, con partes LGPL.
FFmpeg va dentro enlazado estático bajo **LGPLv3**.

No se aplicó ningún parche al código de los proyectos: solo se
eligieron opciones de compilación. El código fuente completo y
sin modificar, en las versiones exactas usadas, está en:

| Componente | Versión | Fuente |
|---|---|---|
| mpv | 0.35.1 | https://github.com/mpv-player/mpv/releases/tag/v0.35.1 |
| FFmpeg | 5.1.6 | https://ffmpeg.org/releases/ffmpeg-5.1.6.tar.xz |
| Mbed TLS | 3.6.2 | https://github.com/Mbed-TLS/mbedtls/releases/tag/v3.6.2 |
| zlib | 1.3.1 | https://www.zlib.net/zlib-1.3.1.tar.gz |
| FreeType | 2.13.3 | https://download.savannah.gnu.org/releases/freetype/freetype-2.13.3.tar.gz |
| FriBidi | 1.0.16 | https://github.com/fribidi/fribidi/releases/tag/v1.0.16 |
| HarfBuzz | 8.5.0 | https://github.com/harfbuzz/harfbuzz/releases/tag/8.5.0 |
| libass | 0.17.3 | https://github.com/libass/libass/releases/tag/0.17.3 |

Los textos de licencia de cada uno van en `PokeTV/licenses/` del
paquete, con el índice en `licenses/THIRD-PARTY.txt` y la oferta
de fuente en `licenses/SOURCE.txt`.

## Toolchain

Bootlin aarch64 glibc (GCC 14.3), `aarch64-buildroot-linux-gnu`,
con `-O2 -fPIC`. Cabeceras EGL/GLES de KhronosGroup
(EGL-Registry/OpenGL-Registry) y de ALSA (alsa-project/alsa-lib)
solo para compilar: en ejecución se usan SDL2, EGL/GLES y
libasound del sistema BananaOS (no se redistribuyen; empaquetar
libasound rompería la ruta de audio banana_eq).

## Opciones

Todo estático salvo el propio `libmpv.so.2` compartido:

- **zlib**: `./configure --static`
- **Mbed TLS**: `make lib` (solo librerías)
- **FreeType**: `--disable-shared --enable-static --without-png
  --without-harfbuzz --without-brotli --without-bzip2 --with-zlib=no`
- **FriBidi**: Meson `--default-library=static -Ddocs=false
  -Dbin=false -Dtests=false`
- **HarfBuzz**: Meson `--default-library=static -Dglib=disabled
  -Dgobject=disabled -Dcairo=disabled -Dicu=disabled
  -Dfreetype=enabled -Dtests=disabled -Ddocs=disabled
  -Dutilities=disabled -Dintrospection=disabled`
- **libass**: `--disable-shared --enable-static
  --disable-fontconfig --disable-require-system-font-provider
  --disable-asm`
- **FFmpeg**: sin `--enable-gpl`, con `--enable-version3`:
  `--disable-everything --disable-programs --disable-doc
  --disable-avdevice --disable-postproc --enable-network
  --enable-mbedtls --enable-zlib
  --enable-protocol=file,http,https,tcp,tls,crypto,data,httpproxy
  --enable-demuxer=hls,mpegts,mov,aac,mp3,ogg,matroska
  --enable-decoder=h264,aac,aac_latm,mp3,vorbis,opus,flac,pcm_s16le
  --enable-parser=h264,aac,mpegaudio,vorbis,opus,flac
  --enable-bsf=aac_adtstoasc,h264_mp4toannexb,extract_extradata,vp9_superframe
  --enable-filter=abuffer,buffersink,aresample,anull,null,format,aformat,scale,transpose,trim,atrim,setpts,asetpts,volume,afade
  --enable-swscale --enable-swresample --enable-avcodec
  --enable-avformat --enable-avutil --enable-avfilter`
  (cross-compile aarch64, PIC, estático)
- **mpv**: Meson `--default-library=shared -Dcplayer=false
  -Dlibmpv=true -Dbuild-date=false -Dlua=disabled
  -Djavascript=disabled -Dlibarchive=disabled -Dlibbluray=disabled
  -Ddvdnav=disabled -Dcdda=disabled -Dlibplacebo=disabled
  -Dvulkan=disabled -Dx11=disabled -Dwayland=disabled
  -Ddrm=disabled -Dgbm=disabled -Dvaapi=disabled -Dvdpau=disabled
  -Dcuda-hwaccel=disabled -Dcuda-interop=disabled -Dsdl2=disabled
  -Djpeg=disabled -Dlcms2=disabled -Duchardet=disabled
  -Dsixel=disabled -Dsndio=disabled -Dpulse=disabled
  -Djack=disabled -Dalsa=enabled -Dgl=enabled -Degl=enabled
  -Degl-x11=disabled -Degl-wayland=disabled -Degl-drm=disabled
  -Degl-android=disabled -Dgl-x11=disabled -Dshaderc=disabled
  -Db_lundef=false` (sin `-Dgpl=false`: queda `gpl=true`)

Resultado: un único `libmpv.so.2` de ~7,9 MB con HLS/HTTPS,
H.264/AAC (+ MP3/Vorbis/Opus/FLAC de reserva), render OpenGL ES
y salida ALSA. Sin Blu-ray/DVD/AV1/x265/X11/Wayland.
