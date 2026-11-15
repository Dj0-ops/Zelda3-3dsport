#pragma GCC optimize("no-ivopts")  // evita literales "array-K" que 3dsxtool rechaza (Relocation to invalid address)
// Paso 2 del constructor: ROM americana -> zelda3_assets.dat (parte "copiar y reempaquetar").
// Cada funcion Print* sigue a su equivalente de assets/compile_resources.py, en el mismo orden,
// porque el orden de los assets cambia la firma del archivo.
#include "builder_assets.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

// ---------------------------------------------------------------- SHA-256
typedef struct { uint32_t h[8]; uint64_t n; uint8_t buf[64]; size_t bl; } Sha256Ctx;
static const uint32_t kK[64] = {
  0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,
  0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
  0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,
  0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
  0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,
  0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
static void Sha256Block(Sha256Ctx *c, const uint8_t *p) {
  uint32_t w[64], a, b, d, e, f, g, h, cc;
  for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i*4] << 24 | p[i*4+1] << 16 | p[i*4+2] << 8 | p[i*4+3];
  for (int i = 16; i < 64; i++) {
    uint32_t s0 = ROR(w[i-15], 7) ^ ROR(w[i-15], 18) ^ (w[i-15] >> 3);
    uint32_t s1 = ROR(w[i-2], 17) ^ ROR(w[i-2], 19) ^ (w[i-2] >> 10);
    w[i] = w[i-16] + s0 + w[i-7] + s1;
  }
  a = c->h[0]; b = c->h[1]; cc = c->h[2]; d = c->h[3]; e = c->h[4]; f = c->h[5]; g = c->h[6]; h = c->h[7];
  for (int i = 0; i < 64; i++) {
    uint32_t S1 = ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25), ch = (e & f) ^ (~e & g);
    uint32_t t1 = h + S1 + ch + kK[i] + w[i];
    uint32_t S0 = ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22), mj = (a & b) ^ (a & cc) ^ (b & cc);
    uint32_t t2 = S0 + mj;
    h = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
  }
  c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d; c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}
static void Sha256(const uint8_t *data, size_t len, uint8_t out[32]) {
  Sha256Ctx c = {{0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19}, 0, {0}, 0};
  size_t i = 0;
  for (; i + 64 <= len; i += 64) Sha256Block(&c, data + i);
  uint8_t tail[128] = {0};
  size_t r = len - i;
  memcpy(tail, data + i, r);
  tail[r] = 0x80;
  size_t tl = r + 1 + 8 <= 64 ? 64 : 128;
  uint64_t bits = (uint64_t)len * 8;
  for (int k = 0; k < 8; k++) tail[tl - 1 - k] = (uint8_t)(bits >> (8 * k));
  for (size_t k = 0; k < tl; k += 64) Sha256Block(&c, tail + k);
  for (int k = 0; k < 8; k++) { out[k*4] = c.h[k] >> 24; out[k*4+1] = c.h[k] >> 16; out[k*4+2] = c.h[k] >> 8; out[k*4+3] = c.h[k]; }
}

// ---------------------------------------------------------------- buffer dinamico
typedef struct { uint8_t *p; size_t n, cap; bool oom; } Buf;
static void BufPut(Buf *b, const void *d, size_t n) {
  if (b->oom) return;
  if (b->n + n > b->cap) {
    size_t nc = b->cap ? b->cap : 256;
    while (nc < b->n + n) nc *= 2;
    uint8_t *np = realloc(b->p, nc);
    if (!np) { b->oom = true; return; }
    b->p = np; b->cap = nc;
  }
  if (n) memcpy(b->p + b->n, d, n);
  b->n += n;
}
static void BufU8(Buf *b, unsigned v) { uint8_t x = (uint8_t)v; BufPut(b, &x, 1); }
static void BufU16(Buf *b, unsigned v) { BufU8(b, v & 255); BufU8(b, v >> 8); }
static void BufU32(Buf *b, uint32_t v) { BufU16(b, v & 0xffff); BufU16(b, v >> 16); }

// ---------------------------------------------------------------- ROM (como util.LoadedRom)
static const uint8_t *g_rom;
static size_t g_rom_len;
static bool g_bad;  // se leyo fuera de la ROM
static uint32_t g_bad_ea;
static const char *g_stage = "", *g_bad_stage = "";

static uint8_t RomByte(uint32_t ea) {
  if (!(ea & 0x8000)) { if (!g_bad) { g_bad_ea = ea; g_bad_stage = g_stage; } g_bad = true; return 0; }
  size_t o = ((ea >> 16) & 0x7f) * 0x8000 + (ea & 0x7fff);
  if (o >= g_rom_len) { if (!g_bad) { g_bad_ea = ea; g_bad_stage = g_stage; } g_bad = true; return 0; }
  return g_rom[o];
}
static unsigned RomWord(uint32_t ea) { return RomByte(ea) | RomByte(ea + 1) << 8; }
// get_bytes: salta al principio del siguiente banco (0x8000) cuando se pasa del final de uno
static void RomBytes(Buf *dst, uint32_t ea, size_t n) {
  for (size_t i = 0; i < n; i++) {
    BufU8(dst, RomByte(ea));
    ea++;
    if (!(ea & 0x8000)) ea += 0x8000;
  }
}
static void RomWords(Buf *dst, uint32_t ea, size_t n) {
  for (size_t i = 0; i < n; i++) {
    BufU16(dst, RomWord(ea));
    ea += 2;
    if (!(ea & 0x8000)) ea += 0x8000;
  }
}

// util.decomp. Devuelve los datos descomprimidos en *out y, en *comp_len, cuantos bytes ocupa lo comprimido.
static bool Decomp(uint32_t ea, bool be, Buf *out, size_t *comp_len) {
  uint32_t p = ea;
#define NEXT() (r = RomByte(p), p++, ((p & 0xffff) == 0 ? (p += 0x8000) : 0), r)
  uint8_t r;
  for (;;) {
    if (g_bad || out->oom || out->n > (1u << 20)) return false;
    unsigned b = NEXT();
    if (b == 0xff) { if (comp_len) *comp_len = (p - ea) & 0x7fff; return true; }
    unsigned lx, cmd;
    if ((b & 0xe0) != 0xe0) { lx = b & 0x1f; cmd = b & 0xe0; }
    else { cmd = (b << 3) & 0xe0; lx = ((b & 3) << 8) | NEXT(); }
    lx++;
    if (cmd == 0x00) {
      while (lx--) BufU8(out, NEXT());
    } else if (cmd & 0x80) {
      unsigned offs = NEXT() << 8;
      offs |= NEXT();
      if (!be) offs = ((offs >> 8) | (offs << 8)) & 0xffff;
      while (lx--) { if (offs >= out->n) return false; BufU8(out, out->p[offs]); offs++; }
    } else if ((cmd & 0x40) == 0) {
      unsigned v = NEXT();
      while (lx--) BufU8(out, v);
    } else if ((cmd & 0x20) == 0) {
      unsigned b1 = NEXT(), b2 = NEXT();
      while (lx) { BufU8(out, b1); if (lx == 1) break; BufU8(out, b2); lx -= 2; }
    } else {
      unsigned v = NEXT();
      while (lx--) { BufU8(out, v); v = (v + 1) & 0xff; }
    }
  }
#undef NEXT
}

// ---------------------------------------------------------------- registro de assets
typedef struct { const char *name; Buf data; } Asset;
enum { kMaxAssets = 256 };
static Asset g_assets[kMaxAssets];
static int g_na;
static BAssetsResult *g_res;
static bool g_fail;

static Buf *NewAsset(const char *name) {
  if (g_na >= kMaxAssets) { g_fail = true; return &g_assets[kMaxAssets - 1].data; }
  Asset *a = &g_assets[g_na++];
  a->name = name;
  memset(&a->data, 0, sizeof(a->data));
  return &a->data;
}
__attribute__((unused)) static void Todo(const char *what) {
  if (g_res->n_todo < 16) g_res->todo[g_res->n_todo++] = what;
}

// pack_arrays: indice de 16 bits si cabe, si no de 32 bits
static void PackArrays(Buf *dst, Buf *arr, int n) {
  if (n == 0) return;
  size_t total = 0;
  for (int i = 0; i < n - 1; i++) total += arr[i].n;
  bool small = total < 65536 && n <= 8192;
  size_t offs = 0;
  for (int i = 0; i < n - 1; i++) {
    offs += arr[i].n;
    if (small) BufU16(dst, (unsigned)offs); else BufU32(dst, (uint32_t)offs);
  }
  for (int i = 0; i < n; i++) BufPut(dst, arr[i].p, arr[i].n);
  BufU16(dst, small ? n - 1 : 8192 + n - 1);
}

// ---------------------------------------------------------------- grupos de assets (en el orden de print_all)
static void PrintEnemyDamageData(void) {
  Buf *b = NewAsset("kEnemyDamageData");
  if (!Decomp(0x83e800, true, b, NULL)) g_fail = true;
}

static void PrintLinkGraphics(void) {  // el PNG de Link se genera de la ROM y vuelve a codificarse igual: son los mismos bytes
  RomBytes(NewAsset("kLinkGraphics"), 0x108000, 0x800 * 448 / 32);
}

static void PrintMap32ToMap16(void) {  // idem: las 4 tablas de 2218 * 6 bytes vuelven tal cual
  static const uint32_t kBase[4] = {0x838000, 0x83b400, 0x848000, 0x84b400};
  static const char *const kNames[4] = {"kMap32ToMap16_0", "kMap32ToMap16_1", "kMap32ToMap16_2", "kMap32ToMap16_3"};
  for (int i = 0; i < 4; i++) RomBytes(NewAsset(kNames[i]), kBase[i], 2218 * 6);
}

static const uint32_t kCompSpritePtrs[108] = {
  0x10f000,0x10f600,0x10fc00,0x118200,0x118800,0x118e00,0x119400,0x119a00,
  0x11a000,0x11a600,0x11ac00,0x11b200,0x14fffc,0x1585d4,0x158ab6,0x158fbe,
  0x1593f8,0x1599a6,0x159f32,0x15a3d7,0x15a8f1,0x15aec6,0x15b418,0x15b947,
  0x15bed0,0x15c449,0x15c975,0x15ce7c,0x15d394,0x15d8ac,0x15ddc0,0x15e34c,
  0x15e8e8,0x15ee31,0x15f3a6,0x15f92d,0x15feba,0x1682ff,0x1688e0,0x168e41,
  0x1692df,0x169883,0x169cd0,0x16a26e,0x16a275,0x16a787,0x16aa06,0x16ae9d,
  0x16b3ff,0x16b87e,0x16be6b,0x16c13d,0x16c619,0x16cbbb,0x16d0f1,0x16d641,
  0x16d95a,0x16dd99,0x16e278,0x16e760,0x16ed25,0x16f20f,0x16f6b7,0x16fa5f,
  0x16fd29,0x1781cd,0x17868d,0x178b62,0x178fd5,0x179527,0x17994b,0x179ea7,
  0x17a30e,0x17a805,0x17acf8,0x17b2a2,0x17b7f9,0x17bc93,0x17c237,0x17c78e,
  0x17cd55,0x17d2bc,0x17d82f,0x17dcec,0x17e1cc,0x17e36b,0x17e842,0x17eb38,
  0x17ed58,0x17f06c,0x17f4fd,0x17fa39,0x17ff86,0x18845c,0x1889a1,0x188d64,
  0x18919d,0x189610,0x189857,0x189b24,0x189dd2,0x18a03f,0x18a4ed,0x18a7ba,
  0x18aedf,0x18af0d,0x18b520,0x18b953,
};
static const uint32_t kCompBgPtrs[115] = {
  0x11b800,0x11bce2,0x11c15f,0x11c675,0x11cb84,0x11cf4c,0x11d2ce,0x11d726,
  0x11d9cf,0x11dec4,0x11e393,0x11e893,0x11ed7d,0x11f283,0x11f746,0x11fc21,
  0x11fff2,0x128498,0x128a0e,0x128f30,0x129326,0x129804,0x129d5b,0x12a272,
  0x12a6fe,0x12aa77,0x12ad83,0x12b167,0x12b51d,0x12b840,0x12bd54,0x12c1c9,
  0x12c73d,0x12cc86,0x12d198,0x12d6b1,0x12db6a,0x12e0ea,0x12e6bd,0x12eb51,
  0x12f135,0x12f6c5,0x12fc71,0x138129,0x138693,0x138bad,0x139117,0x139609,
  0x139b21,0x13a074,0x13a619,0x13ab2b,0x13b00c,0x13b4f5,0x13b9eb,0x13bebf,
  0x13c3ce,0x13c817,0x13cb68,0x13cfb5,0x13d460,0x13d8c2,0x13dd7a,0x13e266,
  0x13e7af,0x13ece5,0x13f245,0x13f6f0,0x13fc30,0x1480e9,0x14863b,0x148a7c,
  0x148f2a,0x149346,0x1497ed,0x149cc2,0x14a173,0x14a61d,0x14ab5d,0x14b083,
  0x14b4bd,0x14b94e,0x14be0e,0x14c291,0x14c7ba,0x14cce4,0x14d1db,0x14d6bd,
  0x14db77,0x14ded1,0x14e2ac,0x14e754,0x14ebae,0x14ef4e,0x14f309,0x14f6f4,
  0x14fa55,0x14ff8c,0x14ff93,0x14ff9a,0x14ffa1,0x14ffa8,0x14ffaf,0x14ffb6,
  0x14ffbd,0x14ffc4,0x14ffcb,0x14ffd2,0x14ffd9,0x14ffe0,0x14ffe7,0x14ffee,
  0x14fff5,0x18b520,0x18b953,
};

// Con la ROM de otro idioma los graficos comprimidos estan en otras direcciones: se leen de la tabla de punteros
// de la propia ROM (00CF80: 223 bancos, luego 223 altos, luego 223 bajos). sprites = entradas 115..222;
// fondos = 0..112 y 221,222. Con la ROM americana salen las mismas direcciones que las listas fijas.
static bool g_gfx_tables;
static uint32_t GfxPtr(int idx) {
  return ((uint32_t)RomByte(0x00CF80 + idx) << 16) | ((uint32_t)RomByte(0x00D05F + idx) << 8) | RomByte(0x00D13E + idx);
}
static uint32_t SprPtr(int i) { return g_gfx_tables ? GfxPtr(115 + i) : kCompSpritePtrs[i]; }
static uint32_t BgPtr(int i) { return g_gfx_tables ? GfxPtr(i < 113 ? i : 221 + (i - 113)) : kCompBgPtrs[i]; }
static void PrintImages(void) {
  Buf arr[115];
  memset(arr, 0, sizeof(arr));
  for (int i = 0; i < 108; i++) {
    if (i < 12) {
      RomBytes(&arr[i], SprPtr(i), 0x600);
    } else {
      Buf tmp = {0};
      size_t cl = 0;
      if (!Decomp(SprPtr(i), false, &tmp, &cl)) g_fail = true;
      free(tmp.p);
      RomBytes(&arr[i], SprPtr(i), cl);
    }
  }
  PackArrays(NewAsset("kSprGfx"), arr, 108);
  for (int i = 0; i < 108; i++) free(arr[i].p);

  memset(arr, 0, sizeof(arr));
  for (int i = 0; i < 115; i++) {
    Buf tmp = {0};
    size_t cl = 0;
    if (!Decomp(BgPtr(i), false, &tmp, &cl)) g_fail = true;
    free(tmp.p);
    RomBytes(&arr[i], BgPtr(i), cl);
  }
  PackArrays(NewAsset("kBgGfx"), arr, 115);
  for (int i = 0; i < 115; i++) free(arr[i].p);
}

