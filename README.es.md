# Zelda3-3dsport

Port de *The Legend of Zelda: A Link to the Past* para la Nintendo 3DS. Está hecho sobre
[snesrev/zelda3](https://github.com/snesrev/zelda3), la reimplementación del juego en C, y
funciona como homebrew (.3dsx) en una Old 3DS, que es la consola en la que lo desarrollo y lo pruebo.

English version: [README.md](README.md)

**Este repositorio no tiene ROM, ni datos sacados de una ROM, ni parches de traducción, y no los va a tener.**
Hace falta tu propia ROM americana.

## Lo que hace hasta ahora

- Corre en una Old 3DS a unos 29 cuadros por segundo, con la lógica del juego a 60.
- Tres modos de vista: normal (256 px), ancha (400 px) y estirada.
- En la pantalla de abajo se ve el mapa, los corazones, los objetos y unos botones.
- Un modo "QoL" con algunas mejoras de comodidad, y algunas mecánicas de la versión de GBA
  y de Redux (todavía en proceso) basado en el proyecto de [ShadowOne333/The-Legend-of-Zelda-Redux](https://github.com/ShadowOne333/The-Legend-of-Zelda-Redux).
- Menú de idioma al arrancar (inglés, más los idiomas que construyas con tu propia ROM traducida).

## El constructor de assets

El juego necesita un archivo `zelda3_assets.dat`. En vez de subir uno, hay una segunda app,
`zelda3_builder.3dsx`, que lo genera en la consola a partir de tu ROM. Copia tu ROM americana (y
si quieres una ROM traducida o un parche) a `sdmc:/3ds/zelda3/`, abre el constructor desde el
Homebrew Launcher, pulsa A, y cuando termine abre el juego. Si algo falla deja un registro en
`sdmc:/3ds/zelda3/saves/builder.log`.

## Compilar

Hace falta devkitPro con las librerías de 3DS (libctru).

```
make                      # el juego
make -f Makefile.builder  # el constructor de assets
```

Copia los dos .3dsx a `sdmc:/3ds/`.

## Lo que falta

- Una capa de datos basada en Redux/GBA (gráficos, textos, música)
- Música MSU-1
- Dibujar con la GPU, y quizás 3D estereoscópico
- Un lanzador en CIA

## Licencia

MIT, igual que zelda3. Mira [LICENSE](LICENSE) y [NOTICE.md](NOTICE.md).
Es un proyecto de fans y no tiene relación con Nintendo.
