# Zelda3-3dsport

Port de *The Legend of Zelda: A Link to the Past* para la Nintendo 3DS. Está hecho sobre
[snesrev/zelda3](https://github.com/snesrev/zelda3), la reimplementación del juego en C, y
funciona como homebrew (.3dsx) en una Old 3DS, que es la consola en la que lo desarrollo y lo pruebo.

English version: [README.md](README.md)

**Este repositorio no tiene ROM, ni datos sacados de una ROM, ni parches de traducción, y no los va a tener.**
Hace falta tu propia ROM americana.

## Lo que hace hasta ahora

- Corre en una Old 3DS con la lógica del juego a 60 por segundo. La imagen llega a unos 59 en vista normal;
  en vista ancha va de 29 a 59 según la zona (todavía en optimización).
- Tres modos de vista: normal (256 px), ancha (400 px) y estirada.
- En la pantalla de abajo se ve el mapa, los corazones, los objetos y unos botones.
- Un modo "Deluxe" con algunas mejoras de comodidad, y algunas mecánicas de la versión de GBA
  y de Redux (todavía en proceso).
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

# Instalacion

- Ve a la seccion de lanzamientos, y en el ultimo lanzamiento descargue el .zip y descomprimalo, ya sea en la pc o en la raiz de la tarjeta SD de su 3ds ya que dentro del zip esta la carpeta "3ds"al hacerlo encontrara zelda3ds.3dsx y una carpeta llamada zelda3
- copia en la carpeta zelda3 su rom americana en formato .sfc y si tiene una rom parcheada o un parche(en este caso los unicos idiomas habilitados son español e ingles los demas se iran añadiendo, para el español use el parche de [D_Skywalk](https://david.dantoine.org/proyecto/25/)) coloquelo en esa carpeta
- en su 3ds vaya a homebrew channel y busque el archivo zelda3ds y abralo, al inicio le pedira el archivo zelda_assets.dat que no se proporciona aqui, al ser la primera vez le da al boton "A" que abrira el constructor el cual detectara si tiene una rom el formato y si tiene un parche, le da al boton "A" luego de eso en unos 5 segundos por archivo(en total 10 por ambos) presiona de nuevo y regresara al hombre menu, y vuelve abrir el juego
- como nota si tiene una partida de su rom en emulador ya sea .sav o srm coloquela en la carpeta SD:/3ds/zelda3/saves
- al iniciar el juego mantiene presionado L para seleccionar el idioma que desea y R para seleccionar la partida guardada y listo el juego arrancara sin problema

- consejo: guarden su rom y los parches que descarguen, ya que aun que despues de abrir por primera vez el juego no sera necesario el zelda_builder y no sea necesario crear de nuevo el zelda_assets.dat, en proximas actualizaciones el juego si se añade un nuevo idioma de ser necesario se avisara si es necesario construir de nuevo el archivo asi que conservelos siempre y tengan respaldos de sus partidas antes de cada actualiacion

## Créditos y enlaces

Este repositorio no incluye ni distribuye ninguna ROM, parche ni datos del juego. Todo lo de abajo
enlaza a las páginas de sus autores:

- [snesrev/zelda3](https://github.com/snesrev/zelda3): la reimplementación en C sobre la que está hecho este port (MIT).
- [Traducción al español de D_Skywalk](https://david.dantoine.org/proyecto/25/): la ROM o el parche traducido
  que puedes usar con el constructor. Consíguelo con el autor y sigue sus instrucciones.
- [A Link to the Past Redux de ShadowOne333](https://github.com/ShadowOne333/A-Link-to-the-Past-Redux)
  (GPLv3): opcional, solo para las mecánicas y datos de Redux en los que estoy trabajando. No hay nada suyo en este repo.
- [camthesaxman/zeldaalttp](https://github.com/camthesaxman/zeldaalttp): desensamblado de la versión de GBA.
  Solo lo leí para entender cómo se comporta el original. No se copió código ni datos.

## Licencia

MIT, igual que zelda3. Mira [LICENSE](LICENSE) y [NOTICE.md](NOTICE.md).
Es un proyecto de fans y no tiene relación con Nintendo.
