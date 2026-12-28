# PokeTV — BananaOS (RG DS Plus)

Reproductor de capítulos de Pokémon para la Anbernic RG DS Plus
con BananaOS: vídeo a pantalla completa arriba, catálogo y
controles abajo. Ligero, minimalista y centrado en rendimiento
y ahorro de batería, con la filosofía de BananaOS. Sin marcos,
sin IPTV ni radio.

Catálogo completo en streaming desde
[Pokémon Project](https://pkproject.net): serie de Ash
(25 temporadas, 1236 capítulos) y serie de Liko / Horizons
(3 temporadas, 136 capítulos). Títulos en 8 idiomas,
descripciones en latino e inglés, audio por idioma según la
fuente, continuar viendo, favoritos, historial, aleatorio,
velocidad de reproducción y configuración de idiomas.
Instalación nueva en inglés por defecto.

![Inicio](docs/screenshots/inicio.jpg)
![Temporada](docs/screenshots/temporada.jpg)
![Configuración](docs/screenshots/configuracion.jpg)
![Reproductor](docs/screenshots/reproductor.jpg)

## Instalación

1. Descarga el zip completo de la versión
   (`PokeTV-0.1-completo.zip`).
2. Descomprímelo y copia `PokeTV.sh`, la carpeta `PokeTV/` y
   `media/` a `roms/ports` de la tarjeta (por SMB vale).
3. Lanza **PokeTV** desde la estantería Ports, con Wi-Fi
   activo: es streaming, el capítulo no se descarga.

Para actualizar, el zip **parche** trae solo lo cambiado y se
copia encima, conservando configuración, posición, vistos,
favoritos e historial.

## Controles

- **Cruceta / palanca**: navegar. **L/R**: fila o página.
- **A**: entrar / ver. **B**: volver (en el inicio pide
  confirmación para cerrar). **X** sobre un capítulo: opciones
  (favorito, visto, ir a su temporada).
- **Botón Anbernic**: configuración (idiomas de app, títulos,
  descripciones y audio, apagar pantalla inferior, velocidad).
- En reproducción: **A** pausa, **L/R** −10/+10 s, **X/Y**
  siguiente capítulo, **B** volver al catálogo, y botones
  táctiles abajo (anterior, velocidad, audio, favorito, salir).
  Tras 10 s sin tocar nada, la pantalla inferior se apaga para
  ahorrar batería; cualquier botón la enciende.
- La pantalla superior muestra en los menús una barra con
  wifi, reloj y batería, y una guía breve de controles.

## Créditos y licencias

Proyecto sin ánimo de lucro. **Sin afiliación con Nintendo,
Game Freak, The Pokémon Company ni Pokémon Project.** Pokémon,
los nombres, posters, logo y descripciones pertenecen a sus
respectivos dueños y se muestran acreditados, como uso justo
para identificar cada serie y temporada; el detalle completo
está en la pantalla Info de la app. Los capítulos se
reproducen en streaming desde Pokémon Project, con peticiones
amables y no masivas, y no se redistribuyen.

- Capítulos y títulos: [Pokémon Project](https://pkproject.net).
  Descripciones: pokemon.com, con atribución.
- Posters: theposterdb, usuario luiszalazar93.
- Pokeball del papel tapiz: SoyGalem vía Noun Project, CC BY 3.0.
- Iconos: Lucide (ISC, deriva de Feather MIT) y Kenney Input
  Prompts (CC0 1.0).
- Código propio de PokeTV: licencia **MIT** (ver `LICENSE`).
- Reproductor: libmpv mínimo compilado a medida. mpv va con
  `gpl=true`, así que ese binario es **GPLv2 o posterior**;
  FFmpeg dentro es LGPLv3. Oferta de fuente, versiones exactas
  y cómo se compiló: `docs/BUILD-LIBMPV.md` y, en el paquete,
  `PokeTV/licenses/SOURCE.txt` con todos los textos de licencia
  de terceros en `PokeTV/licenses/`.

## Changelog

- **0.1** — Primera versión pública: catálogo completo Ash y
  Liko, títulos en 8 idiomas, descripciones latino/inglés,
  audio por idioma, continuar/favoritos/historial/aleatorio,
  velocidad, configuración, barra de notificaciones y guía de
  controles. El desarrollo previo fue prototipado interno.
