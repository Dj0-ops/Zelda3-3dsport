// Zelda3 3DS - Constructor de assets (aplicacion aparte, zelda3_builder.3dsx)
// Lee la ROM americana y los parches (.ips/.ups/.bps) de sdmc:/3ds/zelda3 y genera zelda3_assets.dat
// (y un zelda3_assets_<idioma>.dat por cada idioma extra). Despues se abre el juego normal.
// Archivos del proyecto: main.c (este), builder.c/h, builder_assets.c/h.
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "builder.h"
#include "builder_assets.h"

u32 __stacksize__ = 128 * 1024;
static const char kDataDir[] = "sdmc:/3ds/zelda3";

static int WriteFileAtomic(const char *fn, const uint8_t *d, size_t n) {
  char tmp[96];
  snprintf(tmp, sizeof(tmp), "%s.tmp", fn);
  FILE *f = fopen(tmp, "wb");
  if (!f) return -1;
  size_t w = fwrite(d, 1, n, f);
  int c = fclose(f);
  if (w != n || c != 0) { remove(tmp); return -1; }
  remove(fn);  // en la SD (FAT) rename no sobrescribe
  return rename(tmp, fn) == 0 ? 0 : -1;
}

static void BuilderProgress(const char *what) {
  printf("  - %s\n", what);
}

static bool BuilderWaitAB(void) {  // A = true, B/START = false
  while (aptMainLoop()) {
    hidScanInput();
    u32 k = hidKeysDown();
    if (k & KEY_A) return true;
    if (k & (KEY_B | KEY_START)) return false;
    gspWaitForVBlank();
  }
  return false;
}

static void BuilderLog(const char *fmt, ...) {  // tambien va a saves/builder.log
  char line[160];
  va_list ap; va_start(ap, fmt); vsnprintf(line, sizeof(line), fmt, ap); va_end(ap);
  FILE *f = fopen("saves/builder.log", "a");
  if (f) { fputs(line, f); fputc('\n', f); fclose(f); }
}

static int RunBuilder(void) {
  consoleClear();
  printf("Constructor de assets\n");
  printf("Carpeta: %s\n\n", kDataDir);
  BuilderRom roms[kBuilderMaxRoms];
  int n = Builder_Scan(kDataDir, roms);
  printf("\nROMs utilizables: %d", n);
  if (n > 0) {
    printf(" (");
    for (int i = 0; i < n; i++) printf("%s%s", i ? "," : "", roms[i].lang);
    printf(")");
  }
  int us = -1;
  for (int i = 0; i < n; i++) if (strcmp(roms[i].lang, "us") == 0) { us = i; break; }
  if (us < 0) {
    printf("\nFalta la ROM americana (us).\nPonla en la carpeta y reinicia.\nPulsa A para terminar.\n");
    Builder_Free(roms, n);
    BuilderWaitAB();
    consoleClear();
    return 0;
  }
  // idiomas extra: uno por ROM reconocida (sin repetir ni el americano)
  BLangRom extra[kBuilderMaxRoms];
  int ne = 0;
  for (int i = 0; i < n; i++) {
    if (i == us || !BuilderAssets_HasLang(roms[i].lang)) continue;
    bool dup = false;
    for (int j = 0; j < ne; j++) if (strcmp(extra[j].lang, roms[i].lang) == 0) dup = true;
    if (dup) continue;
    extra[ne].lang = roms[i].lang; extra[ne].rom = roms[i].rom; extra[ne].len = roms[i].len; ne++;
  }
  struct stat st;
  bool have = stat("zelda3_assets.dat", &st) == 0;
  printf("\nSe generara zelda3_assets.dat (us%s", ne ? "," : "");
  for (int i = 0; i < ne; i++) printf("%s%s", i ? "," : "", extra[i].lang);
  printf(")\ny %d archivo(s) por idioma.%s\n", ne, have ? "\nOJO: reemplaza el .dat actual." : "");
  printf("\nA = generar    B = cancelar\n");
  if (!BuilderWaitAB()) {
    Builder_Free(roms, n);
    consoleClear();
    return 0;
  }
  consoleClear();
  mkdir("saves", 0777);
  remove("saves/builder.log");
  BuilderAssets_SetProgress(BuilderProgress);
  int total = 1 + ne, okc = 0;
  for (int step = 0; step < total; step++) {
    const BuilderRom *base = step == 0 ? &roms[us] : NULL;
    const BLangRom *e = step == 0 ? NULL : &extra[step - 1];
    char fn[64];
    if (step == 0) snprintf(fn, sizeof(fn), "zelda3_assets.dat");
    else snprintf(fn, sizeof(fn), "zelda3_assets_%s.dat", e->lang);
    printf("\n[%d/%d] %s\n", step + 1, total, fn);
    u64 t0 = osGetTime();
    uint8_t *out = NULL; size_t olen = 0; BAssetsResult r;
    int rc;
    if (step == 0) rc = BuilderAssets_BuildEx(base->rom, base->len, extra, ne, &out, &olen, &r);
    else rc = BuilderAssets_BuildEx2(e->rom, e->len, roms[us].rom, roms[us].len, extra, ne, &out, &olen, &r);
    if (rc != 0) {
      printf("  ERROR: %s\n", r.err);
      BuilderLog("%s: ERROR %s", fn, r.err);
      if (step == 0) break;  // sin el .dat principal no hay nada que hacer
      continue;
    }
    if (WriteFileAtomic(fn, out, olen) != 0) {
      printf("  ERROR: no se pudo escribir en la SD\n");
      BuilderLog("%s: no se pudo escribir", fn);
      free(out);
      if (step == 0) break;
      continue;
    }
    free(out);
    for (int k = 0; k < r.n_todo; k++) { printf("  aviso: %s\n", r.todo[k]); BuilderLog("%s: aviso %s", fn, r.todo[k]); }
    okc++;
    printf("  OK (%u KB, %d s)\n", (unsigned)(olen / 1024), (int)((osGetTime() - t0) / 1000));
    BuilderLog("%s: OK %u bytes", fn, (unsigned)olen);
  }
  BuilderAssets_SetProgress(NULL);
  printf("\nListo: %d de %d archivos.\n", okc, total);
  Builder_Free(roms, n);
  return okc > 0;
}

