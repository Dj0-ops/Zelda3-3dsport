// zelda3 para Nintendo 3DS - capa de plataforma (v0.1: transiciones suaves en modo ancho, pantalla inferior (mapa, vida, items), PPU mas rapido)
//
// Hace lo mismo que hacia el main.c original, pero sin SDL:
//   1. entra a sdmc:/3ds/zelda3 (ahi van zelda3_assets.dat y la carpeta saves)
//   2. carga los assets
//   3. inicia el juego
//   4. cada frame: lee botones -> ZeldaRunFrame -> ZeldaDrawPpuFrame -> copia a la pantalla superior
// El audio se renderiza en otro hilo (nucleo 1). En la pantalla de abajo muestra los FPS y cuanto tarda cada parte.

#include <3ds.h>
#include <citro3d.h>
#include <citro2d.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <ctype.h>
#include <sys/stat.h>

#include "types.h"
#include "snes/ppu.h"
#include "zelda_rtl.h"
#include "config.h"
#include "assets.h"
#include "audio.h"
#include "util.h"
#include "variables.h"
#include "features.h"
#include "hud.h"
#include "messaging.h"
#include "dungeon.h"
#include "builder.h"
#if __has_include("builder_assets.h")
#include "builder_assets.h"
#define HAVE_BUILDER_ASSETS 1
#endif
#include "third_party/opus-1.3.1-stripped/opus.h"

// Pila grande para el hilo principal (el nucleo del juego usa bastante).
u32 __stacksize__ = 256 * 1024;

enum {
  kSnesW = 256,
  kSnesH = 224,
  kTopW = 400,
  kTopH = 240,
  kOffX = (kTopW - kSnesW) / 2,  // 72: imagen centrada, sin escalar (1:1)
  kOffY = (kTopH - kSnesH) / 2,  // 8
};

static const char kDataDir[] = "sdmc:/3ds/zelda3";

// Buffer donde el juego dibuja un frame. Formato de cada pixel: 0x00RRGGBB (uint32),
// o sea, en memoria: B, G, R, x. Con un poco de margen por seguridad.
enum { kWideMargin = 144, kBufW = kSnesW + kWideMargin * 2 };  // el PPU reserva 144 px a cada lado en modo ancho
static uint8 g_pixels[kBufW * 4 * kSnesH + 4096] __attribute__((aligned(32)));
static uint8 *g_pix = g_pixels;  // con la GPU apunta a memoria lineal (ver GpuInit)

// Variables definidas en snes/ppu.c (cambios para 3DS)
extern int g_ppu_view_extra;
extern int g_ppu_side_cap;
extern int g_ppu_prof_on;
extern int g_ppu_bg3_shift;
extern int g_ppu_view_x0, g_ppu_view_snap;
extern unsigned long long g_ppu_prof[4];

static int g_ppu_render_flags = kPpuRenderFlags_NewRenderer;

// El juego llama a ZeldaApuLock/Unlock desde dentro de ZeldaRunFrame, asi que el
// candado tiene que ser recursivo (igual que el SDL_mutex del original).
static RecursiveLock g_audio_lock;

// ---------------------------------------------------------------------------
// Funciones que el nucleo del juego espera que defina la plataforma
// ---------------------------------------------------------------------------

static bool UiEs(void);
#define T(es, en) (UiEs() ? (es) : (en))

void NORETURN Die(const char *error) {
  consoleClear();
  printf("\x1b[1;1H*** ERROR ***\n\n%s\n\n%s\n", error, T("Pulsa START para salir.", "Press START to exit."));
  gfxFlushBuffers();
  while (aptMainLoop()) {
    hidScanInput();
    if (hidKeysDown() & KEY_START)
      break;
    gfxFlushBuffers();
    gfxSwapBuffers();
    gspWaitForVBlank();
  }
  gfxExit();
  exit(1);
}

void ZeldaApuLock() {
  RecursiveLock_Lock(&g_audio_lock);
}

// Candado de la cola de puertos de audio (ver audio.c): corto, no se mantiene durante la emulacion.
static RecursiveLock g_queue_lock;
void ZeldaQueueLock(void) { RecursiveLock_Lock(&g_queue_lock); }
void ZeldaQueueUnlock(void) { RecursiveLock_Unlock(&g_queue_lock); }

void ZeldaApuUnlock() {
  RecursiveLock_Unlock(&g_audio_lock);
}

const uint8 *g_asset_ptrs[kNumberOfAssets];
uint32 g_asset_sizes[kNumberOfAssets];

MemBlk FindInAssetArray(int asset, int idx) {
  return FindIndexInMemblk((MemBlk) { g_asset_ptrs[asset], g_asset_sizes[asset] }, idx);
}

// audio.c usa Opus solo para musica MSU (musica extra opcional, desactivada aqui).
// Estas versiones vacias evitan compilar la libreria completa. Son "weak": si mas
// adelante agregas opus_decoder_amalgam.c, las reales tienen prioridad.
__attribute__((weak)) OpusDecoder *opus_decoder_create(opus_int32 Fs, int channels, int *error) {
  if (error) *error = OPUS_ALLOC_FAIL;
  return NULL;
}
__attribute__((weak)) void opus_decoder_destroy(OpusDecoder *st) {}
__attribute__((weak)) int opus_decode(OpusDecoder *st, const unsigned char *data, opus_int32 len,
                                      opus_int16 *pcm, int frame_size, int decode_fec) {
  return OPUS_UNIMPLEMENTED;
}
__attribute__((weak)) int opus_decoder_ctl(OpusDecoder *st, int request, ...) {
  return OPUS_UNIMPLEMENTED;
}

// Igual que LoadAssets() del main.c original, pero solo con zelda3_assets.dat.
static char g_language[16];
static int g_lang_set;  // 1 cuando ya se eligio el idioma del juego (despues del selector)
static int g_sys_es = -1;
// Idioma de la interfaz: espanol solo si el juego esta en espanol. Antes de elegir idioma se usa el de saves/lang.txt
// (la eleccion anterior) y si no existe, el idioma del sistema de la 3DS.
static bool UiEs(void) {
  if (g_lang_set) return g_config.language && strncmp(g_config.language, "es", 2) == 0;
  char b[16] = {0};
  FILE *lf = fopen("saves/lang.txt", "r");
  if (lf) {
    bool ok = fgets(b, sizeof(b), lf) != NULL;
    fclose(lf);
    if (ok && b[0] > ' ') return strncmp(b, "es", 2) == 0;
  }
  if (g_sys_es < 0) {
    u8 l = 0;
    g_sys_es = 0;
    if (R_SUCCEEDED(cfguInit())) {
      if (R_SUCCEEDED(CFGU_GetSystemLanguage(&l))) g_sys_es = (l == CFG_LANGUAGE_ES);
      cfguExit();
    }
  }
  return g_sys_es != 0;
}

static void LoadAssets(void) {
  size_t length = 0;
  // Con Language = xx se prueba primero zelda3_assets_xx.dat (graficos del menu de ese idioma);
  // si no existe, o no hay idioma, se usa zelda3_assets.dat.
  uint8 *data = NULL;
  bool lang_ok = g_language[0] && strncmp(g_language, "en", 2) != 0;
  for (const char *c = g_language; lang_ok && *c; c++)
    if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '-' || *c == '_'))
      lang_ok = false;  // solo letras, numeros, - y _ : el idioma no puede apuntar a otra carpeta
  if (lang_ok) {
    char fn[64];
    snprintf(fn, sizeof(fn), "zelda3_assets_%s.dat", g_language);
    data = ReadWholeFile(fn, &length);
  }
  if (!data)
    data = ReadWholeFile("zelda3_assets.dat", &length);
  if (!data)
    Die(T("No se pudo leer zelda3_assets.dat\nDebe estar en sdmc:/3ds/zelda3/", "Could not read zelda3_assets.dat\nIt must be in sdmc:/3ds/zelda3/"));

  static const char kAssetsSig[] = { kAssets_Sig };

  if (length < 16 + 32 + 32 + 8 + kNumberOfAssets * 4 ||
      memcmp(data, kAssetsSig, 48) != 0 ||
      *(uint32 *)(data + 80) != kNumberOfAssets)
    Die(T("zelda3_assets.dat no es valido", "zelda3_assets.dat is not valid"));

  uint32 offset = 88 + kNumberOfAssets * 4 + *(uint32 *)(data + 84);

  for (size_t i = 0; i < kNumberOfAssets; i++) {
    uint32 size = *(uint32 *)(data + 88 + i * 4);
    offset = (offset + 3) & ~3;
    if ((uint64)offset + size > length)
      Die(T("zelda3_assets.dat esta danado", "zelda3_assets.dat is damaged"));
    g_asset_sizes[i] = size;
    g_asset_ptrs[i] = data + offset;
    offset += size;
  }

}

// ---------------------------------------------------------------------------
// Configuracion fija (en vez de leer zelda3.ini, que depende de SDL)
// ---------------------------------------------------------------------------

// Archivo opcional sdmc:/3ds/zelda3/zelda3_3ds.ini, lineas "Clave = valor", '#' = comentario.
//   Language = de     (solo si zelda3_assets.dat se genero con: restool.py --languages=de)
extern int g_ow_limit_on;
static int g_want_16 = 1;
static int g_profile;      // 1: mostrar cuanto tarda cada parte del PPU
static int g_hudpos = 2;     // barra de corazones/rupias: 0 arriba, 1 abajo, 2 en las dos pantallas
static int g_debug_ini;      // 1: empezar con el panel de depuracion
extern int g_ppu_hide_hud;
extern int g_ow_edge, g_ow_fill;
extern int g_ow_dbg[3];
extern int g_ppu_br_last[3];
static int g_qol;            // 0 = juego original, 1 = calidad de vida (opciones de features.h activadas)
// Capa 1 de calidad de vida: opciones que ya trae el nucleo de zelda3 (se activan sin tocar el juego original).
static uint32 g_qol_set = (kFeatures0_CollectItemsWithSword | kFeatures0_BreakPotsWithSword |
    kFeatures0_ShowMaxItemsInYellow | kFeatures0_MoreActiveBombs | kFeatures0_MiscBugFixes |
    kFeatures0_GameChangingBugFixes | kFeatures0_CancelBirdTravel | kFeatures0_SkipIntroOnKeypress |
    kFeatures0_TurnWhileDashing | kFeatures0_SwitchLR |
    kFeatures0_DisableLowHealthBeep | kFeatures0_DimFlashes | kFeatures0_CarryMoreRupees |
    kFeatures0_LampDamage | kFeatures0_SilverArrowBreaksPots | kFeatures0_BoomerangCutsGrass |
    kFeatures0_HurricaneSpin | kFeatures0_SwordCutsSigns |
    kFeatures0_FairyHeals8 | kFeatures0_BeamMasterDamage);
#define kQolFeatures g_qol_set
// Nombres de las opciones (igual que en zelda3.ini): en zelda3_3ds.ini, "Nombre = 0" o "= 1" las quita o pone del modo Deluxe.
static const struct { const char *name; uint32 bit; } kQolNames[] = {
  { "ItemSwitchLR", kFeatures0_SwitchLR }, { "ItemSwitchLRLimit", kFeatures0_SwitchLRLimit },
  { "TurnWhileDashing", kFeatures0_TurnWhileDashing }, { "MirrorToDarkworld", kFeatures0_MirrorToDarkworld },
  { "CollectItemsWithSword", kFeatures0_CollectItemsWithSword }, { "BreakPotsWithSword", kFeatures0_BreakPotsWithSword },
  { "DisableLowHealthBeep", kFeatures0_DisableLowHealthBeep }, { "SkipIntroOnKeypress", kFeatures0_SkipIntroOnKeypress },
  { "ShowMaxItemsInYellow", kFeatures0_ShowMaxItemsInYellow }, { "MoreActiveBombs", kFeatures0_MoreActiveBombs },
  { "CarryMoreRupees", kFeatures0_CarryMoreRupees }, { "MiscBugFixes", kFeatures0_MiscBugFixes },
  { "GameChangingBugFixes", kFeatures0_GameChangingBugFixes }, { "CancelBirdTravel", kFeatures0_CancelBirdTravel },
  { "DimFlashes", kFeatures0_DimFlashes },
  { "LampDamage", kFeatures0_LampDamage }, { "SilverArrowBreaksPots", kFeatures0_SilverArrowBreaksPots },
  { "BoomerangCutsGrass", kFeatures0_BoomerangCutsGrass }, { "HurricaneSpin", kFeatures0_HurricaneSpin },
  { "SwordCutsSigns", kFeatures0_SwordCutsSigns }, { "FairyHeals8", kFeatures0_FairyHeals8 },
  { "BeamMasterDamage", kFeatures0_BeamMasterDamage },
};
static int g_qol_caps99 = 1;  // QoL: bombas y flechas hasta 99 en el ultimo nivel
static int g_dmg_pct = 200;   // QoL: el dano que recibe Link se multiplica por esto / 100 (100 = normal)
static int g_bossbar = 1;     // QoL: barra de vida de jefes en la pantalla superior
static int g_newinv_ini = 1;  // QoL: inventario nuevo (24 casillas: pala y flauta separadas, un hueco por frasco)
extern int g_sign_debris;     // core: tipo de pedazos al cortar un cartel
static int g_boss_tough;      // QoL: los jefes aguantan 1,5 veces mas (reciben 2/3 del dano)
static int g_quit_exit = 1;   // QoL: al elegir "Guardar y salir" se guarda y se cierra el programa
static bool g_exit_req;       // se pide salir del programa (tras guardar)
static int g_full_hearts = 1;  // QoL: al cargar una partida, empezar con todos los corazones llenos
static int g_resume_on = 1;   // QoL: al cargar una partida guardada dentro de un templo, empezar en la entrada de ese templo
static int g_quick_ms = 500;  // QoL: milisegundos manteniendo L o R para abrir la barra rapida de objetos (0 = desactivada)
static int g_display_ini;  // 0 normal, 1 ancho, 2 estirado (valor inicial)

// Ajustes que se cambian tocando la pantalla se guardan en zelda3_3ds_state.ini y se recuerdan al volver a abrir.
static int g_mode_req = -1;  // modo de pantalla guardado (-1 = usar el del .ini)

static void LoadState(void) {
  FILE *f = fopen("zelda3_3ds_state.ini", "r");
  if (!f) return;
  char line[64];
  while (fgets(line, sizeof(line), f)) {
    int v;
    if (sscanf(line, "Mode=%d", &v) == 1) g_qol = v != 0;
    else if (sscanf(line, "Hud=%d", &v) == 1 && v >= 0 && v <= 2) g_hudpos = v;
    else if (sscanf(line, "Display=%d", &v) == 1 && v >= 0 && v <= 2) g_display_ini = v;
  }
  fclose(f);
}

// El archivo se escribe en un hilo aparte: escribir en la SD desde el hilo principal congelaba el juego unos segundos.
static LightEvent g_state_ev;
static Thread g_state_thread;
static volatile int g_state_vals[3];
static volatile bool g_state_quit;

static void StateThreadMain(void *arg) {
  (void)arg;
  for (;;) {
    LightEvent_Wait(&g_state_ev);
    if (g_state_quit) break;
    int v0 = g_state_vals[0], v1 = g_state_vals[1], v2 = g_state_vals[2];
    FILE *f = fopen("zelda3_3ds_state.ini", "w");
    if (!f) continue;
    fprintf(f, "Mode=%d\nHud=%d\nDisplay=%d\n", v0, v1, v2);
    fclose(f);
  }
}

static void StateStartThread(void) {
  LightEvent_Init(&g_state_ev, RESET_ONESHOT);
  s32 prio = 0x30;
  svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
  g_state_thread = threadCreate(StateThreadMain, NULL, 16 * 1024, prio + 2 > 0x3F ? 0x3F : prio + 2, 0, false);
}

static void SaveState(void) {
  g_state_vals[0] = g_qol ? 1 : 0;
  g_state_vals[1] = g_hudpos;
  g_state_vals[2] = g_mode_req >= 0 ? g_mode_req : g_display_ini;
  if (g_state_thread) LightEvent_Signal(&g_state_ev);
}

static int qol_name_index(const char *k) {
  for (int i = 0; i < (int)(sizeof(kQolNames) / sizeof(kQolNames[0])); i++)
    if (strcasecmp(k, kQolNames[i].name) == 0) return i;
  return -1;
}

static void LoadIni(void) {
  FILE *f = fopen("zelda3_3ds.ini", "r");
  if (!f) {
    f = fopen("zelda3_3ds.ini", "w");  // crea uno de ejemplo
    if (f) {
      fputs("# Opciones de Zelda3 para 3DS\n"
            "# Idioma de los textos. Debe estar incluido en zelda3_assets.dat\n"
            "# (se genera en el PC con: python restool.py --extract-from-rom --languages=de,fr,es ...)\n"
            "# Language = de\n"
            "# Pantalla inicial: normal | wide (ancha, 400 px, mas lenta) | stretch (estirada)\n"
            "# En el juego, toca la pantalla de abajo para cambiar de modo.\n"
            "# Display = normal\n"
            "# WideMax = 112 (pixeles extra por lado en modo ancho; baja a 72 si ves basura en los bordes)\n"
            "# WideCheck = 1 (0 desactiva el recorte del ancho segun lo cargado del mapa)\n"
            "# Hud = both (barra de corazones, magia y rupias: top = arriba, bottom = abajo, both = las dos)\n"
            "# Mode = original (original = juego tal cual; deluxe = modo Deluxe, calidad de vida (qol tambien vale): espada recoge objetos y rompe vasijas, mas bombas activas, arreglos de errores...)\n"
            "# WideFill = 0 (1 = experimental: rellenar los margenes del modo ancho que el juego no carga; puede verse basura)\n"
            "# WideEdge = mirror (mas alla del borde de un area: mirror = reflejo del borde, black = negro, neighbor = pantalla vecina (puede verse basura))\n"
            "# QolCaps99 = 1 (modo Deluxe: bombas y flechas hasta 99 con la ultima mejora)\n"
            "# Capa 2 del modo Deluxe (1 = activada, 0 = desactivada): LampDamage = 1 (la lampara daña enemigos), SilverArrowBreaksPots = 1, BoomerangCutsGrass = 1\n"
            "# NewInventory = 1 (modo Deluxe: inventario de 24 casillas, con la pala y la flauta separadas y cada frasco en su hueco; 0 = inventario original)\n"
            "# DamageMul = 200 (modo Deluxe: el dano que recibe Link, en %: 100 = normal, 150 = x1,5, 200 = doble)\n"
            "# BossBar = 1 (modo Deluxe: barra de vida de los jefes en la pantalla de arriba; 0 la quita)\n"
            "# SignDebris = 1 (modo Deluxe: aspecto de los pedazos al cortar un cartel, de 0 a 8; prueba valores hasta que te guste)\n"
            "# ResumeDungeon = 1 (modo Deluxe: si guardas dentro de un templo, al cargar empiezas en la entrada de ese templo y no en la casa/santuario/castillo)\n"
            "# FullHeartsOnLoad = 1 (modo Deluxe: al cargar o continuar empiezas con todos los corazones llenos)\n"
            "# FairyHeals8 = 1 (modo Deluxe: el hada recupera 8 corazones en vez de 7), BeamMasterDamage = 1 (el rayo de la espada hace el dano de la Espada Maestra como minimo), MirrorToDarkworld = 0 (1 = el espejo funciona en los dos mundos)\n"
            "# BossTough = 0 (modo Deluxe: 1 = los jefes aguantan +50%: reciben 2/3 del dano)\n"
            "# SaveQuitExit = 1 (modo Deluxe: Guardar y salir cierra el programa y vuelves al menu de la consola; 0 = vuelve a elegir partida. El menu de SELECT trae Continuar / Guardar / Guardar y salir)\n"
            "# En el juego, manten pulsado el boton Modo ~1 s para abrir las opciones de esa partida (se guardan en saves/qol_slotN.ini)\n"
            "# QuickBarMs = 500 (modo Deluxe: mantener L o R este tiempo en ms abre la barra rapida de objetos; 0 la desactiva)\n"
            "# Opciones del modo Deluxe (mismos nombres que zelda3.ini): MiscBugFixes = 1, ItemSwitchLR = 0, ...\n"
            "# Debug = 0 (1 = empezar con el panel de depuracion en la pantalla de abajo)\n"
            "# Color16 = 1 (pantalla superior en 16 bits: copia mas rapida; 0 = 24 bits)\n"
            "# Profile = 1 muestra cuanto tarda cada parte del PPU (para optimizar)\n"
            "# Profile = 0\n", f);
      fclose(f);
    }
    return;
  }
  char line[128];
  while (fgets(line, sizeof(line), f)) {
    char *p = line;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '#' || *p == '\n' || *p == 0) continue;
    char *eq = strchr(p, '=');
    if (!eq) continue;
    *eq = 0;
    char *key = p, *val = eq + 1;
    for (char *e = key + strlen(key); e > key && (e[-1] == ' ' || e[-1] == '\t'); ) *--e = 0;
    while (*val == ' ' || *val == '\t') val++;
    for (char *e = val + strlen(val); e > val && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\n' || e[-1] == '\r'); ) *--e = 0;
    if (strcasecmp(key, "WideMax") == 0) {
      int v = atoi(val);  // pixeles extra maximos por lado en modo ancho (0-112)
      g_ppu_side_cap = v < 0 ? 0 : v > 112 ? 112 : v;
    } else if (strcasecmp(key, "WideCheck") == 0) {
      g_ow_limit_on = atoi(val) != 0;  // 0: no recortar el ancho segun lo cargado del mapa
    } else if (strcasecmp(key, "Color16") == 0) {
      g_want_16 = atoi(val) != 0;      // 1: pantalla superior en 16 bits (copia mas rapida)
    } else if (strcasecmp(key, "Profile") == 0) {
      g_profile = atoi(val) != 0;
      g_ppu_prof_on = g_profile;
    } else if (strcasecmp(key, "Display") == 0) {
      if (strcasecmp(val, "wide") == 0) g_display_ini = 1;
      else if (strcasecmp(val, "stretch") == 0) g_display_ini = 2;
      else g_display_ini = 0;
    } else if (strcasecmp(key, "Hud") == 0) {
      g_hudpos = strcasecmp(val, "top") == 0 ? 0 : strcasecmp(val, "bottom") == 0 ? 1 : 2;
    } else if (strcasecmp(key, "Mode") == 0) {
      g_qol = strcasecmp(val, "qol") == 0 || strcasecmp(val, "deluxe") == 0;
    } else if (strcasecmp(key, "WideFill") == 0) {
      g_ow_fill = atoi(val) != 0;
    } else if (strcasecmp(key, "WideEdge") == 0) {
      g_ow_edge = strcasecmp(val, "black") == 0 ? 0 : strcasecmp(val, "neighbor") == 0 ? 1 : 2;
    } else if (strcasecmp(key, "QolCaps99") == 0) {
      g_qol_caps99 = atoi(val) != 0;
    } else if (strcasecmp(key, "NewInventory") == 0) {
      g_newinv_ini = atoi(val) != 0;
    } else if (strcasecmp(key, "DamageMul") == 0) {
      int v = atoi(val);
      g_dmg_pct = v < 100 ? 100 : v > 400 ? 400 : v;
    } else if (strcasecmp(key, "BossBar") == 0) {
      g_bossbar = atoi(val) != 0;
    } else if (strcasecmp(key, "SignDebris") == 0) {
      int v = atoi(val);
      g_sign_debris = v < 0 ? 0 : v > 8 ? 8 : v;
    } else if (strcasecmp(key, "FullHeartsOnLoad") == 0) {
      g_full_hearts = atoi(val) != 0;
    } else if (strcasecmp(key, "ResumeDungeon") == 0) {
      g_resume_on = atoi(val) != 0;
    } else if (strcasecmp(key, "BossTough") == 0) {
      g_boss_tough = atoi(val) != 0;
    } else if (strcasecmp(key, "SaveQuitExit") == 0) {
      g_quit_exit = atoi(val) != 0;
    } else if (strcasecmp(key, "QuickBarMs") == 0) {
      int v = atoi(val);
      g_quick_ms = v <= 0 ? 0 : v < 150 ? 150 : v > 3000 ? 3000 : v;
    } else if (strcasecmp(key, "Debug") == 0) {
      g_debug_ini = atoi(val) != 0;
    } else if (qol_name_index(key) >= 0) {
      uint32 bit = kQolNames[qol_name_index(key)].bit;
      if (atoi(val) != 0) g_qol_set |= bit; else g_qol_set &= ~bit;
    } else if (strcasecmp(key, "Language") == 0 && *val) {
      strncpy(g_language, val, sizeof(g_language) - 1);
      g_config.language = g_language;
    }
  }
  fclose(f);
}

