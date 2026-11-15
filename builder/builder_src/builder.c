// Constructor de assets para zelda3 3DS - paso 1 (ver builder.h)
#include "builder.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>

// ---------------------------------------------------------------------------
// SHA-1 y CRC32
// ---------------------------------------------------------------------------
typedef struct { uint32_t h[5]; uint64_t len; uint8_t buf[64]; size_t n; } Sha1Ctx;

static uint32_t Rol(uint32_t v, int s) { return (v << s) | (v >> (32 - s)); }

static void Sha1Block(Sha1Ctx *c, const uint8_t *p) {
  uint32_t w[80];
  for (int i = 0; i < 16; i++)
    w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) | ((uint32_t)p[i * 4 + 2] << 8) | p[i * 4 + 3];
  for (int i = 16; i < 80; i++)
    w[i] = Rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
  uint32_t a = c->h[0], b = c->h[1], cc = c->h[2], d = c->h[3], e = c->h[4];
  for (int i = 0; i < 80; i++) {
    uint32_t f, k;
    if (i < 20) { f = (b & cc) | (~b & d); k = 0x5A827999; }
    else if (i < 40) { f = b ^ cc ^ d; k = 0x6ED9EBA1; }
    else if (i < 60) { f = (b & cc) | (b & d) | (cc & d); k = 0x8F1BBCDC; }
    else { f = b ^ cc ^ d; k = 0xCA62C1D6; }
    uint32_t t = Rol(a, 5) + f + e + k + w[i];
    e = d; d = cc; cc = Rol(b, 30); b = a; a = t;
  }
  c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d; c->h[4] += e;
}

void Builder_Sha1(const uint8_t *data, size_t len, uint8_t out[20]) {
  Sha1Ctx c;
  c.h[0] = 0x67452301; c.h[1] = 0xEFCDAB89; c.h[2] = 0x98BADCFE; c.h[3] = 0x10325476; c.h[4] = 0xC3D2E1F0;
  size_t i = 0;
  for (; i + 64 <= len; i += 64) Sha1Block(&c, data + i);
  uint8_t tail[128];
  size_t rem = len - i;
  memcpy(tail, data + i, rem);
  tail[rem++] = 0x80;
  size_t total = rem <= 56 ? 64 : 128;
  memset(tail + rem, 0, total - rem);
  uint64_t bits = (uint64_t)len * 8;
  for (int k = 0; k < 8; k++) tail[total - 1 - k] = (uint8_t)(bits >> (8 * k));
  Sha1Block(&c, tail);
  if (total == 128) Sha1Block(&c, tail + 64);
  for (int k = 0; k < 5; k++) {
    out[k * 4] = c.h[k] >> 24; out[k * 4 + 1] = c.h[k] >> 16; out[k * 4 + 2] = c.h[k] >> 8; out[k * 4 + 3] = c.h[k];
  }
}

void Builder_Sha1Hex(const uint8_t *data, size_t len, char out[41]) {
  uint8_t h[20];
  Builder_Sha1(data, len, h);
  for (int i = 0; i < 20; i++) sprintf(out + i * 2, "%02X", h[i]);
}

uint32_t Builder_Crc32(const uint8_t *data, size_t len) {
  static uint32_t table[256];
  if (!table[1]) {
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t c = i;
      for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      table[i] = c;
    }
  }
  uint32_t c = 0xFFFFFFFFu;
  for (size_t i = 0; i < len; i++) c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
  return ~c;
}

// ---------------------------------------------------------------------------
// ROMs conocidas (la misma tabla que assets/util.py de zelda3)
// ---------------------------------------------------------------------------
static const struct { const char *sha1, *lang, *desc; } kKnownRoms[] = {
  {"6D4F10A8B10E10DBE624CB23CF03B88BB8252973", "us", "Legend of Zelda, The - A Link to the Past (USA)"},
  {"2E62494967FB0AFDF5DA1635607F9641DF7C6559", "de", "A Link to the Past (Germany)"},
  {"229364A1B92A05167CD38609B1AA98F7041987CC", "fr", "A Link to the Past (France)"},
  {"C1C6C7F76FFF936C534FF11F87A54162FC0AA100", "fr-c", "A Link to the Past (Canada)"},
  {"7C073A222569B9B8E8CA5FCB5DFEC3B5E31DA895", "en", "A Link to the Past (Europe)"},
  {"461FCBD700D1332009C0E85A7A136E2A8E4B111E", "es", "Spanish translation"},
  {"3C4D605EEFDA1D76F101965138F238476655B11D", "pl", "Polish translation"},
  {"D0D09ED41F9C373FE6AFDCCAFBF0DA8C88D3D90D", "pt", "Portuguese translation"},
  {"B2A07A59E64C498BC1B2F28728F9BF4014C8D582", "redux", "English Redux"},
  {"9325C22EB0A2A1F0017157C8B620BC3A605CEDE1", "redux", "English Redux (alt)"},
  {"FA8ADFDBA2697C9A54D583A1284A22AC764C7637", "nl", "Dutch translation"},
  {"43CD3438469B2C3FE879EA2F410B3EF3CB3F1CA4", "sv", "Swedish translation"},
};

