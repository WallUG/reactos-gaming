#!/usr/bin/env python3
# PROJECT:     ReactOS Gaming (NT6)
# LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
# PURPOSE:     Check that the imports and the forwarders of the binaries of a
#              build tree name functions that exist
"""Usage: pe_links.py <build tree> [--exclude DIR]... [--all]

Every PE file of the tree is read. An import or a forwarder is reported when
the module is in the tree and does not export the function, or when the module
is not in the tree. Delay-loaded imports are checked too. api-ms-win-* and
ext-ms-win-* modules, if not in the tree, are listed only with --all.
The exit status is 1 if there is something to report.
"""

import argparse
import os
import struct
import sys

SUFFIXES = ('.dll', '.exe', '.sys', '.drv', '.cpl', '.ocx', '.acm', '.ax', '.scr', '.com', '.tsp', '.ime')


class PE:
    def __init__(self, path):
        with open(path, 'rb') as f:
            self.data = data = f.read()
        if data[:2] != b'MZ' or len(data) < 0x40:
            raise ValueError
        nt = struct.unpack_from('<I', data, 0x3C)[0]
        if data[nt:nt + 4] != b'PE\0\0':
            raise ValueError
        self.machine, count = struct.unpack_from('<HH', data, nt + 4)
        optsize = struct.unpack_from('<H', data, nt + 20)[0]
        opt = nt + 24
        self.plus = struct.unpack_from('<H', data, opt)[0] == 0x20B
        self.base = struct.unpack_from('<Q' if self.plus else '<I', data, opt + (24 if self.plus else 28))[0]
        dirs = opt + (112 if self.plus else 96)
        number = struct.unpack_from('<I', data, dirs - 4)[0]
        self.dirs = [struct.unpack_from('<II', data, dirs + 8 * i) if i < number else (0, 0) for i in range(16)]
        self.sections = []
        for i in range(count):
            size, rva, raw, offset = struct.unpack_from('<IIII', data, opt + optsize + 40 * i + 8)
            self.sections.append((rva, max(size, raw), offset))

    def off(self, rva):
        for start, size, offset in self.sections:
            if start <= rva < start + size:
                return rva - start + offset
        return rva

    def u32(self, rva):
        return struct.unpack_from('<I', self.data, self.off(rva))[0]

    def string(self, rva):
        o = self.off(rva)
        return self.data[o:self.data.index(b'\0', o)].decode('latin-1')

    def exports(self):
        """names -> forwarder or None, and the same for the ordinals"""
        rva, size = self.dirs[0]
        names, ordinals = {}, {}
        if not rva:
            return names, ordinals
        base, functions, count, eat, ent, eot = struct.unpack_from('<IIIIII', self.data, self.off(rva) + 16)
        for i in range(functions):
            address = self.u32(eat + 4 * i)
            if address:
                ordinals[base + i] = self.string(address) if rva <= address < rva + size else None
        for i in range(count):
            index = struct.unpack_from('<H', self.data, self.off(eot + 2 * i))[0]
            if base + index in ordinals:
                names[self.string(self.u32(ent + 4 * i))] = ordinals[base + index]
        return names, ordinals

    def _thunks(self, rva, fix):
        size, flag = (8, 1 << 63) if self.plus else (4, 1 << 31)
        while True:
            value = struct.unpack_from('<Q' if self.plus else '<I', self.data, self.off(rva))[0]
            if not value:
                return
            yield value & 0xFFFF if value & flag else self.string(value - fix + 2)
            rva += size

    def imports(self):
        rva = self.dirs[1][0]
        while rva:
            ilt, _, _, name, iat = struct.unpack_from('<IIIII', self.data, self.off(rva))
            if not name:
                break
            yield self.string(name), list(self._thunks(ilt or iat, 0)), False
            rva += 20
        rva = self.dirs[13][0]
        while rva:
            attributes, name, _, _, ilt = struct.unpack_from('<IIIII', self.data, self.off(rva))
            if not name:
                break
            fix = 0 if attributes & 1 else self.base
            yield self.string(name - fix), list(self._thunks(ilt - fix, fix)), True
            rva += 32


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('tree')
    parser.add_argument('--exclude', action='append', default=[], help='directory to skip, relative to the tree')
    parser.add_argument('--all', action='store_true')
    args = parser.parse_args()

    skip = {os.path.normpath(os.path.join(args.tree, d)) for d in args.exclude}
    files = {}
    for root, dirs, names in os.walk(args.tree):
        dirs[:] = [d for d in dirs if d != 'CMakeFiles' and os.path.normpath(os.path.join(root, d)) not in skip]
        for name in names:
            if name.lower().endswith(SUFFIXES):
                try:
                    files.setdefault(name.lower(), []).append(PE(os.path.join(root, name)))
                except (ValueError, struct.error):
                    pass

    exports = {name: [pe.exports() for pe in pes] for name, pes in files.items()}

    def find(module, symbol, depth=0):
        """None if it exists, or what is wrong"""
        key = module.lower()
        if key not in exports:
            key = next((key + s for s in ('.dll', '.exe', '.sys', '.drv') if key + s in exports), key)
        if key not in exports:
            return 'no module ' + key
        problem = None
        for names, ordinals in exports[key]:
            table = ordinals if isinstance(symbol, int) else names
            if symbol not in table:
                problem = '%s has no %s' % (key, '#%d' % symbol if isinstance(symbol, int) else symbol)
                continue
            target = table[symbol]
            if target is None or depth > 8:
                return None
            next_module, _, next_symbol = target.rpartition('.')
            problem = find(next_module, int(next_symbol[1:]) if next_symbol[:1] == '#' else next_symbol, depth + 1)
            if problem is None:
                return None
        return problem

    report = {}
    for name, pes in files.items():
        for pe, (names, ordinals) in zip(pes, exports[name]):
            for symbol, target in names.items():
                if target is not None:
                    problem = find(name, symbol)
                    if problem:
                        report.setdefault(problem, set()).add(name + ' (forwarder %s)' % symbol)
            for module, symbols, delayed in pe.imports():
                for symbol in symbols:
                    problem = find(module, symbol)
                    if problem:
                        report.setdefault(problem, set()).add(name + (' (delayed)' if delayed else ''))

    shown = 0
    for problem in sorted(report):
        if not args.all and problem.startswith(('no module api-ms-', 'no module ext-ms-')):
            continue
        shown += 1
        users = sorted(report[problem])
        print('%s: %s%s' % (problem, ', '.join(users[:6]), ' and %d more' % (len(users) - 6) if len(users) > 6 else ''))
    print('%d files, %d problems' % (sum(map(len, files.values())), shown))
    return shown != 0


if __name__ == '__main__':
    sys.exit(main())