static void SetupConfig(void) {
  memset(&g_config, 0, sizeof(g_config));
  g_config.new_renderer = true;   // PPU optimizado (el mas rapido)
  g_config.enhanced_mode7 = false;  // mapa del mundo en resolucion normal (mas rapido)
  g_config.enable_audio = true;
  g_config.audio_freq = 32000;
  g_config.audio_channels = 2;
  g_config.audio_samples = 512;
  g_config.msuvolume = 100;
  g_config.features0 = 0;         // juego original, sin mejoras
  g_config.language = NULL;
  LoadIni();
  LoadState();
}

// ---------------------------------------------------------------------------
// Audio (ndsp). El juego genera bloques de 534 muestras estereo a 32000 Hz (~1/60 s).
// Igual que el callback de SDL del original: cuando el DSP necesita datos, se renderiza
// otro bloque y se agrega a la cola. Requiere el archivo sdmc:/3ds/dspfirm.cdc en la SD.
// Si no esta, el juego corre sin sonido.
// ---------------------------------------------------------------------------

enum {
  kAudioRate = 32000,
  kAudioFrames = 534,  // muestras por bloque (534 * 60 ~ 32000)
  kAudioChannels = 2,
  kAudioBlocks = 4,    // bloques en cola (4 * ~17 ms de retraso maximo)
  kAudioBytes = kAudioFrames * kAudioChannels * 2,
  kAudioStride = (kAudioBytes + 127) & ~127,  // separacion entre bloques, alineada
};

static bool g_audio_ok;
static bool g_audio_started;
static u8 *g_audio_mem;
static ndspWaveBuf g_wavebuf[kAudioBlocks];
static u64 g_t_audio;       // ciclos de CPU gastados renderizando audio
static unsigned g_underruns;  // veces que el DSP se quedo sin datos
static Thread g_audio_thread;
static volatile bool g_audio_quit;
static bool g_audio_threaded;  // true: otro hilo rellena la cola; false: lo hace el principal

static void AudioInit(void) {
  if (R_FAILED(ndspInit()))
    return;  // sin dspfirm.cdc
  g_audio_mem = (u8 *)linearMemAlign(kAudioStride * kAudioBlocks, 0x80);
  if (!g_audio_mem) {
    ndspExit();
    return;
  }
  memset(g_audio_mem, 0, kAudioStride * kAudioBlocks);
  ndspSetOutputMode(NDSP_OUTPUT_STEREO);
  ndspChnReset(0);
  ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
  ndspChnSetRate(0, (float)kAudioRate);
  float mix[12];
  memset(mix, 0, sizeof(mix));
  mix[0] = 1.0f;  // izquierda
  mix[1] = 1.0f;  // derecha
  ndspChnSetMix(0, mix);
  memset(g_wavebuf, 0, sizeof(g_wavebuf));
  for (int i = 0; i < kAudioBlocks; i++) {
    g_wavebuf[i].data_pcm16 = (s16 *)(g_audio_mem + i * kAudioStride);
    g_wavebuf[i].nsamples = kAudioFrames;
    g_wavebuf[i].status = NDSP_WBUF_DONE;
  }
  g_audio_ok = true;
}

static inline u8 WaveStatus(const ndspWaveBuf *wb) {
  return *(const volatile u8 *)&wb->status;
}

// Rellena todos los bloques que el DSP ya termino de reproducir.
static void AudioPump(void) {
  if (!g_audio_ok)
    return;
  u64 t0 = svcGetSystemTick();
  int busy = 0;
  for (int i = 0; i < kAudioBlocks; i++) {
    if (WaveStatus(&g_wavebuf[i]) == NDSP_WBUF_QUEUED || WaveStatus(&g_wavebuf[i]) == NDSP_WBUF_PLAYING)
      busy++;
  }
  if (busy == 0 && g_audio_started)
    g_underruns++;
  for (int i = 0; i < kAudioBlocks; i++) {
    ndspWaveBuf *wb = &g_wavebuf[i];
    if (WaveStatus(wb) != NDSP_WBUF_DONE && WaveStatus(wb) != NDSP_WBUF_FREE)
      continue;
    int16 *buf = (int16 *)wb->data_pcm16;
    RecursiveLock_Lock(&g_audio_lock);
    ZeldaRenderAudio(buf, kAudioFrames, kAudioChannels);
    ZeldaDiscardUnusedAudioFrames();
    RecursiveLock_Unlock(&g_audio_lock);
    DSP_FlushDataCache(buf, kAudioBytes);
    ndspChnWaveBufAdd(0, wb);
    g_audio_started = true;
  }
  g_t_audio += svcGetSystemTick() - t0;
}

// Hilo de audio: despierta cada pocos ms y rellena lo que el DSP ya consumio.
static void AudioThreadMain(void *arg) {
  (void)arg;
  while (!g_audio_quit) {
    AudioPump();
    svcSleepThread(2 * 1000 * 1000);  // 2 ms
  }
}

// Intenta mover el audio al nucleo del sistema (nucleo 1). Si no se puede, el hilo
// principal sigue llamando a AudioPump como en v0.0.4.
static void AudioStartThread(void) {
  if (!g_audio_ok)
    return;
  APT_SetAppCpuTimeLimit(70);  // % del nucleo 1 que el sistema nos deja usar
  s32 prio = 0x30;
  svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
  g_audio_quit = false;
  g_audio_thread = threadCreate(AudioThreadMain, NULL, 64 * 1024, prio - 1 < 0x18 ? 0x18 : prio - 1, 1, false);
  g_audio_threaded = (g_audio_thread != NULL);
}

static void AudioShutdown(void) {
  if (!g_audio_ok)
    return;
  if (g_audio_threaded) {
    g_audio_quit = true;
    if (R_FAILED(threadJoin(g_audio_thread, 1000000000ULL)))
      return;  // el hilo no termina: no se toca el audio, el sistema lo limpia al cerrar el programa
    threadFree(g_audio_thread);
    g_audio_threaded = false;
  }
  ndspChnReset(0);
  ndspExit();
  linearFree(g_audio_mem);
  g_audio_ok = false;
}

// ---------------------------------------------------------------------------
// Selector de partidas guardadas. El juego usa saves/sram.dat (8192 bytes). Aqui se pueden
// importar archivos .sav / .srm / .dat de la carpeta saves/ (de otros emuladores o del PC).
// Si el archivo es mas grande (algunos emuladores rellenan hasta 32 KB) se usan los primeros 8192.
// Se abre si se mantiene R al arrancar, o si todavia no existe saves/sram.dat.
// ---------------------------------------------------------------------------

enum { kMaxSaves = 12, kSramSize = 8192 };

static bool EndsWithNoCase(const char *s, const char *suffix) {
  size_t a = strlen(s), b = strlen(suffix);
  return a >= b && strcasecmp(s + a - b, suffix) == 0;
}

static int FindSaves(char names[kMaxSaves][64]) {
  int n = 0;
  DIR *d = opendir("saves");
  if (!d) return 0;
  struct dirent *e;
  while (n < kMaxSaves && (e = readdir(d)) != NULL) {
    const char *nm = e->d_name;
    if (strlen(nm) >= 64) continue;
    if (strcasecmp(nm, "sram.dat") == 0) continue;
    if (!(EndsWithNoCase(nm, ".sav") || EndsWithNoCase(nm, ".srm") || EndsWithNoCase(nm, ".dat")))
      continue;
    char path[80];
    snprintf(path, sizeof(path), "saves/%s", nm);
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size < kSramSize) continue;
    strcpy(names[n++], nm);
  }
  closedir(d);
  return n;
}

static bool ImportSave(const char *name) {
  char path[80];
  snprintf(path, sizeof(path), "saves/%s", name);
  static uint8 buf[kSramSize];
  FILE *f = fopen(path, "rb");
  if (!f) return false;
  size_t got = fread(buf, 1, kSramSize, f);
  fclose(f);
  if (got != kSramSize) return false;
  // respaldo de la partida actual: sram.prev, y si ya existe, sram.prev1, sram.prev2... (nunca se pisa uno viejo)
  {
    struct stat st;
    char bak[48] = "saves/sram.prev";
    for (int i = 1; stat(bak, &st) == 0 && i < 100; i++)
      snprintf(bak, sizeof(bak), "saves/sram.prev%d", i);
    if (stat("saves/sram.dat", &st) == 0 && rename("saves/sram.dat", bak) != 0)
      return false;  // sin respaldo no se sobrescribe la partida actual
  }
  f = fopen("saves/sram.dat", "wb");
  if (!f) return false;
  bool ok = fwrite(buf, 1, kSramSize, f) == kSramSize;
  fclose(f);
  return ok;
}

static void PickSave(bool force) {
  struct stat st;
  bool have_sram = stat("saves/sram.dat", &st) == 0;
  if (!force && have_sram)
    return;
  static char names[kMaxSaves][64];
  int n = FindSaves(names);
  if (n == 0)
    return;
  int sel = 0;
  bool redraw = true;
  while (aptMainLoop()) {
    hidScanInput();
    u32 down = hidKeysDown();
    if (down & KEY_DDOWN) { sel = (sel + 1) % (n + 1); redraw = true; }
    if (down & KEY_DUP) { sel = (sel + n) % (n + 1); redraw = true; }
    if (down & KEY_A) {
      if (sel < n) {
        printf(T("\nImportando %s...\n", "\nImporting %s...\n"), names[sel]);
        gfxFlushBuffers();
        if (!ImportSave(names[sel]))
          printf(T("No se pudo importar ese archivo\n", "Could not import that file\n"));
      }
      break;
    }
    if (down & KEY_B)
      break;
    if (redraw) {
      consoleClear();
      printf(T("Elige la partida a usar\n(arriba/abajo, A = elegir, B = seguir)\n\n", "Choose the save to use\n(up/down, A = select, B = continue)\n\n"));
      for (int i = 0; i < n; i++)
        printf("%s %s\n", sel == i ? ">" : " ", names[i]);
      printf("%s %s\n", sel == n ? ">" : " ", have_sram ? T("(usar sram.dat actual)", "(use current sram.dat)") : T("(partida nueva)", "(new game)"));
      redraw = false;
    }
    gfxFlushBuffers();
    gfxSwapBuffers();
    gspWaitForVBlank();
  }
}

// ---------------------------------------------------------------------------
// Entrada: botones de la 3DS -> bits de joypad SNES que espera ZeldaRunFrame
//   bit: 0=B 1=Y 2=Select 3=Start 4=Arriba 5=Abajo 6=Izq 7=Der 8=A 9=X 10=L 11=R
// ---------------------------------------------------------------------------

static int MapInputs(u32 held) {
  int in = 0;
  if (held & KEY_B) in |= 1 << 0;
  if (held & KEY_Y) in |= 1 << 1;
  if (held & KEY_SELECT) in |= 1 << 2;
  if (held & KEY_START) in |= 1 << 3;
  if (held & KEY_DUP) in |= 1 << 4;
  if (held & KEY_DDOWN) in |= 1 << 5;
  if (held & KEY_DLEFT) in |= 1 << 6;
  if (held & KEY_DRIGHT) in |= 1 << 7;
  if (held & KEY_A) in |= 1 << 8;
  if (held & KEY_X) in |= 1 << 9;
  if (held & KEY_L) in |= 1 << 10;
  if (held & KEY_R) in |= 1 << 11;

  // El stick (circle pad) tambien mueve a Link.
  circlePosition cp;
  hidCircleRead(&cp);
  if (cp.dy > 50) in |= 1 << 4;
  if (cp.dy < -50) in |= 1 << 5;
  if (cp.dx < -50) in |= 1 << 6;
  if (cp.dx > 50) in |= 1 << 7;
  return in;
}

// ---------------------------------------------------------------------------
// Video: copia el frame de 256x224 al centro de la pantalla superior.
// El framebuffer de la 3DS es de 3 bytes por pixel (B,G,R), guardado por columnas
// y "de lado": pixel (x, y) en  ((x * 240) + (239 - y)) * 3.
// ---------------------------------------------------------------------------

static bool g_top16;  // la pantalla superior esta en RGB565 (2 bytes por pixel)
static int g_gpu;       // 1: la pantalla de arriba se dibuja con la GPU
static int g_gclear = 1;  // 1: hay que limpiar la pantalla de arriba (arranque / cambio de vista)
static int g_want_gpu = 1;
static int g_gdiag;  // diagnostico de la GPU (ver gpu_diag.py)
static int g_want_gmix = 1;  // mantener B al arrancar = la mezcla por transparencia se hace en la CPU
static int g_gmix;           // 1: la transparencia por suma (agua, lluvia, niebla) se mezcla en la GPU
static int g_gmix_lines;     // lineas de la ultima imagen mezcladas por la GPU (depuracion)
static void GpuMixReset(void);
extern uint8_t *g_ppu_sub, *g_ppu_gl;
extern int g_ppu_why, g_ppu_hb;
extern unsigned g_ppu_fix;

static void ClearTopScreen(void) {
  if (g_gpu) return;  // la GPU limpia la pantalla en cada imagen
  for (int i = 0; i < 2; i++) {  // la pantalla tiene doble buffer
    u16 w, h;
    u8 *fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &w, &h);
    memset(fb, 0, (size_t)w * h * (g_top16 ? 2 : 3));
    gfxFlushBuffers();
    gfxSwapBuffers();
    gspWaitForVBlank();
  }
}

typedef uint32 __attribute__((may_alias)) u32a;

// Version rapida: la memoria de video es lenta con escrituras de 1 byte, asi que
// se escriben 4 pixeles (12 bytes) de una vez como 3 palabras de 32 bits.
// Cada pixel del juego es 0x00RRGGBB; en la pantalla van en memoria como B,G,R.
// Dentro de una columna los pixeles van de abajo hacia arriba (y decrece al subir la direccion).
//
// El orden de los bucles importa: se recorre de a 4 filas del juego y, dentro, de izquierda
// a derecha. Asi la lectura es secuencial (el buffer tiene pitch de 1024 bytes y recorrerlo
// por columnas hacia fallar la cache en cada pixel).
// Modos de pantalla:
//   normal : 256x224 centrado, sin escalar
//   ancho  : 400x224, el juego dibuja 72 pixeles extra a cada lado (mas lento)
//   estirado: 256 columnas estiradas a 400 (vecino mas cercano), imagen deformada
enum { kModeNormal, kModeWide, kModeStretch, kNumModes };
static int g_mode;
static int g_out_w = kSnesW, g_out_x0 = kOffX;
static size_t g_pitch = kSnesW * 4;
static uint16 g_colmap[kTopW];  // para cada columna de salida: desplazamiento en bytes de la columna origen
static const char *const kModeNames[kNumModes] = { "normal  ", "ancha   ", "estirada" };
static const char *const kModeNamesEn[kNumModes] = { "normal  ", "wide    ", "stretch " };

static void RefreshFeatures(void) {
  g_wanted_zelda_features = g_config.features0 | (g_qol ? kQolFeatures : 0) |
      (g_mode == kModeWide ? (kFeatures0_ExtendScreen64 | kFeatures0_WidescreenVisualFixes) : 0);
}

static void SetDisplayMode(int mode) {
  g_mode = mode;
  bool wide = mode == kModeWide;
  g_zenv.ppu->extraLeftRight = wide ? kWideMargin : 0;
  g_ppu_view_extra = wide ? kTopW - kSnesW : 0;  // 144 px extra en total, repartidos segun el mapa
  // El PPU recuerda cuanto espacio extra uso en el dibujo anterior. Si no se borra al salir del
  // modo ancho, el siguiente dibujo escribe fuera del buffer (causaba el cierre al pasar a "estirada").
  g_ppu_bg3_shift = 0;
  g_ppu_view_x0 = 0;
  g_ppu_view_snap = 1;
  g_zenv.ppu->extraLeftCur = 0;
  g_zenv.ppu->extraRightCur = 0;
  g_zenv.ppu->extraBottomCur = 0;
  RefreshFeatures();
  if (mode == kModeNormal) {
    g_out_w = kSnesW, g_out_x0 = kOffX, g_pitch = kSnesW * 4;
    for (int x = 0; x < g_out_w; x++) g_colmap[x] = x * 2;
  } else if (mode == kModeWide) {
    g_out_w = kTopW, g_out_x0 = 0, g_pitch = g_gpu ? 2048 : kBufW * 4;
    for (int x = 0; x < g_out_w; x++) g_colmap[x] = (kWideMargin - 72 + x) * 2;  // se recalcula en cada imagen
  } else {
    g_out_w = g_gpu ? kSnesW : kTopW, g_out_x0 = 0, g_pitch = kSnesW * 4;  // con la GPU los carteles se hacen a 256 y la GPU estira
    for (int x = 0; x < kTopW; x++) g_colmap[x] = (x * kSnesW / kTopW) * 2;
  }
  ClearTopScreen();  // borra los bordes del modo anterior
  g_gclear = 1;
  GpuMixReset();
}

// Modo ancho: el PPU dibujo (256 + izq + der) pixeles y dejo el resto en negro. Se eligen las
// 400 columnas del buffer que contienen esa zona, centrada (si hay menos de 400, quedan franjas negras).
static void UpdateWideWindow(void) {
  int c0 = kWideMargin + g_ppu_view_x0;  // el PPU decide que x del juego va en la columna 0
  if (c0 < 0) c0 = 0;
  if (c0 > kBufW - kTopW) c0 = kBufW - kTopW;
  for (int x = 0; x < kTopW; x++)
    g_colmap[x] = (c0 + x) * 2;
}

// ---------------------------------------------------------------------------
// Pantalla de arriba con la GPU. El PPU dibuja en un buffer lineal (RGB565, 16 bits por pixel).
// Cada imagen: un hilo aparte la copia por hardware a una textura, la dibuja y la presenta, mientras la CPU
// principal ya dibuja la siguiente imagen en el otro buffer. La GPU gira la imagen sola.
static C3D_RenderTarget *g_gtop;
static C3D_Tex g_gtex[2][2];  // [0: 512 de ancho, 1: 1024][doble buffer]
static uint8 *g_gbuf[2];
static uint8 *g_gpix;         // buffer en el que dibuja ahora el PPU
static uint8 *g_gsnap;
static int g_gsnap_ok, g_gflip, g_gbufi;
static Thread g_gthread;
static LightEvent g_greq, g_gdone;
static volatile int g_gquit;
static uint8 *g_gsub[2];      // capa secundaria (RGBA5551) de cada buffer; mismo pitch que el buffer principal
static uint8 g_ggl[2][256];   // por linea: 0 sin mezcla GPU, 1 suma con mitad, 2 suma entera
static C3D_Tex g_gstex[2][2];
static uint8 *g_gsnap_sub;
static uint8 g_gsnap_gl[256];
enum { kMaxRuns = 8 };
static struct { uint8 *src, *ssrc; C3D_Tex *tex, *stex; Tex3DS_SubTexture st; float x, sx; int tw, clear, nrun;
                struct { int y0, y1, mode; } run[kMaxRuns]; } g_gjob;
static int g_bot_dirty = 1;  // la pantalla de abajo solo se sube cuando UiStep la toco
static unsigned g_gp_up, g_gp_dr, g_gp_sw;  // us por imagen: espera del principal / trabajo del hilo / pantalla de abajo
enum { kGpuBytes = 2048 * kSnesH };

// Pone el buffer en el que dibuja el PPU (y, con la mezcla por GPU, su capa secundaria y su tabla por lineas).
static void GpuBind(void) {
  g_gpix = g_gbuf[g_gbufi];
  g_pix = g_gpix;
  g_ppu_sub = g_gmix ? g_gsub[g_gbufi] : NULL;
  g_ppu_gl = g_gmix ? g_ggl[g_gbufi] : NULL;
}