// ROMs extra registradas en tiempo de ejecucion (para pruebas)
static struct { char sha1[41], lang[8], desc[48]; } g_extra[8];
static int g_n_extra;
void Builder_AddKnown(const char *sha1, const char *lang, const char *desc) {
  if (g_n_extra >= 8) return;
  snprintf(g_extra[g_n_extra].sha1, 41, "%s", sha1);
  snprintf(g_extra[g_n_extra].lang, 8, "%s", lang);
  snprintf(g_extra[g_n_extra].desc, 48, "%s", desc);
  g_n_extra++;
}

const char *Builder_LookupHash(const char *hex, const char **desc) {
  for (int i = 0; i < g_n_extra; i++)
    if (strcasecmp(hex, g_extra[i].sha1) == 0) {
      if (desc) *desc = g_extra[i].desc;
      return g_extra[i].lang;
    }
  for (size_t i = 0; i < sizeof(kKnownRoms) / sizeof(kKnownRoms[0]); i++)
    if (strcasecmp(hex, kKnownRoms[i].sha1) == 0) {
      if (desc) *desc = kKnownRoms[i].desc;
      return kKnownRoms[i].lang;
    }
  return NULL;
}

// ---------------------------------------------------------------------------
// Parches: IPS, UPS, BPS
// ---------------------------------------------------------------------------
enum { kMaxOut = 4 * 1024 * 1024 };

static uint32_t Le32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

// Numero de longitud variable de UPS y BPS. Devuelve false si se sale del parche.
static bool ReadVarint(const uint8_t *p, size_t end, size_t *pos, uint64_t *v) {
  uint64_t x = 0, shift = 1;
  for (;;) {
    if (*pos >= end) return false;
    uint8_t b = p[(*pos)++];
    x += (uint64_t)(b & 0x7f) * shift;
    if (b & 0x80) break;
    shift <<= 7;
    x += shift;
    if (shift > ((uint64_t)1 << 56)) return false;
  }
  *v = x;
  return true;
}

static int ApplyIps(const uint8_t *src, size_t sl, const uint8_t *p, size_t pl, uint8_t **out, size_t *ol, const char **err) {
  size_t cap = sl, len = sl;
  uint8_t *o = malloc(cap ? cap : 1);
  if (!o) { *err = "sin memoria"; return 1; }
  memcpy(o, src, sl);
  size_t pos = 5;
  for (;;) {
    if (pos + 3 > pl) { *err = "IPS cortado (falta EOF)"; goto fail; }
    if (memcmp(p + pos, "EOF", 3) == 0) { pos += 3; break; }
    size_t off = (p[pos] << 16) | (p[pos + 1] << 8) | p[pos + 2];
    pos += 3;
    if (pos + 2 > pl) { *err = "IPS cortado"; goto fail; }
    size_t sz = (p[pos] << 8) | p[pos + 1];
    pos += 2;
    size_t rle = 0, val = 0;
    if (sz == 0) {
      if (pos + 3 > pl) { *err = "IPS cortado"; goto fail; }
      rle = (p[pos] << 8) | p[pos + 1];
      val = p[pos + 2];
      pos += 3;
      sz = rle;
    } else if (pos + sz > pl) { *err = "IPS cortado"; goto fail; }
    if (off + sz > kMaxOut) { *err = "IPS demasiado grande"; goto fail; }
    if (off + sz > cap) {
      size_t ncap = off + sz;
      uint8_t *n = realloc(o, ncap);
      if (!n) { *err = "sin memoria"; goto fail; }
      memset(n + cap, 0, ncap - cap);
      o = n; cap = ncap;
    }
    if (off + sz > len) len = off + sz;
    if (rle) memset(o + off, (int)val, sz);
    else { memcpy(o + off, p + pos, sz); pos += sz; }
  }
  if (pos + 3 == pl) {  // IPS con tamano final (recorte)
    size_t t = (p[pos] << 16) | (p[pos + 1] << 8) | p[pos + 2];
    if (t <= cap) len = t;
  }
  *out = o; *ol = len;
  return 0;
fail:
  free(o);
  return 1;
}