static void PrintMisc(void) {
#define U8(n, a, c) RomBytes(NewAsset(n), a, c)
#define U16(n, a, c) RomWords(NewAsset(n), a, c)
  U8("kOverworldMapGfx", 0x18c000, 0x4000);
  U8("kLightOverworldTilemap", 0xac727, 4096);
  U8("kDarkOverworldTilemap", 0xaD727, 1024);
  U16("kPredefinedTileData", 0x9B52, 6438);
  U16("kMap16ToMap8", 0x8f8000, 3752 * 4);
  U8("kGeneratedWishPondItem", 0x888450, 256);
  U8("kGeneratedBombosArr", 0x8890FC, 256);
  U8("kGeneratedEndSequence15", 0x8ead25, 256);
  U8("kEnding_Credits_Text", 0x8EB178, 1989);
  U16("kEnding_Credits_Offs", 0x8EB93d, 394);
  U16("kEnding_MapData", 0x8EB038, 160);
  U16("kEnding0_Offs", 0x8EC2E1, 17);
  U8("kEnding0_Data", 0x8EBF4C, 917);
  U16("kPalette_DungBgMain", 0x9BD734, 1800);
  U16("kPalette_MainSpr", 0x9BD218, 120);
  U16("kPalette_ArmorAndGloves", 0x9BD308, 75);
  U16("kPalette_Sword", 0x9BD630, 12);
  U16("kPalette_Shield", 0x9BD648, 12);
  U16("kPalette_SpriteAux3", 0x9BD39E, 84);
  U16("kPalette_MiscSprite_Indoors", 0x9BD446, 77);
  U16("kPalette_SpriteAux1", 0x9BD4E0, 168);
  U16("kPalette_OverworldBgMain", 0x9BE6C8, 210);
  U16("kPalette_OverworldBgAux12", 0x9BE86C, 420);
  U16("kPalette_OverworldBgAux3", 0x9BE604, 98);
  U16("kPalette_PalaceMapBg", 0x9BE544, 96);
  U16("kPalette_PalaceMapSpr", 0x9BD70A, 21);
  U16("kHudPalData", 0x9BD660, 64);
  U16("kOverworldMapPaletteData", 0x8ADB27, 256);
#undef U8
#undef U16
}

// ---------------------------------------------------------------- bancos de sonido (compile_music.print_song)
// load_sound_bank: copia los bloques [numbytes, destino, datos...] de la ROM a la memoria del SPC y
// produce_loadable_seq: emite cada tramo definido como [longitud, inicio, datos]; al final 0,0.
// excl: tramos [ini, fin] que el Python original no guarda (codigo del motor SPC y algun byte suelto); se medio en la ROM real
static void PrintSoundBank(const char *name, uint32_t ea, const unsigned (*excl)[2], int n_excl) {
  int16_t *mem = malloc(65536 * sizeof(int16_t));
  if (!mem) { g_fail = true; return; }
  for (int i = 0; i < 65536; i++) mem[i] = -1;
  int blocks = 0;
  for (;;) {
    unsigned numbytes = RomWord(ea), target = RomWord(ea + 2);
    if (g_bad) { free(mem); return; }
    if (numbytes == 0) break;
    ea += 4;
    if (++blocks > 257 || target + numbytes > 65536) { g_fail = true; free(mem); return; }
    for (unsigned i = 0; i < numbytes; i++) {
      mem[target + i] = RomByte(ea);
      ea++;
      if ((ea & 0xffff) < 0x8000) ea += 0x8000;
    }
  }
  for (int e = 0; e < n_excl; e++)
    for (unsigned k = excl[e][0]; k <= excl[e][1]; k++) mem[k] = -1;
  Buf *b = NewAsset(name);
  int start = 0, i = 0;
  while (start < 0x10000) {
    while (i < 0x10000 && mem[i] >= 0) i++;
    int j = i;
    while (i < 0x10000 && mem[i] < 0) i++;
    if (j == start) { start = i; continue; }
    BufU16(b, (unsigned)(j - start)); BufU16(b, (unsigned)start);
    for (int k = start; k < j; k++) BufU8(b, mem[k]);
    start = i;
  }
  BufU16(b, 0);
  free(mem);
}
static void PrintSoundBanks(void) {
  static const unsigned ex_intro[][2] = { {0x0800, 0x179d}, {0x2a8b, 0x2a8b} };
  static const unsigned ex_indoor[][2] = { {0xfcbe, 0xfcbe} };
  PrintSoundBank("kSoundBank_intro", 0x998000, ex_intro, 2);
  PrintSoundBank("kSoundBank_indoor", 0x9b8000, ex_indoor, 1);
  PrintSoundBank("kSoundBank_ending", 0x9ad380, NULL, 0);
}