static void GpuThreadMain(void *arg) {
  (void)arg;
  u64 acc = 0, last = osGetTime();
  int n = 0;
  for (;;) {
    LightEvent_Wait(&g_greq);
    if (g_gquit) break;
    u64 t0 = svcGetSystemTick();
    const int tw = g_gjob.tw;
    GSPGPU_FlushDataCache(g_gjob.src, (size_t)tw * 2 * kSnesH);
    GX_DisplayTransfer((u32 *)g_gjob.src, GX_BUFFER_DIM(tw, kSnesH), (u32 *)g_gjob.tex->data, GX_BUFFER_DIM(tw, kSnesH),
                       GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(1) | GX_TRANSFER_RAW_COPY(0) |
                       GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGB565) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB565) |
                       GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
    gspWaitForPPF();
    if (g_gjob.nrun) {  // segunda textura: la capa secundaria, con el alfa que marca donde se mezcla
      GSPGPU_FlushDataCache(g_gjob.ssrc, (size_t)tw * 2 * kSnesH);
      GX_DisplayTransfer((u32 *)g_gjob.ssrc, GX_BUFFER_DIM(tw, kSnesH), (u32 *)g_gjob.stex->data, GX_BUFFER_DIM(tw, kSnesH),
                         GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(1) | GX_TRANSFER_RAW_COPY(0) |
                         GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGB5A1) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB5A1) |
                         GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
      gspWaitForPPF();
    }
    C3D_FrameBegin(0);
    if (g_gjob.clear) C2D_TargetClear(g_gtop, C2D_Color32(0, 0, 0, 255));
    C2D_SceneBegin(g_gtop);
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_ALL);  // las dos pasadas van una encima de otra, en orden
    C2D_Image img = { g_gjob.tex, &g_gjob.st };
    C2D_DrawImageAt(img, g_gjob.x, (float)kOffY, 0.0f, NULL, g_gjob.sx, 1.0f);
    if (g_gjob.nrun) {
      // Se dibuja la capa secundaria encima, con mezcla: alfa 0 (sin mezcla) no cambia nada; alfa 1 suma el color
      // de la subpantalla, a la mitad (modo 1: color * 0,5 + fondo * 0,5) o entero (modo 2: color + fondo).
      C2D_ImageTint tint;
      for (int k = 0; k < g_gjob.nrun; k++) {
        const int y0 = g_gjob.run[k].y0, y1 = g_gjob.run[k].y1, full = g_gjob.run[k].mode == 2;
        C2D_Flush();
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, full ? GPU_ONE : GPU_ONE_MINUS_SRC_ALPHA,
                       GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
        C2D_AlphaImageTint(&tint, full ? 1.0f : 0.5f);
        Tex3DS_SubTexture sst = g_gjob.st;
        sst.height = (u16)(y1 - y0);
        sst.top = 1.0f - y0 / 256.0f;
        sst.bottom = 1.0f - y1 / 256.0f;
        C2D_Image simg = { g_gjob.stex, &sst };
        C2D_DrawImageAt(simg, g_gjob.x, (float)(kOffY + y0), 0.0f, &tint, g_gjob.sx, 1.0f);
      }
      C2D_Flush();
      C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA,
                     GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);  // lo normal de citro2d
    }
    C3D_FrameEnd(0);
    acc += svcGetSystemTick() - t0;
    n++;
    u64 now = osGetTime();
    if (now - last >= 1000) {
      g_gp_dr = (unsigned)(acc * 1000000ULL / SYSCLOCK_ARM11 / n);
      acc = 0; n = 0; last = now;
    }
    LightEvent_Signal(&g_gdone);
  }
}

static int GpuInit(void) {
  if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE)) { g_gdiag = 1; return 0; }
  if (!C2D_Init(C2D_DEFAULT_MAX_OBJECTS)) { g_gdiag = 2; C3D_Fini(); return 0; }
  C2D_Prepare();
  g_gtop = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
  g_gbuf[0] = (uint8 *)linearAlloc(kGpuBytes + 4096);
  g_gbuf[1] = (uint8 *)linearAlloc(kGpuBytes + 4096);
  g_gsnap = (uint8 *)malloc(kGpuBytes);
  bool ok = g_gtop && g_gbuf[0] && g_gbuf[1] && g_gsnap;
  int made = 0;
  for (int t = 0; ok && t < 2; t++)
    for (int i = 0; ok && i < 2; i++) {
      ok = C3D_TexInit(&g_gtex[t][i], t ? 1024 : 512, 256, GPU_RGB565);
      if (ok) { C3D_TexSetFilter(&g_gtex[t][i], GPU_NEAREST, GPU_NEAREST); made++; }
    }
  if (ok) {
    LightEvent_Init(&g_greq, RESET_ONESHOT);
    LightEvent_Init(&g_gdone, RESET_ONESHOT);
    LightEvent_Signal(&g_gdone);  // al principio no hay ninguna imagen pendiente
    g_gquit = 0;
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    g_gthread = threadCreate(GpuThreadMain, NULL, 32 * 1024, prio - 1 < 0x18 ? 0x18 : prio - 1, 0, false);
    ok = g_gthread != NULL;
  }
  if (!ok) {
    g_gdiag = !(g_gtop && g_gbuf[0] && g_gbuf[1] && g_gsnap) ? 3 : (made < 4 ? 4 : 5);
    for (int j = 0; j < made; j++) C3D_TexDelete(&g_gtex[j / 2][j % 2]);
    if (g_gbuf[0]) linearFree(g_gbuf[0]);
    if (g_gbuf[1]) linearFree(g_gbuf[1]);
    if (g_gsnap) free(g_gsnap);
    g_gbuf[0] = g_gbuf[1] = NULL; g_gsnap = NULL;
    C2D_Fini(); C3D_Fini();
    return 0;
  }
  memset(g_gbuf[0], 0, kGpuBytes + 4096);
  memset(g_gbuf[1], 0, kGpuBytes + 4096);
  g_gbufi = 0;
  g_gmix = 0;
  if (g_want_gmix) {  // capa secundaria para la mezcla por GPU
    g_gsub[0] = (uint8 *)linearAlloc(kGpuBytes + 4096);
    g_gsub[1] = (uint8 *)linearAlloc(kGpuBytes + 4096);
    g_gsnap_sub = (uint8 *)malloc(kGpuBytes);
    bool sok = g_gsub[0] && g_gsub[1] && g_gsnap_sub;
    int sm = 0;
    for (int t = 0; sok && t < 2; t++)
      for (int i = 0; sok && i < 2; i++) {
        sok = C3D_TexInit(&g_gstex[t][i], t ? 1024 : 512, 256, GPU_RGBA5551);
        if (sok) { C3D_TexSetFilter(&g_gstex[t][i], GPU_NEAREST, GPU_NEAREST); sm++; }
      }
    if (sok) {
      memset(g_gsub[0], 0, kGpuBytes + 4096);
      memset(g_gsub[1], 0, kGpuBytes + 4096);
      memset(g_ggl, 0, sizeof(g_ggl));
      g_gmix = 1;
    } else {
      g_gdiag = 6;
      for (int j = 0; j < sm; j++) C3D_TexDelete(&g_gstex[j / 2][j % 2]);
      if (g_gsub[0]) linearFree(g_gsub[0]);
      if (g_gsub[1]) linearFree(g_gsub[1]);
      if (g_gsnap_sub) free(g_gsnap_sub);
      g_gsub[0] = g_gsub[1] = NULL; g_gsnap_sub = NULL;
    }
  }
  GpuBind();
  return 1;
}

static void GpuShutdown(void) {
  g_gquit = 1;
  LightEvent_Signal(&g_greq);
  threadJoin(g_gthread, U64_MAX);
  threadFree(g_gthread);
  for (int j = 0; j < 4; j++) C3D_TexDelete(&g_gtex[j / 2][j % 2]);
  linearFree(g_gbuf[0]);
  linearFree(g_gbuf[1]);
  free(g_gsnap);
  if (g_gmix) {
    g_gmix = 0;
    g_ppu_sub = NULL;
    g_ppu_gl = NULL;
    for (int j = 0; j < 4; j++) C3D_TexDelete(&g_gstex[j / 2][j % 2]);
    linearFree(g_gsub[0]);
    linearFree(g_gsub[1]);
    free(g_gsnap_sub);
  }
  C2D_Fini();
  C3D_Fini();
}

// Pausa (opciones, barra rapida): la imagen no se vuelve a dibujar, asi que se guarda una copia limpia
// (la ultima imagen dibujada esta en el otro buffer) y se repone cada imagen antes de pintar encima.
static void GpuPauseBase(void) {
  if (!g_gsnap_ok) {
    memcpy(g_gsnap, g_gbuf[g_gbufi ^ 1], kGpuBytes);
    if (g_gmix) {
      memcpy(g_gsnap_sub, g_gsub[g_gbufi ^ 1], kGpuBytes);
      memcpy(g_gsnap_gl, g_ggl[g_gbufi ^ 1], sizeof(g_gsnap_gl));
    }
    g_gsnap_ok = 1;
  }
  memcpy(g_gpix, g_gsnap, kGpuBytes);
  if (g_gmix) {
    memcpy(g_gsub[g_gbufi], g_gsnap_sub, kGpuBytes);
    memcpy(g_ggl[g_gbufi], g_gsnap_gl, sizeof(g_gsnap_gl));
  }
}

// Al cambiar de vista cambia el pitch: la capa secundaria vieja ya no sirve (y debe quedar en cero).
static void GpuMixReset(void) {
  if (!g_gmix) return;
  LightEvent_Wait(&g_gdone);  // el hilo ya no lee estos buffers
  LightEvent_Signal(&g_gdone);
  for (int i = 0; i < 2; i++) memset(g_gsub[i], 0, kGpuBytes + 4096);
  memset(g_ggl, 0, sizeof(g_ggl));
  g_gsnap_ok = 0;
}
static void GpuNewFrame(void) { g_gsnap_ok = 0; }

// Columna de la imagen que corresponde a la columna de salida xo (ver BannerPut)
static inline int GpuCol(int xo) { return g_mode == kModeWide ? (g_colmap[xo] >> 1) : xo; }

static void PresentFrame(void) {
  if (!g_gpu) {
    gfxFlushBuffers();
    gfxSwapBuffers();
    return;
  }
  u64 p0 = svcGetSystemTick();
  LightEvent_Wait(&g_gdone);  // el hilo ya termino con la imagen anterior (normalmente no espera nada)
  u64 p1 = svcGetSystemTick();

  const bool wide = g_mode == kModeWide;
  const int tw = wide ? 1024 : 512;
  g_gjob.src = g_gpix;
  g_gjob.tex = &g_gtex[wide ? 1 : 0][g_gflip];
  g_gjob.stex = &g_gstex[wide ? 1 : 0][g_gflip];
  g_gflip ^= 1;
  g_gjob.tw = tw;
  g_gjob.x = 0.0f;
  g_gjob.sx = 1.0f;
  if (wide) {
    int c0 = g_colmap[0] >> 1;
    g_gjob.st.width = kTopW;
    g_gjob.st.left = c0 / (float)tw;
    g_gjob.st.right = (c0 + kTopW) / (float)tw;
  } else {
    g_gjob.st.width = kSnesW;
    g_gjob.st.left = 0.0f;
    g_gjob.st.right = kSnesW / (float)tw;
    if (g_mode == kModeStretch) g_gjob.sx = kTopW / (float)kSnesW;
    else g_gjob.x = (float)kOffX;
  }
  g_gjob.st.height = kSnesH;
  g_gjob.st.top = 1.0f;
  g_gjob.st.bottom = 1.0f - kSnesH / 256.0f;
  g_gjob.clear = g_gclear;  // limpiar solo al arrancar y al cambiar de vista
  g_gclear = 0;
  // Mezcla por GPU: tramos de lineas seguidas con el mismo modo (las lineas sin mezcla del medio no molestan: su
  // fila de la capa secundaria es toda de alfa 0).
  g_gjob.nrun = 0;
  g_gjob.ssrc = NULL;
  g_gmix_lines = 0;
  if (g_gmix) {
    const uint8 *gl = g_ggl[g_gbufi];
    for (int y = 0; y < kSnesH; y++) g_gmix_lines += gl[y] != 0;
    int y = 0;
    while (y < kSnesH && g_gjob.nrun < kMaxRuns) {
      if (!gl[y]) { y++; continue; }
      const int m = gl[y];
      int y1 = y + 1, last = y + 1;
      for (; y1 < kSnesH && (gl[y1] == 0 || gl[y1] == m); y1++)
        if (gl[y1]) last = y1 + 1;
      g_gjob.run[g_gjob.nrun].y0 = y;
      g_gjob.run[g_gjob.nrun].y1 = last;
      g_gjob.run[g_gjob.nrun].mode = m;
      g_gjob.nrun++;
      y = last;
    }
    if (g_gjob.nrun) g_gjob.ssrc = g_gsub[g_gbufi];
  }
  LightEvent_Signal(&g_greq);

  g_gbufi ^= 1;  // el PPU dibuja la siguiente imagen en el otro buffer
  GpuBind();

  u64 p2 = svcGetSystemTick();
  if (g_bot_dirty) {
    u16 bw, bh;
    u8 *bfb = gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &bw, &bh);
    GSPGPU_FlushDataCache(bfb, (size_t)bw * bh * gspGetBytesPerPixel(gfxGetScreenFormat(GFX_BOTTOM)));
    g_bot_dirty = 0;
  }
  u64 p3 = svcGetSystemTick();

  static u64 acc[2]; static int cnt; static u64 last;
  acc[0] += p1 - p0; acc[1] += p3 - p2; cnt++;
  u64 now = osGetTime();
  if (now - last >= 1000) {
    g_gp_up = (unsigned)(acc[0] * 1000000ULL / SYSCLOCK_ARM11 / cnt);
    g_gp_sw = (unsigned)(acc[1] * 1000000ULL / SYSCLOCK_ARM11 / cnt);
    acc[0] = acc[1] = 0; cnt = 0; last = now;
  }
}

// Version de 16 bits (RGB565): 4 pixeles = 8 bytes. Un pixel del juego 0x00RRGGBB pasa a 5-6-5
// (el SNES solo tiene 5 bits por color, asi que casi no se pierde nada).
// El PPU deja cada pixel en RGB565 (2 bytes). Con la pantalla de arriba en 16 bits se copia tal cual.
// 4 pixeles = 8 bytes de una columna.
static void BlitToTopScreen16(const uint8 *src, size_t pitch) {
  u16 w, h;
  u8 *fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &w, &h);
  const int out_w = g_out_w;
  for (int y = 0; y < kSnesH; y += 4) {
    u32a *d = (u32a *)(fb + (g_out_x0 * kTopH + (kTopH - 1 - kOffY - 3 - y)) * 2);
    const uint8 *row = src + y * pitch;
    for (int x = 0; x < out_w; x++) {
      const uint8 *s = row + g_colmap[x];
      uint32 p0 = *(const u16 *)(s);
      uint32 p1 = *(const u16 *)(s + pitch);
      uint32 p2 = *(const u16 *)(s + pitch * 2);
      uint32 p3 = *(const u16 *)(s + pitch * 3);
      d[0] = p3 | p2 << 16;
      d[1] = p1 | p0 << 16;
      d += kTopH / 2;  // siguiente columna (480 bytes)
    }
  }
}

// RGB565 -> 0x00RRGGBB (para la pantalla de arriba en 24 bits)
#define E565(p) ((((p) & 0xF800) << 8 | ((p) & 0xE000) << 3) | (((p) & 0x07E0) << 5 | ((p) & 0x0600) >> 1) | (((p) & 0x001F) << 3 | ((p) & 0x001C) >> 2))

// Copia a la pantalla superior. Cada pasada escribe 4 pixeles (12 bytes) de una columna.
static void BlitToTopScreen(const uint8 *src, size_t pitch) {
  if (g_gpu) return;  // con la GPU la imagen se sube en PresentFrame
  if (g_top16) { BlitToTopScreen16(src, pitch); return; }
  u16 w, h;
  u8 *fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &w, &h);
  const int out_w = g_out_w;
  for (int y = 0; y < kSnesH; y += 4) {
    u32a *d = (u32a *)(fb + (g_out_x0 * kTopH + (kTopH - 1 - kOffY - 3 - y)) * 3);
    const uint8 *row = src + y * pitch;
    for (int x = 0; x < out_w; x++) {
      const uint8 *s = row + g_colmap[x];
      uint32 q0 = *(const u16 *)(s);
      uint32 q1 = *(const u16 *)(s + pitch);
      uint32 q2 = *(const u16 *)(s + pitch * 2);
      uint32 q3 = *(const u16 *)(s + pitch * 3);
      uint32 p0 = E565(q0), p1 = E565(q1), p2 = E565(q2), p3 = E565(q3);
      d[0] = (p3 & 0xFFFFFF) | (p2 << 24);
      d[1] = ((p2 >> 8) & 0xFFFF) | (p1 << 16);
      d[2] = ((p1 >> 16) & 0xFF) | (p0 << 8);
      d += kTopH * 3 / 4;  // siguiente columna (720 bytes)
    }
  }
}

// ---------------------------------------------------------------------------

static unsigned TicksToUs(u64 ticks) {
  return (unsigned)(ticks * 1000000ULL / SYSCLOCK_ARM11);
}

// ---------------------------------------------------------------------------
// Pantalla inferior (320x240, RGB565, guardada por columnas: pixel (x,y) en x*240 + (239-y)).
// Arriba (filas de texto 0-5): datos de depuracion. En medio: mapa, corazones, magia, objetos.
// Abajo: dos botones tactiles. El texto sale por la consola de libctru (celdas de 8x8) y los
// graficos se dibujan directamente en el framebuffer; no se pisan porque usan zonas distintas.
// ---------------------------------------------------------------------------

enum { kBotW = 320, kBotH = 240 };
static u16 *g_bot;
static bool g_bot_ok;
#define kShowDebug 0  // 1 = muestra el boton Debug y el texto de diagnostico (solo para desarrollo)
static bool g_debug_on;

static inline u16 Rgb565(uint32 rgb) {  // 0xRRGGBB
  return ((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F);
}

static void FillRect(int x, int y, int w, int h, u16 c) {
  for (int xx = 0; xx < w; xx++) {
    u16 *col = g_bot + (x + xx) * kBotH + (kBotH - 1 - y);
    for (int yy = 0; yy < h; yy++)
      col[-yy] = c;
  }
}

static void Rect(int x, int y, int w, int h, u16 c) {  // borde de 1 pixel
  FillRect(x, y, w, 1, c);
  FillRect(x, y + h - 1, w, 1, c);
  FillRect(x, y, 1, h, c);
  FillRect(x + w - 1, y, 1, h, c);
}

// Texto en la pantalla inferior. Escribir por la consola es lento, asi que solo se escribe lo que
// cambio, y como maximo g_say_budget textos por imagen (el resto queda para la siguiente).
static struct { int key; char s[48]; } g_sc[64];
static int g_sc_n;
static int g_say_budget = 1000;
static void Say(int row, int col, const char *fmt, ...) {
  char b[48];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof(b), fmt, ap);
  va_end(ap);
  // La consola mide 40 columnas: si el texto llega a la ultima columna, el cursor salta a la linea
  // siguiente y lo que siga se escribe encima del mapa (cuadro negro). Se recorta para que no pase.
  int maxlen = 39 - col;
  if (maxlen < 1) maxlen = 1;
  if ((int)strlen(b) > maxlen) b[maxlen] = 0;
  int key = row * 64 + col, i = 0;
  while (i < g_sc_n && g_sc[i].key != key) i++;
  if (i == g_sc_n) {
    if (g_sc_n == 64) return;
    g_sc[g_sc_n].key = key, g_sc[g_sc_n].s[0] = 0x01, g_sc[g_sc_n].s[1] = 0, g_sc_n++;
  }
  if (!strcmp(g_sc[i].s, b) || g_say_budget <= 0) return;
  g_say_budget--;
  strcpy(g_sc[i].s, b);
  printf("\x1b[%d;%dH%s", row + 1, col + 1, b);
}

// --- Mapa del reino ---------------------------------------------------------
// Se arma al inicio, a partir de los datos del propio juego (los mismos del mapa que se abre con X),
// una imagen de 512x512 para el Mundo de la Luz y otra para el Oscuro. Las tierras ocupan solo el
// centro (pixeles 128..383) y 1 pixel de imagen = 16 del mundo: x_imagen = 128 + x_mundo / 16.
// Se ve un recorte de 150x150 con 4 niveles de zoom; sigue a Link o se arrastra con el dedo.
// Se marca a Link y los objetivos (cristales / pendientes que faltan), igual que el juego.
enum { kImgN = 512, kViewW = 150, kViewH = 150, kViewX = 4, kViewY = 58, kLandLo = 120, kLandHi = 392 };
static u16 g_img[2][kImgN * kImgN];
static u16 g_view[kViewW * kViewH];  // recorte ya escalado, en el orden del framebuffer (por columnas, Y invertida)
static int g_view_key[5] = { -1, -1, -1, -1, -1 };
static unsigned g_map_sig = 1;
static int g_zoom = 1;       // 0 todo el mapa ... 3 muy cerca
static bool g_follow = true;  // el mapa sigue a Link
static int g_cx = kImgN / 2, g_cy = kImgN / 2;  // centro de la vista (en pixeles de la imagen)
static int g_last_lx = kImgN / 2, g_last_ly = kImgN / 2;
static const int kZoomScale[4] = { 464, 256, 128, 64 };  // pixeles de imagen por pixel de pantalla (x256)
static unsigned g_ui_frames;

static bool OnOverworld(void) { return main_module_index == 9; }

static void MapInit(void) {
  WorldMap_RenderImage(g_img[0], 0);
  WorldMap_RenderImage(g_img[1], 1);
}

static inline void ClipFill(int x, int y, int w, int h, u16 c) {
  int x1 = x + w, y1 = y + h;
  if (x < kViewX) x = kViewX;
  if (y < kViewY) y = kViewY;
  if (x1 > kViewX + kViewW) x1 = kViewX + kViewW;
  if (y1 > kViewY + kViewH) y1 = kViewY + kViewH;
  if (x1 > x && y1 > y) FillRect(x, y, x1 - x, y1 - y, c);
}

static const char *const kIcoPend[11] = {
  "...kkkkk...", "..k.....k..", "..k.....k..", "...kk.kk...", "....kkk....", "...kaaak...", "..kawaaak..", "..kaaaaak..", "..kaaaabk..", "...kabbk...", "....kkk...." };
static const char *const kIcoCrys[11] = {
  "....kkk....", "...kwaak...", "..kwaaaak..", ".kwaaaaabk.", "kwaaaaaabbk", ".kaaaaabbk.", "..kaaabbk..", "...kaabk...", "....kbk....", ".....k.....", "..........." };
static const char *const kIcoSword[11] = {
  ".....k.....", "....kwk....", "....kwk....", "....kwk....", "....kwk....", "....kwk....", "..kkkkkkk..", "..kaaaaak..", "..kkkkkkk..", ".....kak...", ".....kk...." };
static const char *const kIcoTower[11] = {
  "..k.k.k.k..", "..kkkkkkk..", "...kaaak...", "...kabak...", "...kaaak...", "...kakak...", "...kaaak...", "..kkkkkkk..", "..kaaaaak..", "..kaaaaak..", "..kkkkkkk.." };
