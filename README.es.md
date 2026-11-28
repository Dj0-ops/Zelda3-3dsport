# Zelda3-3dsport

Port de *The Legend of Zelda: A Link to the Past* para la Nintendo 3DS, hecho sobre
[snesrev/zelda3](https://github.com/snesrev/zelda3), la reimplementación del juego en C. Funciona como
homebrew (`.3dsx`) y lo desarrollo y pruebo en una Old 3DS.

English version: [README.md](README.md)

**Este repositorio no contiene ROM, ni datos sacados de una ROM, ni parches de traducción, y nunca los tendrá.**
Hace falta tu propia ROM americana.

💬 **Comunidad:** [únete al Discord](https://discord.gg/Z7tZrk4q4e) para dudas, errores y sugerencias.

## Características (v0.1)

- La lógica del juego va a 60 ticks por segundo estables en una Old 3DS. La imagen llega a unas 59 por segundo
  en vista normal, y entre 30 y 59 en vista ancha según la zona (todavía en optimización).
- Tres vistas: normal (256 px), ancha (400 px) y estirada.
- La pantalla de abajo muestra el mapa, los corazones, los objetos y unos botones táctiles.
- **Modo Deluxe**: mejoras de comodidad y algunas mecánicas de la versión de GBA y de Redux, con opciones por
  partida (todavía en desarrollo).
- Menú de idioma al arrancar: inglés, más los idiomas que construyas con tu propia ROM traducida o parche.

## Requisitos

- Una Nintendo 3DS / 2DS con homebrew (Homebrew Launcher). Probado en una Old 3DS.
- Tu propia **ROM americana** de *A Link to the Past* (`.sfc` / `.smc`).
- Opcional: una ROM traducida o su parche (`.ips`, `.ups`, `.bps`) para más idiomas, por ejemplo la
  [traducción al español de D_Skywalk](https://david.dantoine.org/proyecto/25/). Consíguela con su autor.
- Opcional, para el sonido: `sdmc:/3ds/dspfirm.cdc`, extraído de tu propia consola.

## Instalación

1. Descarga el ZIP de la sección **Releases** y descomprímelo en la **raíz de la tarjeta SD**
   (se combina con tu carpeta `3ds`). Debes tener:

   ```
   SD:/
   └── 3ds/
       ├── zelda3.3dsx              <- el juego
       └── zelda3/                  <- datos del juego (el nombre debe ser exactamente "zelda3")
           ├── zelda3_builder.3dsx  <- el constructor de assets
           └── LEEME.txt
   ```

2. Copia tu ROM americana en `sdmc:/3ds/zelda3/`. Si tienes una ROM traducida o un parche, ponlo en la misma carpeta.
3. Abre **zelda3** desde el Homebrew Launcher. Como todavía no existe `zelda3_assets.dat`, el juego te ofrece abrir
   el constructor: pulsa **A**. Reconoce tu ROM y los parches y crea `zelda3_assets.dat` (más un
   `zelda3_assets_<idioma>.dat` por cada idioma extra) en unos segundos por archivo. Si algo falla, mira
   `sdmc:/3ds/zelda3/saves/builder.log`.
4. Cuando termine, pulsa **A** para volver al menú Home y abre **zelda3** otra vez. Listo.

Notas:

- Después de la primera vez ya no hacen falta la ROM ni los parches en la SD, pero **guárdalos** (y haz copia de tus
  partidas) antes de cada actualización: una versión futura puede pedirte reconstruir el `.dat`. Para reconstruirlo
  a mano, mantén **X** al iniciar el juego.
- Si tienes una partida de un emulador (`.sav` / `.srm`), ponla en `sdmc:/3ds/zelda3/saves/`.

## Al iniciar

- **Partida guardada**: si hay partidas importables, el juego te deja elegir (↑/↓, **A** elige, **B** omite).
  Mantén **R** al iniciar para ver la lista otra vez.
- **Idioma**: con más de un idioma aparece un menú. La elección se recuerda. Mantén **L** al iniciar para elegir
  de nuevo.

## Controles

| 3DS | Juego |
|---|---|
| Cruceta | Mover a Link / menús |
| A, B, X, Y | Igual que el mando de SNES |
| L / R | Cambiar de objeto (modo Deluxe); mantener abre la barra rápida |
| START | Pausa / menú de objetos |
| SELECT | Menú de guardado (modo Deluxe: Continuar / Guardar / Guardar y salir) |
| START + SELECT + L + R | Salir del juego |

### Pantalla de abajo (táctil)

- **Vista** (botón izquierdo): normal / ancha / estirada. Se recuerda.
- **Barra** (botón del centro): corazones y rupias en la pantalla de arriba, la de abajo, o en ambas.
- **Modo** (botón del borde derecho): un toque alterna entre Original y Deluxe; mantenerlo cerca de un segundo abre
  las opciones de esa partida.
- En las mazmorras, el mapa tiene botones para cambiar de piso.

## Modos Original y Deluxe

- **Original**: el juego tal cual.
- **Deluxe**: arreglos y comodidades configurables por partida (se guardan en `saves/qol_slotN.ini`): la espada
  recoge objetos y rompe vasijas, más bombas activas, corrección de errores, cambio de objeto con L/R, corazones
  llenos al cargar, el hada cura 8 corazones, inventario de 24 casillas (pala y flauta separadas, una casilla por
  frasco), barra de vida de los jefes, cartel con el nombre de la mazmorra, menú de guardado estilo GBA, y si
  guardas dentro de una mazmorra al cargar empiezas en su entrada.
- **Mecánicas inspiradas en GBA / Redux** (cada una se puede desactivar): lámpara que daña, flechas de plata que
  rompen vasijas, bumerán que corta hierba, Giro Huracán, espada que corta carteles, doble daño a Link y +50 % de
  vida en los jefes.
- **Barra rápida**: mantén L o R medio segundo, muévete con ←/→ y pulsa **A** para equipar. El juego se pausa
  mientras tanto.

## Configuración

La primera vez se crea `sdmc:/3ds/zelda3/zelda3_3ds.ini` con ejemplos comentados. Las líneas son `Clave = valor`:

| Clave | Qué hace |
|---|---|
| `Language` | Idioma de los textos (su `.dat` debe existir) |
| `Display` | `normal`, `wide` o `stretch` |
| `Mode` | `original` o `deluxe` |
| `Hud` | `top`, `bottom` o `both` |
| `WideMax`, `WideCheck`, `WideFill`, `WideEdge` | Ajustes de la vista ancha |
| `QuickBarMs` | Milisegundos para abrir la barra rápida (0 la desactiva) |
| `DamageMul` | Daño que recibe Link en % (100 normal, 200 doble) |
| `BossBar`, `BossTough` | Barra de vida de jefes / jefes más duros |
| `SaveQuitExit`, `ResumeDungeon`, `FullHeartsOnLoad` | Guardado y carga del modo Deluxe |

Cada opción del modo Deluxe también se puede poner en `0` o `1` por su nombre (`LampDamage = 0`,
`HurricaneSpin = 1`, ...).

Todo se guarda en `sdmc:/3ds/zelda3/`: `saves/sram.dat` (tu partida; se hace una copia `sram.prevN` antes de
reemplazarla), `saves/qol_slotN.ini`, `saves/lang.txt`, `zelda3_3ds_state.ini` y los registros.

## Solución de problemas

- "No existe la carpeta": la carpeta debe llamarse exactamente `sdmc:/3ds/zelda3/`.
- "No se pudo leer zelda3_assets.dat": mantén **X** al iniciar para abrir el constructor
  (`zelda3_builder.3dsx` debe estar en `sdmc:/3ds/zelda3/`).
- Sin sonido: falta `sdmc:/3ds/dspfirm.cdc`.
- Basura en los bordes de la vista ancha: baja `WideMax` a 72 o pon `WideEdge = black`.
- Lento en vista ancha: usa la vista normal. Las zonas con mucha transparencia (lluvia, Montaña de la Muerte) son
  las más lentas.

## Compilar

Hace falta [devkitPro](https://devkitpro.org/) con las librerías de 3DS: libctru, citro3d y citro2d.

```
make                      # el juego
make -f Makefile.builder  # el constructor de assets
```

Copia el juego a `sdmc:/3ds/zelda3.3dsx` y el constructor a `sdmc:/3ds/zelda3/zelda3_builder.3dsx`.

## Pendiente

- Una capa de datos basada en Redux/GBA (gráficos, textos, música)
- Música MSU-1
- Dibujar los fondos con la GPU, y quizás 3D estereoscópico
- Un instalador CIA

## Comunidad

Para dudas, errores y sugerencias, entra al [Discord](https://discord.gg/M9WFHrMzYX) o abre un *issue* aquí en GitHub. En el Discord
no se comparten ROMs, parches ni enlaces para conseguirlos.

## Créditos

Este repositorio no incluye ni distribuye ninguna ROM, parche ni datos del juego. Todo lo de abajo enlaza a las
páginas de sus autores:

- [snesrev/zelda3](https://github.com/snesrev/zelda3): la reimplementación en C sobre la que está hecho este port (MIT).
- [Traducción al español de D_Skywalk](https://david.dantoine.org/proyecto/25/): la ROM o el parche traducido que
  puedes usar con el constructor. Consíguelo con el autor y sigue sus instrucciones.
- [A Link to the Past Redux de ShadowOne333](https://github.com/ShadowOne333/A-Link-to-the-Past-Redux) (GPLv3):
  opcional, solo para las mecánicas y datos de Redux en los que se está trabajando. No hay nada suyo en este repositorio.
- [camthesaxman/zeldaalttp](https://github.com/camthesaxman/zeldaalttp): desensamblado de la versión de GBA. Solo
  se leyó para entender cómo se comporta el original; no se copió código ni datos.
- Ilustración del icono por [Orion.insane](https://www.instagram.com/orion.insane).

## Licencia

MIT, igual que zelda3. Mira [LICENSE](LICENSE) y [NOTICE.md](NOTICE.md).
Es un proyecto de fans y no tiene relación con Nintendo.
