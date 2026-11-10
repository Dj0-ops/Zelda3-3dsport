#!/usr/bin/env python3
# Mira una carpeta antes del primer commit y lista lo que no deberia subirse (roms, .dat, parches, archivos grandes).
# No cambia nada. Se ejecuta en la raiz del repo: python auditar_repo.py
import os, sys
BAD_EXT = {".sfc", ".smc", ".swc", ".fig", ".rom", ".ips", ".bps", ".ups", ".xdelta", ".dat", ".srm", ".sav", ".3dsx", ".cia", ".elf", ".smdh"}
SKIP_DIRS = {".git", "build", "node_modules", "__pycache__"}
root = sys.argv[1] if len(sys.argv) > 1 else "."
bad, big = [], []
for d, dirs, files in os.walk(root):
    dirs[:] = [x for x in dirs if x not in SKIP_DIRS]
    for f in files:
        p = os.path.join(d, f)
        ext = os.path.splitext(f)[1].lower()
        try:
            sz = os.path.getsize(p)
        except OSError:
            continue
        if ext in BAD_EXT:
            bad.append((p, sz))
        elif sz > 2 * 1024 * 1024:
            big.append((p, sz))
print("== Archivos que el .gitignore bloquea (no se subiran; solo confirma que son los esperados) ==")
for p, sz in bad:
    print("  %-70s %9d" % (p, sz))
print("== Otros archivos > 2 MB (revisa que no contengan datos de la ROM) ==")
for p, sz in big:
    print("  %-70s %9d" % (p, sz))
print("Listo. Luego usa 'git status' y 'git add -n .' para ver exactamente que se subiria.")