static const char *const kIcoGoal[11] = {
  "..kkkkkkk..", ".kaaaaaaak.", ".kawwaaaak.", ".kawaaaaak.", ".kaaaaaabk.", "..kaaaabk..", "...kaabk...", "....kbk....", ".....k.....", "...........", "..........." };
static const char *const kIcoSkull[9] = {
  "..wwwww..", ".wwwwwww.", "wwwwwwwww", "wkkwwwkkw", "wkkwwwkkw", "wwwwkwwww", ".wwwwwww.", "..wkwkw..", "..wwwww.." };

typedef struct { u16 a, b, w; } IcoPal;
static IcoPal MkPal(uint32 a, uint32 b, uint32 w) { IcoPal p = { Rgb565(a), Rgb565(b), Rgb565(w) }; return p; }

static inline void SetPx(int x, int y, u16 c) {
  if (x < kViewX || x >= kViewX + kViewW || y < kViewY || y >= kViewY + kViewH) return;
  g_bot[x * kBotH + (kBotH - 1 - y)] = c;
}

// Dibuja un icono de letras (k borde, a color, b sombra, w brillo) centrado en (cx, cy).
static void DrawIcon(int cx, int cy, const char *const *rows, int w, int h, IcoPal p, u16 outline) {
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      char ch = rows[y][x];
      u16 c;
      switch (ch) {
      case 'k': c = outline; break;
      case 'a': c = p.a; break;
      case 'b': c = p.b; break;
      case 'w': c = p.w; break;
      default: continue;
      }
      SetPx(cx - w / 2 + x, cy - h / 2 + y, c);
    }
}


// Marcador de Link en los mapas de la pantalla de abajo: flecha roja que apunta hacia donde mira Link.
// (Mas adelante se cambiara por un dibujo de Link.)
static const char *const kArrowUp[11] = {
  ".....k.....",
  "....krk....",
  "...krrrk...",
  "..krrrrrk..",
  ".krrrrrrrk.",
  "kkkkrrrkkkk",
  "....krk....",
  "....krk....",
  "....krk....",
  "....kkk....",
  "..........." };
static u16 GrayOf(uint32 rgb) {
  uint32 l = (((rgb >> 16) & 255) * 30 + ((rgb >> 8) & 255) * 59 + (rgb & 255) * 11) / 100;
  return Rgb565((l << 16) | (l << 8) | l);
}
static void DrawLinkIcon(int cx, int cy, bool gray, bool bright_outline) {
  int dir = (link_direction_facing >> 1) & 3;  // 0 arriba, 1 abajo, 2 izquierda, 3 derecha
  u16 red = gray ? GrayOf(0xE02828) : Rgb565(0xE02828);
  for (int y = 0; y < 11; y++)
    for (int x = 0; x < 11; x++) {
      char ch = dir == 0 ? kArrowUp[y][x] : dir == 1 ? kArrowUp[10 - y][x] : dir == 2 ? kArrowUp[x][y] : kArrowUp[10 - x][y];
      if (ch == '.') continue;
      u16 c = ch == 'k' ? (bright_outline ? 0xFFFF : 0) : red;
      SetPx(cx - 5 + x, cy - 5 + y, c);
    }
}

static void DrawObjectiveIcon(int cx, int cy, int kind, u16 outline) {
  switch (kind) {
  case 1: DrawIcon(cx, cy, kIcoPend, 11, 11, MkPal(0x40D050, 0x208030, 0xE8FFE8), outline); break;
  case 2: DrawIcon(cx, cy, kIcoPend, 11, 11, MkPal(0xE04848, 0xA02020, 0xFFE0E0), outline); break;
  case 3: DrawIcon(cx, cy, kIcoPend, 11, 11, MkPal(0x4888F0, 0x2048B0, 0xE0F0FF), outline); break;
  case 4: DrawIcon(cx, cy, kIcoSword, 11, 11, MkPal(0xE0B020, 0xA07010, 0xD8ECFF), outline); break;
  case 5: DrawIcon(cx, cy, kIcoCrys, 11, 11, MkPal(0xA868E8, 0x6838A8, 0xF4E8FF), outline); break;
  case 6: DrawIcon(cx, cy, kIcoTower, 11, 11, MkPal(0xC8C8D0, 0x787888, 0xFFFFFF), outline); break;
  default: DrawIcon(cx, cy, kIcoGoal, 11, 11, MkPal(0xFFD030, 0xC08000, 0xFFF8B0), outline); break;
  }
}

// --- Mapa de mazmorra ---
// Mismas reglas que el mapa del juego: las habitaciones solo aparecen si ya se visitaron (por cuartos de
// habitacion) o si Link tiene el MAPA de esa mazmorra; el jefe y los cofres sin abrir, solo con la BRUJULA.
static DungMap3ds g_dm;
static unsigned g_dm_sig = 1;
static bool g_dm_force = true;
static int g_dfloor;
static bool g_dfollow = true;
static bool g_page_dungeon;

static void DrawChest(int x, int y) {
  FillRect(x, y, 7, 5, 0);
  FillRect(x + 1, y + 1, 5, 3, Rgb565(0xB07020));
  FillRect(x + 1, y + 1, 5, 1, Rgb565(0xF0C040));
  FillRect(x + 3, y + 2, 1, 2, Rgb565(0xFFFFFF));
}

static void DrawDungeonMap(void) {
  const DungMap3ds *m = &g_dm;
  int lf = m->link_floor >= 0 ? m->link_floor : 0;
  if (g_dfollow) g_dfloor = lf;
  if (g_dfloor < 0) g_dfloor = 0;
  if (g_dfloor >= m->nfloors) g_dfloor = m->nfloors - 1;
  int f = g_dfloor;
  unsigned phase = (g_ui_frames / 8) & 1;
  bool link_here = m->link_floor == f;
  unsigned sig = 17 + m->dung * 31 + f * 7 + phase + m->have_map * 3 + m->have_compass * 5 + (link_here ? 1000 + m->link_cell : 0)
                 + (link_here ? (m->link_sx >> 5) * 37 + (m->link_sy >> 5) * 41 : 0) + (m->boss_floor == f ? 9999 + m->boss_cell : 0);
  for (int i = 0; i < 25; i++)
    sig = (sig * 31 + m->room[f][i]) * 31 + m->quad[f][i] * 7 + m->vis[f][i] * 13 + m->chests[f][i] * 17;
  if (sig == g_dm_sig) return;
  g_dm_sig = sig;

  FillRect(kViewX, kViewY, kViewW, kViewH, Rgb565(0x080C14));
  const u16 cvis = Rgb565(0x5A8CE0), cmap = Rgb565(0x2C3C60), ccur = Rgb565(0x8CC0FF);
  for (int r = 0; r < 5; r++)
    for (int c = 0; c < 5; c++) {
      int i = r * 5 + c;
      if (m->room[f][i] == 0xF) continue;
      int cx = kViewX + 4 + c * 29, cy = kViewY + 4 + r * 29;
      bool cur = link_here && m->link_cell == i;
      for (int q = 0; q < 4; q++) {
        if (!(m->quad[f][i] & (1 << q))) continue;
        bool vis = m->vis[f][i] & (1 << q);
        if (!vis && !m->have_map) continue;
        FillRect(cx + (q & 1) * 13, cy + (q >> 1) * 13, 12, 12, vis ? (cur ? ccur : cvis) : cmap);
      }
      if (m->have_compass && m->chests[f][i]) {
        int n = m->chests[f][i] > 6 ? 6 : m->chests[f][i];
        for (int k = 0; k < n; k++)
          DrawChest(cx + 1 + (k % 3) * 8, cy + 6 + (k / 3) * 7);
      }
    }
  if (m->boss_floor == f) {
    int i = m->boss_cell;
    int cx = kViewX + 4 + (i % 5) * 29 + 12, cy = kViewY + 4 + (i / 5) * 29 + 12;
    DrawIcon(cx, cy, kIcoSkull, 9, 9, MkPal(0, 0, phase ? 0xFF3030 : 0xFFFFFF), Rgb565(0));
  }
  if (link_here) {
    int i = m->link_cell;
    int px = kViewX + 4 + (i % 5) * 29 + ((m->link_sx * 25) >> 9), py = kViewY + 4 + (i / 5) * 29 + ((m->link_sy * 25) >> 9);
    DrawLinkIcon(px, py, false, phase != 0);
  }
  Rect(kViewX - 1, kViewY - 1, kViewW + 2, kViewH + 2, 0xFFFF);
}

static void DrawMiniMap(void) {
  bool here = OnOverworld();
  int lx = here ? 128 + (link_x_coord >> 4) : g_last_lx;
  int ly = here ? 128 + (link_y_coord >> 4) : g_last_ly;
  lx = lx < 0 ? 0 : lx >= kImgN ? kImgN - 1 : lx;
  ly = ly < 0 ? 0 : ly >= kImgN ? kImgN - 1 : ly;
  if (here) g_last_lx = lx, g_last_ly = ly;
  if (g_follow) g_cx = lx, g_cy = ly;
  int sc = kZoomScale[g_zoom];
  int spanx = (kViewW * sc) >> 8, spany = (kViewH * sc) >> 8;
  int ox = g_cx - spanx / 2, oy = g_cy - spany / 2;
  ox = ox < kLandLo ? kLandLo : ox > kLandHi - spanx ? kLandHi - spanx : ox;
  oy = oy < kLandLo ? kLandLo : oy > kLandHi - spany ? kLandHi - spany : oy;
  g_cx = ox + spanx / 2, g_cy = oy + spany / 2;  // asi arrastrar no se "pasa" del borde

  uint16 obj[14];
  uint8 okind[7];
  int n = WorldMap_GetObjectives(obj, okind, 7);
  unsigned phase = (g_ui_frames / 8) & 1;
  unsigned sig = (unsigned)(ox * 31 + oy) * 31 + (unsigned)(lx * 31 + ly) * 7 + g_zoom * 3 + phase + (here ? 11 : 0) + (is_in_dark_world ? 101 : 0) + n * 977;
  for (int i = 0; i < n * 2; i++) sig = sig * 31 + obj[i];
  for (int i = 0; i < n; i++) sig = sig * 31 + okind[i];
  if (sig == g_map_sig) return;
  g_map_sig = sig;

  // 1) recorte escalado (solo si cambio el recorte)
  int world = is_in_dark_world ? 1 : 0;
  if (g_view_key[0] != ox || g_view_key[1] != oy || g_view_key[2] != g_zoom || g_view_key[3] != world) {
    g_view_key[0] = ox, g_view_key[1] = oy, g_view_key[2] = g_zoom, g_view_key[3] = world;
    const u16 *img = g_img[world];
    int sx_of[kViewW];
    for (int vx = 0; vx < kViewW; vx++) {
      int sx = ox + ((vx * sc) >> 8);
      sx_of[vx] = sx >= kImgN ? kImgN - 1 : sx;
    }
    for (int vy = 0; vy < kViewH; vy++) {
      int sy = oy + ((vy * sc) >> 8);
      const u16 *row = img + (sy >= kImgN ? kImgN - 1 : sy) * kImgN;
      u16 *dst = g_view + (kViewH - 1 - vy);
      for (int vx = 0; vx < kViewW; vx++)
        dst[vx * kViewH] = row[sx_of[vx]];
    }
  }
  for (int vx = 0; vx < kViewW; vx++)
    memcpy(g_bot + (kViewX + vx) * kBotH + (kBotH - 1 - (kViewY + kViewH - 1)), g_view + vx * kViewH, kViewH * 2);

  // 2) marcas
  for (int i = 0; i < n; i++) {
    int ix = 128 + (obj[i * 2] >> 4), iy = 128 + (obj[i * 2 + 1] >> 4);
    int px = kViewX + (((ix - ox) << 8) / sc), py = kViewY + (((iy - oy) << 8) / sc);
    if (px < kViewX - 6 || px > kViewX + kViewW + 6 || py < kViewY - 6 || py > kViewY + kViewH + 6) continue;
    DrawObjectiveIcon(px, py, okind[i], phase ? 0xFFFF : Rgb565(0));
  }
  {
    int px = kViewX + (((lx - ox) << 8) / sc), py = kViewY + (((ly - oy) << 8) / sc);
    DrawLinkIcon(px, py, !here, here && phase != 0);
  }
  Rect(kViewX - 1, kViewY - 1, kViewW + 2, kViewH + 2, 0xFFFF);
}

// Elige entre el mapa del reino y el mapa de la mazmorra segun donde esta Link.
static void DrawMapArea(void) {
  if ((g_ui_frames % 6) == 0 || g_dm_force) {
    g_dm_force = false;
    DungMap3ds_Fill(&g_dm);
    bool d = g_dm.valid != 0;
    if (d != g_page_dungeon) {
      g_page_dungeon = d;
      g_map_sig = 1, g_dm_sig = 1;
      g_view_key[0] = -1;
      g_dfollow = true;
      FillRect(kViewX, kViewY, kViewW, kViewH, 0);
    }
  }
  if (g_page_dungeon) DrawDungeonMap();
  else DrawMiniMap();
}

// --- Corazones, magia y objetos ---------------------------------------------
static void DrawHeart(int x, int y, int fill) {  // fill: 0 vacio, 1 medio, 2 lleno
  static const uint8 kHeart[6] = { 0x36, 0x7F, 0x7F, 0x3E, 0x1C, 0x08 };
  const u16 red = Rgb565(0xE82020), empty = Rgb565(0x402828);
  for (int r = 0; r < 6; r++)
    for (int c = 0; c < 7; c++)
      if (kHeart[r] & (0x40 >> c))
        g_bot[(x + c) * kBotH + (kBotH - 1 - (y + r))] =
            fill == 2 || (fill == 1 && c <= 3) ? red : empty;
}

// Nombres de las mazmorras (indice de palacio del juego).
static const char *BannerName(int pd);
static const char *const kDungNames[14] = {
  "Alcantarillas", "Castillo de Hyrule", "Palacio del Este", "Palacio del Desierto", "Torre de Agahnim",
  "Palacio del Pantano", "Palacio Oscuro", "Cienaga de la Miseria", "Bosque de Calaveras", "Palacio de Hielo",
  "Torre de Hera", "Pueblo del Ladron", "Roca Tortuga", "Torre de Ganon" };

static const char *const kItemNames[20] = {
  "Arco", "Boomerang", "Gancho", "Bombas", "Hongo/Polvo", "Vara de fuego", "Vara de hielo",
  "Bombos", "Ether", "Quake", "Lampara", "Martillo", "Ocarina/Pala", "Red", "Libro",
  "Botella", "Vara Somaria", "Vara Byrna", "Capa", "Espejo" };
static const char *const kBottleContents[9] = {
  "Frasco", "Hongo", "Frasco vacio", "Pocion roja", "Pocion verde", "Pocion azul", "Hada", "Abeja", "Abeja buena" };
// Nombre de un objeto (1..24) segun el inventario activo.
static const char *QbItemName(int i);
static const char *ItemNameEs(int it) {
  int n = Hud3ds_ItemCount();
  if (it < 1 || it > n) return T("Sin objeto", "No item");
  return QbItemName(it - 1);  // nombre segun el idioma (tambien Arco de Plata, Flauta/Pala...)
}
static const uint32 kItemColors[20] = {
  0xC08040, 0x4060E0, 0x909090, 0x3030B0, 0xD04040, 0xE06020, 0x40C0E0, 0xE0A020, 0x60A0E0, 0xA06020,
  0xE0E040, 0xB0B0B0, 0x40A040, 0xC0C0FF, 0x60C060, 0x40E0E0, 0xE04040, 0x5050E0, 0xE070A0, 0xC0E0F0 };

// Los iconos se leen de los graficos y la paleta que el juego tiene cargados para la barra de arriba
// (capa BG3), asi que se ven igual que en el menu. Esos datos se pisan con otras cosas (mapa del
// reino, transiciones...), por eso se guardan en g_icon y solo se vuelven a leer cuando es seguro.
static u16 g_icon[24][16 * 16];  // por columnas, Y invertida (igual que el framebuffer)
static unsigned g_items_key = 1, g_icons_key = 0;
static bool g_icons_ok;

static void RenderItemIcon(u16 *out, int item) {
  const uint16 *tw = Hud3ds_ItemTiles(item);
  const Ppu *p = g_zenv.ppu;
  for (int t = 0; t < 4; t++) {
    int w = tw[t], tile = w & 0x3FF, pal = (w >> 10) & 7;
    int tx = (t & 1) * 8, ty = (t >> 1) * 8;
    for (int row = 0; row < 8; row++) {
      int r = (w & 0x8000) ? 7 - row : row;
      u16 pl = p->vram[(p->bgLayer[2].tileAdr + tile * 8 + r) & 0x7FFF];
      for (int col = 0; col < 8; col++) {
        int bit = (w & 0x4000) ? col : 7 - col;
        int px = ((pl >> bit) & 1) | (((pl >> (8 + bit)) & 1) << 1);
        u16 c = 0;
        if (px) {
          u16 k = p->cgram[pal * 4 + px];
          c = ((k & 31) << 11) | ((((k >> 5) & 31) << 1 | ((k >> 9) & 1)) << 5) | ((k >> 10) & 31);
        }
        out[(tx + col) * 16 + (15 - (ty + row))] = c;
      }
    }
  }
}

static unsigned g_st_key = 1;

// Corazones y contadores (rupias, bombas, flechas, llaves) se dibujan con los mismos graficos y la misma
// paleta que usa el juego: se leen del mapa de la barra (hud_tile_indices_buffer), de los graficos BG3
// y de la paleta. Esos datos se pisan con otras cosas (mapa, menus), por eso solo se redibuja cuando
// es seguro (juego normal con brillo completo).
static unsigned g_hud_key = 1;
static bool g_hud_shown;

static void DrawHudTile(int bx, int by, unsigned w) {
  const Ppu *p = g_zenv.ppu;
  int tile = w & 0x3FF, pal = (w >> 10) & 7;
  for (int row = 0; row < 8; row++) {
    int r = (w & 0x8000) ? 7 - row : row;
    u16 pl = p->vram[(p->bgLayer[2].tileAdr + tile * 8 + r) & 0x7FFF];
    for (int col = 0; col < 8; col++) {
      int bit = (w & 0x4000) ? col : 7 - col;
      int px = ((pl >> bit) & 1) | (((pl >> (8 + bit)) & 1) << 1);
      u16 c = 0;
      if (px) {
        u16 k = p->cgram[pal * 4 + px];
        c = ((k & 31) << 11) | ((((k >> 5) & 31) << 1 | ((k >> 9) & 1)) << 5) | ((k >> 10) & 31);
      }
      g_bot[(bx + col) * kBotH + (kBotH - 1 - (by + row))] = c;
    }
  }
}

// Copia un bloque de tiles de la barra del juego: columnas c0..c0+nc-1, filas r0..r0+nr-1.
static void DrawHudBlock(int bx, int by, int c0, int r0, int nc, int nr) {
  for (int r = 0; r < nr; r++)
    for (int c = 0; c < nc; c++) {
      int idx = (r0 + r) * 32 + c0 + c;
      DrawHudTile(bx + c * 8, by + r * 8, idx < 165 ? hud_tile_indices_buffer[idx] : 0x207f);
    }
}

static void DrawHud(void) {
  if (g_hudpos == 0) {
    if (g_hud_shown) {
      FillRect(164, 56, 156, 34, 0);
      FillRect(256, 94, 64, 40, 0);
    }
    g_hud_shown = false;
    g_hud_key = 1;
    return;
  }
  bool safe = (main_module_index == 7 || main_module_index == 9) && g_zenv.ppu->brightness == 15;
  if (!safe) return;
  unsigned k = 17;
  for (int i = 0; i < 165; i++) k = k * 31 + hud_tile_indices_buffer[i];
  for (int i = 0; i < 32; i++) k = k * 31 + g_zenv.ppu->cgram[i];
  if (g_hud_shown && k == g_hud_key) return;
  g_hud_key = k;
  g_hud_shown = true;
  DrawHudBlock(164, 60, 20, 1, 10, 2);  // corazones
  DrawHudBlock(256, 96, 8, 0, 4, 2);    // rupias
  DrawHudBlock(292, 96, 18, 0, 2, 2);   // llaves
  DrawHudBlock(256, 114, 12, 0, 3, 2);  // bombas
  DrawHudBlock(284, 114, 15, 0, 3, 2);  // flechas
}

// Inventario nuevo (solo QoL): se cambia con el juego en marcha, no con el menu o una transicion.
static int g_newinv_applied = -1;
static void NewInvSync(void) {
  int want = (g_qol && g_newinv_ini) ? 1 : 0;
  if (want == g_newinv_applied) return;
  if (!((main_module_index == 7 || main_module_index == 9) && submodule_index == 0)) return;
  RecursiveLock_Lock(&g_audio_lock);
  Hud3ds_SetNewInventory(want != 0);
  RecursiveLock_Unlock(&g_audio_lock);
  g_newinv_applied = want;
  g_icons_key = 0, g_items_key = 1;  // volver a leer los iconos y redibujar la rejilla
  g_icons_ok = false;
}

static void QolApplyCaps(void) {
  RecursiveLock_Lock(&g_audio_lock);
  Hud3ds_SetQolCaps(g_qol && g_qol_caps99);
  RecursiveLock_Unlock(&g_audio_lock);
}

static bool HudHideNow(void) {
  int m = main_module_index;
  if (m >= 6 && m <= 11) return true;        // mazmorra, mundo, cargas y escenas especiales
  if (m == 15 || m == 16 || m == 17) return true;  // transiciones de entrada / salida, espejo
  return m == 14 && submodule_index == 2;      // dialogos (la pausa no: su menu llega hasta arriba)
}

