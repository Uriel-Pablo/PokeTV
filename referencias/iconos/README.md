# Iconos (0.52; chevrones de configuración en 0.57)

SVG aportados por Uriel en tres zip (`iconos-menu_7_1cop.zip`,
`iconos-reproductor_6_ew68.zip`, `iconos_5_9bff.zip`), guardados
aquí tal cual. En la 0.57 se añaden `chevron-left.svg` y
`chevron-right.svg` de su zip `iconos-config_11_a703.zip`, para
los costados del valor en configuración. Todos son iconos Lucide
(licencia ISC, lucide.dev; derivados de Feather, MIT) salvo
`pokeball-1.svg` (Noun Project, SoyGalem, licencia CC BY 3.0,
según el propio SVG), que no se embebe como icono: es el papel
tapiz de la pantalla superior (`tools/generar_papel_tapiz.py`).

`tools/generar_iconos.py` los rasteriza offline a `src/iconos.h`
(atlas alfa4 + RLE, celdas al tamaño exacto de uso: menú 96,
reproductor 88, barra superior 40, guía 36, chevrones 32); en
consola no hay parser SVG.