// ---------------------------------------------------------------- dialogos, diccionario y fuentes (print_dialogue)
// ---- tablas de idiomas generadas desde text_compression.py (gen_tables2.py): sin punteros, para no anadir relocaciones al .3dsx ----
static const char kSa_us[] = "A\000B\000C\000D\000E\000F\000G\000H\000I\000J\000K\000L\000M\000N\000O\000P\000Q\000R\000S\000T\000U\000V\000W\000X\000Y\000Z\000a\000b\000c\000d\000e\000f\000g\000h\000i\000j\000k\000l\000m\000n\000o\000p\000q\000r\000s\000t\000u\000v\000w\000x\000y\000z\0000\0001\0002\0003\0004\0005\0006\0007\0008\0009\000!\000?\000-\000.\000,\000[...]\000>\000(\000)\000[Ankh]\000[Waves]\000[Snake]\000[LinkL]\000[LinkR]\000\"\000[Up]\000[Down]\000[Left]\000[Right]\000'\000[1HeartL]\000[1HeartR]\000[2HeartL]\000[3HeartL]\000[3HeartR]\000[4HeartL]\000[4HeartR]\000 \000<\000[A]\000[B]\000[X]\000[Y]\000";
static const uint16_t kOa_us[] = {0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30,32,34,36,38,40,42,44,46,48,50,52,54,56,58,60,62,64,66,68,70,72,74,76,78,80,82,84,86,88,90,92,94,96,98,100,102,104,106,108,110,112,114,116,118,120,122,124,126,128,130,132,134,140,142,144,146,153,161,169,177,185,187,192,199,206,214,216,226,236,246,256,266,276,286,288,290,294,298,302};
static const char kSd_us[] = "    \000   \000  \000's \000and \000are \000all \000ain\000and\000at \000ast\000an\000at\000ble\000ba\000be\000bo\000can \000che\000com\000ck\000des\000di\000do\000en \000er \000ear\000ent\000ed \000en\000er\000ev\000for\000fro\000give \000get\000go\000have\000has\000her\000hi\000ha\000ight \000ing \000in\000is\000it\000just\000know\000ly \000la\000lo\000man\000ma\000me\000mu\000n't \000non\000not\000open\000ound\000out \000of\000on\000or\000per\000ple\000pow\000pro\000re \000re\000some\000se\000sh\000so\000st\000ter \000thin\000ter\000tha\000the\000thi\000to\000tr\000up\000ver\000with\000wa\000we\000wh\000wi\000you\000Her\000Tha\000The\000Thi\000You\000";
static const uint16_t kOd_us[] = {0,5,9,12,16,21,26,31,35,39,43,47,50,53,57,60,63,66,71,75,79,82,86,89,92,96,100,104,108,112,115,118,121,125,129,135,139,142,147,151,155,158,161,167,172,175,178,181,186,191,195,198,201,205,208,211,214,219,223,227,232,237,242,245,248,251,255,259,263,267,271,274,279,282,285,288,291,296,301,305,309,313,317,320,323,326,330,335,338,341,344,347,351,355,359,363,367};
static const char kSn_us[] = "NextPic\000Choose\000Item\000Name\000Window\000Number\000Position\000ScrollSpd\000Selchg\000Unused_Crash\000Choose3\000Choose2\000Scroll\0001\0002\0003\000Color\000Wait\000Sound\000Speed\000Unused_Mark\000Unused_Mark2\000Unused_Clear\000Waitkey\000";
static const uint16_t kOn_us[] = {0,8,15,20,25,32,39,48,58,65,78,86,94,101,103,105,107,113,118,124,130,142,155,168};
static const uint8_t kCmdL_us[] = {1,1,1,1,2,2,2,2,1,1,1,1,1,1,1,1,2,2,2,2,1,1,1,1,1};
static const char kSa_de[] = "A\000B\000C\000D\000E\000F\000G\000H\000I\000J\000K\000L\000M\000N\000O\000P\000Q\000R\000S\000T\000U\000V\000W\000X\000Y\000Z\000a\000b\000c\000d\000e\000f\000g\000h\000i\000j\000k\000l\000m\000n\000o\000p\000q\000r\000s\000t\000u\000v\000w\000x\000y\000z\0000\0001\0002\0003\0004\0005\0006\0007\0008\0009\000!\000?\000-\000.\000,\000[...]\000>\000(\000)\000[Ankh]\000[Waves]\000[Snake]\000[LinkL]\000[LinkR]\000\"\000[UpL]\000[UpR]\000[LeftL]\000[LeftR]\000'\000[1HeartL]\000[1HeartR]\000[2HeartL]\000[3HeartL]\000[3HeartR]\000[4HeartL]\000[4HeartR]\000 \000\303\266\000[A]\000[B]\000[X]\000[Y]\000\303\274\000\303\237\000:\000[DownL]\000[DownR]\000[RightL]\000[RightR]\000\303\250\000\303\251\000\303\252\000\303\240\000\303\271\000\303\247\000\303\204\000\303\226\000\303\234\000\303\244\000";
static const uint16_t kOa_de[] = {0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30,32,34,36,38,40,42,44,46,48,50,52,54,56,58,60,62,64,66,68,70,72,74,76,78,80,82,84,86,88,90,92,94,96,98,100,102,104,106,108,110,112,114,116,118,120,122,124,126,128,130,132,134,140,142,144,146,153,161,169,177,185,187,193,199,207,215,217,227,237,247,257,267,277,287,289,292,296,300,304,308,311,314,316,324,332,341,350,353,356,359,362,365,368,371,374,377};
static const char kSd_de[] = "    \000   \000                                          \000-Knopf\000 ich \000 Sch\000 Ver\000 zu \000 es \000aber\000alle\000auch\000ang\000aus\000auf\000an\000bist\000bin\000bei\000der \000die \000das \000den \000dem \000da\303\237\000der\000die\000das\000den\000da\000etwas\000ein \000ein\000en \000er \000es \000en\000er\000es\000ei\000f\303\274r\000fe\000habe\000hier\000hast\000her\000ich \000icht\000ich\000ist\000ie \000im\000ie\000kannst \000kannst\000kommen\000kann \000ll\000mich\000mein\000mit\000mal\000mir\000nicht \000nicht\000nen\000nn\000och \000och\000or\000schon\000sich\000sein\000sch\000sie\000st\000tte\000te \000te\000und \000und\000ung\000um\000von\000ver\000vor\000wird\000zu \000Amulett\000Aber\000Deine\000Dich \000Dir \000Dir\000Der\000Die\000Das\000Du \000Du\000Da\000Ein\000Hyrule\000Hier\000Ich \000Master-Schwert\000Mach\000Rubine\000Sch\000Sie\000Ver\000Weisen\000Zelda\000";
static const uint16_t kOd_de[] = {0,5,9,52,59,65,70,75,80,85,90,95,100,104,108,112,115,120,124,128,133,138,143,148,153,158,162,166,170,174,177,183,188,192,196,200,204,207,210,213,216,221,224,229,234,239,243,248,253,257,261,265,268,271,279,286,293,299,302,307,312,316,320,324,331,337,341,344,349,353,356,362,367,372,376,380,383,387,391,394,399,403,407,410,414,418,422,427,431,439,444,450,456,461,465,469,473,477,481,484,487,491,498,503,508,523,528,535,539,543,547,554};
static const char kSn_de[] = "Selchg\000Choose3\000Choose2\000Scroll\0001\0002\0003\000Color\000Wait\000Sound\000Speed\000Mark\000Mark2\000Clear\000Waitkey\000EndMessage\000NextPic\000Choose\000Item\000Name\000Window\000Number\000Position\000ScrollSpd\000";
static const uint16_t kOn_de[] = {0,7,15,23,30,32,34,36,42,47,53,59,64,70,76,84,95,103,110,115,120,127,134,143};
static const uint8_t kCmdL_de[] = {1,1,1,1,1,1,1,2,2,2,2,1,1,1,1,1,1,1,1,1,2,2,2,2};
static const char kSa_fr[] = "A\000B\000C\000D\000E\000F\000G\000H\000I\000J\000K\000L\000M\000N\000O\000P\000Q\000R\000S\000T\000U\000V\000W\000X\000Y\000Z\000a\000b\000c\000d\000e\000f\000g\000h\000i\000j\000k\000l\000m\000n\000o\000p\000q\000r\000s\000t\000u\000v\000w\000x\000y\000z\0000\0001\0002\0003\0004\0005\0006\0007\0008\0009\000!\000?\000-\000.\000,\000[...]\000>\000(\000)\000[Ankh]\000[Waves]\000[Snake]\000[LinkL]\000[LinkR]\000\"\000[UpL]\000[UpR]\000[LeftL]\000[LeftR]\000'\000[1HeartL]\000[1HeartR]\000[2HeartL]\000[3HeartL]\000[3HeartR]\000[4HeartL]\000[4HeartR]\000 \000\303\266\000[A]\000[B]\000[X]\000[Y]\000\303\274\000\303\264\000:\000[DownL]\000[DownR]\000[RightL]\000[RightR]\000\303\250\000\303\251\000\303\252\000\303\240\000\303\271\000\303\247\000\303\242\000\303\273\000\303\256\000\303\244\000";
static const uint16_t kOa_fr[] = {0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30,32,34,36,38,40,42,44,46,48,50,52,54,56,58,60,62,64,66,68,70,72,74,76,78,80,82,84,86,88,90,92,94,96,98,100,102,104,106,108,110,112,114,116,118,120,122,124,126,128,130,132,134,140,142,144,146,153,161,169,177,185,187,193,199,207,215,217,227,237,247,257,267,277,287,289,292,296,300,304,308,311,314,316,324,332,341,350,353,356,359,362,365,368,371,374,377};
static const char kSd_fr[] = "                                          \000 de \000 la \000 le \000 ! \000 d\000 p\000 t\000 !\000, c'est moi, Sahasrahla\000, \000ais \000as \000an\000ai\000a \000che\000ce\000ch\000dans \000des \000de \000de\000est \000ent\000en \000er \000es \000en\000es\000et\000eu\000e,\000e \000ique\000ien\000is \000ie\000in\000ir\000is\000i \000les \000la \000le \000le\000ll\000maintenant\000magique\000ment\000mon\000mai\000me\000ne \000onne\000oir\000our\000ouv\000oi\000on\000ou\000or\000pouvoir\000pour\000peux\000pas\000que \000qu\000rubis\000re \000ra\000re\000r \000sorcier\000s l\000s d\000se\000so\000s \000tro\000te \000tu \000te\000t \000un\000ur\000u \000ver\000Ah ! Ah ! Ah !\000C'est\000Ganon\000Maintenant\000Merci\000Monde\000Perle de Lune\000Tu as trouv\303\251 \000T\303\251n\303\250bres\000Tu peux\000Tu \000";
static const uint16_t kOd_fr[] = {0,43,48,53,58,62,65,68,71,74,98,101,106,110,113,116,119,123,126,129,135,140,144,147,152,156,160,164,168,171,174,177,180,183,186,191,195,199,202,205,208,211,214,219,223,227,230,233,244,252,257,261,265,268,272,277,281,285,289,292,295,298,301,309,314,319,323,328,331,337,341,344,347,350,358,362,366,369,372,375,379,383,387,390,393,396,399,402,406,421,427,433,444,450,456,470,485,496,504};
static const char kSn_fr[] = "Selchg\000Choose3\000Choose2\000Scroll\0001\0002\0003\000Color\000Wait\000Sound\000Speed\000Mark\000Mark2\000Clear\000Waitkey\000EndMessage\000NextPic\000Choose\000Item\000Name\000Window\000Number\000Position\000ScrollSpd\000";
static const uint16_t kOn_fr[] = {0,7,15,23,30,32,34,36,42,47,53,59,64,70,76,84,95,103,110,115,120,127,134,143};
static const uint8_t kCmdL_fr[] = {1,1,1,1,1,1,1,2,2,2,2,1,1,1,1,1,1,1,1,1,2,2,2,2};
static const char kSa_fr_c[] = "A\000B\000C\000D\000E\000F\000G\000H\000I\000J\000K\000L\000M\000N\000O\000P\000Q\000R\000S\000T\000U\000V\000W\000X\000Y\000Z\000a\000b\000c\000d\000e\000f\000g\000h\000i\000j\000k\000l\000m\000n\000o\000p\000q\000r\000s\000t\000u\000v\000w\000x\000y\000z\0000\0001\0002\0003\0004\0005\0006\0007\0008\0009\000!\000?\000-\000.\000,\000[...]\000>\000(\000)\000[Ankh]\000[Waves]\000[Snake]\000[LinkL]\000[LinkR]\000\"\000[UpL]\000[UpR]\000[LeftL]\000[LeftR]\000'\000[1HeartL]\000[1HeartR]\000[2HeartL]\000[3HeartL]\000[3HeartR]\000[4HeartL]\000[4HeartR]\000 \000\303\266\000[A]\000[B]\000[X]\000[Y]\000\303\274\000\303\264\000:\000[DownL]\000[DownR]\000[RightL]\000[RightR]\000\303\250\000\303\251\000\303\252\000\303\240\000\303\271\000\303\247\000\303\242\000\303\273\000\303\256\000\303\244\000";
static const uint16_t kOa_fr_c[] = {0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30,32,34,36,38,40,42,44,46,48,50,52,54,56,58,60,62,64,66,68,70,72,74,76,78,80,82,84,86,88,90,92,94,96,98,100,102,104,106,108,110,112,114,116,118,120,122,124,126,128,130,132,134,140,142,144,146,153,161,169,177,185,187,193,199,207,215,217,227,237,247,257,267,277,287,289,292,296,300,304,308,311,314,316,324,332,341,350,353,356,359,362,365,368,371,374,377};
static const char kSd_fr_c[] = "                                          \000 de \000 la \000 le \000 ! \000 d\000 p\000 t\000 !\000, c'est moi, Sahasrahla\000, \000ais \000as \000an\000ai\000a \000che\000ce\000ch\000dans \000des \000de \000de\000est \000ent\000en \000er \000es \000en\000es\000et\000eu\000e,\000e \000ique\000ien\000is \000ie\000in\000ir\000is\000i \000les \000la \000le \000le\000ll\000maintenant\000magique\000ment\000mon\000mai\000me\000ne \000onne\000oir\000our\000ouv\000oi\000on\000ou\000or\000pouvoir\000pour\000peux\000pas\000que \000qu\000rubis\000re \000ra\000re\000r \000sorcier\000s l\000s d\000se\000so\000s \000tro\000te \000tu \000te\000t \000un\000ur\000u \000ver\000Ah ! Ah ! Ah !\000C'est\000Ganon\000Maintenant\000Merci\000Monde\000Perle de Lune\000Tu as trouv\303\251 \000T\303\251n\303\250bres\000Tu peux\000Tu \000";
static const uint16_t kOd_fr_c[] = {0,43,48,53,58,62,65,68,71,74,98,101,106,110,113,116,119,123,126,129,135,140,144,147,152,156,160,164,168,171,174,177,180,183,186,191,195,199,202,205,208,211,214,219,223,227,230,233,244,252,257,261,265,268,272,277,281,285,289,292,295,298,301,309,314,319,323,328,331,337,341,344,347,350,358,362,366,369,372,375,379,383,387,390,393,396,399,402,406,421,427,433,444,450,456,470,485,496,504};
static const char kSn_fr_c[] = "Selchg\000Choose3\000Choose2\000Scroll\0001\0002\0003\000Color\000Wait\000Sound\000Speed\000Mark\000Mark2\000Clear\000Waitkey\000EndMessage\000NextPic\000Choose\000Item\000Name\000Window\000Number\000Position\000ScrollSpd\000";
static const uint16_t kOn_fr_c[] = {0,7,15,23,30,32,34,36,42,47,53,59,64,70,76,84,95,103,110,115,120,127,134,143};
static const uint8_t kCmdL_fr_c[] = {1,1,1,1,1,1,1,2,2,2,2,1,1,1,1,1,1,1,1,1,2,2,2,2};
static const char kSa_en[] = "A\000B\000C\000D\000E\000F\000G\000H\000I\000J\000K\000L\000M\000N\000O\000P\000Q\000R\000S\000T\000U\000V\000W\000X\000Y\000Z\000a\000b\000c\000d\000e\000f\000g\000h\000i\000j\000k\000l\000m\000n\000o\000p\000q\000r\000s\000t\000u\000v\000w\000x\000y\000z\0000\0001\0002\0003\0004\0005\0006\0007\0008\0009\000!\000?\000-\000.\000,\000[...]\000>\000(\000)\000[Ankh]\000[Waves]\000[Snake]\000[LinkL]\000[LinkR]\000\"\000[UpL]\000[UpR]\000[LeftL]\000[LeftR]\000'\000[1HeartL]\000[1HeartR]\000[2HeartL]\000[3HeartL]\000[3HeartR]\000[4HeartL]\000[4HeartR]\000 \000\303\266\000[A]\000[B]\000[X]\000[Y]\000\303\274\000\303\237\000:\000[DownL]\000[DownR]\000[RightL]\000[RightR]\000\303\250\000\303\251\000\303\252\000\303\240\000\303\271\000\303\247\000\303\204\000\303\226\000\303\234\000\303\244\000";
static const uint16_t kOa_en[] = {0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30,32,34,36,38,40,42,44,46,48,50,52,54,56,58,60,62,64,66,68,70,72,74,76,78,80,82,84,86,88,90,92,94,96,98,100,102,104,106,108,110,112,114,116,118,120,122,124,126,128,130,132,134,140,142,144,146,153,161,169,177,185,187,193,199,207,215,217,227,237,247,257,267,277,287,289,292,296,300,304,308,311,314,316,324,332,341,350,353,356,359,362,365,368,371,374,377};
static const char kSd_en[] = "    \000   \000  \000's \000and \000are \000all \000ain\000and\000at \000ast\000an\000at\000ble\000ba\000be\000bo\000can \000che\000com\000ck\000des\000di\000do\000en \000er \000ear\000ent\000ed \000en\000er\000ev\000for\000fro\000give \000get\000go\000have\000has\000her\000hi\000ha\000ight \000ing \000in\000is\000it\000just\000know\000ly \000la\000lo\000man\000ma\000me\000mu\000n't \000non\000not\000open\000ound\000out \000of\000on\000or\000per\000ple\000pow\000pro\000re \000re\000some\000se\000sh\000so\000st\000ter \000thin\000ter\000tha\000the\000thi\000to\000tr\000up\000ver\000with\000wa\000we\000wh\000wi\000you\000Her\000Tha\000The\000Thi\000You\000";
static const uint16_t kOd_en[] = {0,5,9,12,16,21,26,31,35,39,43,47,50,53,57,60,63,66,71,75,79,82,86,89,92,96,100,104,108,112,115,118,121,125,129,135,139,142,147,151,155,158,161,167,172,175,178,181,186,191,195,198,201,205,208,211,214,219,223,227,232,237,242,245,248,251,255,259,263,267,271,274,279,282,285,288,291,296,301,305,309,313,317,320,323,326,330,335,338,341,344,347,351,355,359,363,367};
static const char kSn_en[] = "NextPic\000Choose\000Item\000Name\000Window\000Number\000Position\000ScrollSpd\000Selchg\000Unused_Crash\000Choose3\000Choose2\000Scroll\0001\0002\0003\000Color\000Wait\000Sound\000Speed\000Unused_Mark\000Unused_Mark2\000Unused_Clear\000Waitkey\000";
static const uint16_t kOn_en[] = {0,8,15,20,25,32,39,48,58,65,78,86,94,101,103,105,107,113,118,124,130,142,155,168};
static const uint8_t kCmdL_en[] = {1,1,1,1,2,2,2,2,1,1,1,1,1,1,1,1,2,2,2,2,1,1,1,1,1};
static const char kSa_es[] = "A\000B\000C\000D\000E\000F\000G\000H\000I\000J\000K\000L\000M\000N\000O\000P\000Q\000R\000S\000T\000U\000V\000W\000\303\251\000Y\000Z\000a\000b\000c\000d\000e\000f\000g\000h\000i\000j\000k\000l\000m\000n\000o\000p\000q\000r\000s\000t\000u\000v\000\303\263\000x\000y\000z\0000\0001\0002\0003\0004\0005\0006\0007\0008\0009\000!\000?\000[Waves]\000.\000,\000[...]\000>\000(\000)\000\303\261\000\303\272\000\303\241\000[LinkL]\000[LinkR]\000\"\000[Up]\000[Down]\000[Left]\000[Right]\000\303\255\000[1HeartL]\000[1HeartR]\000[2HeartL]\000[3HeartL]\000[3HeartR]\000[Ankh]\000[4HeartR]\000 \000[Snake]\000[A]\000[B]\000[X]\000[Y]\000[I]\000\302\241\000\302\277\000\303\221\000";
static const uint16_t kOa_es[] = {0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30,32,34,36,38,40,42,44,46,49,51,53,55,57,59,61,63,65,67,69,71,73,75,77,79,81,83,85,87,89,91,93,95,97,100,102,104,106,108,110,112,114,116,118,120,122,124,126,128,130,138,140,142,148,150,152,154,157,160,163,171,179,181,186,193,200,208,211,221,231,241,251,261,268,278,280,288,292,296,300,304,308,311,314};
static const char kSd_es[] = "    \000   \000  \000 en\000 la \000 el \000 de \000ien\000tra\000 de\000te \000ar\000a \000ada\000es\000as\000o \000 con\000ero\000ado\000e \000que\000en\000al\000os \000ora\000nte\000 al\000lo \000or\000os\000er\000aci\000res\000 que \000 es\000el\000los \000tar\000 se\000, \000ro\000 de l\000 est\000re\000on\000an\000pued\000 del\000\303\241s \000la\000ti\000la \000Es\000to\000ta\000para\000uer\000ier\000 un \000 por\000oder\000da\000in\000cu\000 ha\000per\000ano\000 ve\000cer\000lo\000 no \000ic\000ra\000ab\000ir\000 una\000undo\000es \000as \000con\000a, \000te\000 m\000gu\000 tu\000ando\000 p\000de\000le\000ol\000o, \000ten\000lle\000 a \000aba\000com\000";
static const uint16_t kOd_es[] = {0,5,9,12,16,21,26,31,35,39,43,47,50,53,57,60,63,66,71,75,79,82,86,89,92,96,100,104,108,112,115,118,121,125,129,135,139,142,147,151,155,158,161,167,172,175,178,181,186,191,196,199,202,206,209,212,215,220,224,228,233,238,243,246,249,252,256,260,264,268,272,275,280,283,286,289,292,297,302,306,310,314,318,321,324,327,331,336,339,342,345,348,352,356,360,364,368};
static const char kSn_es[] = "NextPic\000Choose\000Item\000Name\000Window\000Number\000Position\000ScrollSpd\000Selchg\000Unused_Crash\000Choose3\000Choose2\000Scroll\0001\0002\0003\000Color\000Wait\000Sound\000Speed\000Unused_Mark\000Unused_Mark2\000Unused_Clear\000Waitkey\000";
static const uint16_t kOn_es[] = {0,8,15,20,25,32,39,48,58,65,78,86,94,101,103,105,107,113,118,124,130,142,155,168};
static const uint8_t kCmdL_es[] = {1,1,1,1,2,2,2,2,1,1,1,1,1,1,1,1,2,2,2,2,1,1,1,1,1};
static const char kSa_pl[] = "A\000B\000C\000D\000E\000F\000G\000H\000I\000J\000K\000L\000M\000N\000O\000P\000Q\000R\000S\000T\000U\000V\000W\000X\000Y\000Z\000a\000b\000c\000d\000e\000f\000g\000h\000i\000j\000k\000l\000m\000n\000o\000p\000q\000r\000s\000t\000u\000v\000w\000x\000y\000z\0000\0001\0002\0003\0004\0005\0006\0007\0008\0009\000!\000?\000-\000.\000,\000\304\207\000[Right]\000(\000)\000[Ankh]\000[Waves]\000[Snake]\000[LinkL]\000[LinkR]\000\"\000[Up]\000[Down]\000\304\231\000\305\202\000\305\204\000[1HeartL]\000[1HeartR]\000[2HeartL]\000[3HeartL]\000[3HeartR]\000\304\205\000[4HeartR]\000 \000[Left]\000\303\263\000\305\233\000\305\274\000\305\272\000\305\201\000\305\232\000\305\273\000\305\271\000";
static const uint16_t kOa_pl[] = {0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30,32,34,36,38,40,42,44,46,48,50,52,54,56,58,60,62,64,66,68,70,72,74,76,78,80,82,84,86,88,90,92,94,96,98,100,102,104,106,108,110,112,114,116,118,120,122,124,126,128,130,132,134,137,145,147,149,156,164,172,180,188,190,195,202,205,208,211,221,231,241,251,261,264,274,276,283,286,289,292,295,298,301,304};
static const char kSd_pl[] = "Tr\303\263j\000...\000\305\233\304\207\000Nie\000 nie\000 si\304\231\000mo\305\274e\000 \305\274e\000and\000at \000 ty\000an\000at\000kus\000ba\000be\000bo\000chce\000che\000ki \000za\000des\000di\000do\000en \000er \000sz \000ent\000ed \000en\000er\000 w\000moc\000zi\304\231\000przez\000ale\000go\000dzie\000has\000rze\000hi\000ha\000kt\303\263ry\000aby \000in\000is\000it\000twoj\000Mo\305\274e\000\305\202e\305\233\000la\000lo\000czn\000ma\000me\000mu\000szcz\000ska\000\305\233li\000przy\000znaj\000iecz\000of\000on\000or\000   \000ple\000pow\000pro\000re \000re\000mnie\000se\000 z\000so\000st\000kt\303\263r\000 jak\000ksz\000sze\000co\305\233\000 je\000to\000tr\000up\000kie\000praw\000wa\000we\000mi\000wi\000szy\000chc\000pra\000cie\000 i \000esz\000";
static const uint16_t kOd_pl[] = {0,6,10,15,19,24,30,36,41,45,49,53,56,59,63,66,69,72,77,81,85,88,92,95,98,102,106,110,114,118,121,124,127,131,136,142,146,149,154,158,162,165,168,175,180,183,186,189,194,200,206,209,212,216,219,222,225,230,234,239,244,249,254,257,260,263,267,271,275,279,283,286,291,294,297,300,303,309,314,318,322,327,331,334,337,340,344,349,352,355,358,361,365,369,373,377,381};
static const char kSn_pl[] = "NextPic\000Choose\000Item\000Name\000Window\000Number\000Position\000ScrollSpd\000Selchg\000Unused_Crash\000Choose3\000Choose2\000Scroll\0001\0002\0003\000Color\000Wait\000Sound\000Speed\000Unused_Mark\000Unused_Mark2\000Unused_Clear\000Waitkey\000";
static const uint16_t kOn_pl[] = {0,8,15,20,25,32,39,48,58,65,78,86,94,101,103,105,107,113,118,124,130,142,155,168};
static const uint8_t kCmdL_pl[] = {1,1,1,1,2,2,2,2,1,1,1,1,1,1,1,1,2,2,2,2,1,1,1,1,1};
static const char kSa_pt[] = "A\000B\000C\000D\000E\000F\000G\000H\000I\000J\000K\000L\000M\000N\000O\000P\000Q\000R\000S\000T\000U\000V\000W\000X\000Y\000Z\000a\000b\000c\000d\000e\000f\000g\000h\000i\000j\000k\000l\000m\000n\000o\000p\000q\000r\000s\000t\000u\000v\000w\000x\000y\000z\0000\0001\0002\0003\0004\0005\0006\0007\0008\0009\000!\000?\000-\000.\000,\000[...]\000>\000(\000)\000[Ankh]\000[Waves]\000[Snake]\000[LinkL]\000[LinkR]\000\"\000[Up]\000[Down]\000[Left]\000[Right]\000'\000[1HeartL]\000[1HeartR]\000[2HeartL]\000[3HeartL]\000[3HeartR]\000[4HeartL]\000[4HeartR]\000 \000<\000[A]\000[B]\000[X]\000[Y]\000[I]\000\302\241\000[!]\000\303\201\000\303\200\000\303\202\000\303\203\000\303\211\000\303\212\000\303\215\000\303\223\000\303\224\000\303\225\000\303\232\000\303\241\000\303\240\000\303\242\000\303\243\000\303\251\000\303\252\000\303\255\000\303\263\000\303\264\000\303\265\000\303\272\000\303\247\000";
static const uint16_t kOa_pt[] = {0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30,32,34,36,38,40,42,44,46,48,50,52,54,56,58,60,62,64,66,68,70,72,74,76,78,80,82,84,86,88,90,92,94,96,98,100,102,104,106,108,110,112,114,116,118,120,122,124,126,128,130,132,134,140,142,144,146,153,161,169,177,185,187,192,199,206,214,216,226,236,246,256,266,276,286,288,290,294,298,302,306,310,313,317,320,323,326,329,332,335,338,341,344,347,350,353,356,359,362,365,368,371,374,377,380,383};
static const char kSd_pt[] = "     \000    \000   \000                                          \000o \000a \000e \000..\000de\000ar\000s \000ra\000 d\000es\000oc\303\252 \000do\000 a\000 p\000er\000 e\000que\000r \000os\000te\000, \000as\000or\000m \000en\000 o\000nt\000re\000 s\000co\000da\000se\000st\000 c\000 m\000em\000ma\000ta\000 n\000ad\000on\000al\000ro\000an\000u \000nd\000 um\000pa\000ca\000el\000 f\000to\000in\000 t\000ou\000ei\000ss\000ir\000no\000ri\000tr\000me\000la\000ia\000le\000ve\000is\000sa\000eu\000pe\000a.\000na\000so\000mo\000ga\000o.\000\303\241 \000lo\000ha\000pr\000ua\000 l\000! \000ui\000am\000ti\000io\000gu\000i \000di\000nh\000 i\000id\000";
static const uint16_t kOd_pt[] = {0,6,11,15,58,61,64,67,70,73,76,79,82,85,88,94,97,100,103,106,109,113,116,119,122,125,128,131,134,137,140,143,146,149,152,155,158,161,164,167,170,173,176,179,182,185,188,191,194,197,200,204,207,210,213,216,219,222,225,228,231,234,237,240,243,246,249,252,255,258,261,264,267,270,273,276,279,282,285,288,291,295,298,301,304,307,310,313,316,319,322,325,328,331,334,337,340};
static const char kSn_pt[] = "NextPic\000Choose\000Item\000Name\000Window\000Number\000Position\000ScrollSpd\000Selchg\000Unused_Crash\000Choose3\000Choose2\000Scroll\0001\0002\0003\000Color\000Wait\000Sound\000Speed\000Unused_Mark\000Unused_Mark2\000Unused_Clear\000Waitkey\000";
static const uint16_t kOn_pt[] = {0,8,15,20,25,32,39,48,58,65,78,86,94,101,103,105,107,113,118,124,130,142,155,168};
static const uint8_t kCmdL_pt[] = {1,1,1,1,2,2,2,2,1,1,1,1,1,1,1,1,2,2,2,2,1,1,1,1,1};
static const char kSa_redux[] = "A\000B\000C\000D\000E\000F\000G\000H\000I\000J\000K\000L\000M\000N\000O\000P\000Q\000R\000S\000T\000U\000V\000W\000X\000Y\000Z\000a\000b\000c\000d\000e\000f\000g\000h\000i\000j\000k\000l\000m\000n\000o\000p\000q\000r\000s\000t\000u\000v\000w\000x\000y\000z\0000\0001\0002\0003\0004\0005\0006\0007\0008\0009\000!\000?\000-\000.\000,\000[...]\000>\000(\000)\000[Ankh]\000[Waves]\000[Snake]\000[LinkL]\000[LinkR]\000\"\000[Up]\000[Down]\000[Left]\000[Right]\000'\000[1HeartL]\000[1HeartR]\000[2HeartL]\000[3HeartL]\000[3HeartR]\000[4HeartL]\000[4HeartR]\000 \000<\000[A]\000[B]\000[X]\000[Y]\000";
static const uint16_t kOa_redux[] = {0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30,32,34,36,38,40,42,44,46,48,50,52,54,56,58,60,62,64,66,68,70,72,74,76,78,80,82,84,86,88,90,92,94,96,98,100,102,104,106,108,110,112,114,116,118,120,122,124,126,128,130,132,134,140,142,144,146,153,161,169,177,185,187,192,199,206,214,216,226,236,246,256,266,276,286,288,290,294,298,302};
static const char kSd_redux[] = "    \000   \000  \000's \000and \000are \000all \000ain\000and\000at \000ast\000an\000at\000ble\000ba\000be\000bo\000can \000che\000com\000ck\000des\000di\000do\000en \000er \000ear\000ent\000ed \000en\000er\000ev\000for\000fro\000give \000get\000go\000have\000has\000her\000hi\000ha\000ight \000ing \000in\000is\000it\000just\000know\000ly \000la\000lo\000man\000ma\000me\000mu\000n't \000non\000not\000open\000ound\000out \000of\000on\000or\000per\000ple\000pow\000pro\000re \000re\000some\000se\000sh\000so\000st\000ter \000thin\000ter\000tha\000the\000thi\000to\000tr\000up\000ver\000with\000wa\000we\000wh\000wi\000you\000Her\000Tha\000The\000Thi\000You\000";
static const uint16_t kOd_redux[] = {0,5,9,12,16,21,26,31,35,39,43,47,50,53,57,60,63,66,71,75,79,82,86,89,92,96,100,104,108,112,115,118,121,125,129,135,139,142,147,151,155,158,161,167,172,175,178,181,186,191,195,198,201,205,208,211,214,219,223,227,232,237,242,245,248,251,255,259,263,267,271,274,279,282,285,288,291,296,301,305,309,313,317,320,323,326,330,335,338,341,344,347,351,355,359,363,367};
static const char kSn_redux[] = "NextPic\000Choose\000Item\000Name\000Window\000Number\000Position\000ScrollSpd\000Selchg\000Unused_Crash\000Choose3\000Choose2\000Scroll\0001\0002\0003\000Color\000Wait\000Sound\000Speed\000Unused_Mark\000Unused_Mark2\000Unused_Clear\000Waitkey\000";
static const uint16_t kOn_redux[] = {0,8,15,20,25,32,39,48,58,65,78,86,94,101,103,105,107,113,118,124,130,142,155,168};
static const uint8_t kCmdL_redux[] = {1,1,1,1,2,2,2,2,1,1,1,1,1,1,1,1,2,2,2,2,1,1,1,1,1};
static const char kSa_nl[] = "A\000B\000C\000D\000E\000F\000G\000H\000I\000J\000K\000L\000M\000N\000O\000P\000Q\000R\000S\000T\000U\000V\000W\000X\000Y\000Z\000a\000b\000c\000d\000e\000f\000g\000h\000i\000j\000k\000l\000m\000n\000o\000p\000q\000r\000s\000t\000u\000v\000w\000x\000y\000z\0000\0001\0002\0003\0004\0005\0006\0007\0008\0009\000!\000?\000-\000.\000,\000[...]\000>\000(\000)\000[Ankh]\000[Waves]\000[Snake]\000[LinkL]\000[LinkR]\000\"\000[Up]\000[Down]\000[Left]\000[Right]\000'\000[1HeartL]\000[1HeartR]\000[2HeartL]\000[3HeartL]\000[3HeartR]\000[4HeartL]\000[4HeartR]\000 \000<\000[A]\000[B]\000[X]\000[Y]\000";
static const uint16_t kOa_nl[] = {0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30,32,34,36,38,40,42,44,46,48,50,52,54,56,58,60,62,64,66,68,70,72,74,76,78,80,82,84,86,88,90,92,94,96,98,100,102,104,106,108,110,112,114,116,118,120,122,124,126,128,130,132,134,140,142,144,146,153,161,169,177,185,187,192,199,206,214,216,226,236,246,256,266,276,286,288,290,294,298,302};
static const char kSd_nl[] = "    \000   \000  \000's \000and \000are \000all \000ain\000and\000at \000ast\000an\000at\000ble\000ba\000be\000bo\000can \000che\000com\000ck\000des\000di\000do\000en \000er \000ear\000ent\000ed \000en\000er\000ev\000for\000fro\000give \000get\000go\000have\000has\000her\000hi\000ha\000ight \000ing \000in\000is\000it\000just\000know\000ly \000la\000lo\000man\000ma\000me\000mu\000n't \000non\000not\000open\000ound\000out \000of\000on\000or\000per\000ple\000pow\000pro\000re \000re\000some\000se\000sh\000so\000st\000ter \000thin\000ter\000tha\000the\000thi\000to\000tr\000up\000ver\000with\000wa\000we\000wh\000wi\000you\000Her\000Tha\000The\000Thi\000You\000";
static const uint16_t kOd_nl[] = {0,5,9,12,16,21,26,31,35,39,43,47,50,53,57,60,63,66,71,75,79,82,86,89,92,96,100,104,108,112,115,118,121,125,129,135,139,142,147,151,155,158,161,167,172,175,178,181,186,191,195,198,201,205,208,211,214,219,223,227,232,237,242,245,248,251,255,259,263,267,271,274,279,282,285,288,291,296,301,305,309,313,317,320,323,326,330,335,338,341,344,347,351,355,359,363,367};
static const char kSn_nl[] = "NextPic\000Choose\000Item\000Name\000Window\000Number\000Position\000ScrollSpd\000Selchg\000Unused_Crash\000Choose3\000Choose2\000Scroll\0001\0002\0003\000Color\000Wait\000Sound\000Speed\000Unused_Mark\000Unused_Mark2\000Unused_Clear\000Waitkey\000";
static const uint16_t kOn_nl[] = {0,8,15,20,25,32,39,48,58,65,78,86,94,101,103,105,107,113,118,124,130,142,155,168};
static const uint8_t kCmdL_nl[] = {1,1,1,1,2,2,2,2,1,1,1,1,1,1,1,1,2,2,2,2,1,1,1,1,1};
static const char kSa_sv[] = "A\000B\000C\000D\000E\000F\000G\000H\000I\000J\000K\000L\000M\000N\000\303\226\000P\000Q\000R\000S\000T\000U\000V\000W\000X\000Y\000Z\000a\000b\000c\000d\000e\000f\000g\000h\000i\000j\000k\000l\000m\000n\000o\000p\000q\000r\000s\000t\000u\000v\000w\000x\000y\000z\0000\0001\0002\0003\0004\0005\0006\0007\0008\0009\000!\000?\000\303\245\000.\000,\000\303\244\000>\000(\000)\000\303\266\000\303\205\000\303\204\000[LinkL]\000[LinkR]\000\"\000[Up]\000[Down]\000[Left]\000[Right]\000'\000[1HeartL]\000[1HeartR]\000[2HeartL]\000[3HeartL]\000[3HeartR]\000[4HeartL]\000[4HeartR]\000 \000<\000[Ankh]\000[Waves]\000[Snake]\000-\000[I]\000[i]\000\342\200\246\000 \000";
static const uint16_t kOa_sv[] = {0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,31,33,35,37,39,41,43,45,47,49,51,53,55,57,59,61,63,65,67,69,71,73,75,77,79,81,83,85,87,89,91,93,95,97,99,101,103,105,107,109,111,113,115,117,119,121,123,125,127,129,132,134,136,139,141,143,145,148,151,154,162,170,172,177,184,191,199,201,211,221,231,241,251,261,271,273,275,282,290,298,300,304,308,312};
static const char kSd_sv[] = "    \000   \000  \000Du \000till\000vill\000bara\000det\000den\000och\000en \000r \000n \000ett\000en\000 d\000a \000Hj\303\244l\000har\000ter\000t \000var\000 s\000de\000kan\000med\000som\000f\303\266r\000att\000ar\000 h\000er\000jag\000dig\000\303\266ppna\000mig\000\303\244r\000inte\000hit\000p\303\245 \000an\000e \000rupie\0000kej\000 m\000et\000, \000g\303\245ng\000m\303\245st\000ten\000 f\000u \000men\000te\000tt\000ka\000vara\000ken\0000m \000fr\303\245n\000myck\000n\303\245go\000in\000 k\000 i\000vil\000bar\000ond\000F\303\266r\000Jag\000ra\000tack\000ll\000g \000ta\000om\000anna\000alla\000en,\000ber\000hem\000han\000st\000ig\000 t\000tro\000kraf\000\303\266r\000 v\000ag\000\342\200\246 \000f\303\245r\000sin\000mme\000mma\000en \000tat\000";
static const uint16_t kOd_sv[] = {0,5,9,12,16,21,26,31,35,39,43,47,50,53,57,60,63,66,72,76,80,83,87,90,93,97,101,105,110,114,117,120,123,127,131,138,142,146,151,155,160,163,166,172,177,180,183,186,192,198,202,205,208,212,215,218,221,226,230,234,240,245,251,254,257,260,264,268,272,277,281,284,289,292,295,298,301,306,311,315,319,323,327,330,333,336,340,345,349,352,355,360,365,369,373,377,381};
static const char kSn_sv[] = "NextPic\000Choose\000Item\000Name\000Window\000Number\000Position\000ScrollSpd\000Selchg\000Unused_Crash\000Choose3\000Choose2\000Scroll\0001\0002\0003\000Color\000Wait\000Sound\000Speed\000Unused_Mark\000Unused_Mark2\000Unused_Clear\000Waitkey\000";
static const uint16_t kOn_sv[] = {0,8,15,20,25,32,39,48,58,65,78,86,94,101,103,105,107,113,118,124,130,142,155,168};
static const uint8_t kCmdL_sv[] = {1,1,1,1,2,2,2,2,1,1,1,1,1,1,1,1,2,2,2,2,1,1,1,1,1};
typedef struct { const char *id; const char *sa, *sd, *sn; const uint16_t *oa, *od, *on; int n_alpha, n_dict, n_cmd, n_len; const uint8_t *cmd_len;
  uint32_t rom_addrs[2]; int cmd_start, switch_bank, finish, dict_enc, dict_dec, escape; int new_fmt; uint32_t font_addr; int font_n; uint32_t w_addr; int w_n; } BLang;