static void DrawStatus(void) {
  DrawHud();
  // magia (barra horizontal, mismo verde que el medidor del juego)
  unsigned k = link_magic_power * 31u + g_hudpos * 7u;
  if (k != g_st_key) {
    g_st_key = k;
    if (g_hudpos == 0) {
      FillRect(164, 80, 100, 8, 0);
    } else {
      FillRect(164, 80, 100, 8, 0);
      Rect(164, 80, 100, 8, 0xFFFF);
      FillRect(166, 82, link_magic_power * 96 / 128, 4, Rgb565(0x30D030));
    }
  }
  // objetos (5 x 4 en el inventario original, 6 x 4 en el nuevo). Los frascos (0xF35C..) y la flauta (0xF34C) entran en la clave.
  int nitems = Hud3ds_ItemCount(), cols = nitems > 20 ? 6 : 5, step = nitems > 20 ? 15 : 17;
  unsigned ik = 7 + nitems;
  for (int i = 0; i < 32; i++) ik = ik * 31 + g_ram[0xF340 + i];
  bool safe = (main_module_index == 7 || main_module_index == 9) && g_zenv.ppu->brightness == 15;
  bool icons_stale = ik != g_icons_key;
  if (icons_stale && safe) {
    for (int i = 0; i < nitems; i++)
      if (Hud3ds_Have(i + 1)) RenderItemIcon(g_icon[i], i + 1);
    g_icons_key = ik;
    g_icons_ok = true;
    g_items_key = ik * 3 + 1;  // forzar el dibujo
  }
  unsigned dk = g_icons_key * 33 + hud_cur_item;
  if (g_icons_ok && dk != g_items_key) {
    g_items_key = dk;
    FillRect(163, 89, 92, 69, 0);
    for (int i = 0; i < nitems; i++) {
      int x = 164 + (i % cols) * step, y = 90 + (i / cols) * 17;
      if (Hud3ds_Have(i + 1)) {
        for (int c = 0; c < 16; c++)
          memcpy(g_bot + (x + c) * kBotH + (kBotH - 1 - (y + 15)), g_icon[i] + c * 16, 32);
      } else {
        FillRect(x + 7, y + 7, 2, 2, Rgb565(0x404850));
      }
    }
    if (hud_cur_item >= 1 && hud_cur_item <= nitems) {
      int i = hud_cur_item - 1, x = 164 + (i % cols) * step, y = 90 + (i / cols) * 17;
      Rect(x - 1, y - 1, 18, 18, 0xFFFF);
    }
  }
}

static void DrawButtons(void) {
  Rect(254, 134, 64, 22, 0xFFFF);  // modo: original / calidad de vida
  Rect(4, 210, 100, 26, 0xFFFF);
  Rect(110, 210, 100, 26, 0xFFFF);
  if (kShowDebug) Rect(216, 210, 100, 26, 0xFFFF);
  Rect(164, 188, 36, 20, 0xFFFF);  // zoom -
  Rect(204, 188, 36, 20, 0xFFFF);  // zoom +
  Rect(244, 188, 72, 20, 0xFFFF);  // centrar en Link
}

// --- Texto ------------------------------------------------------------------
static unsigned g_s_ui, g_s_lock;
static unsigned g_s_img, g_s_log, g_s_logic_us, g_s_draw_us, g_s_blit_us, g_s_audio_ms;
static unsigned g_s_prof[4];


// Idioma de los textos: lo pedido en el .ini y los idiomas que realmente trae zelda3_assets.dat.
static char g_lang_list[40];
static bool g_lang_found;
static void LangProbe(void) {
  g_lang_list[0] = 0;
  g_lang_found = g_config.language == NULL;
  for (int i = 0; i < 12; i++) {
    MemBlk mb = kDialogueMap(i);
    if (mb.ptr == 0) break;
    MemBlk name = FindIndexInMemblk(mb, 0);
    char nm[12] = {0};
    size_t n = name.size < 11 ? name.size : 11;
    memcpy(nm, name.ptr, n);
    if (strlen(g_lang_list) + strlen(nm) + 2 < sizeof(g_lang_list)) {
      if (g_lang_list[0]) strcat(g_lang_list, ",");
      strcat(g_lang_list, nm);
    }
    if (g_config.language && strcmp(nm, g_config.language) == 0) g_lang_found = true;
  }
}

static void DrawDebugText(void) {
  static bool s_was_on;
  if (!g_debug_on) {
    if (s_was_on) {
      s_was_on = false;
      g_say_budget = 1000;
      for (int r = 0; r < 7; r++) Say(r, 0, "%39s", "");
    }
    return;
  }
  s_was_on = true;
  Say(0, 0, "Zelda3 3DS v0.1  %-18s",
      !g_audio_ok ? "Audio: apagado" : g_audio_threaded ? "Audio: hilo aparte" : "Audio: hilo principal");
  Say(1, 0, "Img/s %2u  Logica/s %2u (meta 60)   ", g_s_img, g_s_log);
  Say(2, 0, "log %u.%u dib %u.%u cop %u.%u ms        ",
      g_s_logic_us / 1000, g_s_logic_us % 1000 / 100, g_s_draw_us / 1000, g_s_draw_us % 1000 / 100,
      g_s_blit_us / 1000, g_s_blit_us % 1000 / 100);
  Say(3, 0, "Audio %3u ms/s huecos %-3u G%d M%d E%d    ", g_s_audio_ms, g_underruns, g_gpu, g_gmix, g_gdiag);
  if (g_profile)
    Say(4, 0, "PPU spr%3u fon%3u sub%3u mez%3u    ", g_s_prof[0], g_s_prof[1], g_s_prof[2], g_s_prof[3]);
  else
    Say(4, 0, "Idioma %s %s [en .dat: %s]       ", g_config.language ? g_config.language : "(ini sin Language)", g_lang_found ? "OK" : "NO ESTA", g_lang_list[0] ? g_lang_list : "ninguno extra");
  Say(5, 0, "ui%2u.%u up%2u.%u dr%2u.%u sw%2u.%u ms   ", g_s_ui / 1000, g_s_ui % 1000 / 100, g_gp_up / 1000, g_gp_up % 1000 / 100, g_gp_dr / 1000, g_gp_dr % 1000 / 100, g_gp_sw / 1000, g_gp_sw % 1000 / 100);
  if (g_mode == kModeWide)
    Say(6, 0, "nm%3d ad%3d gl%3d w%d F%04x H%d B%02d     ", g_ppu_br_last[0], g_ppu_br_last[1], g_gmix_lines, g_ppu_why, g_ppu_fix, g_ppu_hb >> 8, g_ppu_hb & 255);
  else
    Say(6, 0, "%39s", "");
}

static void DrawInfoText(void) {
  int it = hud_cur_item;
  Say(17, 33, "%-4s", T("Modo", "Mode"));
  Say(18, 33, "%-6s", g_qol ? "Deluxe" : "Orig");
  int pm = main_module_index == 14 ? saved_module_for_menu : main_module_index;
  int pd = (pm == 7 && (uint8)cur_palace_index_x2 != 0xff) ? (cur_palace_index_x2 >> 1) : -1;
  if (pd >= 0 && pd < 14)
    Say(20, 20, "%-19.19s", BannerName(pd));  // nombre de la mazmorra en la que estas
  else
    Say(20, 20, "%-19s", ItemNameEs(it));
  if (g_dm.valid) {
    int fl = g_dfloor - g_dm.low;
    char fname[8];
    if (fl >= 0) snprintf(fname, sizeof(fname), "%dF", fl + 1); else snprintf(fname, sizeof(fname), "B%d", -fl);
    Say(21, 20, T("Piso %-3s (%d/%d)     ", "Floor %-3s (%d/%d)    "), fname, g_dfloor + 1, g_dm.nfloors);
    Say(22, 20, T("Mapa:%-2s Brujula:%-2s", "Map:%-3s Compass:%-3s"), g_dm.have_map ? T("si", "yes") : "no", g_dm.have_compass ? T("si", "yes") : "no");
  } else if (OnOverworld()) {
    Say(21, 20, "X %4u Y %4u         ", link_x_coord, link_y_coord);
    Say(22, 20, T("Zona %02X %-12s", "Area %02X %-12s"), overworld_screen_index & 0xFF, is_in_dark_world ? T("Oscuro", "Dark") : T("Luz", "Light"));
  } else {
    Say(21, 20, "%-19s", main_module_index == 7 ? "Interior" : T("Menu / transicion", "Menu / transition"));
    Say(22, 20, T("Cuarto %03X          ", "Room %03X            "), dungeon_room_index & 0x1FF);
  }
  Say(24, 21, "%-4s", g_dm.valid ? T("Baja", "Down") : " -");
  Say(24, 26, "%-4s", g_dm.valid ? T("Sube", "Up") : " +");
  Say(24, 32, "%-7s", (g_dm.valid ? g_dfollow : g_follow) ? T("En Link", "On Link") : T("Centrar", "Center"));
  static const char *const kHudNames[3] = { "Arriba", "Abajo ", "Ambas " };
  static const char *const kHudNamesEn[3] = { "Top   ", "Bottom", "Both  " };
  Say(27, 1, "%s%-6.6s", T("Vista:", "View: "), (UiEs() ? kModeNames : kModeNamesEn)[g_mode]);
  Say(27, 14, "%s%-6s", T("Barra:", "Bar:  "), (UiEs() ? kHudNames : kHudNamesEn)[g_hudpos]);
  if (kShowDebug) Say(27, 28, "Debug:%-4s", !g_debug_on ? "no" : g_profile ? "prof" : "si");
  else Say(27, 28, "%-10s", "");
}

static void UiRedraw(void) {  // dibujo completo (al iniciar y al tocar botones)
  if (!g_bot_ok) return;
  g_map_sig = 1, g_dm_sig = 1, g_dm_force = true, g_st_key = 1, g_items_key = 1;
  g_say_budget = 1000;
  DrawMapArea();
  DrawStatus();
  DrawButtons();
  DrawInfoText();
}

// Se llama despues de cada imagen: dibuja solo lo que cambio y con poco trabajo por vez.

// ---------------------------------------------------------------------------
// Cartel con el nombre de la mazmorra (solo modo Deluxe): sale arriba a la derecha de la pantalla
// superior unos 3 segundos al entrar. Se dibuja encima del framebuffer ya copiado, con la letra
// de los dialogos del juego (glifos 8x16, 2 bits por pixel, anchura variable).
// Los nombres NO estan en la ROM (el SNES no los muestra); de momento van en esta tabla segun el
// idioma de los assets. Mas adelante el constructor del .dat los incluira para cada idioma.
// Solo se usan letras sin acento (todos los alfabetos del juego las tienen en las mismas posiciones).
// ---------------------------------------------------------------------------
static const char *const kDungNamesEn[14] = {
  "Sewers", "Hyrule Castle", "Eastern Palace", "Desert Palace", "Agahnim's Tower",
  "Swamp Palace", "Palace of Darkness", "Misery Mire", "Skull Woods", "Ice Palace",
  "Tower of Hera", "Thieves' Town", "Turtle Rock", "Ganon's Tower" };
static const char *const kDungNamesEs[14] = {
  "Alcantarillas", "Castillo de Hyrule", "Palacio del Este", "Palacio del Desierto", "Torre de Agahnim",
  "Palacio del Pantano", "Palacio Oscuro", "Cienaga de la Miseria", "Bosque de Calaveras", "Palacio de Hielo",
  "Torre de Hera", "Pueblo del Ladron", "Roca Tortuga", "Torre de Ganon" };

static const char *BannerName(int pd) {
  bool es = UiEs();
  return (es ? kDungNamesEs : kDungNamesEn)[pd];
}

// Codigo de glifo (posicion en el alfabeto del juego) de un caracter ASCII; -1 si no existe.
static int BannerGlyph(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return 26 + c - 'a';
  if (c >= '0' && c <= '9') return 52 + c - '0';
  switch (c) {
  case '!': return 62; case '?': return 63; case '-': return 64; case '.': return 65;
  case ',': return 66; case '\'': return 81; case ' ': return 89;
  }
  return -1;
}

static int g_banner_pd = -1;  // mazmorra para la que ya se mostro el cartel
static int g_banner_t;        // ticks restantes (60 por segundo)
enum { kBannerTicks = 190, kBannerFade = 16 };

static void BannerPut(u8 *fb, int xo, int y, int r, int g, int b, int a) {  // a: 0..16
  if (xo < 0 || xo >= g_out_w || y < 0 || y >= kSnesH) return;
  if (g_gpu) {
    u16 *d = (u16 *)(g_gpix + (size_t)y * g_pitch) + GpuCol(xo);
    if (g_gmix) *((u16 *)(g_gsub[g_gbufi] + (size_t)y * g_pitch) + GpuCol(xo)) = 0;  // sin mezcla bajo el cartel
    u16 o = *d;
    int or_ = (o >> 11) << 3, og = ((o >> 5) & 63) << 2, ob = (o & 31) << 3;
    r = (r * a + or_ * (16 - a)) >> 4; g = (g * a + og * (16 - a)) >> 4; b = (b * a + ob * (16 - a)) >> 4;
    *d = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
    return;
  }
  size_t idx = (size_t)(g_out_x0 + xo) * kTopH + (kTopH - 1 - kOffY - y);
  if (g_top16) {
    u16 *d = (u16 *)fb + idx;
    u16 o = *d;
    int or_ = (o >> 11) << 3, og = ((o >> 5) & 63) << 2, ob = (o & 31) << 3;
    r = (r * a + or_ * (16 - a)) >> 4; g = (g * a + og * (16 - a)) >> 4; b = (b * a + ob * (16 - a)) >> 4;
    *d = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
  } else {
    u8 *d = fb + idx * 3;
    d[0] = (b * a + d[0] * (16 - a)) >> 4;
    d[1] = (g * a + d[1] * (16 - a)) >> 4;
    d[2] = (r * a + d[2] * (16 - a)) >> 4;
  }
}

static void BannerStep(int ticks) {
  if (!g_qol) { g_banner_t = 0; g_banner_pd = -1; return; }
  int pd = (main_module_index == 7 && (uint8)cur_palace_index_x2 != 0xff) ? (cur_palace_index_x2 >> 1) : -1;
  if (pd >= 14) pd = -1;
  if (main_module_index == 7 || main_module_index == 9) {
    if (pd != g_banner_pd) {
      g_banner_pd = pd;
      g_banner_t = pd >= 0 ? kBannerTicks : 0;
    }
  }
  g_banner_t = g_banner_t > ticks ? g_banner_t - ticks : 0;
}

static void BannerDraw(void) {
  if (g_banner_t <= 0 || g_banner_pd < 0 || main_module_index != 7) return;
  MemBlk fontblk = FindIndexInMemblk(g_zenv.dialogue_font_blk, 0);
  MemBlk widblk = FindIndexInMemblk(g_zenv.dialogue_font_blk, 1);
  if (!fontblk.ptr || !widblk.ptr) return;
  const char *name = BannerName(g_banner_pd);
  // 1) el texto se compone en un mapa de indices de color (0..3) de 16 filas
  static uint8 mask[16][400];
  int n = 0, tw = 0, cnt[4] = {0, 0, 0, 0};
  memset(mask, 0, sizeof(mask));
  for (const char *c = name; *c && tw < 360; c++, n++) {
    int g = BannerGlyph(*c);
    if (g < 0) g = 89;
    int wd = widblk.ptr[g] & 15;
    int t0 = (g & 0x70) * 2 + (g & 0xf);
    for (int half = 0; half < 2; half++) {
      const uint16 *src = (const uint16 *)(fontblk.ptr + (t0 + half * 16) * 16);
      for (int row = 0; row < 8; row++)
        for (int col = 0; col < wd && col < 8; col++) {
          int bit = 7 - col;
          int v = ((src[row] >> bit) & 1) | (((src[row] >> (bit + 8)) & 1) << 1);
          mask[half * 8 + row][tw + col] = v;
          cnt[v]++;
        }
    }
    tw += wd + 1;
  }
  // el color "de texto" es el indice mas frecuente; los otros (sombra/borde del font) se tratan como borde
  int main_idx = 1;
  for (int k = 2; k <= 3; k++)
    if (cnt[k] > cnt[main_idx]) main_idx = k;

  int el = kBannerTicks - g_banner_t, a = g_banner_t < el ? g_banner_t : el;
  if (a > kBannerFade) a = kBannerFade;
  a = a * 16 / kBannerFade;
  int bw = tw + 14, bh = 16 + 10;
  int bx = g_out_w - bw - 6;
  int by = g_hudpos == 1 ? 6 : 46;  // debajo de las 2 filas de corazones (hasta 20) si la barra esta arriba
  u16 w, h;
  u8 *fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &w, &h);
  // cuadro como el de los dialogos: fondo azul oscuro, doble borde claro y esquinas cortadas
  for (int y = 0; y < bh; y++)
    for (int x = 0; x < bw; x++) {
      bool corner = (x < 2 || x >= bw - 2) && (y < 2 || y >= bh - 2);
      if (corner) continue;
      bool edge = x == 0 || y == 0 || x == bw - 1 || y == bh - 1;
      bool in2 = x == 2 || y == 2 || x == bw - 3 || y == bh - 3;
      if (edge) BannerPut(fb, bx + x, by + y, 0xF8, 0xF8, 0xF8, a);
      else if (in2) BannerPut(fb, bx + x, by + y, 0x58, 0x68, 0xC8, a);
      else BannerPut(fb, bx + x, by + y, 0x08, 0x0C, 0x30, a);  // fondo opaco: se lee mejor
    }
  // 2) contorno oscuro de 1 px alrededor del texto, 3) texto blanco
  int ox = bx + 7, oy = by + 5;
  for (int y = -1; y <= 16; y++)
    for (int x = -1; x <= tw; x++) {
      bool on = false;
      for (int dy = -1; dy <= 1 && !on; dy++)
        for (int dx = -1; dx <= 1; dx++) {
          int yy = y + dy, xx = x + dx;
          if (yy >= 0 && yy < 16 && xx >= 0 && xx < tw && mask[yy][xx] == main_idx) { on = true; break; }
        }
      if (on) BannerPut(fb, ox + x, oy + y, 0x00, 0x00, 0x00, a);
    }
  for (int y = 0; y < 16; y++)
    for (int x = 0; x < tw; x++)
      if (mask[y][x] == main_idx)
        BannerPut(fb, ox + x, oy + y, 0xFF, 0xFF, 0xFF, a);
}

// ---------------------------------------------------------------------------
// Barra rapida de objetos (solo modo Deluxe): mantener L o R (QuickBarMs, 0,5 s por defecto) abre una
// barra horizontal abajo de la pantalla superior con los objetos de Link y PAUSA el juego.
// Izquierda/derecha (cruceta o stick) mueve el cursor, A equipa el objeto y cierra, B cierra.
// Un toque corto de L/R sigue cambiando de objeto como siempre. Se dibuja encima del framebuffer
// con la letra de los dialogos y los mismos iconos que usa la pantalla de abajo (g_icon).
// ---------------------------------------------------------------------------
static const char *const kQbNamesEn[20] = {
  "Bow", "Boomerang", "Hookshot", "Bombs", "Mushroom", "Fire Rod", "Ice Rod", "Bombos", "Ether", "Quake",
  "Lamp", "Magic Hammer", "Flute", "Bug Net", "Book of Mudora", "Bottle", "Cane of Somaria", "Cane of Byrna",
  "Magic Cape", "Magic Mirror" };
static const char *const kQbNamesEs[20] = {
  "Arco", "Boomerang", "Gancho", "Bombas", "Hongo", "Vara de Fuego", "Vara de Hielo", "Bombos", "Ether", "Quake",
  "Lampara", "Martillo", "Flauta", "Red", "Libro de Mudora", "Frasco", "Vara de Somaria", "Vara de Byrna",
  "Capa Magica", "Espejo Magico" };

static const char *const kQbBottleEn[9] = {
  "Bottle", "Mushroom", "Empty Bottle", "Red Potion", "Green Potion", "Blue Potion", "Fairy", "Bee", "Good Bee" };
static const char *const kQbBottleEs[9] = {
  "Frasco", "Hongo", "Frasco Vacio", "Pocion Roja", "Pocion Verde", "Pocion Azul", "Hada", "Abeja", "Abeja Buena" };

static const char *QbItemName(int i) {
  bool es = UiEs();
  if (Hud3ds_ItemCount() > 20) {
    if (i == 15) return es ? "Pala" : "Shovel";
    if (i >= 20) {
      int c = g_ram[0xF35C + i - 20];
      return (es ? kQbBottleEs : kQbBottleEn)[c < 9 ? c : 0];
    }
  }
  if (i == 0 && g_ram[0xF340] >= 3) return es ? "Arco de Plata" : "Silver Bow";
  if (i == 1 && g_ram[0xF341] >= 2) return es ? "Boomerang Magico" : "Magic Boomerang";
  if (i == 4 && g_ram[0xF344] == 2) return es ? "Polvos Magicos" : "Magic Powder";
  if (i == 12 && g_ram[0xF34C] == 1) return es ? "Pala" : "Shovel";
  if (i == 12 && g_ram[0xF34C] >= 2) return es ? "Flauta" : "Flute";
  return (es ? kQbNamesEs : kQbNamesEn)[i];
}

static bool g_qb_open, g_qb_on, g_qb_armed = true;
static u64 g_qb_t0;
static int g_qb_pre;          // objeto equipado al empezar a mantener L/R (1..20)
static int g_qb_list[24], g_qb_n, g_qb_sel, g_qb_off;
static u32 g_qb_block;        // botones de la 3DS que el juego no debe ver hasta que se suelten
static int g_qb_cpx;          // estado anterior del stick (para detectar el "toque")

static void QbBuildList(void) {
  g_qb_n = 0;
  for (int i = 0; i < Hud3ds_ItemCount(); i++)
    if (Hud3ds_Have(i + 1)) g_qb_list[g_qb_n++] = i;
}

static bool QbCanOpen(void) {
  return g_qol && g_quick_ms > 0 && g_icons_ok && g_bot_ok &&
         (main_module_index == 7 || main_module_index == 9) && submodule_index == 0;
}

static void QbOpen(void) {
  QbBuildList();
  if (g_qb_n == 0) return;
  // el toque inicial de L/R ya cambio de objeto: se vuelve al que llevaba Link y se elige desde ahi
  if (g_qb_pre >= 1 && g_qb_pre <= 20 && hud_cur_item != g_qb_pre) {
    RecursiveLock_Lock(&g_audio_lock);
    Hud3ds_SelectItem(g_qb_pre);
    sound_effect_2 = 0;
    RecursiveLock_Unlock(&g_audio_lock);
  }
  int cur = hud_cur_item - 1;
  g_qb_sel = 0;
  for (int k = 0; k < g_qb_n; k++)
    if (g_qb_list[k] == cur) g_qb_sel = k;
  g_qb_off = 0;
  g_qb_open = true;
  g_qb_cpx = 0;
}

static void QbClose(u32 held) {
  g_qb_open = false;
  g_qb_armed = false;  // no volver a abrir hasta soltar L y R
  g_qb_on = false;
  g_qb_block = held & (KEY_A | KEY_B | KEY_L | KEY_R | KEY_DLEFT | KEY_DRIGHT);
}

