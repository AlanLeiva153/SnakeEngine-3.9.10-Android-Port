#!/usr/bin/env python3
"""Arreglos automaticos al codigo del motor para compilarlo en 64 bits (telefono/PC).
Se aplican solos al compilar (CMake). Son seguros de repetir: si ya estan, no hacen nada.
Si actualizas el motor, solo copia la carpeta source/ nueva a engine/source/."""
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "engine", "source")

PATCHES = [
    # punteros a u32 (en 64 bits no caben): direcciones de VRAM de la 3DS
    (r"u32 v = \(u32\)addr;", "uintptr_t v = (uintptr_t)addr;"),
]


def main():
    changed = 0
    for dp, _dn, fn in os.walk(ROOT):
        for f in fn:
            if not f.endswith((".cpp", ".hpp", ".c", ".h")):
                continue
            p = os.path.join(dp, f)
            with open(p, encoding="utf-8", errors="surrogateescape") as fh:
                src = fh.read()
            new = src
            for pat, rep in PATCHES:
                new = re.sub(pat, rep, new)
            if new != src:
                with open(p, "w", encoding="utf-8", errors="surrogateescape") as fh:
                    fh.write(new)
                changed += 1
                print("parche:", os.path.relpath(p, ROOT))
    print("archivos del motor arreglados:", changed)


if __name__ == "__main__":
    sys.exit(main())