#define ALPHA(L, i) ((L)->sa + (L)->oa[i])
#define DICT(L, i) ((L)->sd + (L)->od[i])
#define CMDN(L, i) ((L)->sn + (L)->on[i])
static const BLang kLangs[] = {
  {"us", kSa_us, kSd_us, kSn_us, kOa_us, kOd_us, kOn_us, 95, 97, 24, 25, kCmdL_us, {0x9c8000, 0x8edf40}, 103, 128, 255, 136, 136, -1, 0, 0x8e8000, 256, 0x8ecadf, 99},
  {"de", kSa_de, kSd_de, kSn_de, kOa_de, kOd_de, kOn_de, 112, 112, 24, 24, kCmdL_de, {0x9c8000, 0x8ceb00}, 112, 136, 143, 136, 144, -1, 1, 0xcc6e8, 256, 0x8cdecf, 112},
  {"fr", kSa_fr, kSd_fr, kSn_fr, kOa_fr, kOd_fr, kOn_fr, 112, 99, 24, 24, kCmdL_fr, {0x9c8000, 0x8ce800}, 112, 136, 143, 136, 144, -1, 1, 0xcc6e8, 256, 0x8cdeaf, 112},
  {"fr-c", kSa_fr_c, kSd_fr_c, kSn_fr_c, kOa_fr_c, kOd_fr_c, kOn_fr_c, 112, 99, 24, 24, kCmdL_fr_c, {0x9c8000, 0x8cf150}, 112, 136, 143, 136, 144, -1, 1, 0xcd078, 256, 0x8ce83f, 112},
  {"en", kSa_en, kSd_en, kSn_en, kOa_en, kOd_en, kOn_en, 112, 97, 24, 25, kCmdL_en, {0x9c8000, 0x8edf60}, 103, 128, 255, 136, 136, -1, 0, 0x8e8000, 256, 0x8ecaff, 102},
  {"es", kSa_es, kSd_es, kSn_es, kOa_es, kOd_es, kOn_es, 99, 97, 24, 25, kCmdL_es, {0x9c8000, 0x8edf40}, 103, 128, 255, 136, 136, -1, 0, 0x8e8000, 256, 0x8ecadf, 99},
  {"pl", kSa_pl, kSd_pl, kSn_pl, kOa_pl, kOd_pl, kOn_pl, 99, 97, 24, 25, kCmdL_pl, {0x9c8000, 0x8edf40}, 103, 128, 255, 136, 136, -1, 0, 0x8e8000, 256, 0x8ecadf, 99},
  {"pt", kSa_pt, kSd_pt, kSn_pt, kOa_pt, kOd_pt, kOn_pt, 121, 97, 24, 25, kCmdL_pt, {0x9c8000, 0x8edf40}, 103, 128, 255, 136, 136, 98, 1, 0x8e8000, 256, 0x8ecadf, 121},
  {"redux", kSa_redux, kSd_redux, kSn_redux, kOa_redux, kOd_redux, kOn_redux, 95, 97, 24, 25, kCmdL_redux, {0x9c8000, 0x8edf40}, 103, 128, 255, 136, 136, -1, 0, 0x8e8000, 256, 0x8ecadf, 99},
  {"nl", kSa_nl, kSd_nl, kSn_nl, kOa_nl, kOd_nl, kOn_nl, 95, 97, 24, 25, kCmdL_nl, {0x9c8000, 0x8edf40}, 103, 128, 255, 136, 136, -1, 0, 0x8e8000, 256, 0x8ecadf, 99},
  {"sv", kSa_sv, kSd_sv, kSn_sv, kOa_sv, kOd_sv, kOn_sv, 99, 97, 24, 25, kCmdL_sv, {0x9c8000, 0x8edf40}, 103, 128, 255, 136, 136, -1, 0, 0x8e8000, 256, 0x8ecadf, 99},
};