// Maneja los botones con la barra abierta (el juego esta en pausa).
static void QbInput(u32 down, u32 held) {
  circlePosition cp;
  hidCircleRead(&cp);
  int cx = cp.dx < -50 ? -1 : cp.dx > 50 ? 1 : 0;
  int mv = 0;
  if (down & KEY_DLEFT) mv = -1;
  if (down & KEY_DRIGHT) mv = 1;
  if (cx != 0 && cx != g_qb_cpx) mv = cx;
  g_qb_cpx = cx;
  if (mv && g_qb_n > 0) g_qb_sel = (g_qb_sel + mv + g_qb_n) % g_qb_n;
  if (down & KEY_A) {
    if (g_qb_n > 0) {
      RecursiveLock_Lock(&g_audio_lock);
      Hud3ds_SelectItem(g_qb_list[g_qb_sel] + 1);
      RecursiveLock_Unlock(&g_audio_lock);
    }
    QbClose(held);
  } else if (down & KEY_B) {
    QbClose(held);
  }
}

// Compone un texto con la letra del juego en una mascara de indices de color; devuelve el ancho (-1 si falla).
static int ComposeText(const char *name, uint8 mask[16][400], int *main_idx_out) {
  MemBlk fontblk = FindIndexInMemblk(g_zenv.dialogue_font_blk, 0);
  MemBlk widblk = FindIndexInMemblk(g_zenv.dialogue_font_blk, 1);
  if (!fontblk.ptr || !widblk.ptr) return -1;
  int tw = 0, cnt[4] = {0, 0, 0, 0};
  memset(mask, 0, 16 * 400);
  for (const char *c = name; *c && tw < 360; c++) {
    int g = BannerGlyph(*c);
    if (g < 0) g = 89;
    int wd = widblk.ptr[g] & 15;
    int t0 = (g & 0x70) * 2 + (g & 0xf);
    for (int half = 0; half < 2; half++) {
      const uint16 *src = (const uint16 *)(fontblk.ptr + (t0 + half * 16) * 16);
      for (int row = 0; row < 8; row++)
        for (int col = 0; col < wd && col < 8; col++) {
          int bit = 7 - col;
          int v = ((src[row] >> bit) & 1) | (((src[row] >> (bit + 8)) & 1) << 1);
          mask[half * 8 + row][tw + col] = v;
          cnt[v]++;
        }
    }
    tw += wd + 1;
  }
  int mi = 1;
  for (int k = 2; k <= 3; k++)
    if (cnt[k] > cnt[mi]) mi = k;
  *main_idx_out = mi;
  return tw;
}

static void QbDraw(void) {
  if (!g_qb_open) return;
  QbBuildList();
  if (g_qb_n == 0) return;
  if (g_qb_sel >= g_qb_n) g_qb_sel = g_qb_n - 1;
  int vis = (g_out_w - 16) / 20;
  if (vis > g_qb_n) vis = g_qb_n;
  if (g_qb_sel < g_qb_off) g_qb_off = g_qb_sel;
  if (g_qb_sel >= g_qb_off + vis) g_qb_off = g_qb_sel - vis + 1;

  static uint8 mask[16][400];
  int mi = 1;
  int item = g_qb_list[g_qb_sel];
  int tw = ComposeText(QbItemName(item), mask, &mi);
  if (tw < 0) tw = 0;
  int bw = vis * 20 + 16;
  if (tw + 16 > bw) bw = tw + 16;
  int bh = 5 + 18 + 4 + 16 + 5;
  int bx = (g_out_w - bw) / 2, by = kSnesH - bh - 6;
  u16 w, h;
  u8 *fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &w, &h);
  for (int y = 0; y < bh; y++)
    for (int x = 0; x < bw; x++) {
      bool corner = (x < 2 || x >= bw - 2) && (y < 2 || y >= bh - 2);
      if (corner) continue;
      bool edge = x == 0 || y == 0 || x == bw - 1 || y == bh - 1;
      bool in2 = x == 2 || y == 2 || x == bw - 3 || y == bh - 3;
      if (edge) BannerPut(fb, bx + x, by + y, 0xF8, 0xF8, 0xF8, 16);
      else if (in2) BannerPut(fb, bx + x, by + y, 0x58, 0x68, 0xC8, 16);
      else BannerPut(fb, bx + x, by + y, 0x08, 0x0C, 0x30, 16);
    }
  // iconos (16x16 en casillas de 20) centrados en el cuadro
  int ix0 = bx + (bw - vis * 20) / 2 + 2, iy = by + 6;
  for (int k = 0; k < vis; k++) {
    int idx = g_qb_off + k, i = g_qb_list[idx];
    int x0 = ix0 + k * 20;
    if (idx == g_qb_sel) {
      for (int y = -2; y < 18; y++)
        for (int x = -2; x < 18; x++) {
          bool edge = x == -2 || y == -2 || x == 17 || y == 17;
          if (edge) BannerPut(fb, x0 + x, iy + y, 0xFF, 0xFF, 0xFF, 16);
          else BannerPut(fb, x0 + x, iy + y, 0x30, 0x40, 0x90, 16);
        }
    }
    for (int x = 0; x < 16; x++)
      for (int y = 0; y < 16; y++) {
        u16 c = g_icon[i][x * 16 + (15 - y)];
        if (!c) continue;
        BannerPut(fb, x0 + x, iy + y, (c >> 11) << 3, ((c >> 5) & 63) << 2, (c & 31) << 3, 16);
      }
  }
  // flechas si hay objetos fuera de la vista
  int ay = iy + 8;
  if (g_qb_off > 0)
    for (int d = 0; d < 4; d++) for (int e = -d; e <= d; e++) BannerPut(fb, bx + 4 + d, ay + e, 0xFF, 0xFF, 0xFF, 16);
  if (g_qb_off + vis < g_qb_n)
    for (int d = 0; d < 4; d++) for (int e = -d; e <= d; e++) BannerPut(fb, bx + bw - 5 - d, ay + e, 0xFF, 0xFF, 0xFF, 16);
  // nombre del objeto seleccionado, centrado, con contorno
  if (tw > 0) {
    int ox = bx + (bw - tw) / 2, oy = by + 5 + 18 + 4;
    for (int y = -1; y <= 16; y++)
      for (int x = -1; x <= tw; x++) {
        bool on = false;
        for (int dy = -1; dy <= 1 && !on; dy++)
          for (int dx = -1; dx <= 1; dx++) {
            int yy = y + dy, xx = x + dx;
            if (yy >= 0 && yy < 16 && xx >= 0 && xx < tw && mask[yy][xx] == mi) { on = true; break; }
          }
        if (on) BannerPut(fb, ox + x, oy + y, 0x00, 0x00, 0x00, 16);
      }
    for (int y = 0; y < 16; y++)
      for (int x = 0; x < tw; x++)
        if (mask[y][x] == mi) BannerPut(fb, ox + x, oy + y, 0xFF, 0xFF, 0xFF, 16);
  }
}

// ---------------------------------------------------------------------------
// Dano a Link multiplicado (modo Deluxe, DamageMul): los golpes (enemigos, proyectiles...) dejan su dano en
// link_give_damage y el juego lo resta en el siguiente cuadro; aqui se escala antes de que lo reste.
// ---------------------------------------------------------------------------
static uint8 g_dmg_scaled;

static void QolScaleDamage(void) {
  uint8 d = link_give_damage;
  if (d == 0) { g_dmg_scaled = 0; return; }
  if (!g_qol || g_dmg_pct <= 100 || d == g_dmg_scaled) return;
  unsigned v = ((unsigned)d * g_dmg_pct + 50) / 100;
  if (v > 0xA0) v = 0xA0;
  if (v < d) v = d;
  link_give_damage = (uint8)v;
  g_dmg_scaled = (uint8)v;
}

// ---------------------------------------------------------------------------
// Barra de vida de jefes (modo Deluxe, BossBar): suma la vida de las partes vivas de cada jefe
// (sprite_health) y la compara con el maximo visto en esa pelea.
// ---------------------------------------------------------------------------
static const char *const kBossNamesEn[11] = {
  "Armos Knights", "Lanmolas", "Moldorm", "Agahnim", "Helmasaur King", "Mothula",
  "Arrghus", "Kholdstare", "Vitreous", "Trinexx", "Blind" };
static const char *const kBossNamesEs[11] = {
  "Caballeros Armos", "Lanmolas", "Moldorm", "Agahnim", "Rey Helmasaur", "Mothula",
  "Arrghus", "Kholdstare", "Vitreous", "Trinexx", "Blind" };

static int BossGroup(int type) {  // grupo 1..11, 0 si el sprite no es un jefe
  switch (type) {
  case 0x53: return 1;  case 0x54: return 2;  case 0x09: return 3;  case 0x7A: return 4;
  case 0x92: return 5;  case 0x88: return 6;  case 0x8C: return 7;
  case 0xA2: case 0xA3: return 8;
  case 0xBD: return 9;
  case 0xCB: case 0xCC: case 0xCD: return 10;
  case 0xCE: return 11;
  }
  return 0;
}

// Jefes con mas vida (BossTough): despues de cada tick, si la vida de un jefe bajo, se le devuelve parte del
// dano para que en total reciba 2/3 (el jefe aguanta 1,5 veces mas). Nunca se devuelve si el golpe lo mata.
static uint8 g_bt_prev[16], g_bt_acc[16];
static void BossToughStep(void) {
  for (int k = 0; k < 16; k++) {
    int st = sprite_state[k];
    if (st < 8 || st > 11 || BossGroup(sprite_type[k]) == 0 || sprite_health[k] >= 200) {
      g_bt_prev[k] = 0, g_bt_acc[k] = 0;
      continue;
    }
    int cur = sprite_health[k], prev = g_bt_prev[k];
    if (g_qol && g_boss_tough && prev > 0 && cur > 0 && cur < prev) {
      int acc = g_bt_acc[k] + (prev - cur);
      int back = acc / 3;
      g_bt_acc[k] = (uint8)(acc % 3);
      if (back > 0) {
        cur += back;
        if (cur > prev) cur = prev;
        sprite_health[k] = (uint8)cur;
      }
    }
    g_bt_prev[k] = (uint8)cur;
  }
}

// Reanudar en el templo (ResumeDungeon, modo Deluxe). El juego guarda tu progreso pero, al apagar la consola y volver a
// cargar, te pregunta si empezar en la casa o el santuario (mundo de la luz) o te lleva al castillo (oscuridad).
// Aqui, si guardas DENTRO de un templo, se anota (saves/resume_slotN.ini) cual era la entrada de ese templo y, al cargar
// esa partida, el juego entra por ella con su propia rutina de "volver al templo tras morir". Se anotan tambien los datos de
// salida al mundo (los usa el espejo magico). Solo vale si la partida no se guardo despues por otro camino (se comprueba
// con la suma de comprobacion que el juego guarda en la partida).
enum { kExitOff = 0xC140, kExitLen = 0x32 };
static bool g_live_valid;
static int g_live_ent;
static uint8 g_live_exit[kExitLen];

static void ResumeTrack(void) {  // cada tick: recuerda la entrada del templo en el que estas
  if (main_module_index == 7 && player_is_indoors && (uint8)cur_palace_index_x2 != 0xff &&
      which_entrance < kEntranceData_rooms_SIZE / 2) {
    g_live_valid = true;
    g_live_ent = which_entrance;
    memcpy(g_live_exit, g_ram + kExitOff, kExitLen);
  } else if (main_module_index == 9) {
    g_live_valid = false;
  }
}

static void ResumePath(char *out, size_t n, int slot) { snprintf(out, n, "saves/resume_slot%d.ini", slot); }

static void ResumeSave(void) {  // justo despues de guardar
  int slot = srm_var1 >> 1;
  if (slot < 1 || slot > 3) return;
  char path[40];
  ResumePath(path, sizeof(path), slot);
  if (!(g_qol && g_resume_on && g_live_valid)) {
    remove(path);  // guardado fuera de un templo: que no quede un registro viejo
    return;
  }
  FILE *f = fopen(path, "w");
  if (!f) return;
  // La suma se lee de la partida ya guardada (SRAM): al "Guardar y salir" el juego borra su copia en memoria justo despues.
  unsigned sum = *(uint16 *)(g_zenv.sram + ((slot - 1) * 0x500) + 0x4fe);
  fprintf(f, "Entrance=%d\nSum=%u\nExit=", g_live_ent, sum);
  for (int i = 0; i < kExitLen; i++) fprintf(f, "%02X", g_live_exit[i]);
  fputs("\n", f);
  fclose(f);
}

static void ResumeApply(void) {  // cada tick: al terminar de elegir partida (modulo 5) prepara la entrada al templo
  static int s_prev;
  static bool s_loading;
  int m = main_module_index;
  if (m == 5) s_loading = true;
  else if (s_loading && (m == 7 || m == 9)) {
    s_loading = false;
    if (g_qol && g_full_hearts) link_health_current = link_health_capacity;
  }
  if (m == 5 && s_prev < 5 && g_qol && g_resume_on) {
    int slot = srm_var1 >> 1;
    char path[40];
    FILE *f = NULL;
    if (slot >= 1 && slot <= 3) {
      ResumePath(path, sizeof(path), slot);
      f = fopen(path, "r");
    }
    if (f) {
      int ent = -1;
      unsigned sum = 0;
      char line[200], hex[2 * kExitLen + 8] = {0};
      while (fgets(line, sizeof(line), f)) {
        sscanf(line, "Entrance=%d", &ent);
        sscanf(line, "Sum=%u", &sum);
        sscanf(line, "Exit=%100s", hex);
      }
      fclose(f);
      uint8 ex[kExitLen];
      bool ok = ent >= 0 && ent < (int)(kEntranceData_rooms_SIZE / 2) && sum == (unsigned)(uint16)word_7EF4FE &&
                strlen(hex) == 2 * kExitLen && (uint8)follower_indicator != 4;
      for (int i = 0; ok && i < kExitLen; i++) {
        unsigned v;
        if (sscanf(hex + 2 * i, "%2x", &v) != 1) ok = false; else ex[i] = (uint8)v;
      }
      if (ok) {
        which_entrance = (uint8)ent;
        player_is_indoors = 1;
        death_var5 = 1;
        death_var4 = 0;
        memcpy(g_ram + kExitOff, ex, kExitLen);
      } else {
        remove(path);  // registro viejo o danado
      }
    }
  }
  s_prev = m;
}

// Guardar y salir al menu 3DS (SaveQuitExit): el juego guarda dentro del modulo 23 y luego pasa a la seleccion de partida.
// Al dejar el modulo 23 (ya guardado) se cierra el programa (si la opcion esta activada).
static void QuitCheck(void) {
  static bool s_in_quit;
  if (main_module_index == 23) { s_in_quit = true; return; }
  if (!s_in_quit) return;
  s_in_quit = false;
  ResumeSave();
  if (g_qol && g_quit_exit) {
    ZeldaWriteSram();
    g_exit_req = true;
  }
}

static int g_bb_grp, g_bb_cur, g_bb_max, g_bb_gone;

static void BossBarStep(int ticks) {
  int sum[12] = {0};
  bool play = (main_module_index == 7 || main_module_index == 9) && submodule_index == 0;
  if (play)
    for (int k = 0; k < 16; k++) {
      int st = sprite_state[k];
      if (st < 8 || st > 11) continue;
      int g = BossGroup(sprite_type[k]);
      if (g && sprite_health[k] < 200) sum[g] += sprite_health[k];
    }
  int best = 0;
  for (int g = 1; g <= 11; g++)
    if (sum[g] > sum[best]) best = g;
  if (best == 0) {
    // sin jefe: se oculta; tras un rato sin verlo se olvida el maximo (la siguiente pelea empieza de cero)
    g_bb_gone += ticks;
    if (g_bb_gone > 120) g_bb_grp = 0, g_bb_max = 0;
    g_bb_cur = 0;
    return;
  }
  g_bb_gone = 0;
  if (best != g_bb_grp) g_bb_grp = best, g_bb_max = 0;
  g_bb_cur = sum[best];
  if (g_bb_cur > g_bb_max) g_bb_max = g_bb_cur;
}

static void BossBarDraw(void) {
  if (!g_qol || !g_bossbar || g_bb_grp == 0 || g_bb_cur <= 0 || g_bb_max <= 0) return;
  if (!((main_module_index == 7 || main_module_index == 9) && submodule_index == 0)) return;
  bool es = UiEs();
  const char *name = (es ? kBossNamesEs : kBossNamesEn)[g_bb_grp - 1];
  static uint8 mask[16][400];
  int mi = 1;
  int tw = ComposeText(name, mask, &mi);
  if (tw < 0) tw = 0;
  int barw = 120;
  int bw = (tw + 16 > barw + 12) ? tw + 16 : barw + 12;
  int bh = 4 + 16 + 2 + 8 + 5;
  int bx = (g_out_w - bw) / 2, by = kSnesH - bh - 4;
  u16 w, h;
  u8 *fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &w, &h);
  for (int y = 0; y < bh; y++)
    for (int x = 0; x < bw; x++) {
      bool corner = (x < 2 || x >= bw - 2) && (y < 2 || y >= bh - 2);
      if (corner) continue;
      bool edge = x == 0 || y == 0 || x == bw - 1 || y == bh - 1;
      bool in2 = x == 2 || y == 2 || x == bw - 3 || y == bh - 3;
      if (edge) BannerPut(fb, bx + x, by + y, 0xF8, 0xF8, 0xF8, 16);
      else if (in2) BannerPut(fb, bx + x, by + y, 0x58, 0x68, 0xC8, 16);
      else BannerPut(fb, bx + x, by + y, 0x08, 0x0C, 0x30, 16);
    }
  if (tw > 0) {
    int ox = bx + (bw - tw) / 2, oy = by + 4;
    for (int y = -1; y <= 16; y++)
      for (int x = -1; x <= tw; x++) {
        bool on = false;
        for (int dy = -1; dy <= 1 && !on; dy++)
          for (int dx = -1; dx <= 1; dx++) {
            int yy = y + dy, xx = x + dx;
            if (yy >= 0 && yy < 16 && xx >= 0 && xx < tw && mask[yy][xx] == mi) { on = true; break; }
          }
        if (on) BannerPut(fb, ox + x, oy + y, 0x00, 0x00, 0x00, 16);
      }
    for (int y = 0; y < 16; y++)
      for (int x = 0; x < tw; x++)
        if (mask[y][x] == mi) BannerPut(fb, ox + x, oy + y, 0xFF, 0xFF, 0xFF, 16);
  }
  int fx = bx + (bw - barw) / 2, fy = by + 4 + 16 + 2;
  int fill = (int)((long)g_bb_cur * barw / g_bb_max);
  if (fill < 1) fill = 1;
  if (fill > barw) fill = barw;
  for (int x = -1; x <= barw; x++)
    for (int y = -1; y <= 6; y++) {
      if (x == -1 || x == barw || y == -1 || y == 6) BannerPut(fb, fx + x, fy + y, 0x00, 0x00, 0x00, 16);
      else if (x < fill) BannerPut(fb, fx + x, fy + y, y < 2 ? 0xFF : 0xD8, y < 2 ? 0x70 : 0x20, y < 2 ? 0x70 : 0x20, 16);
      else BannerPut(fb, fx + x, fy + y, 0x30, 0x10, 0x18, 16);
    }
}

// Menu de guardado estilo GBA (modo Deluxe). Al pulsar SELECT el juego abre su cuadro "Continuar / Guardar y salir";
// aqui se tapa con uno propio de tres opciones: Continuar / Guardar / Guardar y salir. Tras "Guardar" sale
// "Partida guardada." con Continuar / Salir. El juego sigue en su menu (pausa) y se le "pulsa A" por dentro con la
// opcion elegida, asi que todo lo demas (salir de verdad, sonidos...) lo hace el propio juego.
// Guardar a mitad de partida graba igual que al salir, pero sin mover a Link ni cambiarle la vida: al cargar
// esa partida empieza en la ultima entrada, como siempre en este juego.
static int g_sm;          // 0 sin menu, 1 menu principal, 2 tras guardar, 3 aplicando la eleccion
static int g_sm_sel, g_sm_saved, g_sm_choice, g_sm_wait, g_sm_tick;

// Fondo congelado: el cuadro propio es translucido, y debajo estaria el del juego (con "Continue / Save and Quit").
// Por eso, al abrirse el menu se guarda la imagen de esa zona (antes de que el juego dibuje su cuadro) y se repone en
// cada imagen antes de dibujar el menu.
static u8 g_sm_snap[400 * 68 * 3];
static bool g_sm_snap_ok;

static void SmRect(int *bx, int *by, int *bw, int *bh) {
  // El cuadro del juego va abajo si Link esta en la mitad de arriba, y arriba si no (8 filas de 8 px).
  uint16 ly = (uint16)(link_y_coord - BG2VOFS_copy2);
  int y0 = (ly < 0x78) ? 144 : 72;
  *bw = g_mode == kModeWide ? 264 : g_out_w;
  *bh = 68;
  *bx = (g_out_w - *bw) / 2;
  *by = y0 - 2;
}

static void SmSnapshot(bool save) {
  int bx, by, bw, bh;
  SmRect(&bx, &by, &bw, &bh);
  u16 w, h;
  u8 *fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &w, &h);
  if (g_gpu) {
    for (int x = 0; x < bw; x++) {
      int xo = bx + x;
      if (xo < 0 || xo >= g_out_w) continue;
      for (int y = 0; y < bh; y++) {
        int yy = by + y;
        if (yy < 0 || yy >= kSnesH) continue;
        u16 *px = (u16 *)(g_gpix + (size_t)yy * g_pitch) + GpuCol(xo);
        u16 *sp = (u16 *)g_sm_snap + ((size_t)x * bh + y);
        if (save) *sp = *px; else *px = *sp;
      }
    }
    return;
  }
  int bpp = g_top16 ? 2 : 3;
  for (int x = 0; x < bw; x++) {
    int xo = bx + x;
    if (xo < 0 || xo >= g_out_w) continue;
    for (int y = 0; y < bh; y++) {
      int yy = by + y;
      if (yy < 0 || yy >= kSnesH) continue;
      size_t idx = (size_t)(g_out_x0 + xo) * kTopH + (kTopH - 1 - kOffY - yy);
      u8 *px = fb + idx * bpp;
      u8 *sp = g_sm_snap + ((size_t)x * bh + y) * bpp;
      if (save) memcpy(sp, px, bpp); else memcpy(px, sp, bpp);
    }
  }
}

static bool SaveMenuActive(void) { return main_module_index == 14 && submodule_index == 11; }