static int ApplyUps(const uint8_t *src, size_t sl, const uint8_t *p, size_t pl, uint8_t **out, size_t *ol, const char **err) {
  if (pl < 4 + 3 + 12) { *err = "UPS demasiado corto"; return 1; }
  size_t end = pl - 12, pos = 4;
  uint64_t ssz, tsz;
  if (!ReadVarint(p, end, &pos, &ssz) || !ReadVarint(p, end, &pos, &tsz)) { *err = "UPS danado"; return 1; }
  if (tsz > kMaxOut) { *err = "UPS demasiado grande"; return 1; }
  uint32_t crc_src = Le32(p + pl - 12), crc_tgt = Le32(p + pl - 8), crc_patch = Le32(p + pl - 4);
  if (Builder_Crc32(p, pl - 4) != crc_patch) { *err = "el parche esta danado (CRC del parche)"; return 1; }
  if (ssz != sl || Builder_Crc32(src, sl) != crc_src) { *err = "este parche no es para esta ROM (CRC de origen)"; return 1; }
  uint8_t *o = calloc((size_t)tsz ? (size_t)tsz : 1, 1);
  if (!o) { *err = "sin memoria"; return 1; }
  memcpy(o, src, sl < tsz ? sl : (size_t)tsz);
  uint64_t off = 0;
  while (pos < end) {
    uint64_t d;
    if (!ReadVarint(p, end, &pos, &d)) { *err = "UPS danado"; free(o); return 1; }
    off += d;
    for (;;) {
      if (pos >= end) { *err = "UPS danado"; free(o); return 1; }
      uint8_t x = p[pos++];
      if (off < tsz) o[off] ^= x;
      off++;
      if (x == 0) break;
    }
  }
  if (Builder_Crc32(o, (size_t)tsz) != crc_tgt) { *err = "el resultado no coincide (CRC final)"; free(o); return 1; }
  *out = o; *ol = (size_t)tsz;
  return 0;
}

static int ApplyBps(const uint8_t *src, size_t sl, const uint8_t *p, size_t pl, uint8_t **out, size_t *ol, const char **err) {
  if (pl < 4 + 3 + 12) { *err = "BPS demasiado corto"; return 1; }
  size_t end = pl - 12, pos = 4;
  uint64_t ssz, tsz, msz;
  if (!ReadVarint(p, end, &pos, &ssz) || !ReadVarint(p, end, &pos, &tsz) || !ReadVarint(p, end, &pos, &msz)) {
    *err = "BPS danado"; return 1;
  }
  if (msz > end - pos) { *err = "BPS danado"; return 1; }
  pos += (size_t)msz;
  if (tsz > kMaxOut) { *err = "BPS demasiado grande"; return 1; }
  uint32_t crc_src = Le32(p + pl - 12), crc_tgt = Le32(p + pl - 8), crc_patch = Le32(p + pl - 4);
  if (Builder_Crc32(p, pl - 4) != crc_patch) { *err = "el parche esta danado (CRC del parche)"; return 1; }
  if (ssz != sl || Builder_Crc32(src, sl) != crc_src) { *err = "este parche no es para esta ROM (CRC de origen)"; return 1; }
  uint8_t *o = calloc((size_t)tsz ? (size_t)tsz : 1, 1);
  if (!o) { *err = "sin memoria"; return 1; }
  size_t outpos = 0;
  int64_t src_rel = 0, tgt_rel = 0;
  while (pos < end) {
    uint64_t data;
    if (!ReadVarint(p, end, &pos, &data)) goto bad;
    uint64_t len = (data >> 2) + 1;
    if (len > tsz - outpos) goto bad;
    switch (data & 3) {
    case 0:  // SourceRead: copia de la ROM original en la misma posicion
      if (outpos + len > sl) goto bad;
      memcpy(o + outpos, src + outpos, (size_t)len);
      outpos += (size_t)len;
      break;
    case 1:  // TargetRead: bytes que trae el parche
      if (len > end - pos) goto bad;
      memcpy(o + outpos, p + pos, (size_t)len);
      pos += (size_t)len; outpos += (size_t)len;
      break;
    case 2: case 3: {  // SourceCopy / TargetCopy: copia desde otra posicion
      uint64_t d;
      if (!ReadVarint(p, end, &pos, &d)) goto bad;
      int64_t delta = (d & 1) ? -(int64_t)(d >> 1) : (int64_t)(d >> 1);
      if ((data & 3) == 2) {
        src_rel += delta;
        if (src_rel < 0 || (uint64_t)src_rel + len > sl) goto bad;
        memcpy(o + outpos, src + src_rel, (size_t)len);
        src_rel += (int64_t)len;
      } else {
        tgt_rel += delta;
        if (tgt_rel < 0 || (uint64_t)tgt_rel >= outpos) goto bad;  // solo se copia de lo ya escrito
        for (uint64_t i = 0; i < len; i++) o[outpos + i] = o[(size_t)tgt_rel + i];  // se copia byte a byte (puede solaparse)
        tgt_rel += (int64_t)len;
      }
      outpos += (size_t)len;
      break;
    }
    }
  }
  if (outpos != tsz) goto bad;
  if (Builder_Crc32(o, (size_t)tsz) != crc_tgt) { *err = "el resultado no coincide (CRC final)"; free(o); return 1; }
  *out = o; *ol = (size_t)tsz;
  return 0;
bad:
  *err = "BPS danado";
  free(o);
  return 1;
}