// Abre otro .3dsx al salir de esta aplicacion (Homebrew Launcher). "back" se pasa como argumento para que el otro sepa volver.
// Pide al cargador de Luma3DS (servicio hb:ldr, igual que el Homebrew Launcher) que abra otro .3dsx al salir de esta aplicacion.
static bool HbLaunch(const char *path, const char *back) {
  Handle h;
  if (R_FAILED(svcConnectToPort(&h, "hb:ldr"))) return false;
  const char *p = strncmp(path, "sdmc:/", 6) == 0 ? path + 5 : path;
  u32 plen = (u32)strlen(p) + 1;
  u32 *cb = getThreadCommandBuffer();
  cb[0] = IPC_MakeHeader(2, 0, 2);
  cb[1] = IPC_Desc_StaticBuffer(plen, 0);
  cb[2] = (u32)p;
  Result rc = svcSendSyncRequest(h);
  if (R_SUCCEEDED(rc)) rc = cb[1];
  if (R_SUCCEEDED(rc)) {
    static u32 argbuf[0x400 / sizeof(u32)];
    memset(argbuf, 0, sizeof(argbuf));
    char *d = (char *)&argbuf[1];
    char *end = (char *)argbuf + sizeof(argbuf);
    u32 n = 0;
    const char *list[2] = {path, back};
    for (int i = 0; i < 2; i++) {
      if (!list[i]) continue;
      size_t l = strlen(list[i]) + 1;
      if (d + l >= end) break;
      memcpy(d, list[i], l); d += l; n++;
    }
    argbuf[0] = n;
    cb = getThreadCommandBuffer();
    cb[0] = IPC_MakeHeader(3, 0, 2);
    cb[1] = IPC_Desc_StaticBuffer(sizeof(argbuf), 1);
    cb[2] = (u32)argbuf;
    rc = svcSendSyncRequest(h);
    if (R_SUCCEEDED(rc)) rc = cb[1];
  }
  svcCloseHandle(h);
  return R_SUCCEEDED(rc);
}
static bool ChainLoad(const char *path, const char *back) {
  struct stat st;
  if (stat(path, &st) != 0) return false;
  return HbLaunch(path, back);
}

static bool OpenGame(int argc, char **argv) {
  char p[300];
  if (argc > 1 && ChainLoad(argv[1], argv[0])) return true;  // el juego nos paso su ruta
  static const char *const kCand[] = {
    "sdmc:/3ds/zelda3_3ds.3dsx", "sdmc:/3ds/zelda3_3ds/zelda3_3ds.3dsx",
    "sdmc:/3ds/zelda3/zelda3_3ds.3dsx", "sdmc:/3ds/zelda3.3dsx", "sdmc:/3ds/zelda3/zelda3.3dsx"};
  const char *self = argc > 0 ? argv[0] : NULL;
  if (self) {  // misma carpeta que este programa
    const char *sl = strrchr(self, '/');
    if (sl) { snprintf(p, sizeof(p), "%.*s/zelda3_3ds.3dsx", (int)(sl - self), self); if (ChainLoad(p, self)) return true; }
  }
  for (int i = 0; i < 5; i++) if (ChainLoad(kCand[i], self)) return true;
  return false;
}


int main(int argc, char **argv) {
  gfxInitDefault();
  consoleInit(GFX_TOP, NULL);
  setvbuf(stdout, NULL, _IONBF, 0);
  printf("Zelda3 3DS - Constructor v0.1\n\n");
  bool ok = false;
  if (chdir(kDataDir) != 0) {
    printf("No existe la carpeta\n%s\nCrea la carpeta y pon ahi la ROM.\n\nPulsa START para salir.\n", kDataDir);
  } else {
    mkdir("saves", 0777);
    ok = RunBuilder();
    printf(ok ? "\nA = abrir el juego    START = salir\n" : "\nPulsa START para salir.\n");
  }
  while (aptMainLoop()) {
    hidScanInput();
    u32 k = hidKeysDown();
    if (k & KEY_START) break;
    if (ok && (k & KEY_A)) {
      if (OpenGame(argc, argv)) break;
      printf("No encuentro zelda3_3ds.3dsx en sdmc:/3ds\nAbrelo desde el Homebrew Launcher.\n");
      ok = false;
    }
    gspWaitForVBlank();
  }
  gfxExit();
  return 0;
}
