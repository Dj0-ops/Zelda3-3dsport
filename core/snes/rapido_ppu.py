#!/usr/bin/env python3
# Uso: python rapido_ppu.py ppu.c   (copia ppu.c.bak4)
# Los buffers de linea del PPU se borran enteros (256 + 2*margen pixeles) en cada linea. Aqui solo se
# borra la parte que de verdad se usa: en vista normal las 256 columnas y en vista ancha lo que
# se dibuja (incluida la barra BG3, que se corre con g_ppu_bg3_shift).
# Sirve tanto si ya aplicaste la version anterior de este script como si no.
import sys, shutil, re
fn = sys.argv[1]
s = open(fn, encoding="utf-8", errors="surrogateescape").read()
shutil.copy(fn, fn + ".bak4")
new = """static inline void ClearBackdropEx(Ppu *ppu, PpuPixelPrioBufs *buf) {
  // Rango de columnas del buffer que se escribe y se lee en esta imagen.
  int lo = kPpuExtraLeftRight - (int)ppu->extraLeftCur;
  int hi = kPpuExtraLeftRight + 256 + (int)ppu->extraRightCur;
  int sh = g_ppu_bg3_shift;  // BG3 (la barra) se dibuja corrida sh pixeles
  if (kPpuExtraLeftRight + sh < lo) lo = kPpuExtraLeftRight + sh;
  if (kPpuExtraLeftRight + 256 + sh > hi) hi = kPpuExtraLeftRight + 256 + sh;
  if (lo < 0) lo = 0;
  if (hi > (int)countof(buf->data)) hi = (int)countof(buf->data);
  size_t i = (size_t)lo & ~(size_t)3, n = ((size_t)hi + 3) & ~(size_t)3;
  if (n > countof(buf->data)) n = countof(buf->data);
  for (; i < n; i += 4)
    *(uint64*)&buf->data[i] = 0x0500050005000500;
}
#define ClearBackdrop(buf) ClearBackdropEx(ppu, buf)"""
old_orig = """static inline void ClearBackdrop(PpuPixelPrioBufs *buf) {
  for (size_t i = 0; i != countof(buf->data); i += 4)
    *(uint64*)&buf->data[i] = 0x0500050005000500;
}"""
if "ClearBackdropEx" in s:
    s, n = re.subn(r"static inline void ClearBackdropEx\(.*?\n#define ClearBackdrop\(buf\) ClearBackdropEx\(ppu, buf\)", lambda m: new, s, count=1, flags=re.S)
    assert n == 1, "no encontre la version anterior"
else:
    assert s.count(old_orig) == 1, "no encontre ClearBackdrop"
    s = s.replace(old_orig, new, 1)
open(fn, "w", encoding="utf-8", errors="surrogateescape").write(s)
print("listo")