static const BLang *FindLang(const char *id) {
  for (size_t i = 0; i < sizeof(kLangs) / sizeof(kLangs[0]); i++) if (!strcmp(kLangs[i].id, id)) return &kLangs[i];
  return NULL;
}
static void BufStr(Buf *b, const char *s) { BufPut(b, s, strlen(s)); }

// text_compression.decode_strings_generic + print_strings. Devuelve los textos en out[] (cada uno con un 0 al final).
enum { kMaxStrings = 600 };
static bool DecodeStrings(const BLang *L, Buf *out, int *nout) {
  uint32_t p = L->rom_addrs[0];
  int rom_idx = 1, n = 0;
  bool pt = !strcmp(L->id, "pt");
  for (;;) {
    Buf s = {0};
    for (;;) {
      if (g_bad || s.oom || s.n > 100000) { free(s.p); return false; }
      int c = RomByte(p);
      int l = 1;
      if (c >= L->cmd_start && c < L->switch_bank) {
        if (c - L->cmd_start >= L->n_len) { free(s.p); return false; }
        l = L->cmd_len[c - L->cmd_start];
      }
      p += l;
      if (c == 0x7f) break;
      if (c < L->cmd_start) {
        if (c == L->escape) { c = RomByte(p); p++; }
        if (c >= L->n_alpha) { free(s.p); return false; }
        BufStr(&s, ALPHA(L, c));
      } else if (c < L->switch_bank) {
        if (c - L->cmd_start >= L->n_cmd) { free(s.p); return false; }
        char tmp[96];
        if (l == 2) snprintf(tmp, sizeof(tmp), "[%s %.2d]", CMDN(L, c - L->cmd_start), RomByte(p - 1));
        else snprintf(tmp, sizeof(tmp), "[%s]", CMDN(L, c - L->cmd_start));
        BufStr(&s, tmp);
      } else if (c == L->finish) {
        free(s.p);
        if (n == 396) {  // print_strings: a "Pal" le falta una cadena
          if (n + 1 > kMaxStrings) return false;
          Buf *x = &out[4];
          Buf ex = {0};
          BufStr(&ex, "[Speed 00]0- [Number 00]. 1- [Number 01][2]2- [Number 02]. 3- [Number 03]");
          BufU8(&ex, 0);
          memmove(out + 5, out + 4, (n - 4) * sizeof(Buf));
          *x = ex;
          n++;
        }
        *nout = n;
        return !g_bad;
      } else if (c == L->switch_bank) {
        if (rom_idx >= 2) { free(s.p); return false; }
        p = L->rom_addrs[rom_idx++];
        s.n = 0;
      } else if (c < L->switch_bank + 8) {
        if (!pt) { free(s.p); return false; }
      } else {
        int d = c - L->dict_dec;
        if (d < 0 || d >= L->n_dict) { free(s.p); return false; }
        BufStr(&s, DICT(L, d));
      }
    }
    BufU8(&s, 0);
    if (n >= kMaxStrings - 1) { free(s.p); return false; }
    out[n++] = s;
    if (n >= 397 && pt) { *nout = n; return !g_bad; }
  }
}

// text_compression.new_encoder: false si el comando o su parametro no son validos
static bool NewEncoder(const char *cmd, bool has, int param, Buf *o) {
  static const struct { const char *name; int b0; int b1; } plain[] = {  // b1 < 0: un solo byte
    {"Scroll", 0x80, -1}, {"Waitkey", 0x81, -1}, {"1", 0x82, -1}, {"2", 0x83, -1}, {"3", 0x84, -1}, {"Name", 0x85, -1},
    {"Choose", 0x87, 0x80}, {"Choose2", 0x87, 0x81}, {"Choose3", 0x87, 0x82}, {"Selchg", 0x87, 0x83}, {"Item", 0x87, 0x84}, {"NextPic", 0x87, 0x85},
  };
  for (size_t i = 0; i < sizeof(plain) / sizeof(plain[0]); i++) if (!strcmp(cmd, plain[i].name)) {
    if (has) return false;
    BufU8(o, plain[i].b0);
    if (plain[i].b1 >= 0) BufU8(o, plain[i].b1);
    return true;
  }
  static const struct { const char *name; int base; } rng[] = { {"Wait", 0}, {"Color", 0x10}, {"Number", 0x20}, {"Speed", 0x30} };
  for (size_t i = 0; i < 4; i++) if (!strcmp(cmd, rng[i].name)) {
    if (!has || param < 0 || param > 15) return false;
    BufU8(o, 0x87); BufU8(o, rng[i].base + param);
    return true;
  }
  if (!has) return false;
  if (!strcmp(cmd, "Sound")) { if (param == 45) { BufU8(o, 0x87); BufU8(o, 0x40); return true; } return param == 64; }
  if (!strcmp(cmd, "Window")) { if (param == 2) { BufU8(o, 0x87); BufU8(o, 0x86); return true; } return param == 0; }
  if (!strcmp(cmd, "Position")) { if (param == 0 || param == 1) { BufU8(o, 0x87); BufU8(o, param ? 0x88 : 0x87); return true; } return false; }
  if (!strcmp(cmd, "ScrollSpd")) return param == 0;
  return false;
}

// text_compression.compress_strings (una cadena)
static bool CompressString(const BLang *L, const char *s, const int *dval, Buf *out) {
  size_t len = strlen(s), i = 0;
  while (i < len) {
    const char *a = s + i;
    int done = 0;
    for (int k = 0; k < L->n_dict && !done; k++) {
      if (dval[k] < 0) continue;
      size_t dl = strlen(DICT(L, k));
      if (dl && !strncmp(a, DICT(L, k), dl)) {
        int v = dval[k] + L->dict_enc;
        if (v > 255) return false;
        BufU8(out, v); i += dl; done = 1;
      }
    }
    if (done) continue;
    if (*a == '[') {
      const char *e = strchr(a, ']');
      if (!e) return false;
      size_t tl = (size_t)(e - a) + 1;  // incluye corchetes
      int r = -1;
      for (int k = 0; k < L->n_alpha; k++) if (strlen(ALPHA(L, k)) == tl && !strncmp(ALPHA(L, k), a, tl)) r = k;
      if (r >= 0) { BufU8(out, r); i += tl; continue; }
      char cmd[64];
      if (tl - 2 >= sizeof(cmd)) return false;
      memcpy(cmd, a + 1, tl - 2); cmd[tl - 2] = 0;
      bool has = false; int param = 0;
      char *sp = strchr(cmd, ' ');
      if (sp) {
        *sp = 0; has = true;
        char *end; long v = strtol(sp + 1, &end, 10);
        if (end == sp + 1 || *end) return false;
        param = (int)v;
      }
      if (L->new_fmt) {
        if (!NewEncoder(cmd, has, param, out)) return false;
      } else {
        int idx = -1;
        for (int k = 0; k < L->n_cmd; k++) if (!strcmp(CMDN(L, k), cmd)) { idx = k; break; }
        if (idx < 0 || idx >= L->n_len) return false;
        if (L->cmd_len[idx] != (has ? 2 : 1)) return false;
        BufU8(out, idx + 0x67);
        if (has) { if (param < 0 || param > 255) return false; BufU8(out, param); }
      }
      i += tl;
    } else {
      size_t cl = (unsigned char)*a < 0x80 ? 1 : (unsigned char)*a < 0xe0 ? 2 : (unsigned char)*a < 0xf0 ? 3 : 4;
      int r = -1;
      for (int k = 0; k < L->n_alpha; k++) if (strlen(ALPHA(L, k)) == cl && !strncmp(ALPHA(L, k), a, cl)) r = k;
      if (r < 0) return false;
      BufU8(out, r); i += cl;
    }
  }
  return !out->oom;
}

// encode_dictionary: cada entrada del diccionario como indices del alfabeto
static bool EncodeDictionary(const BLang *L, Buf *out) {
  for (int k = 0; k < L->n_dict; k++) {
    const char *a = DICT(L, k);
    while (*a) {
      size_t cl = (unsigned char)*a < 0x80 ? 1 : (unsigned char)*a < 0xe0 ? 2 : (unsigned char)*a < 0xf0 ? 3 : 4;
      int r = -1;
      for (int j = 0; j < L->n_alpha; j++) if (strlen(ALPHA(L, j)) == cl && !strncmp(ALPHA(L, j), a, cl)) r = j;
      if (r < 0) return false;
      BufU8(&out[k], r); a += cl;
    }
  }
  return true;
}

// sprite_sheets.decode_font + encode_font_from_png: los mismos bytes de la ROM (en 'pt' con la tabla de reasignacion)
// Listas de texto del menu de objetos (tiles) de la ROM del idioma: las lee HudTbl() de hud.c como tercera parte del
// bloque de fuente. Formato: 8 veces { u16 palabras, palabras uint16 LE }. Orden: habilidades, guantes, botellas, seta,
// flauta, espejo, arco, objetos. Solo se anade cuando la ROM del idioma es la ROM base (modo un .dat por idioma).
static bool g_font_hud;
static void BuildHudTables(Buf *out) {
  static const struct { uint32_t ea; int words; } kHudTxt[8] = {
    {0x0DF959, 80}, {0x0DF931, 20}, {0x0DF449, 128}, {0x0DF549, 16}, {0x0DF569, 32}, {0x0DF5A9, 16}, {0x0DF5C9, 48}, {0x0DF1C9, 320}};
  for (int i = 0; i < 8; i++) {
    BufU16(out, (unsigned)kHudTxt[i].words);
    for (int w = 0; w < kHudTxt[i].words; w++) BufU16(out, RomWord(kHudTxt[i].ea + w * 2));
  }
}
static void BuildFont(const BLang *L, Buf *font_packed) {
  Buf parts[3] = {{0}, {0}, {0}};
  if (!strcmp(L->id, "pt")) {
    uint8_t rm[121 * 3];
    for (int i = 0; i < 121 * 3; i++) rm[i] = RomByte(0x8EFC09 + i);
    int remap[256];
    for (int i = 0; i < 256; i++) remap[i] = i;
    for (int i = 0; i < 121; i++) {
      int ch = (i & 0xf) | ((i << 1) & 0xe0);
      remap[ch] = rm[i * 3]; remap[ch | 0x10] = rm[i * 3 + 1];
    }
    uint8_t tiles[256 * 16];
    { Buf t = {0}; RomBytes(&t, L->font_addr, 256 * 16); if (t.p) memcpy(tiles, t.p, 4096); free(t.p); }
    for (int i = 0; i < 256; i++) BufPut(&parts[0], tiles + remap[i] * 16, 16);
    for (int j = 0; j < 121; j++) { int w = rm[j * 3 + 2]; BufU8(&parts[1], (w >= 1 && w <= 8) ? w : 8); }
  } else {
    RomBytes(&parts[0], L->font_addr, 256 * 16);
    RomBytes(&parts[1], L->w_addr, L->w_n);
  }
  int np = 2;
  if (g_font_hud) { BuildHudTables(&parts[2]); np = 3; }
  PackArrays(font_packed, parts, np);
  free(parts[0].p); free(parts[1].p); free(parts[2].p);
}

static const uint8_t *g_us_rom;
static size_t g_us_len;
static const BLangRom *g_extra;
static int g_n_extra;

