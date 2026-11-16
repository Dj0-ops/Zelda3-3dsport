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
- Un modo "QoL" con algunas mejoras de comodidad, y algunas mecánicas de la versión de GBA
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

- Ve a la seccion de lanzamientos, y alli descarga la ultima version disponible que sera un .zip
- descomprime el .zip que te dara una carpeta que sera 3ds, dentro contendra zelda3ds y zelda3ds.3dsx
- dentro de la carpeta zelda3ds colocar la rom americana que posean, y si poseen un parche en español(en este caso se uso la traduccion de [D_Skywalk](https://david.dantoine.org/proyecto/25/) para el proyecto) y se coloca dentro de la carpeta junto a la rom
- luego la carpeta 3ds la copian en la raiz del juego
- en la 3ds abren homebrew launcher y desde alli abren el zelda3ds.3dsx
- si es la primera vez que abren el juego al iniciar pedira el zelda_assets.dat que no se proporcina aqui, les saldra un aviso de si quieren crear el archivo y le daran a la A alli, y abrira el builder, si tienen su rom americana limpia en formato sfc y si adicional tienen el parche en español, le dan a la A, en promedio deberian tardar 10 segundos, luego cuando este terminado le dan a la A y iniciaran el juego
- aclaro que el builder solo es cosa de una vez, los mismo para la creacion de archivos, se generan una sola vez, a menos que se añadan mas idiomas se recomienda siempre que guarden su copia y el parche
- si tienen una copia de sus partidas que extraigan de emuladores o otros medios, pueden colocarlas en las carpetas saves en formato .srm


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