int Builder_ApplyPatch(const uint8_t *src, size_t sl, const uint8_t *p, size_t pl, uint8_t **out, size_t *ol, const char **err) {
  static const char *none;
  if (!err) err = &none;
  if (pl >= 8 && memcmp(p, "PATCH", 5) == 0) return ApplyIps(src, sl, p, pl, out, ol, err);
  if (pl >= 4 && memcmp(p, "UPS1", 4) == 0) return ApplyUps(src, sl, p, pl, out, ol, err);
  if (pl >= 4 && memcmp(p, "BPS1", 4) == 0) return ApplyBps(src, sl, p, pl, out, ol, err);
  *err = "formato de parche no reconocido";
  return 1;
}

// ---------------------------------------------------------------------------
// Busqueda en la SD
// ---------------------------------------------------------------------------
static bool EndsWithNoCase(const char *s, const char *suf) {
  size_t a = strlen(s), b = strlen(suf);
  return a >= b && strcasecmp(s + a - b, suf) == 0;
}

static uint8_t *ReadAll(const char *dir, const char *name, size_t *len) {
  char path[256];
  snprintf(path, sizeof(path), "%s/%s", dir, name);
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  long sz = ftell(f);
  rewind(f);
  if (sz <= 0 || sz > 16 * 1024 * 1024) { fclose(f); return NULL; }
  uint8_t *b = malloc((size_t)sz);
  if (!b || fread(b, 1, (size_t)sz, f) != (size_t)sz) { free(b); fclose(f); return NULL; }
  fclose(f);
  *len = (size_t)sz;
  return b;
}

static void ShortName(char *dst, size_t n, const char *name) {  // la consola mide 40 columnas
  size_t l = strlen(name);
  if (l < n) { strcpy(dst, name); return; }
  snprintf(dst, n, "%.*s~%s", (int)(n / 2 - 1), name, name + l - (n - n / 2 - 1));
}

static bool AddRom(BuilderRom out[], int *n, const char *lang, const char *desc, const char *file, bool patch, uint8_t *rom, size_t len) {
  for (int i = 0; i < *n; i++)
    if (strcmp(out[i].lang, lang) == 0) return false;  // ya hay una ROM de ese idioma
  if (*n >= kBuilderMaxRoms) return false;
  BuilderRom *r = &out[(*n)++];
  snprintf(r->lang, sizeof(r->lang), "%s", lang);
  snprintf(r->desc, sizeof(r->desc), "%s", desc);
  snprintf(r->file, sizeof(r->file), "%s", file);
  r->from_patch = patch;
  r->rom = rom;
  r->len = len;
  return true;
}

// Quita la cabecera de 512 bytes (copiers antiguos) y devuelve el hash en hex.
static size_t StripHeader(size_t len, size_t *skip) {
  *skip = (len & 0xfffff) == 0x200 ? 0x200 : 0;
  return len - *skip;
}