static void PrintDialogue(void) {
  enum { kMaxLangs = 12 };
  static Buf all_langs[kMaxLangs], all_fonts[kMaxLangs], maps[kMaxLangs];
  memset(all_langs, 0, sizeof(all_langs)); memset(all_fonts, 0, sizeof(all_fonts)); memset(maps, 0, sizeof(maps));
  int nl = 0;
  const uint8_t *base_rom = g_rom; size_t base_len = g_rom_len;
  for (int li = 0; li <= g_n_extra && li < kMaxLangs; li++) {
    const BLang *L = li == 0 ? FindLang("us") : FindLang(g_extra[li - 1].lang);
    if (!L) { g_fail = true; break; }
    if (li > 0) { g_rom = g_extra[li - 1].rom; g_rom_len = g_extra[li - 1].len; }
    else if (g_us_rom) { g_rom = g_us_rom; g_rom_len = g_us_len; }
    // dialogos de la ROM de ese idioma
    Buf *texts = calloc(kMaxStrings, sizeof(Buf));
    if (!texts) { g_fail = true; break; }
    int nt = 0;
    bool ok = DecodeStrings(L, texts, &nt);
    int dval[256];
    for (int k = 0; k < L->n_dict && k < 256; k++) {
      dval[k] = k;
      for (int j = 0; j < k; j++) if (!strcmp(DICT(L, j), DICT(L, k))) { dval[k] = -1; break; }
      if (dval[k] >= 0) for (int j = k + 1; j < L->n_dict; j++) if (!strcmp(DICT(L, j), DICT(L, k))) dval[k] = j;
    }
    Buf *dict = calloc(256, sizeof(Buf));
    if (!dict) { free(texts); g_fail = true; break; }
    Buf *cstr = calloc(nt ? nt : 1, sizeof(Buf));
    if (ok && L->n_dict <= 256 && cstr) ok = EncodeDictionary(L, dict);
    else ok = false;
    for (int k = 0; ok && k < nt; k++) ok = CompressString(L, (const char *)texts[k].p, dval, &cstr[k]);
    if (!ok) g_fail = true;
    if (ok) {
      Buf dict_packed = {0}, dlg_packed = {0}, pair[2];
      PackArrays(&dict_packed, dict, L->n_dict);
      PackArrays(&dlg_packed, cstr, nt);
      pair[0] = dict_packed; pair[1] = dlg_packed;
      PackArrays(&all_langs[nl], pair, 2);
      free(dict_packed.p); free(dlg_packed.p);
      g_font_hud = g_gfx_tables && g_rom == base_rom;
      BuildFont(L, &all_fonts[nl]);
      g_font_hud = false;
      Buf m[2] = {{0}, {0}};
      BufStr(&m[0], L->id);
      BufU8(&m[1], li); BufU8(&m[1], li); BufU8(&m[1], (L->new_fmt ? 1 : 0) | (li != 0 ? 2 : 0));
      PackArrays(&maps[nl], m, 2);
      free(m[0].p); free(m[1].p);
      nl++;
    }
    for (int k = 0; k < nt; k++) free(texts[k].p);
    for (int k = 0; k < 256; k++) free(dict[k].p);
    free(dict); free(texts);
    for (int k = 0; k < nt; k++) free(cstr[k].p);
    free(cstr);
    if (g_bad || g_fail) break;
  }
  g_rom = base_rom; g_rom_len = base_len;
  if (!g_fail && !g_bad) {
    PackArrays(NewAsset("kDialogue"), all_langs, nl);
    PackArrays(NewAsset("kDialogueFont"), all_fonts, nl);
    PackArrays(NewAsset("kDialogueMap"), maps, nl);
  }
  for (int k = 0; k < kMaxLangs; k++) { free(all_langs[k].p); free(all_fonts[k].p); free(maps[k].p); }
}

static void PrintDungeonMap(void) {
  static const int kSizes[14] = {75, 125, 50, 75, 175, 75, 50, 75, 50, 200, 150, 75, 100, 200};
  Buf r[14], r2[14];
  memset(r, 0, sizeof(r));
  memset(r2, 0, sizeof(r2));
  for (int i = 0; i < 14; i++) {
    RomBytes(&r[i], 0xa0000 + RomWord(0x8AF605 + i * 2), kSizes[i]);
    int nz = 0;
    for (size_t k = 0; k < r[i].n; k++) if (r[i].p[k] != 0xf) nz++;
    RomBytes(&r2[i], 0xa0000 + RomWord(0x8AFBE4 + i * 2), nz);
  }
  PackArrays(NewAsset("kDungMap_FloorLayout"), r, 14);
  PackArrays(NewAsset("kDungMap_Tiles"), r2, 14);
  for (int i = 0; i < 14; i++) { free(r[i].p); free(r2[i].p); }
}

// Con la ROM de otro idioma los tilemaps de los menus pueden estar en otro sitio: su direccion se lee de la tabla de
// la propia ROM (00937D: 9 bajos, 9 altos, 9 bancos; los casos 3,5,6,7,8,9 del NMI). Con la americana da kSrcs.
static uint32_t TmPtr(int i) {
  static const int kCase[6] = {3, 5, 6, 7, 8, 9};
  int o = kCase[i] - 3;
  return RomByte(0x00937D + o) | ((uint32_t)RomByte(0x00937D + 9 + o) << 8) | ((uint32_t)RomByte(0x00937D + 18 + o) << 16);
}
static void PrintTilemaps(void) {
  static const uint32_t kSrcs[6] = {0xcdd6d, 0xce7bf, 0xce2a8, 0xce63c, 0xce456, 0xeda9c};
  static const char *const kNames[6] = {"kBgTilemap_0", "kBgTilemap_1", "kBgTilemap_2", "kBgTilemap_3", "kBgTilemap_4", "kBgTilemap_5"};
  for (int i = 0; i < 6; i++) {
    uint32_t src = g_gfx_tables ? TmPtr(i) : kSrcs[i];
    uint32_t p = src, p0 = p;
    while (!(RomByte(p) & 0x80)) {
      bool memset_ = (RomByte(p + 2) & 0x40) != 0;
      unsigned len = ((RomByte(p + 2) * 256 + RomByte(p + 3)) & 0x3fff) + 1;
      p += 4;
      p += memset_ ? 2 : len;
      if (g_bad) break;
    }
    RomBytes(NewAsset(kNames[i]), src, p - p0 + 1);
  }
}

// ---------------------------------------------------------------- mazmorras: salas, entradas, sprites, secretos
// En zelda3 el script extrae la ROM a archivos YAML y luego los vuelve a empaquetar. Aqui se hace de una vez; donde el
// viaje de ida y vuelta cambia algun byte (normaliza), se hace igual para que el resultado sea identico.
static inline int8_t RomI8(uint32_t ea) { return (int8_t)RomByte(ea); }

// Una capa de objetos de sala. Escribe en dst; devuelve false si el flujo esta danado.
// doors_mode: 0 = sin puertas (capas por defecto y overlay), 1 = capas 1 y 2 (la marca de puertas solo si hay puertas),
// 2 = capa 3 (siempre con marca de puertas). *door_off recibe la posicion de las puertas (capa 3).
static bool PrintLayer(uint32_t *pp, Buf *dst, int doors_mode, unsigned *door_off) {
  uint32_t p = *pp;
  uint8_t doors[512][2];
  int nd = 0;
  bool has_doors = false;
  for (;;) {
    if (g_bad || dst->oom) return false;
    unsigned p0 = RomByte(p), p1 = RomByte(p + 1), p2 = RomByte(p + 2);
    unsigned A = p0 | p1 << 8;
    if (A == 0xffff) { p += 2; break; }
    if (A == 0xfff0) {
      p += 2;
      has_doors = true;
      for (;;) {
        unsigned d0 = RomByte(p), d1 = RomByte(p + 1);
        if ((d0 | d1 << 8) == 0xffff) { p += 2; break; }
        if (g_bad || nd >= 512) return false;
        doors[nd][0] = (uint8_t)(d0 & 0xf3);  // dir | pos << 4: se pierden los bits 2 y 3
        doors[nd][1] = (uint8_t)d1;
        nd++;
        p += 2;
      }
      break;
    }
    BufU8(dst, p0); BufU8(dst, p1); BufU8(dst, p2);
    p += 3;
  }
  if (doors_mode == 0 && has_doors) return false;
  if (doors_mode == 2 || (doors_mode == 1 && nd > 0)) {
    BufU8(dst, 0xf0); BufU8(dst, 0xff);
    if (door_off) *door_off = (unsigned)dst->n;
    for (int i = 0; i < nd; i++) { BufU8(dst, doors[i][0]); BufU8(dst, doors[i][1]); }
  }
  BufU8(dst, 0xff); BufU8(dst, 0xff);
  *pp = p;
  return true;
}

// kTagNames tiene dos entradas "Crash" (30 y 31): al volver de nombre a numero siempre sale 31.
static unsigned TagCanon(unsigned i) { return i == 30 ? 31 : i; }

// append_scan_bytes: pega "little" al final de "big" aprovechando que ya termine con parte de el
static unsigned AppendScan(Buf *big, const uint8_t *little, int len) {
  for (int n = len; n >= 0; n--) {
    if (n == 0 || (big->n >= (size_t)n && memcmp(big->p + big->n - n, little, n) == 0)) {
      unsigned off = (unsigned)(big->n - n);
      BufPut(big, little + n, len - n);
      return off;
    }
  }
  return 0;
}

static void PutU16Arr(const char *name, const unsigned *v, int n) {
  Buf *b = NewAsset(name);
  for (int i = 0; i < n; i++) BufU16(b, v[i]);
}
static void PutU8Arr(const char *name, const unsigned *v, int n) {
  Buf *b = NewAsset(name);
  for (int i = 0; i < n; i++) BufU8(b, v[i]);
}

static void PrintEntranceInfo(int set, const char *const names[16]) {
  // names: rooms, relativeCoords, scrollX, scrollY, playerX, playerY, cameraX, cameraY, blockset, floor, palace,
  //        doorwayOrientation, startingBg, quadrant1, quadrant2, doorSettings, entrance, musicTrack
  static const uint32_t kRooms[2] = {0x82C813, 0x82DB6E}, kSe[2] = {0x82C91D, 0x82DB7C};
  static const uint32_t kScrX[2] = {0x82CD45, 0x82DBB4}, kScrY[2] = {0x82CE4F, 0x82DBC2};
  static const uint32_t kPlY[2] = {0x82CF59, 0x82DBD0}, kPlX[2] = {0x82D063, 0x82DBDE};
  static const uint32_t kCamY[2] = {0x82D16D, 0x82DBEC}, kCamX[2] = {0x82D277, 0x82DBFA};
  static const uint32_t kBlk[2] = {0x82D381, 0x82DC08}, kFloor[2] = {0x82D406, 0x82DC0F};
  static const uint32_t kPal[2] = {0x82D48B, 0x82DC16}, kPlane[2] = {0x82D595, 0x82DC1D};
  static const uint32_t kQ1[2] = {0x82D61a, 0x82DC24}, kQ2[2] = {0x82D69F, 0x82DC2B};
  static const uint32_t kDoor[2] = {0x82D724, 0x82DC32};
  int n = set == 0 ? 133 : 7;
  unsigned v[133 * 8];
#define LOOP for (int i = 0; i < n; i++)
  LOOP { v[i] = RomWord(kRooms[set] + i * 2); } PutU16Arr(names[0], v, n);
  { Buf *b = NewAsset(names[1]); LOOP for (int j = 0; j < 8; j++) BufU8(b, RomByte(kSe[set] + i * 8 + j)); }
  LOOP { v[i] = RomWord(kScrX[set] + i * 2); } PutU16Arr(names[2], v, n);
  LOOP { v[i] = RomWord(kScrY[set] + i * 2); } PutU16Arr(names[3], v, n);
  LOOP { v[i] = RomWord(kPlX[set] + i * 2); } PutU16Arr(names[4], v, n);
  LOOP { v[i] = RomWord(kPlY[set] + i * 2); } PutU16Arr(names[5], v, n);
  LOOP { v[i] = RomWord(kCamX[set] + i * 2); } PutU16Arr(names[6], v, n);
  LOOP { v[i] = RomWord(kCamY[set] + i * 2); } PutU16Arr(names[7], v, n);
  LOOP { v[i] = RomByte(kBlk[set] + i); } PutU8Arr(names[8], v, n);
  LOOP { v[i] = RomByte(kFloor[set] + i); } PutU8Arr(names[9], v, n);
  LOOP {  // palace: el numero del palacio vuelve a calcularse (-1 para "ninguno")
    int idx = ((int)RomI8(kPal[set] + i) + 2) >> 1;
    v[i] = (uint8_t)(idx == 0 ? -1 : (idx - 1) * 2);
  }
  PutU8Arr(names[10], v, n);
  LOOP { v[i] = set == 0 ? RomByte(0x82D510 + i) : 0; } PutU8Arr(names[11], v, n);
  LOOP { v[i] = RomByte(kPlane[set] + i); } PutU8Arr(names[12], v, n);
  LOOP { v[i] = (RomByte(kQ1[set] + i) & 0x20 ? 0x20 : 0) + (RomByte(kQ1[set] + i) & 2 ? 2 : 0); } PutU8Arr(names[13], v, n);
  LOOP { v[i] = RomByte(kQ2[set] + i); } PutU8Arr(names[14], v, n);
  LOOP {  // puerta de salida de la casa: se pierden los bits 14 y 0
    unsigned x = RomWord(kDoor[set] + i * 2);
    v[i] = (x == 0 || x == 0xffff) ? x : (x & (0x8000 | 0x7e | 0x3f80));
  }
  PutU16Arr(names[15], v, n);
}

