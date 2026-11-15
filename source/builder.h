// Constructor de assets para zelda3 3DS - paso 1: encontrar la ROM y los parches en la SD,
// aplicar los parches (.ips / .ups / .bps) y reconocer cada ROM por su SHA-1.
// (No depende de libctru: se puede probar en el PC.)
#ifndef BUILDER_H_
#define BUILDER_H_
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

typedef struct {
  char lang[8];     // idioma segun la tabla de ROMs conocidas: us, es, de, fr, en, pl, pt, nl, sv, redux...
  char desc[96];    // descripcion de la tabla
  char file[64];    // archivo de donde sale (la ROM, o el parche aplicado sobre la americana)
  bool from_patch;
  uint8_t *rom;     // ROM sin cabecera (1 MB); la libera Builder_Free
  size_t len;
} BuilderRom;

enum { kBuilderMaxRoms = 8 };

void Builder_Sha1(const uint8_t *data, size_t len, uint8_t out[20]);
void Builder_Sha1Hex(const uint8_t *data, size_t len, char out[41]);
uint32_t Builder_Crc32(const uint8_t *data, size_t len);
// Devuelve idioma y descripcion si el hash (en hexadecimal mayusculas) esta en la tabla; NULL si no.
const char *Builder_LookupHash(const char *hex, const char **desc);
void Builder_AddKnown(const char *sha1, const char *lang, const char *desc);  // solo para pruebas
// Aplica un parche (el formato se reconoce por su cabecera). Devuelve 0 si salio bien; si no, un texto de error en *err.
// *out se reserva con malloc.
int Builder_ApplyPatch(const uint8_t *src, size_t src_len, const uint8_t *patch, size_t patch_len,
                       uint8_t **out, size_t *out_len, const char **err);
// Busca ROMs y parches en "dir", escribe lo que encuentra con printf y rellena out[].
int Builder_Scan(const char *dir, BuilderRom out[kBuilderMaxRoms]);
void Builder_Free(BuilderRom out[kBuilderMaxRoms], int n);

#endif