static void SaveNow(void) {
  if (sram_progress_indicator == 0) {  // el juego tampoco guarda antes de empezar la aventura
    g_sm_saved = 2;
    return;
  }
  if (player_is_indoors)
    Dungeon_FlagRoomData_Quadrants();
  uint8 i = (uint8)cur_palace_index_x2;
  if (i != 0xff)
    link_keys_earned_per_dungeon[(i == 2 ? 0 : i) >> 1] = link_num_keys;
  SaveGameFile();
  ResumeSave();
  g_sm_saved = 1;
}

static void ExitLog(const char *m) {  // saves/exit.log: ayuda a ver donde se queda si la salida falla
  FILE *f = fopen("saves/exit.log", "a");
  if (!f) return;
  fprintf(f, "%s\n", m);
  fclose(f);
}

// Guardar y salir al menu 3DS: guarda aqui mismo y cierra el programa, sin pasar por la animacion de salida del juego.
static void QuitDirect(void) {
  remove("saves/exit.log");
  ExitLog("salir: inicio");
  RecursiveLock_Lock(&g_audio_lock);
  if (g_sm == 1) SaveNow();
  ZeldaWriteSram();
  RecursiveLock_Unlock(&g_audio_lock);
  ExitLog("salir: guardado");
  g_exit_req = true;
}

static void SaveMenuCommit(int choice, u32 held) {
  g_sm = 3, g_sm_choice = choice, g_sm_wait = 0, g_sm_tick = 0;
  g_qb_block = held & (KEY_A | KEY_B | KEY_START | KEY_SELECT | KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT);
}

static void SaveMenuStep(u32 down, u32 held) {
  if (!(g_qol && SaveMenuActive())) { g_sm = 0, g_sm_snap_ok = false; return; }
  if (g_sm == 0) { g_sm = 1, g_sm_sel = 0, g_sm_saved = 0; SmSnapshot(true); g_sm_snap_ok = true; return; }
  if (g_sm == 3) { if (++g_sm_wait > 400) g_sm = 0, g_sm_snap_ok = false; return; }  // si algo falla, vuelve el cuadro del juego
  int n = g_sm == 1 ? 3 : 2;
  if (down & KEY_DUP) g_sm_sel = (g_sm_sel + n - 1) % n;
  if (down & KEY_DDOWN) g_sm_sel = (g_sm_sel + 1) % n;
  if (down & KEY_B) { SaveMenuCommit(0, held); return; }
  if (down & KEY_A) {
    if (g_sm == 1 && g_sm_sel == 1) {
      RecursiveLock_Lock(&g_audio_lock);
      SaveNow();
      RecursiveLock_Unlock(&g_audio_lock);
      g_sm = 2, g_sm_sel = 0;
    } else {
      int ch = g_sm == 1 ? (g_sm_sel == 2) : g_sm_sel;
      if (ch == 1 && g_quit_exit) { QuitDirect(); return; }
      SaveMenuCommit(ch, held);
    }
  }
}

static void OvText(u8 *fb, const char *text, int ox, int oy, int r, int g, int b) {
  static uint8 mask[16][400];
  int mi = 1;
  int tw = ComposeText(text, mask, &mi);
  if (tw <= 0) return;
  for (int y = -1; y <= 16; y++)
    for (int x = -1; x <= tw; x++) {
      bool on = false;
      for (int dy = -1; dy <= 1 && !on; dy++)
        for (int dx = -1; dx <= 1; dx++) {
          int yy = y + dy, xx = x + dx;
          if (yy >= 0 && yy < 16 && xx >= 0 && xx < tw && mask[yy][xx] == mi) { on = true; break; }
        }
      if (on) BannerPut(fb, ox + x, oy + y, 0x00, 0x00, 0x00, 16);
    }
  for (int y = 0; y < 16; y++)
    for (int x = 0; x < tw; x++)
      if (mask[y][x] == mi) BannerPut(fb, ox + x, oy + y, r, g, b, 16);
}

static void SaveMenuDraw(void) {
  if (g_sm == 0 || !g_qol) return;
  bool es = UiEs();
  const char *title = NULL, *opt[3];
  int n;
  if (g_sm == 1) {
    n = 3;
    opt[0] = es ? "Continuar" : "Continue Game";
    opt[1] = es ? "Guardar" : "Save";
    opt[2] = es ? (g_quit_exit ? "Guardar y salir al menu 3DS" : "Guardar y salir")
                : (g_quit_exit ? "Save and Quit to 3DS" : "Save and Quit");
  } else {
    n = 2;
    title = g_sm_saved == 2 ? (es ? "Aun no se puede guardar." : "Cannot save yet.")
                            : (es ? "Partida guardada." : "The game has been saved.");
    opt[0] = es ? "Continuar" : "Continue Game";
    opt[1] = es ? "Salir" : "Quit";
  }
  int bx, by, bw, bh;
  SmRect(&bx, &by, &bw, &bh);
  if (g_sm_snap_ok)
    SmSnapshot(false);  // repone el fondo (tapa el cuadro del juego)
  u16 w, h;
  u8 *fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &w, &h);
  for (int y = 0; y < bh; y++)
    for (int x = 0; x < bw; x++) {
      bool corner = (x < 2 || x >= bw - 2) && (y < 2 || y >= bh - 2);
      if (corner) continue;
      bool edge = x == 0 || y == 0 || x == bw - 1 || y == bh - 1;
      bool in2 = x == 2 || y == 2 || x == bw - 3 || y == bh - 3;
      if (edge) BannerPut(fb, bx + x, by + y, 0xF8, 0xF8, 0xF8, 16);
      else if (in2) BannerPut(fb, bx + x, by + y, 0xD8, 0xB0, 0x18, 16);
      else BannerPut(fb, bx + x, by + y, 0x00, 0x00, 0x00, g_sm_snap_ok ? 4 : 16);  // muy translucido (opaco si no hay fondo guardado)
    }
  int line = by + 6;
  if (title) {
    OvText(fb, title, bx + 24, line - 2, 0xA8, 0xD8, 0xFF);
    line += 18;
  }
  for (int i = 0; i < n; i++) {
    int ly2 = line + i * (title ? 17 : 19);
    bool sel = i == g_sm_sel && g_sm != 3;
    OvText(fb, opt[i], bx + 24, ly2, sel ? 0xFF : 0xA8, sel ? 0xFF : 0xC8, sel ? 0xFF : 0xF8);
    if (sel)
      for (int r = 0; r < 9; r++) {
        int cw = r < 5 ? r + 1 : 9 - r;
        for (int c = 0; c < cw; c++)
          BannerPut(fb, bx + 10 + c, ly2 + 3 + r, 0xFF, 0xFF, 0xFF, 16);
      }
  }
}

static void UiStep(void) {
  if (!g_bot_ok) return;
  g_ui_frames++;
  DrawMapArea();
  DrawStatus();
  g_say_budget = 3;
  DrawInfoText();
  DrawDebugText();
}

// ---------------------------------------------------------------------------
// Opciones de cada partida (modo Deluxe). Se guardan en saves/qol_slotN.ini (N = 1..3, la partida elegida
// en el juego). La primera vez que se juega una partida en modo Deluxe se abre solas; despues, manten
// pulsado el boton Modo (pantalla de abajo) ~0,7 s. Arriba/Abajo elige, Izq/Der o A cambia, B o START cierra.
// ---------------------------------------------------------------------------
typedef struct { int newinv, dmg, bossbar, tough, lamp, silver, boom, quitexit, hurricane, signs, resume, fullh, fairy, beam, mirror; } QolOpts;
enum { kOptRows = 15 };
static QolOpts g_opt_def, g_opt;   // g_opt_def: lo que dice zelda3_3ds.ini
static int g_opt_slot;             // partida actual (1..3, 0 = ninguna)
static bool g_opt_asked;           // esta partida ya tiene su archivo de opciones
static bool g_opt_open;
static int g_opt_sel;
static u64 g_opt_t0;

static void OptsCapture(QolOpts *o) {
  o->newinv = g_newinv_ini != 0;
  o->dmg = g_dmg_pct;
  o->bossbar = g_bossbar != 0;
  o->tough = g_boss_tough != 0;
  o->lamp = (g_qol_set & kFeatures0_LampDamage) != 0;
  o->silver = (g_qol_set & kFeatures0_SilverArrowBreaksPots) != 0;
  o->boom = (g_qol_set & kFeatures0_BoomerangCutsGrass) != 0;
  o->quitexit = g_quit_exit != 0;
  o->hurricane = (g_qol_set & kFeatures0_HurricaneSpin) != 0;
  o->signs = (g_qol_set & kFeatures0_SwordCutsSigns) != 0;
  o->resume = g_resume_on != 0;
  o->fullh = g_full_hearts != 0;
  o->fairy = (g_qol_set & kFeatures0_FairyHeals8) != 0;
  o->beam = (g_qol_set & kFeatures0_BeamMasterDamage) != 0;
  o->mirror = (g_qol_set & kFeatures0_MirrorToDarkworld) != 0;
}

static void OptsApply(const QolOpts *o) {
  g_newinv_ini = o->newinv;
  g_dmg_pct = o->dmg < 100 ? 100 : o->dmg > 400 ? 400 : o->dmg;
  g_bossbar = o->bossbar;
  g_boss_tough = o->tough;
  g_quit_exit = o->quitexit;
  g_resume_on = o->resume;
  g_full_hearts = o->fullh;
  uint32 m = kFeatures0_LampDamage | kFeatures0_SilverArrowBreaksPots | kFeatures0_BoomerangCutsGrass | kFeatures0_HurricaneSpin | kFeatures0_SwordCutsSigns |
             kFeatures0_FairyHeals8 | kFeatures0_BeamMasterDamage | kFeatures0_MirrorToDarkworld;
  uint32 v = (o->lamp ? kFeatures0_LampDamage : 0) | (o->silver ? kFeatures0_SilverArrowBreaksPots : 0) |
             (o->boom ? kFeatures0_BoomerangCutsGrass : 0) | (o->hurricane ? kFeatures0_HurricaneSpin : 0) |
             (o->signs ? kFeatures0_SwordCutsSigns : 0) | (o->fairy ? kFeatures0_FairyHeals8 : 0) |
             (o->beam ? kFeatures0_BeamMasterDamage : 0) | (o->mirror ? kFeatures0_MirrorToDarkworld : 0);
  g_qol_set = (g_qol_set & ~m) | v;
  RefreshFeatures();
}

static void OptsPath(char *out, size_t n, int slot) { snprintf(out, n, "saves/qol_slot%d.ini", slot); }

static bool OptsLoad(int slot, QolOpts *o) {
  char path[40];
  OptsPath(path, sizeof(path), slot);
  FILE *f = fopen(path, "r");
  if (!f) return false;
  char line[64];
  while (fgets(line, sizeof(line), f)) {
    char k[32]; int v;
    if (sscanf(line, "%31[A-Za-z0-9]=%d", k, &v) != 2) continue;
    if (!strcasecmp(k, "NewInventory")) o->newinv = v != 0;
    else if (!strcasecmp(k, "DamageMul")) o->dmg = v < 100 ? 100 : v > 400 ? 400 : v;
    else if (!strcasecmp(k, "BossBar")) o->bossbar = v != 0;
    else if (!strcasecmp(k, "BossTough")) o->tough = v != 0;
    else if (!strcasecmp(k, "LampDamage")) o->lamp = v != 0;
    else if (!strcasecmp(k, "SilverArrowBreaksPots")) o->silver = v != 0;
    else if (!strcasecmp(k, "BoomerangCutsGrass")) o->boom = v != 0;
    else if (!strcasecmp(k, "SaveQuitExit")) o->quitexit = v != 0;
    else if (!strcasecmp(k, "HurricaneSpin")) o->hurricane = v != 0;
    else if (!strcasecmp(k, "SwordCutsSigns")) o->signs = v != 0;
    else if (!strcasecmp(k, "ResumeDungeon")) o->resume = v != 0;
    else if (!strcasecmp(k, "FullHeartsOnLoad")) o->fullh = v != 0;
    else if (!strcasecmp(k, "FairyHeals8")) o->fairy = v != 0;
    else if (!strcasecmp(k, "BeamMasterDamage")) o->beam = v != 0;
    else if (!strcasecmp(k, "MirrorToDarkworld")) o->mirror = v != 0;
  }
  fclose(f);
  return true;
}

static void OptsSave(int slot, const QolOpts *o) {
  char path[40];
  OptsPath(path, sizeof(path), slot);
  FILE *f = fopen(path, "w");
  if (!f) return;
  fprintf(f, "NewInventory=%d\nDamageMul=%d\nBossBar=%d\nBossTough=%d\nLampDamage=%d\n"
             "SilverArrowBreaksPots=%d\nBoomerangCutsGrass=%d\nSaveQuitExit=%d\nHurricaneSpin=%d\nSwordCutsSigns=%d\nResumeDungeon=%d\n"
             "FullHeartsOnLoad=%d\nFairyHeals8=%d\nBeamMasterDamage=%d\nMirrorToDarkworld=%d\n",
          o->newinv, o->dmg, o->bossbar, o->tough, o->lamp, o->silver, o->boom, o->quitexit, o->hurricane, o->signs, o->resume,
          o->fullh, o->fairy, o->beam, o->mirror);
  fclose(f);
}

static int *OptsField(QolOpts *o, int row) {
  switch (row) {
  case 0: return &o->newinv;   case 1: return &o->dmg;    case 2: return &o->bossbar;
  case 3: return &o->tough;    case 4: return &o->lamp;   case 5: return &o->silver;
  case 6: return &o->boom;     case 7: return &o->hurricane;  case 8: return &o->signs;  case 9: return &o->resume;
  case 10: return &o->fullh;  case 11: return &o->fairy;  case 12: return &o->beam;  case 13: return &o->mirror;  default: return &o->quitexit;
  }
}

static void OptsDraw(void) {
  static const char *const kNames[kOptRows] = {
    "Inventario nuevo (24 casillas)", "Dano que recibe Link", "Barra de vida de jefes",
    "Jefes con +50% de vida", "Lampara hiere enemigos", "Flechas de plata rompen vasijas",
    "Bumeran corta hierba", "Giro Huracan (B repetido)", "La espada corta carteles", "Reanudar en el templo", "Corazones llenos al cargar", "Hada cura 8 corazones",
    "Rayo con dano de Esp. Maestra", "Espejo en los dos mundos", "Guardar y salir al menu 3DS" };
  static const char *const kNamesEn[kOptRows] = {
    "New inventory (24 slots)", "Damage taken by Link", "Boss health bar",
    "Bosses with +50% health", "Lamp hurts enemies", "Silver arrows break pots",
    "Boomerang cuts grass", "Hurricane Spin (repeat B)", "Sword cuts signs", "Resume in dungeon", "Full hearts on load", "Fairy heals 8 hearts",
    "Beam with Master Sword dmg", "Mirror works in both worlds", "Save and quit to 3DS menu" };
  g_say_budget = 1000;
  Say(1, 1, T("OPCIONES DE LA PARTIDA %d (modo Deluxe)", "SAVE SLOT %d OPTIONS (Deluxe mode)"), g_opt_slot ? g_opt_slot : 0);
  for (int r = 0; r < kOptRows; r++) {
    int v = *OptsField(&g_opt, r);
    char val[8];
    if (r == 1) snprintf(val, sizeof(val), "%d%%", v);
    else snprintf(val, sizeof(val), "%s", v ? T("Si", "Yes") : "No");
    Say(3 + r, 1, "%c %-30.30s %-4s", r == g_opt_sel ? '>' : ' ', (UiEs() ? kNames : kNamesEn)[r], val);
  }
  Say(25, 1, "%s", T("Arriba/Abajo: elegir", "Up/Down: select"));
  Say(26, 1, "%s", T("Izq/Der o A: cambiar", "Left/Right or A: change"));
  Say(27, 1, "%s", T("B o START: guardar y cerrar", "B or START: save and close"));
  Say(28, 1, T("Se guarda en saves/qol_slot%d.ini", "Saved to saves/qol_slot%d.ini"), g_opt_slot ? g_opt_slot : 0);
}

static void OptsResetBottom(void) {
  consoleClear();
  g_sc_n = 0;
  if (g_bot_ok) memset(g_bot, 0, kBotW * kBotH * 2);
}

static void OptsOpen(void) {
  if (!g_bot_ok) return;
  g_opt_open = true;
  g_opt_sel = 0;
  OptsCapture(&g_opt);
  OptsResetBottom();
  OptsDraw();
}

static void OptsClose(u32 held) {
  g_opt_open = false;
  if (g_opt_slot) OptsSave(g_opt_slot, &g_opt);
  OptsApply(&g_opt);
  g_opt_asked = true;
  g_qb_block = held & (KEY_A | KEY_B | KEY_START | KEY_DUP | KEY_DDOWN | KEY_DLEFT | KEY_DRIGHT);
  OptsResetBottom();
  UiRedraw();
}

static void OptsInput(u32 down, u32 held) {
  int mv = 0;
  if (down & KEY_DUP) g_opt_sel = (g_opt_sel + kOptRows - 1) % kOptRows;
  if (down & KEY_DDOWN) g_opt_sel = (g_opt_sel + 1) % kOptRows;
  if (down & (KEY_DRIGHT | KEY_A)) mv = 1;
  if (down & KEY_DLEFT) mv = -1;
  if (mv) {
    int *f = OptsField(&g_opt, g_opt_sel);
    if (g_opt_sel == 1) {
      static const int kSteps[4] = { 100, 150, 200, 300 };
      int i = 0;
      for (int k = 0; k < 4; k++) if (*f >= kSteps[k]) i = k;
      *f = kSteps[(i + mv + 4) % 4];
    } else {
      *f = !*f;
    }
  }
  if (down & (KEY_B | KEY_START)) { OptsClose(held); return; }
  OptsDraw();
}

// Cada imagen: detecta la partida elegida (srm_var1 = 2, 4, 6) y carga sus opciones; la primera vez en modo Deluxe abre la pantalla.
static void OptsCheckSlot(void) {
  int slot = (srm_var1 >> 1);
  if (slot < 1 || slot > 3) slot = 0;
  if (slot != g_opt_slot) {
    g_opt_slot = slot;
    g_opt = g_opt_def;
    g_opt_asked = slot ? OptsLoad(slot, &g_opt) : true;
    OptsApply(&g_opt);
  }
  if (g_opt_slot && !g_opt_asked && g_qol && !g_opt_open &&
      (main_module_index == 7 || main_module_index == 9) && submodule_index == 0) {
    g_opt_asked = true;
    OptsSave(g_opt_slot, &g_opt);  // crea el archivo para no volver a preguntar
    OptsOpen();
  }
}

static void ToggleQol(void) {
  g_qol = !g_qol;
  SaveState();
  QolApplyCaps();
  RefreshFeatures();
}

// Boton Modo: toque corto = original <-> QoL; mantenerlo ~0,7 s = opciones de la partida.
static bool g_modo_down, g_modo_long;
static u64 g_modo_t0;
static void ModoButtonStep(u32 down, u32 held) {
  if (held & KEY_TOUCH) {
    touchPosition t;
    hidTouchRead(&t);
    if (down & KEY_TOUCH) {
      g_modo_down = t.px >= 254 && t.py >= 134 && t.py < 156;
      g_modo_long = false;
      g_modo_t0 = svcGetSystemTick();
    } else if (g_modo_down && !g_modo_long &&
               svcGetSystemTick() - g_modo_t0 >= (u64)700 * (SYSCLOCK_ARM11 / 1000)) {
      g_modo_long = true;
      OptsOpen();
    }
  } else {
    if (g_modo_down && !g_modo_long) ToggleQol();
    g_modo_down = false;
  }
}

static bool g_drag;
static int g_drag_x, g_drag_y;

static void UiHandleTouch(u32 down, u32 held) {
  if (!(held & KEY_TOUCH)) { g_drag = false; return; }
  touchPosition t;
  hidTouchRead(&t);
  if (down & KEY_TOUCH) {
    g_drag = false;
    if (t.py >= 208) {
      if (t.px < 107) {
        SetDisplayMode((g_mode + 1) % kNumModes);
        g_mode_req = g_mode;
        SaveState();
      } else if (t.px < 213) {
        g_hudpos = (g_hudpos + 1) % 3;
        g_hud_key = 1, g_hud_shown = false;
        SaveState();
      } else if (kShowDebug) {
        // no -> si -> prof (con el desglose de tiempos del PPU) -> no
        if (!g_debug_on) g_debug_on = true, g_profile = 0;
        else if (!g_profile) g_profile = 1;
        else g_debug_on = false, g_profile = 0;
        g_ppu_prof_on = g_debug_on && g_profile;
        DrawDebugText();
      }
    } else if (t.px >= 254 && t.py >= 134 && t.py < 156) {
      // boton Modo: lo maneja ModoButtonStep (toque corto = cambiar modo, mantener = opciones)
    } else if (t.py >= 188 && t.px >= 164) {
      if (g_dm.valid) {
        if (t.px < 202) { g_dfloor--; g_dfollow = false; }
        else if (t.px < 242) { g_dfloor++; g_dfollow = false; }
        else g_dfollow = true;
        g_dm_sig = 1;
      } else {
        if (t.px < 202) { if (g_zoom > 0) g_zoom--; }
        else if (t.px < 242) { if (g_zoom < 3) g_zoom++; }
        else g_follow = true;
      }
      UiRedraw();
    } else if (t.px >= 163 && t.px < 255 && t.py >= 89 && t.py < 157) {
      // seleccionar objeto tocando su icono (solo durante el juego normal)
      int nit = Hud3ds_ItemCount(), cl = nit > 20 ? 6 : 5, st = nit > 20 ? 15 : 17;
      int cx = (t.px - 163) / st;
      int i = ((t.py - 89) / 17) * cl + cx;
      if (cx < cl && i >= 0 && i < nit && Hud3ds_Have(i + 1) && (main_module_index == 7 || main_module_index == 9) && submodule_index == 0) {
        RecursiveLock_Lock(&g_audio_lock);
        Hud3ds_SelectItem(i + 1);
        RecursiveLock_Unlock(&g_audio_lock);
      }
    } else if (!g_dm.valid && t.px >= kViewX && t.px < kViewX + kViewW && t.py >= kViewY && t.py < kViewY + kViewH) {
      g_drag = true, g_drag_x = t.px, g_drag_y = t.py;
    }
  } else if (g_drag) {
    int dx = t.px - g_drag_x, dy = t.py - g_drag_y;
    if (dx || dy) {
      int sc = kZoomScale[g_zoom];
      g_cx -= (dx * sc) >> 8, g_cy -= (dy * sc) >> 8;
      g_follow = false;
      g_drag_x = t.px, g_drag_y = t.py;
      UiRedraw();
    }
  }
}