static void PrintDungeonRooms(void) {
  Buf data = {0}, headers = {0}, chests = {0};
  unsigned offsets[320], door_offsets[320], header_offsets[320], tele[320];
  unsigned pits[64];
  int npits = 0;
  unsigned pitset[57];
  for (int i = 0; i < 57; i++) pitset[i] = RomWord(0x80990C + i * 2);

  for (int i = 0; i < 320; i++) {
    uint32_t pa = 0x1f8000 + i * 3;
    uint32_t room_addr = RomByte(pa) | RomByte(pa + 1) << 8 | RomByte(pa + 2) << 16;
    uint32_t hp = 0x40000 | RomWord(0x4f502 + i * 2);
    if (hp == 0x4FFEF) hp = 0x82EDC5;

    for (int k = 0; k < 57; k++)
      if (pitset[k] == (unsigned)i) { pits[npits++] = i; break; }

    offsets[i] = (unsigned)data.n;
    BufU8(&data, RomByte(room_addr));
    BufU8(&data, RomByte(room_addr + 1));
    uint32_t p = room_addr + 2;
    if (!PrintLayer(&p, &data, 1, NULL)) g_fail = true;
    if (!PrintLayer(&p, &data, 1, NULL)) g_fail = true;
    unsigned dof = 0;
    if (!PrintLayer(&p, &data, 2, &dof)) g_fail = true;
    door_offsets[i] = dof;

    unsigned flags = RomByte(hp), p7 = RomByte(hp + 7), p8 = RomByte(hp + 8);
    uint8_t hdr[14] = {
      (uint8_t)(flags & 0xfd), RomByte(hp + 1), RomByte(hp + 2), RomByte(hp + 3), RomByte(hp + 4),
      (uint8_t)TagCanon(RomByte(hp + 5)), (uint8_t)TagCanon(RomByte(hp + 6)), (uint8_t)p7, (uint8_t)(p8 & 3),
      RomByte(hp + 9), RomByte(hp + 10), RomByte(hp + 11), RomByte(hp + 12), RomByte(hp + 13) };
    header_offsets[i] = AppendScan(&headers, hdr, 14);
    tele[i] = RomWord(0x87F61D + i * 2);

    for (int k = 0; k < 168; k++) {  // cofres: se reagrupan por sala
      unsigned room = RomWord(0x81e96e + k * 3);
      if ((room & 0x7fff) == (unsigned)i) {
        BufU8(&chests, i & 0xff);
        BufU8(&chests, (i >> 8) | ((room & 0x8000) ? 0x80 : 0));
        BufU8(&chests, RomByte(0x81e96e + k * 3 + 2));
      }
    }
  }
  { Buf *b = NewAsset("kDungeonRoom"); BufPut(b, data.p, data.n); }
  PutU16Arr("kDungeonRoomOffs", offsets, 320);
  PutU16Arr("kDungeonRoomDoorOffs", door_offsets, 320);
  { Buf *b = NewAsset("kDungeonRoomHeaders"); BufPut(b, headers.p, headers.n); }
  PutU16Arr("kDungeonRoomHeadersOffs", header_offsets, 320);
  { Buf *b = NewAsset("kDungeonRoomChests"); BufPut(b, chests.p, chests.n); }
  PutU16Arr("kDungeonRoomTeleMsg", tele, 320);
  PutU16Arr("kDungeonPitsHurtPlayer", pits, npits);
  free(data.p); free(headers.p); free(chests.p);

  static const char *const kE[16] = {"kEntranceData_rooms", "kEntranceData_relativeCoords", "kEntranceData_scrollX",
    "kEntranceData_scrollY", "kEntranceData_playerX", "kEntranceData_playerY", "kEntranceData_cameraX",
    "kEntranceData_cameraY", "kEntranceData_blockset", "kEntranceData_floor", "kEntranceData_palace",
    "kEntranceData_doorwayOrientation", "kEntranceData_startingBg", "kEntranceData_quadrant1",
    "kEntranceData_quadrant2", "kEntranceData_doorSettings"};
  static const char *const kS[16] = {"kStartingPoint_rooms", "kStartingPoint_relativeCoords", "kStartingPoint_scrollX",
    "kStartingPoint_scrollY", "kStartingPoint_playerX", "kStartingPoint_playerY", "kStartingPoint_cameraX",
    "kStartingPoint_cameraY", "kStartingPoint_blockset", "kStartingPoint_floor", "kStartingPoint_palace",
    "kStartingPoint_doorwayOrientation", "kStartingPoint_startingBg", "kStartingPoint_quadrant1",
    "kStartingPoint_quadrant2", "kStartingPoint_doorSettings"};
  // las 16 primeras columnas de cada juego; "entrance" (solo puntos de inicio) y "musicTrack" van al final
  for (int set = 0; set < 2; set++) {
    PrintEntranceInfo(set, set == 0 ? kE : kS);
    int n = set == 0 ? 133 : 7;
    unsigned v[133];
    if (set == 1) {
      for (int i = 0; i < n; i++) v[i] = RomWord(0x82DC40 + i * 2) & 0xff;
      PutU8Arr("kStartingPoint_entrance", v, n);
    }
    for (int i = 0; i < n; i++) v[i] = RomByte((set == 0 ? 0x82D82E : 0x82DC4E) + i);
    PutU8Arr(set == 0 ? "kEntranceData_musicTrack" : "kStartingPoint_musicTrack", v, n);
  }

  Buf d = {0};
  unsigned off8[8], off19[19];
  for (int i = 0; i < 8; i++) {
    off8[i] = (unsigned)d.n;
    uint32_t pa = 0x84EF2F + i * 3, a = RomByte(pa) | RomByte(pa + 1) << 8 | RomByte(pa + 2) << 16;
    if (!PrintLayer(&a, &d, 0, NULL)) g_fail = true;
  }
  { Buf *b = NewAsset("kDungeonRoomDefault"); BufPut(b, d.p, d.n); }
  PutU16Arr("kDungeonRoomDefaultOffs", off8, 8);
  free(d.p);
  memset(&d, 0, sizeof(d));
  for (int i = 0; i < 19; i++) {
    off19[i] = (unsigned)d.n;
    uint32_t pa = 0x84ECC0 + i * 3, a = RomByte(pa) | RomByte(pa + 1) << 8 | RomByte(pa + 2) << 16;
    if (!PrintLayer(&a, &d, 0, NULL)) g_fail = true;
  }
  { Buf *b = NewAsset("kDungeonRoomOverlay"); BufPut(b, d.p, d.n); }
  PutU16Arr("kDungeonRoomOverlayOffs", off19, 19);
  free(d.p);

  // secretos
  Buf sec = {0};
  for (int i = 0; i < 640; i++) BufU8(&sec, 0);
  bool has[320];
  for (int i = 0; i < 320; i++) {
    uint32_t ea = 0x810000 | RomWord(0x81db69 + i * 2);
    has[i] = RomWord(ea) != 0xffff;
    if (!has[i]) continue;
    sec.p[i * 2] = (uint8_t)(sec.n & 0xff);
    sec.p[i * 2 + 1] = (uint8_t)(sec.n >> 8);
    while (RomWord(ea) != 0xffff) {
      if (g_bad) break;
      BufU16(&sec, RomWord(ea));
      BufU8(&sec, RomByte(ea + 2));
      ea += 3;
    }
    BufU8(&sec, 0xff); BufU8(&sec, 0xff);
  }
  for (int i = 0; i < 320; i++)
    if (!has[i]) { unsigned l = (unsigned)sec.n - 2; sec.p[i * 2] = (uint8_t)l; sec.p[i * 2 + 1] = (uint8_t)(l >> 8); }
  { Buf *b = NewAsset("kDungeonSecrets"); BufPut(b, sec.p, sec.n); }
  free(sec.p);

  RomWords(NewAsset("kDungAttrsForTile_Offs"), 0x8e9000, 21);
  RomBytes(NewAsset("kDungAttrsForTile"), 0x8e902a, 1024);
  RomWords(NewAsset("kMovableBlockDataInit"), 0x84f1de, 198);
  RomWords(NewAsset("kTorchDataInit"), 0x84F36A, 144);
  RomWords(NewAsset("kTorchDataJunk"), 0x84F48a, 48);
}

static void PrintDungeonSprites(void) {
  Buf data = {0};
  unsigned offsets[320];
  BufU8(&data, 0); BufU8(&data, 0xff);
  for (int i = 0; i < 320; i++) {
    uint32_t ea = 0x890000 + RomWord(0x89D62E + i * 2);
    unsigned sort = RomByte(ea);
    ea++;
    Buf t = {0};
    int ns = 0, drops = 0;
    unsigned last_drop = 0;
    bool have_last = false;
    for (;;) {
      if (g_bad || t.oom) break;
      unsigned y = RomByte(ea), x = RomByte(ea + 1), ty = RomByte(ea + 2);
      if (y == 0xff) break;
      if (ty == 0xe4 && (y == 0xfe || y == 0xfd)) {
        if (have_last) { drops++; last_drop = y; }
        ea += 3;
        continue;
      }
      if (have_last && drops == 1) { BufU8(&t, last_drop); BufU8(&t, 0); BufU8(&t, 0xe4); }  // un solo "drop" por sprite
      drops = 0;
      if (ty != 0xe4 && x >= 0xe0) {
        BufU8(&t, (y & 0x80) | (y & 0x1f)); BufU8(&t, (x & 0x1f) | 0xe0); BufU8(&t, ty);
      } else {
        BufU8(&t, y); BufU8(&t, x); BufU8(&t, ty);
      }
      ns++;
      have_last = true;
      ea += 3;
    }
    if (have_last && drops == 1) { BufU8(&t, last_drop); BufU8(&t, 0); BufU8(&t, 0xe4); }
    if (ns == 0 && sort == 0) { offsets[i] = 0; free(t.p); continue; }
    offsets[i] = (unsigned)data.n;
    BufU8(&data, sort);
    BufPut(&data, t.p, t.n);
    BufU8(&data, 0xff);
    free(t.p);
  }
  { Buf *b = NewAsset("kDungeonSprites"); BufPut(b, data.p, data.n); }
  PutU16Arr("kDungeonSpriteOffs", offsets, 320);
  free(data.p);
}



// ---------------------------------------------------------------- mapa del mundo (overworld)
static void PrintOverworld(void) {  // mapas comprimidos: las 160 pantallas, parte alta y parte baja
  for (int pass = 0; pass < 2; pass++) {
    Buf arr[160];
    memset(arr, 0, sizeof(arr));
    uint32_t base = pass == 0 ? 0x82F94D : 0x82FB2D;
    for (int i = 0; i < 160; i++) {
      uint32_t a = RomByte(base + i * 3) | RomByte(base + i * 3 + 1) << 8 | RomByte(base + i * 3 + 2) << 16;
      Buf tmp = {0};
      size_t cl = 0;
      if (!Decomp(a, true, &tmp, &cl)) g_fail = true;
      free(tmp.p);
      RomBytes(&arr[i], a, cl);
    }
    PackArrays(NewAsset(pass == 0 ? "kOverworld_Hibytes_Comp" : "kOverworld_Lobytes_Comp"), arr, 160);
    for (int i = 0; i < 160; i++) free(arr[i].p);
  }
}

// Tablas del mundo. En el original se vuelcan a un YAML por pantalla "cabeza" y se reconstruyen. Solo cuentan las pantallas
// cabeza (las que ocupan el primer cuadro de un area grande); los demas cuadros de un area grande reciben el mismo valor
// (awrite: key, key+1, key+8, key+9). Lo que se lee de la ROM vuelve igual salvo donde se comenta.
#define NONE INT32_MIN
static int g_small[192];
static bool g_head[160];

static void Aw(int *arr, int n, int area, int key, int val) {
  if (key < 0 || key >= n) { g_fail = true; return; }
  arr[key] = val;
  if (area < 128 && !g_small[area]) {
    if (key + 9 >= n) { g_fail = true; return; }
    arr[key + 1] = arr[key + 8] = arr[key + 9] = val;
  }
}
static void FillNone(int *a, int n) { for (int i = 0; i < n; i++) a[i] = NONE; }
static void Emit(const char *name, const int *a, int n, int bytes) {  // bytes: 1 o 2 (complemento a dos)
  Buf *b = NewAsset(name);
  for (int i = 0; i < n; i++) {
    if (a[i] == NONE) { g_fail = true; return; }
    if (bytes == 1) BufU8(b, a[i] & 0xff); else BufU16(b, a[i] & 0xffff);
  }
}
static int OwInt8(uint32_t ea) { int v = RomByte(ea); return v >= 128 ? v - 256 : v; }
static int OwInt16(uint32_t ea) { int v = RomWord(ea); return v >= 32768 ? v - 65536 : v; }

typedef struct { int id, pos, area; } Hole;
static int HoleCmp(const void *a, const void *b) {
  const Hole *x = a, *y = b;
  if (x->id != y->id) return x->id < y->id ? -1 : 1;
  if (x->pos != y->pos) return x->pos < y->pos ? -1 : 1;
  return x->area < y->area ? -1 : x->area > y->area;
}