int Builder_Scan(const char *dir, BuilderRom out[kBuilderMaxRoms]) {
  int n = 0;
  DIR *d = opendir(dir);
  if (!d) { printf("No se puede abrir %s\n", dir); return 0; }
  char roms[8][64], patches[8][64];
  int nr = 0, np = 0;
  struct dirent *e;
  while ((e = readdir(d)) != NULL) {
    const char *nm = e->d_name;
    if (strlen(nm) >= 64) continue;
    if (EndsWithNoCase(nm, ".sfc") || EndsWithNoCase(nm, ".smc")) { if (nr < 8) strcpy(roms[nr++], nm); }
    else if (EndsWithNoCase(nm, ".ips") || EndsWithNoCase(nm, ".ups") || EndsWithNoCase(nm, ".bps")) { if (np < 8) strcpy(patches[np++], nm); }
  }
  closedir(d);

  printf("ROMs encontradas: %d   Parches: %d\n", nr, np);
  int us_idx = -1;
  for (int i = 0; i < nr; i++) {
    char sn[40];
    ShortName(sn, sizeof(sn), roms[i]);
    size_t len, skip;
    uint8_t *raw = ReadAll(dir, roms[i], &len);
    if (!raw) { printf(" ? %s\n   no se pudo leer\n", sn); continue; }
    size_t rl = StripHeader(len, &skip);
    char hex[41];
    Builder_Sha1Hex(raw + skip, rl, hex);
    const char *desc = NULL;
    const char *lang = Builder_LookupHash(hex, &desc);
    if (!lang && len > 0x200) {  // algunas traducciones llevan cabecera de otro tamano
      char hex2[41];
      Builder_Sha1Hex(raw + 0x200, len - 0x200, hex2);
      const char *l2 = Builder_LookupHash(hex2, &desc);
      if (l2) { lang = l2; skip = 0x200; rl = len - 0x200; memcpy(hex, hex2, 41); }
    }
    if (!lang) {
      printf(" X %s\n   no reconocida, SHA-1 %.12s...\n", sn, hex);
      free(raw);
      continue;
    }
    printf(" OK %s\n   idioma: %s%s\n", sn, lang, skip ? " (cabecera quitada)" : "");
    uint8_t *rom = malloc(rl);
    if (rom) memcpy(rom, raw + skip, rl);
    free(raw);
    if (!rom) continue;
    if (!AddRom(out, &n, lang, desc, roms[i], false, rom, rl)) free(rom);
    else if (strcmp(lang, "us") == 0) us_idx = n - 1;
  }
  if (us_idx < 0)
    for (int i = 0; i < n; i++) if (strcmp(out[i].lang, "us") == 0) us_idx = i;

  for (int i = 0; i < np; i++) {
    char sn[40];
    ShortName(sn, sizeof(sn), patches[i]);
    if (us_idx < 0) { printf(" ? %s\n   falta la ROM americana\n", sn); continue; }
    size_t pl;
    uint8_t *pd = ReadAll(dir, patches[i], &pl);
    if (!pd) { printf(" ? %s\n   no se pudo leer\n", sn); continue; }
    uint8_t *res = NULL;
    size_t rl = 0;
    const char *err = NULL;
    if (Builder_ApplyPatch(out[us_idx].rom, out[us_idx].len, pd, pl, &res, &rl, &err) != 0) {
      printf(" X %s\n   %s\n", sn, err);
      free(pd);
      continue;
    }
    free(pd);
    size_t skip;
    size_t rl2 = StripHeader(rl, &skip);
    char hex[41];
    Builder_Sha1Hex(res + skip, rl2, hex);
    const char *desc = NULL;
    const char *lang = Builder_LookupHash(hex, &desc);
    if (!lang) {
      printf(" X %s\n   resultado no reconocido, SHA-1 %.12s...\n", sn, hex);
      free(res);
      continue;
    }
    if (strcmp(lang, "us") == 0) {
      printf(" - %s\n   no cambia la ROM americana\n", sn);
      free(res);
      continue;
    }
    uint8_t *rom = malloc(rl2);
    if (rom) memcpy(rom, res + skip, rl2);
    free(res);
    if (!rom) continue;
    if (!AddRom(out, &n, lang, desc, patches[i], true, rom, rl2)) {
      printf(" - %s\n   ya hay una ROM de idioma %s\n", sn, lang);
      free(rom);
    } else {
      printf(" OK %s\n   resultado: idioma %s\n", sn, lang);
    }
  }
  return n;
}

void Builder_Free(BuilderRom out[kBuilderMaxRoms], int n) {
  for (int i = 0; i < n; i++) { free(out[i].rom); out[i].rom = NULL; }
}