static void UiInit(void) {
  gfxSetDoubleBuffering(GFX_BOTTOM, false);  // un solo buffer: no hace falta intercambiar
  gfxScreenSwapBuffers(GFX_BOTTOM, false);
  consoleClear();
  g_bot = (u16 *)gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL);
  g_bot_ok = gfxGetScreenFormat(GFX_BOTTOM) == GSP_RGB565_OES && g_bot != NULL;
  if (!g_bot_ok) {
    printf(T("Pantalla inferior: formato inesperado,\nsin mapa. Solo texto.\n", "Bottom screen: unexpected format,\nno map. Text only.\n"));
    return;
  }
  memset(g_bot, 0, kBotW * kBotH * 2);
  MapInit();
  UiRedraw();
}

// ---------------------------------------------------------------------------
// Constructor de assets: busca la ROM americana y los parches (.ips/.ups/.bps) en la SD, aplica los
// parches, reconoce cada ROM por su SHA-1 y genera zelda3_assets.dat (graficos de la ROM americana, textos de
// todos los idiomas encontrados) y un zelda3_assets_<idioma>.dat por cada idioma extra (con los graficos
// del menu de ese idioma). Se abre manteniendo X al arrancar, o solo si falta zelda3_assets.dat.
// ---------------------------------------------------------------------------
static bool g_chain_done;  // true si se pidio abrir el constructor: main debe salir ya
#ifdef HAVE_BUILDER_ASSETS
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

static void RunBuilderScan(void) {
  consoleClear();
  printf(T("Constructor de assets\n", "Asset builder\n"));
  printf(T("Carpeta: %s\n\n", "Folder: %s\n\n"), kDataDir);
  BuilderRom roms[kBuilderMaxRoms];
  int n = Builder_Scan(kDataDir, roms);
  printf(T("\nROMs utilizables: %d", "\nUsable ROMs: %d"), n);
  if (n > 0) {
    printf(" (");
    for (int i = 0; i < n; i++) printf("%s%s", i ? "," : "", roms[i].lang);
    printf(")");
  }
  int us = -1;
  for (int i = 0; i < n; i++) if (strcmp(roms[i].lang, "us") == 0) { us = i; break; }
  if (us < 0) {
    printf(T("\nFalta la ROM americana (us).\nPonla en la carpeta y reinicia.\nPulsa A para continuar.\n", "\nThe US ROM is missing.\nPut it in the folder and restart.\nPress A to continue.\n"));
    Builder_Free(roms, n);
    BuilderWaitAB();
    consoleClear();
    return;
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
  printf(T("\nSe generara zelda3_assets.dat (us%s", "\nWill generate zelda3_assets.dat (us%s"), ne ? "," : "");
  for (int i = 0; i < ne; i++) printf("%s%s", i ? "," : "", extra[i].lang);
  printf(T(")\ny %d archivo(s) por idioma.%s\n", ")\nand %d per-language file(s).%s\n"), ne, have ? T("\nOJO: reemplaza el .dat actual.", "\nWARNING: replaces the current .dat.") : "");
  printf(T("\nA = generar    B = cancelar\n", "\nA = generate    B = cancel\n"));
  if (!BuilderWaitAB()) {
    Builder_Free(roms, n);
    consoleClear();
    return;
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
      printf(T("  ERROR: no se pudo escribir en la SD\n", "  ERROR: could not write to the SD\n"));
      BuilderLog("%s: no se pudo escribir", fn);
      free(out);
      if (step == 0) break;
      continue;
    }
    free(out);
    okc++;
    printf("  OK (%u KB, %d s)\n", (unsigned)(olen / 1024), (int)((osGetTime() - t0) / 1000));
    BuilderLog("%s: OK %u bytes", fn, (unsigned)olen);
  }
  BuilderAssets_SetProgress(NULL);
  printf(T("\nListo: %d de %d archivos.\nPulsa A para continuar.\n", "\nDone: %d of %d files.\nPress A to continue.\n"), okc, total);
  Builder_Free(roms, n);
  BuilderWaitAB();
  consoleClear();
}

#else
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
static bool OpenBuilder(const char *self) {
  char p[300];
  static const char *const kCand[] = {
    "sdmc:/3ds/zelda3_builder.3dsx", "sdmc:/3ds/zelda3_builder/zelda3_builder.3dsx",
    "sdmc:/3ds/zelda3/zelda3_builder.3dsx"};
  const char *sl = self ? strrchr(self, '/') : NULL;
  if (sl) { snprintf(p, sizeof(p), "%.*s/zelda3_builder.3dsx", (int)(sl - self), self); if (ChainLoad(p, self)) return true; }
  for (int i = 0; i < 3; i++) if (ChainLoad(kCand[i], self)) return true;
  return false;
}
static const char *g_argv0;
static void RunBuilderScan(void) {
  consoleClear();
  printf(T("Falta zelda3_assets.dat.\n\nA = abrir el constructor\n    (lo genera desde tu ROM)\nB = continuar\n", "zelda3_assets.dat is missing.\n\nA = open the builder\n    (it creates it from your ROM)\nB = continue\n"));
  while (aptMainLoop()) {
    hidScanInput();
    u32 k = hidKeysDown();
    if (k & KEY_A) {
      if (OpenBuilder(g_argv0)) { g_chain_done = true; break; }
      printf(T("\nNo encuentro zelda3_builder.3dsx\nen sdmc:/3ds. Copialo ahi.\n", "\nCannot find zelda3_builder.3dsx\nin sdmc:/3ds. Copy it there.\n"));
    }
    if (k & (KEY_B | KEY_START)) break;
    gspWaitForVBlank();
  }
  consoleClear();
}
#endif

// ---------------------------------------------------------------------------
// Selector de idioma al iniciar. Idiomas disponibles = ingles (zelda3_assets.dat) + uno por cada
// zelda3_assets_<idioma>.dat que haya en la carpeta. La eleccion se guarda en saves/lang.txt.
// Mantener L al arrancar vuelve a abrir el menu.
static const struct { const char *id, *name; } kLangNames[] = {
  {"us", "English"}, {"es", "Espanol"}, {"de", "Deutsch"}, {"fr", "Francais"}, {"fr-c", "Francais (Canada)"},
  {"en", "English (UK)"}, {"pl", "Polski"}, {"pt", "Portugues"}, {"nl", "Nederlands"}, {"sv", "Svenska"}, {"redux", "Redux"}};
static const char *LangDisplay(const char *id) {
  if (!id[0]) return "English";
  for (size_t i = 0; i < sizeof(kLangNames) / sizeof(kLangNames[0]); i++)
    if (strcmp(kLangNames[i].id, id) == 0) return kLangNames[i].name;
  return id;
}
static int ScanLangs(char ids[][16], int max) {
  int n = 0;
  ids[n++][0] = 0;  // "" = ingles (zelda3_assets.dat)
  DIR *d = opendir(".");
  if (!d) return n;
  struct dirent *e;
  while (n < max && (e = readdir(d)) != NULL) {
    const char *nm = e->d_name;
    size_t l = strlen(nm);
    if (l < 20 || strncmp(nm, "zelda3_assets_", 14) != 0 || strcmp(nm + l - 4, ".dat") != 0) continue;
    size_t il = l - 18;  // largo del id
    if (il == 0 || il >= 16) continue;
    bool ok = true;
    for (size_t i = 0; i < il; i++) {
      char c = nm[14 + i];
      if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) ok = false;
    }
    if (!ok) continue;
    memcpy(ids[n], nm + 14, il); ids[n][il] = 0;
    n++;
  }
  closedir(d);
  for (int i = 2; i < n; i++)  // orden alfabetico (el ingles queda primero)
    for (int j = i; j > 1 && strcmp(ids[j - 1], ids[j]) > 0; j--) {
      char t[16]; memcpy(t, ids[j], 16); memcpy(ids[j], ids[j - 1], 16); memcpy(ids[j - 1], t, 16);
    }
  return n;
}
static void ApplyLang(const char *id) {
  if (!id[0]) { g_language[0] = 0; g_config.language = NULL; return; }
  strncpy(g_language, id, sizeof(g_language) - 1);
  g_language[sizeof(g_language) - 1] = 0;
  g_config.language = g_language;
}
static void PickLanguage(bool force) {
  char ids[12][16];
  int n = ScanLangs(ids, 12);
  char saved[16] = {0};
  bool have_saved = false;
  FILE *f = fopen("saves/lang.txt", "r");
  if (f) {
    if (fgets(saved, sizeof(saved), f)) {
      saved[strcspn(saved, "\r\n")] = 0;
      if (strcmp(saved, "us") == 0) saved[0] = 0;
      for (int i = 0; i < n; i++) if (strcmp(ids[i], saved) == 0) have_saved = true;
    }
    fclose(f);
  }
  if (n < 2) return;  // solo ingles: se queda lo del .ini
  if (have_saved && !force) { ApplyLang(saved); return; }
  int sel = 0;
  const char *cur = have_saved ? saved : g_language;
  for (int i = 0; i < n; i++) if (strcmp(ids[i], cur) == 0) sel = i;
  bool redraw = true;
  while (aptMainLoop()) {
    if (redraw) {
      consoleClear();
      printf("Idioma / Language\n\n");
      for (int i = 0; i < n; i++) printf(" %s %s\n", i == sel ? ">" : " ", LangDisplay(ids[i]));
      printf(T("\nArriba/Abajo = mover   A = elegir\nMantener L al iniciar: cambiar idioma\n", "\nUp/Down = move   A = select\nHold L at startup: change language\n"));
      redraw = false;
    }
    hidScanInput();
    u32 k = hidKeysDown();
    if ((k & KEY_DDOWN) && sel < n - 1) { sel++; redraw = true; }
    if ((k & KEY_DUP) && sel > 0) { sel--; redraw = true; }
    if (k & KEY_A) break;
    gspWaitForVBlank();
  }
  ApplyLang(ids[sel]);
  f = fopen("saves/lang.txt", "w");
  if (f) { fprintf(f, "%s\n", ids[sel][0] ? ids[sel] : "us"); fclose(f); }
  consoleClear();
}

int main(int argc, char **argv) {
#ifndef HAVE_BUILDER_ASSETS
  g_argv0 = argc > 0 ? argv[0] : NULL;
#endif
  gfxInitDefault();
  consoleInit(GFX_BOTTOM, NULL);
  setvbuf(stdout, NULL, _IONBF, 0);  // el texto debe salir de inmediato (se escribe sin saltos de linea)
  RecursiveLock_Init(&g_audio_lock);
  RecursiveLock_Init(&g_queue_lock);
  ClearTopScreen();

  printf("Zelda3 3DS - v0.1\n\n");
  printf(T("Entrando a %s...\n", "Entering %s...\n"), kDataDir);
  if (chdir(kDataDir) != 0)
    Die(T("No existe la carpeta sdmc:/3ds/zelda3\nCrea la carpeta y pon ahi\nzelda3_assets.dat", "The folder sdmc:/3ds/zelda3 does not exist\nCreate it and put\nzelda3_assets.dat there"));
  mkdir("saves", 0777);  // el juego guarda aqui (saves/sram.dat)
  hidScanInput();
  {
    struct stat st_dat;
    if ((hidKeysHeld() & KEY_X) || stat("zelda3_assets.dat", &st_dat) != 0)
      RunBuilderScan();
  }
  if (g_chain_done) { gfxExit(); return 0; }
  bool force_lang = (hidKeysHeld() & KEY_L) != 0;
  PickSave((hidKeysHeld() & KEY_R) != 0);
  consoleClear();
  printf("Zelda3 3DS - v0.1\n\n");

  SetupConfig();
  PickLanguage(force_lang);
  g_lang_set = 1;  // desde aqui la interfaz sigue el idioma del juego
  printf("Zelda3 3DS - v0.1\n\n");
  OptsCapture(&g_opt_def);
  g_opt = g_opt_def;
  hidScanInput();
  g_want_gpu = (hidKeysHeld() & KEY_Y) == 0;  // mantener Y al arrancar = camino de antes (sin GPU)
  if (!g_want_gpu) g_gdiag = 7;
  g_want_gmix = (hidKeysHeld() & KEY_B) == 0;  // mantener B = GPU, pero la mezcla de transparencias en la CPU
  if (g_want_16 && !g_want_gpu) {
    gfxSetScreenFormat(GFX_TOP, GSP_RGB565_OES);
    g_top16 = gfxGetScreenFormat(GFX_TOP) == GSP_RGB565_OES;
  }

  printf(T("Cargando assets...\n", "Loading assets...\n"));
  gfxFlushBuffers();
  LoadAssets();

  printf(T("Iniciando juego...\n", "Starting game...\n"));
  gfxFlushBuffers();
  ZeldaInitialize();
  ZeldaEnableMsu(g_config.enable_msu);
  ZeldaSetLanguage(g_config.language);
  LangProbe();
  ZeldaReadSram();

  if (g_want_gpu) {
    if (GpuInit()) {
      g_gpu = 1;
    } else if (g_want_16) {  // no hay memoria para la GPU: camino de antes
      gfxSetScreenFormat(GFX_TOP, GSP_RGB565_OES);
      g_top16 = gfxGetScreenFormat(GFX_TOP) == GSP_RGB565_OES;
    }
  }
  SetDisplayMode(g_display_ini);

  AudioInit();
  AudioPump();  // llena la cola antes de empezar
  AudioStartThread();

  g_ppu_prof_on = g_profile;
  g_debug_on = kShowDebug && g_debug_ini != 0;
  QolApplyCaps();
  StateStartThread();
  UiInit();
  DrawDebugText();

  // El juego debe avanzar 60 "ticks" de logica por segundo. Si la consola no llega a
  // dibujar 60 imagenes por segundo, se dibujan menos imagenes pero la logica sigue a
  // 60 por segundo (el juego va a velocidad normal, solo que con menos cuadros).
  const u64 kTickLen = SYSCLOCK_ARM11 / 60;  // duracion de un tick en ciclos
  const int kMaxTicksPerDraw = 5;            // si vamos muy atrasados, el juego se hace mas lento
  u64 t_run = 0, t_draw = 0, t_blit = 0, t_ui = 0, t_lock = 0;
  int frames = 0, ticks = 0;
  u64 last_report = osGetTime();
  u64 last_time = svcGetSystemTick();
  s64 owed = 0;
  int step = 1, step_low = 0, blink_alt = 0;  // tiempo transcurrido que aun no se convirtio en ticks

  while (aptMainLoop()) {
    hidScanInput();
    u32 held = hidKeysHeld();
    const u32 kExit = KEY_SELECT | KEY_START | KEY_L | KEY_R;
    if ((held & kExit) == kExit)
      break;
    u32 down = hidKeysDown();
    if (g_exit_req)
      break;
    if (!g_opt_open) {
      ModoButtonStep(down, held);
      UiHandleTouch(down, held);
    }
    OptsCheckSlot();

    // Pantalla de opciones de la partida: el juego queda en pausa.
    if (g_opt_open) {
      OptsInput(down, held);
      if (g_opt_open) {
        if (!g_audio_threaded)
          AudioPump();
        if (g_gpu) GpuPauseBase(); else BlitToTopScreen(g_pix, g_pitch);
        PresentFrame();
        gspWaitForVBlank();
        last_time = svcGetSystemTick();
        owed = 0;
        continue;
      }
      last_time = svcGetSystemTick();
      owed = 0;
    }

    // Barra rapida de objetos (modo Deluxe): mantener L o R la abre y pausa el juego.
    {
      bool lr = (held & (KEY_L | KEY_R)) != 0;
      if (!lr) {
        g_qb_armed = true;
        g_qb_on = false;
      } else if (!g_qb_open && g_qb_armed) {
        u64 t = svcGetSystemTick();
        if (!QbCanOpen()) {
          g_qb_on = false;
        } else if (!g_qb_on) {
          g_qb_on = true;
          g_qb_t0 = t;
          g_qb_pre = hud_cur_item;
        } else if (t - g_qb_t0 >= (u64)g_quick_ms * (SYSCLOCK_ARM11 / 1000)) {
          g_qb_on = false;
          g_qb_armed = false;
          QbOpen();
        }
      }
    }
    if (g_qb_open) {
      QbInput(down, held);
      if (g_qb_open) {
        if (!g_audio_threaded)
          AudioPump();
        if (g_gpu) GpuPauseBase(); else BlitToTopScreen(g_pix, g_pitch);
        QbDraw();
        PresentFrame();
        gspWaitForVBlank();
        last_time = svcGetSystemTick();  // el tiempo en pausa no cuenta: el juego no se "adelanta" al volver
        owed = 0;
        continue;
      }
      last_time = svcGetSystemTick();
      owed = 0;
    }
    g_qb_block &= held;
    SaveMenuStep(down, held);
    int inputs = MapInputs(held & ~g_qb_block);
    if (g_sm != 0)
      inputs = 0;  // el juego no ve los botones mientras el menu de guardado es nuestro
    NewInvSync();

    if (!g_audio_threaded)
      AudioPump();

    u64 now_t = svcGetSystemTick();
    owed += now_t - last_time;
    last_time = now_t;
    // Ticks por imagen = los que realmente pasaron (redondeado), sin forzar paridad:
    // si cada imagen tarda ~2 ticks se avanza siempre 2 (movimiento parejo).
    int n = (int)((owed + (s64)(kTickLen / 4)) / (s64)kTickLen);
    if (n > kMaxTicksPerDraw) {
      n = kMaxTicksPerDraw;
      owed = 0;
    } else if (n > 0) {
      // Solo mientras Link parpadea (dano) se evita un numero par, para que el parpadeo no se congele.
      if (n >= 2 && (n & 1) == 0 && countdown_for_blink != 0)
        n--;
      owed -= (s64)n * (s64)kTickLen;
      if (owed < -(s64)kTickLen) owed = -(s64)kTickLen;
    }

    if (n > 0) {
      u64 a = svcGetSystemTick();
      t_lock += svcGetSystemTick() - a;
      for (int i = 0; i < n; i++) {
        if (g_sm == 3) {
          // aplicar la eleccion: el cursor del juego se fija y se le pulsa A (un cuadro si, otro no)
          choice_in_multiselect_box = (uint8)g_sm_choice;
          ZeldaRunFrame((g_sm_tick++ & 1) ? 0 : MapInputs(KEY_A));
          if (!SaveMenuActive()) g_sm = 0;
        } else {
          ZeldaRunFrame(inputs);
        }
        QolScaleDamage();
        BossToughStep();
        QuitCheck();
        ResumeTrack();
        ResumeApply();
      }
      u64 b = svcGetSystemTick();
      BannerStep(n);
      BossBarStep(n);

      // Barra superior oculta (modo "Abajo"): en el juego, las transiciones, la pausa y los dialogos.
      g_ppu_hide_hud = (g_hudpos == 1 && HudHideNow()) ? (main_module_index == 14 ? 60 : 63) : 0;
      ZeldaDrawPpuFrame(g_pix, g_pitch, g_ppu_render_flags);
      u64 c = svcGetSystemTick();

      if (g_mode == kModeWide)
        UpdateWideWindow();
      GpuNewFrame();
      BlitToTopScreen(g_pix, g_pitch);
      BannerDraw();
      BossBarDraw();
      SaveMenuDraw();
      if (!g_audio_threaded)
        AudioPump();

      PresentFrame();
      u64 d = svcGetSystemTick();  // 'cop' incluye ahora subir la imagen y dibujarla

      t_run += b - a;
      t_draw += c - b;
      t_blit += d - c;
      frames++;
      ticks += n;
    }
    {
      // Ritmo: se mide cuanto tarda el trabajo de cada imagen SIN la espera, y se promedia. Si el promedio
      // se acerca a un refresco (16.7 ms) no se espera nunca (antes, las vueltas rapidas sueltas esperaban un
      // refresco entero y bajaban la media). Con histeresis para no oscilar.
      static u64 s_after_wait;
      static u64 s_ema;      // promedio en ticks del reloj
      static int s_free;
      u64 tn = svcGetSystemTick();
      if (n > 0 && s_after_wait) {
        u64 body = tn - s_after_wait;
        if (body > (u64)SYSCLOCK_ARM11 / 10) body = (u64)SYSCLOCK_ARM11 / 10;  // por si hubo una pausa larga
        s_ema = s_ema ? (s_ema * 7 + body) / 8 : body;
        u64 hi = (u64)SYSCLOCK_ARM11 * 150ULL / 10000ULL;  // 15.0 ms: pasar a ritmo libre
        u64 lo = (u64)SYSCLOCK_ARM11 * 135ULL / 10000ULL;  // 13.5 ms: volver a esperar el refresco
        if (!s_free && s_ema > hi) s_free = 1;
        else if (s_free && s_ema < lo) s_free = 0;
      }
      if (n == 0 || !s_free) gspWaitForVBlank();
      s_after_wait = svcGetSystemTick();
    }

    u64 now = osGetTime();
    if (n > 0) {
      static unsigned s_ui_skip;
      if ((s_ui_skip++ & 1) == 0) {
        u64 u0 = svcGetSystemTick();
        UiStep();
        g_bot_dirty = 1;
        t_ui += svcGetSystemTick() - u0;
      }
    }
    if (now - last_report >= 1000) {
      unsigned ms = (unsigned)(now - last_report);
      g_s_img = frames * 1000 / ms;
      g_s_log = ticks * 1000 / ms;
      g_s_logic_us = ticks ? TicksToUs(t_run) / ticks : 0;
      g_s_draw_us = frames ? TicksToUs(t_draw) / frames : 0;
      g_s_blit_us = frames ? TicksToUs(t_blit) / frames : 0;
      g_s_audio_ms = TicksToUs(g_t_audio) / 1000;
      for (int i = 0; i < 4; i++)
        g_s_prof[i] = TicksToUs(g_ppu_prof[i]) / 1000;
      memset(g_ppu_prof, 0, sizeof(g_ppu_prof));
      g_t_audio = 0;
      g_s_ui = frames ? TicksToUs(t_ui) / frames : 0;
      g_s_lock = frames ? TicksToUs(t_lock) / frames : 0;
      t_ui = t_lock = 0;
      t_run = t_draw = t_blit = 0;
      frames = ticks = 0;
      last_report = now;
    }
  }

  if (g_exit_req) ExitLog("salir: bucle terminado");
  AudioShutdown();
  if (g_exit_req) ExitLog("salir: audio cerrado");
  if (g_gpu) GpuShutdown();
  gfxExit();
  return 0;
}