static void PrintOverworldTables(void) {
  static int aux[128], bgpal[136], sign[128], mus[256], mus2[96];
  static int b_scr[17], b_lo[17], b_sx[17], b_sy[17], b_px[17], b_py[17], b_cx[17], b_cy[17], b_u1[17], b_u3[17], whirl[8];
  static int e_area[129], e_pos[129], e_id[129];
  static int f_area[19], f_pos[19], f_ent[19];
  static int x_scr[79], x_room[79], x_lo[79], x_sx[79], x_sy[79], x_px[79], x_py[79], x_cx[79], x_cy[79], x_nd[79], x_fd[79], x_u1[79], x_u3[79];
  static int sp[14][16];  // top,bottom,left,right,tab4..7,leftedge,dir,sprgfx,auxgfx,palbg,palspr
  static int s_off[128], o_off[432], o_gfx[256], o_pal[256];
  memset(g_small, 0, sizeof(g_small));
  FillNone(aux, 128); FillNone(bgpal, 136); FillNone(sign, 128); FillNone(mus, 256); FillNone(mus2, 96);
  FillNone(b_scr, 17); FillNone(b_lo, 17); FillNone(b_sx, 17); FillNone(b_sy, 17); FillNone(b_px, 17); FillNone(b_py, 17);
  FillNone(b_cx, 17); FillNone(b_cy, 17); FillNone(b_u1, 17); FillNone(b_u3, 17); FillNone(whirl, 8);
  FillNone(e_area, 129); FillNone(e_pos, 129); FillNone(e_id, 129);
  FillNone(f_area, 19); FillNone(f_pos, 19); FillNone(f_ent, 19);
  FillNone(x_scr, 79); FillNone(x_room, 79); FillNone(x_lo, 79); FillNone(x_sx, 79); FillNone(x_sy, 79); FillNone(x_px, 79);
  FillNone(x_py, 79); FillNone(x_cx, 79); FillNone(x_cy, 79); FillNone(x_u1, 79); FillNone(x_u3, 79);
  for (int i = 0; i < 79; i++) x_nd[i] = x_fd[i] = 0;
  memset(sp, 0, sizeof(sp));
  FillNone(s_off, 128);
  for (int i = 0; i < 432; i++) o_off[i] = 0;
  FillNone(o_gfx, 256); FillNone(o_pal, 256);

  for (int i = 0; i < 160; i++) g_head[i] = i >= 128 || RomByte(0x82A5EC + (i & 63)) == (unsigned)(i & 63);

  for (int i = 0; i < 160; i++) {
    if (!g_head[i]) continue;
    g_small[i] = RomByte(0x82F88D + i) != 0;
    if (i < 128) Aw(aux, 128, i, i, RomByte(0x80FC9C + i));
    if (i < 136) Aw(bgpal, 136, i, i, RomByte(0x80FD1C + i));
    if (i < 128) Aw(sign, 128, i, i, RomWord(0x87F51D + i * 2));
    if (i < 64) { for (int k = 0; k < 4; k++) Aw(mus, 256, i, i + 64 * k, RomByte(0x82C303 + i + 64 * k)); }
    else Aw(mus2, 96, i, i - 64, RomByte(0x82C403 + i - 64));
  }

  // viajes en pajaro (0-8) y remolinos (9-16): los remolinos se numeran en el orden en que salen al recorrer las pantallas
  int nwhirl = 0;
  for (int a = 0; a < 160; a++) {
    if (!g_head[a]) continue;
    for (int j = 0; j < 17; j++) {
      if (RomWord(0x82EAE5 + j * 2) != (unsigned)a) continue;
      int o = j;
      if (j >= 9) {
        if (nwhirl >= 8) { g_fail = true; return; }
        whirl[nwhirl] = RomWord(0x82ECF8 + (j - 9) * 2);
        o = nwhirl + 9;
        nwhirl++;
      }
      b_scr[o] = a;
      b_lo[o] = RomWord(0x82EB07 + j * 2) & 0x1FFE;
      b_sy[o] = RomWord(0x82EB29 + j * 2); b_sx[o] = RomWord(0x82EB4B + j * 2);
      b_py[o] = RomWord(0x82EB6D + j * 2); b_px[o] = RomWord(0x82EB8F + j * 2);
      b_cy[o] = RomWord(0x82EBB1 + j * 2); b_cx[o] = RomWord(0x82EBD3 + j * 2);
      b_u1[o] = OwInt8(0x82EBF5 + j * 2);  // (el original lee de 2 en 2)
      b_u3[o] = OwInt8(0x82EC17 + j * 2);
    }
  }

  // entradas del mundo
  for (int a = 0; a < 160; a++) {
    if (!g_head[a]) continue;
    for (int j = 0; j < 129; j++) {
      if (RomWord(0x9BB96F + j * 2) != (unsigned)a) continue;
      e_area[j] = a;
      e_pos[j] = RomWord(0x9BBA71 + j * 2) & 0x1FFE;
      e_id[j] = RomByte(0x9BBB73 + j);
    }
  }

  // agujeros: se ordenan por (entrada, posicion, area); la posicion pierde el desplazamiento de 8 filas y vuelve a sumarse
  {
    Hole holes[19];
    int nh = 0;
    for (int a = 0; a < 160; a++) {
      if (!g_head[a]) continue;
      for (int k = 0; k < 19; k++) {
        if (RomWord(0x9BB826 + k * 2) != (unsigned)a) continue;
        int pos = (int)RomWord(0x9BB800 + k * 2) + 0x400;
        int x = (pos >> 1) & 0x3f, y = (pos >> 7) & 0x3f;
        holes[nh].id = RomByte(0x9BB84C + k);
        holes[nh].pos = x << 1 | ((y - 8) & 0x3f) << 7;
        holes[nh].area = a;
        nh++;
      }
    }
    qsort(holes, nh, sizeof(Hole), HoleCmp);
    if (nh > 19) { g_fail = true; return; }
    for (int i = 0; i < nh; i++) { f_area[i] = holes[i].area; f_pos[i] = holes[i].pos; f_ent[i] = holes[i].id; }
  }

  // salidas (79) y salidas especiales (16)
  for (int a = 0; a < 160; a++) {
    if (!g_head[a]) continue;
    for (int j = 0; j < 79; j++) {
      if (RomByte(0x82DE28 + j) != (unsigned)a) continue;
      int room = RomWord(0x82dd8a + j * 2);
      x_scr[j] = a; x_room[j] = room;
      x_lo[j] = RomWord(0x82DE77 + j * 2) & 0x1FFE;
      x_sy[j] = RomWord(0x82DF15 + j * 2); x_sx[j] = RomWord(0x82DFB3 + j * 2);
      x_py[j] = RomWord(0x82E051 + j * 2); x_px[j] = RomWord(0x82E0EF + j * 2);
      x_cy[j] = RomWord(0x82E18D + j * 2); x_cx[j] = RomWord(0x82E22B + j * 2);
      x_u1[j] = OwInt8(0x82E2C9 + j); x_u3[j] = OwInt8(0x82E318 + j);
      unsigned nd = RomWord(0x82E367 + j * 2), fd = RomWord(0x82E405 + j * 2);
      if (nd != 0) { if (fd != 0) { g_fail = true; return; } x_nd[j] = nd & 0xBFFE; }  // de la puerta solo se conservan 14 bits
      else if (fd != 0) x_fd[j] = fd & 0xBFFE;
      if (room >= 0x180 && room < 0x190) {
        int r = room - 0x180;
        sp[0][r] = RomWord(0x82e6e1 + r * 2); sp[1][r] = RomWord(0x82e701 + r * 2);
        sp[2][r] = RomWord(0x82e721 + r * 2); sp[3][r] = RomWord(0x82e741 + r * 2);
        sp[4][r] = OwInt16(0x82e761 + r * 2); sp[6][r] = OwInt16(0x82e781 + r * 2);  // unk4 y unk6
        sp[5][r] = OwInt16(0x82e7a1 + r * 2); sp[7][r] = OwInt16(0x82e7c1 + r * 2);  // unk5 y unk7
        sp[8][r] = RomWord(0x82E7E1 + r * 2);
        sp[9][r] = RomByte(0x82E801 + r) & 0xfe;
        sp[10][r] = RomByte(0x82E811 + r); sp[11][r] = RomByte(0x82E821 + r);
        sp[12][r] = RomByte(0x82E831 + r); sp[13][r] = RomByte(0x82E841 + r);
      }
    }
  }

  // objetos escondidos del mundo
  Buf secrets = {0};
  for (int a = 0; a < 128; a++) {
    if (!g_head[a]) continue;
    uint32_t ea = 0x9b0000 | RomWord(0x9BC2F9 + a * 2);
    if (RomWord(ea) == 0xffff) continue;
    Aw(s_off, 128, a, a, (int)secrets.n);
    for (int guard = 0; RomWord(ea) != 0xffff; guard++) {
      if (guard > 1000 || g_bad || (RomWord(ea) & 1)) { g_fail = true; return; }
      BufU16(&secrets, RomWord(ea));
      BufU8(&secrets, RomByte(ea + 2));
      ea += 3;
    }
    BufU8(&secrets, 0xff); BufU8(&secrets, 0xff);
  }
  for (int i = 0; i < 128; i++) if (s_off[i] == NONE) s_off[i] = (int)secrets.n - 2;

  // sprites del mundo
  Buf sprites = {0};
  BufU8(&sprites, 0xff);
  static const struct { int start, end; uint32_t base; int stages[2]; int infostage; } kRanges[4] = {
    {0, 64, 0x89C881, {0, -1}, 0}, {0, 64, 0x89C901, {1, -1}, 1}, {0, 64, 0x89CA21, {2, -1}, 2}, {64, 144, 0x89CA21, {1, 2}, 3}};
  for (int r = 0; r < 4; r++) {
    for (int a = kRanges[r].start; a < kRanges[r].end; a++) {
      if (!g_head[a]) continue;
      if (a < 128) {
        int st = kRanges[r].infostage;
        Aw(o_gfx, 256, a, (a & 63) + st * 64, RomByte(0x80FA41 + (a & 63) + st * 64));
        Aw(o_pal, 256, a, (a & 63) + st * 64, RomByte(0x80FB41 + (a & 63) + st * 64));
      }
      uint32_t ea = 0x890000 + RomWord(kRanges[r].base + a * 2);
      if (RomByte(ea) == 0xff) continue;
      for (int k = 0; k < 2; k++)
        if (kRanges[r].stages[k] >= 0) o_off[kRanges[r].stages[k] * 144 + a] = (int)sprites.n;
      for (int guard = 0; RomByte(ea) != 0xff; guard++) {
        if (guard > 500 || g_bad) { g_fail = true; return; }
        BufU8(&sprites, RomByte(ea)); BufU8(&sprites, RomByte(ea + 1)); BufU8(&sprites, RomByte(ea + 2));
        ea += 3;
      }
      BufU8(&sprites, 0xff);
    }
  }

  // ---- escritura de los assets, en el orden del original
  Emit("kOverworldMapIsSmall", g_small, 192, 1);
  Emit("kOverworldAuxTileThemeIndexes", aux, 128, 1);
  Emit("kOverworldBgPalettes", bgpal, 136, 1);
  Emit("kOverworld_SignText", sign, 128, 2);
  Emit("kOwMusicSets", mus, 256, 1);
  Emit("kOwMusicSets2", mus2, 96, 1);
  Emit("kBirdTravel_ScreenIndex", b_scr, 17, 2); Emit("kBirdTravel_Map16LoadSrcOff", b_lo, 17, 2);
  Emit("kBirdTravel_ScrollX", b_sx, 17, 2); Emit("kBirdTravel_ScrollY", b_sy, 17, 2);
  Emit("kBirdTravel_LinkXCoord", b_px, 17, 2); Emit("kBirdTravel_LinkYCoord", b_py, 17, 2);
  Emit("kBirdTravel_CameraXScroll", b_cx, 17, 2); Emit("kBirdTravel_CameraYScroll", b_cy, 17, 2);
  Emit("kBirdTravel_Unk1", b_u1, 17, 1); Emit("kBirdTravel_Unk3", b_u3, 17, 1);
  Emit("kWhirlpoolAreas", whirl, 8, 2);
  Emit("kOverworld_Entrance_Area", e_area, 129, 2); Emit("kOverworld_Entrance_Pos", e_pos, 129, 2);
  Emit("kOverworld_Entrance_Id", e_id, 129, 1);
  Emit("kFallHole_Area", f_area, 19, 2); Emit("kFallHole_Pos", f_pos, 19, 2); Emit("kFallHole_Entrances", f_ent, 19, 1);
  Emit("kExitData_ScreenIndex", x_scr, 79, 1); Emit("kExitDataRooms", x_room, 79, 2);
  Emit("kExitData_Map16LoadSrcOff", x_lo, 79, 2);
  Emit("kExitData_ScrollX", x_sx, 79, 2); Emit("kExitData_ScrollY", x_sy, 79, 2);
  Emit("kExitData_XCoord", x_px, 79, 2); Emit("kExitData_YCoord", x_py, 79, 2);
  Emit("kExitData_CameraXScroll", x_cx, 79, 2); Emit("kExitData_CameraYScroll", x_cy, 79, 2);
  Emit("kExitData_NormalDoor", x_nd, 79, 2); Emit("kExitData_FancyDoor", x_fd, 79, 2);
  Emit("kExitData_Unk1", x_u1, 79, 1); Emit("kExitData_Unk3", x_u3, 79, 1);
  Emit("kSpExit_Top", sp[0], 16, 2); Emit("kSpExit_Bottom", sp[1], 16, 2);
  Emit("kSpExit_Left", sp[2], 16, 2); Emit("kSpExit_Right", sp[3], 16, 2);
  Emit("kSpExit_Tab4", sp[4], 16, 2); Emit("kSpExit_Tab5", sp[5], 16, 2);
  Emit("kSpExit_Tab6", sp[6], 16, 2); Emit("kSpExit_Tab7", sp[7], 16, 2);
  Emit("kSpExit_LeftEdgeOfMap", sp[8], 16, 2);
  Emit("kSpExit_Dir", sp[9], 16, 1); Emit("kSpExit_SprGfx", sp[10], 16, 1); Emit("kSpExit_AuxGfx", sp[11], 16, 1);
  Emit("kSpExit_PalBg", sp[12], 16, 1); Emit("kSpExit_PalSpr", sp[13], 16, 1);
  Emit("kOverworldSecrets_Offs", s_off, 128, 2);
  { Buf *b = NewAsset("kOverworldSecrets"); BufPut(b, secrets.p, secrets.n); }
  Emit("kOverworldSpriteOffs", o_off, 432, 2);
  { Buf *b = NewAsset("kOverworldSprites"); BufPut(b, sprites.p, sprites.n); }
  Emit("kOverworldSpriteGfx", o_gfx, 256, 1);
  Emit("kOverworldSpritePalettes", o_pal, 256, 1);
  free(secrets.p); free(sprites.p);
  RomBytes(NewAsset("kMap8DataToTileAttr"), 0x8E9459, 512);
  RomBytes(NewAsset("kSomeTileAttr"), 0x9bf110, 3824);
}

// ---------------------------------------------------------------- escritura del .dat
static int WriteDat(Buf *out) {
  Buf key = {0};
  for (int i = 0; i < g_na; i++) { BufPut(&key, g_assets[i].name, strlen(g_assets[i].name)); BufU8(&key, 0); }
  uint8_t sha[32];
  Sha256(key.p, key.n, sha);
  static const uint8_t sig[16] = {'Z','e','l','d','a','3','_','v','0',' ',' ',' ',' ',' ','\n',0};
  BufPut(out, sig, 16);
  BufPut(out, sha, 32);
  for (int i = 0; i < 32; i++) BufU8(out, 0);
  BufU32(out, (uint32_t)g_na);
  BufU32(out, (uint32_t)key.n);
  for (int i = 0; i < g_na; i++) BufU32(out, (uint32_t)g_assets[i].data.n);
  BufPut(out, key.p, key.n);
  for (int i = 0; i < g_na; i++) {
    while (out->n & 3) BufU8(out, 0);
    BufPut(out, g_assets[i].data.p, g_assets[i].data.n);
  }
  free(key.p);
  return out->oom ? -1 : 0;
}

static void (*g_prog)(const char *);
void BuilderAssets_SetProgress(void (*fn)(const char *)) { g_prog = fn; }
static void Prog(const char *s) { if (g_prog) g_prog(s); }
bool BuilderAssets_HasLang(const char *id) { return FindLang(id) != NULL; }

// Ejecuta una etapa; si la ROM base (de otro idioma) no tiene el formato esperado, repite la etapa con la ROM americana.
#define STAGE(fn) do { \
    int sv_ = g_na; g_stage = #fn; fn(); \
    if ((g_bad || g_fail) && us_rom) { \
      for (int k_ = sv_; k_ < g_na; k_++) free(g_assets[k_].data.p); \
      g_na = sv_; g_bad = false; g_fail = false; \
      g_rom = us_rom; g_rom_len = us_len; g_gfx_tables = false; fn(); g_gfx_tables = true; g_rom = rom; g_rom_len = rom_len; \
      if (res->n_todo < 16) res->todo[res->n_todo++] = #fn " (usa ROM US)"; \
    } \
  } while (0)

int BuilderAssets_BuildEx2(const uint8_t *rom, size_t rom_len, const uint8_t *us_rom, size_t us_len, const BLangRom *extra, int n_extra, uint8_t **out, size_t *out_len, BAssetsResult *res) {
  memset(res, 0, sizeof(*res));
  g_extra = extra; g_n_extra = n_extra;
  g_us_rom = us_rom; g_us_len = us_len;
  if (us_rom && us_len != 0x100000) { snprintf(res->err, sizeof(res->err), "la ROM americana no mide 1 MB"); return -1; }
  for (int i = 0; i < n_extra; i++) {
    if (!FindLang(extra[i].lang)) { snprintf(res->err, sizeof(res->err), "idioma desconocido: %.20s", extra[i].lang); return -1; }
    if (extra[i].len != 0x100000) { snprintf(res->err, sizeof(res->err), "la ROM %.10s no mide 1 MB", extra[i].lang); return -1; }
  }
  g_res = res;
  g_rom = rom; g_rom_len = rom_len; g_bad = false; g_fail = false; g_na = 0;
  g_gfx_tables = us_rom != NULL;
  if (rom_len != 0x100000) { snprintf(res->err, sizeof(res->err), "la ROM no mide 1 MB (%u)", (unsigned)rom_len); return -1; }

  Prog("musica"); STAGE(PrintSoundBanks);
  Prog("salas de mazmorra"); STAGE(PrintDungeonRooms);
  Prog("graficos y sprites"); STAGE(PrintEnemyDamageData);
  STAGE(PrintLinkGraphics);
  STAGE(PrintDungeonSprites);
  STAGE(PrintMap32ToMap16);
  STAGE(PrintImages);
  STAGE(PrintMisc);
  Prog("dialogos y fuentes"); STAGE(PrintDialogue);
  STAGE(PrintDungeonMap);
  STAGE(PrintTilemaps);
  Prog("mapa del mundo"); STAGE(PrintOverworld);
  Prog("tablas del mapa"); STAGE(PrintOverworldTables);

  int rc = 0;
  Buf dat = {0};
  if (g_bad || g_fail) { (g_bad ? snprintf(res->err, sizeof(res->err), "lectura fuera de ROM %06X en %s", (unsigned)g_bad_ea, g_bad_stage) : snprintf(res->err, sizeof(res->err), "error al descomprimir en %s", g_stage)); rc = -1; }
  else if (WriteDat(&dat) != 0) { snprintf(res->err, sizeof(res->err), "sin memoria"); rc = -1; }
  res->n_assets = g_na;
  for (int i = 0; i < g_na; i++) free(g_assets[i].data.p);
  g_na = 0;
  if (rc) { free(dat.p); return rc; }
  *out = dat.p; *out_len = dat.n;
  return 0;
}

int BuilderAssets_BuildEx(const uint8_t *rom, size_t rom_len, const BLangRom *extra, int n_extra, uint8_t **out, size_t *out_len, BAssetsResult *res) {
  return BuilderAssets_BuildEx2(rom, rom_len, NULL, 0, extra, n_extra, out, out_len, res);
}
int BuilderAssets_Build(const uint8_t *rom, size_t rom_len, uint8_t **out, size_t *out_len, BAssetsResult *res) {
  return BuilderAssets_BuildEx(rom, rom_len, NULL, 0, out, out_len, res);
}
