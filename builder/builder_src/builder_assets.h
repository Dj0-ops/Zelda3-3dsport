// Constructor de assets para zelda3 3DS - paso 2: genera zelda3_assets.dat desde la ROM americana (sin PC).
// Porta a C lo que hace assets/compile_resources.py de zelda3. Se puede probar en el PC (no depende de libctru).
#ifndef BUILDER_ASSETS_H_
#define BUILDER_ASSETS_H_
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

// Lectura de la ROM (LoROM, direcciones SNES como en util.py). La ROM es de 1 MB sin cabecera.
typedef struct { const uint8_t *rom; size_t len; } BRom;

// Resultado de la construccion: cuantos assets se generaron y cuales faltan por portar.
typedef struct {
  int n_assets;       // assets generados
  int n_todo;         // grupos de assets que aun no estan portados
  const char *todo[16];
  char err[96];
} BAssetsResult;

// ROM adicional para un idioma extra (de,fr,fr-c,en,es,pl,pt,redux,nl,sv): la ROM ya parcheada/traducida de ese idioma.
typedef struct { const char *lang; const uint8_t *rom; size_t len; } BLangRom;

// Igual que BuilderAssets_Build pero anadiendo idiomas extra (el primero siempre es "us" con la ROM base).
int BuilderAssets_BuildEx(const uint8_t *rom, size_t rom_len, const BLangRom *extra, int n_extra, uint8_t **out, size_t *out_len, BAssetsResult *res);

// Igual que BuildEx, pero "rom" es solo la base de graficos/mapas/mazmorras (puede ser la ROM de otro idioma) y
// "us_rom" (si no es NULL) es la ROM americana de la que salen los dialogos del idioma "us".
int BuilderAssets_BuildEx2(const uint8_t *rom, size_t rom_len, const uint8_t *us_rom, size_t us_len, const BLangRom *extra, int n_extra, uint8_t **out, size_t *out_len, BAssetsResult *res);
// true si el idioma (us,de,fr,fr-c,en,es,pl,pt,redux,nl,sv) tiene tablas de texto
bool BuilderAssets_HasLang(const char *id);
// Funcion opcional que se llama al empezar cada grupo de assets (para mostrar progreso)
void BuilderAssets_SetProgress(void (*fn)(const char *));

// Genera el .dat en memoria. *out se reserva con malloc. Devuelve 0 si salio bien.
// "language" (de momento solo "us") y "extra" se usaran en los siguientes pasos.
int BuilderAssets_Build(const uint8_t *rom, size_t rom_len, uint8_t **out, size_t *out_len, BAssetsResult *res);

#endif
