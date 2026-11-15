#!/usr/bin/env python3
"""
 * PROJECT:     ReactOS WDDM - herramientas de diagnostico
 * PURPOSE:     Convierte el registro de eventos del driver nvlddmkm en codigo
 *              desensamblado, para saber POR QUE falla.
 *
 * El driver NVIDIA lleva un registro propio de eventos (buffers circulares
 * con la entrada, la salida y el error de sus funciones, con el estado y la
 * direccion de codigo que lo anoto). dxgkrnl lo vuelca al log con la forma:
 *
 *   DxgKrnl: nvlog c0 80000102: 00000020 c0000017 af1d456a b8315000 ...
 *              ^codigo  ^status  ^direccion de codigo que lo anoto
 *
 * Este script:
 *   1. Saca la base de carga del driver del propio log.
 *   2. Agrupa los eventos de error por (codigo interno, status).
 *   3. Desensambla la direccion de cada error y muestra el codigo alrededor,
 *      que es donde se decide que falla.
 *
 * Uso:
 *   python3 tools/nt6/nvrev.py <log-de-la-maquina-real> [binario-del-driver]
 *
 * Por defecto usa boot/bootdata/livecd/nvlddmkm.sys del repositorio.
"""

import re
import sys
import os
import struct

# Codigos internos de error que se han identificado, con su significado.
KNOWN_CODES = {
    0x04: "INVALID_PARAMETER en la asignacion",
    0x10: "INVALID_PARAMETER en otro sitio",
    0x20: "NO_MEMORY: no encuentra la superficie",
}


def load_base(log_text):
    """La base de carga del driver, que cambia con ASLR en cada arranque."""
    m = re.search(r'nvlddmkm\.sys at ([0-9A-Fa-f]+)', log_text)
    return int(m.group(1), 16) if m else None


def parse_events(log_text):
    """Eventos del nvlog con su codigo interno, status y direccion."""
    events = []
    pat = re.compile(
        r'nvlog\s+c(\d+)\s+(8[0-9a-f]{7}):\s+([0-9a-f]{8})\s+([0-9a-f]{8})\s+([0-9a-f]{8})')
    for m in pat.finditer(log_text):
        categoria = int(m.group(1))
        es_error = int(m.group(2), 16) & 0x80000000
        codigo = int(m.group(3), 16)
        status = int(m.group(4), 16)
        direccion = int(m.group(5), 16)
        events.append((categoria, es_error != 0, codigo, status, direccion))
    return events


def disasm(path, rva, count=24):
    """Desensambla alrededor de una RVA del driver."""
    try:
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        from pe import PE
    except ImportError:
        return None

    try:
        pe = PE(path)
    except Exception:
        return None

    out = []
    try:
        out = pe.show(rva - 48, count * 3, 'RVA 0x%X' % rva)
        if isinstance(out, list):
            return '\n'.join(out)
        return str(out)
    except Exception as exc:
        return "  (no se pudo desensamblar: %s)" % exc


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 1

    log_path = sys.argv[1]
    with open(log_path, encoding='utf-8', errors='replace') as f:
        log_text = f.read()

    base = load_base(log_text)
    events = parse_events(log_text)

    print("Log: %s" % log_path)
    if base:
        print("Base de carga de nvlddmkm: 0x%X" % base)
    else:
        print("AVISO: no se encontro la base de carga del driver en el log")

    if not events:
        print("No hay eventos de nvlog en el log")
        return 1

    driver = sys.argv[2] if len(sys.argv) > 2 else \
        os.path.join(os.path.dirname(os.path.abspath(__file__)),
                     '..', '..', 'boot', 'bootdata', 'livecd', 'nvlddmkm.sys')
    driver = os.path.normpath(driver)
    if not os.path.exists(driver):
        print("AVISO: no existe el binario del driver %s" % driver)
        driver = None

    # Agrupar los eventos de error
    errores = {}
    for cat, es_error, codigo, status, direccion in events:
        if not es_error:
            continue
        clave = (codigo, status, direccion)
        errores[clave] = errores.get(clave, 0) + 1

    print("\n%d eventos en total, %d combinaciones de error:"
          % (len(events), len(errores)))
    for (codigo, status, direccion), n in sorted(errores.items(),
                                                key=lambda x: -x[1]):
        nombre = KNOWN_CODES.get(codigo, '')
        print("  codigo 0x%02x  status 0x%08x  x%-3d  dir 0x%08x  %s"
              % (codigo, status, n, direccion, nombre))

    if not base or not driver:
        return 0

    print("\n=== CODIGO QUE ANOTA CADA ERROR ===")
    for (codigo, status, direccion), n in sorted(errores.items(),
                                                key=lambda x: -x[1]):
        rva = direccion - base
        print("\n--- codigo 0x%02x status 0x%08x (x%d) -- anota en RVA 0x%X"
              % (codigo, status, n, rva))
        texto = disasm(driver, rva)
        if texto:
            print(texto)
        else:
            print("  (sin desensamblador disponible)")

    return 0


if __name__ == '__main__':
    sys.exit(main())
