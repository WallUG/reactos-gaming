#!/usr/bin/env python3
# PROJECT:     ReactOS Gaming (NT6)
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Generate the CSR message layouts csrsrv uses for WoW64 clients
#
# A 32-bit client sends CSR API messages in the i386 layout of the structures
# of basemsg.h, conmsg.h and winmsg.h; the servers read the amd64 layout. This
# script finds, for every API of BASESRV, CONSRV and USERSRV, the request
# structure its server routine reads (the Data member it takes from the API
# message), flattens it into fields that are copied as they are (data), sign
# extended (handles) or zero extended (pointers), and takes the offset and
# size of every field from the compilers themselves: a probe file is compiled
# to assembly once for i386 and once for amd64 with the flags consrv is built
# with, and the numbers are read back from the assembly.
#
# Usage:
#   gen_csrwow64.py <amd64 build dir> <i386 build dir> <output header>
# The i386 build dir is the nested WoW64 tree (<amd64 build>/_wow64_i386).

import os
import re
import shlex
import subprocess
import sys
import tempfile

SRC = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))

HEADERS = [
    'sdk/include/reactos/subsys/csr/csrmsg.h',
    'sdk/include/reactos/subsys/win/base.h',
    'sdk/include/reactos/subsys/win/basemsg.h',
    'sdk/include/reactos/subsys/win/conmsg.h',
    'sdk/include/reactos/subsys/win/winmsg.h',
    'sdk/include/reactos/wincon_undoc.h',
]

# server name, dispatch table file, table name, API message type, first API constant, enum prefix
SERVERS = [
    ('Base', 'subsystems/win/basesrv/init.c', 'BaseServerApiDispatchTable',
     'BASE_API_MESSAGE', 'BASESRV_FIRST_API_NUMBER', 'Basep', 'subsystems/win/basesrv'),
    ('Console', 'win32ss/user/winsrv/consrv/init.c', 'ConsoleServerApiDispatchTable',
     'CONSOLE_API_MESSAGE', 'CONSRV_FIRST_API_NUMBER', 'Consolep', 'win32ss/user/winsrv/consrv'),
    ('User', 'win32ss/user/winsrv/usersrv/init.c', 'UserServerApiDispatchTable',
     'USER_API_MESSAGE', 'USERSRV_FIRST_API_NUMBER', 'Userp', 'win32ss/user/winsrv/usersrv'),
]

# Pointer-sized types; the ones that hold handles are sign extended
HANDLE_TYPES = {'HANDLE', 'HWND', 'HICON', 'HMENU', 'HCURSOR', 'HPALETTE', 'HDESK',
                'HKEY', 'HINSTANCE', 'HMODULE', 'LPARAM'}
POINTER_TYPES = {'PVOID', 'ULONG_PTR', 'SIZE_T', 'WPARAM', 'LPTHREAD_START_ROUTINE',
                 'PCSR_CAPTURE_BUFFER', 'LONG_PTR', 'UINT_PTR', 'DWORD_PTR', 'KAFFINITY'}
# Structures every header uses, given here rather than parsed
KNOWN_STRUCTS = {
    'UNICODE_STRING': [('USHORT', 'Length', None), ('USHORT', 'MaximumLength', None), ('PWSTR', 'Buffer', None)],
    'CLIENT_ID': [('HANDLE', 'UniqueProcess', None), ('HANDLE', 'UniqueThread', None)],
    'SYSTEM_BASIC_INFORMATION': [('ULONG', 'Reserved', None), ('ULONG', 'TimerResolution', None),
                                 ('ULONG', 'PageSize', None), ('ULONG', 'NumberOfPhysicalPages', None),
                                 ('ULONG', 'LowestPhysicalPageNumber', None), ('ULONG', 'HighestPhysicalPageNumber', None),
                                 ('ULONG', 'AllocationGranularity', None), ('ULONG_PTR', 'MinimumUserModeAddress', None),
                                 ('ULONG_PTR', 'MaximumUserModeAddress', None), ('KAFFINITY', 'ActiveProcessorsAffinityMask', None),
                                 ('CCHAR', 'NumberOfProcessors', None)],
}

# Fields whose i386 offset csrsrv needs by name: (type, field path)
EXTRA_OFFSETS = [
    ('BASE_STATIC_SERVER_DATA', 'WindowsSystemDirectory'),
    ('BASE_STATIC_SERVER_DATA', 'WindowsSys32x86Directory'),
    ('BASE_STATIC_SERVER_DATA', 'SysInfo.MaximumUserModeAddress'),
]
# Types that look like pointers by name but hold data
DATA_TYPES = {'PROCESSOR_CACHE_TYPE'}


def read(path):
    with open(os.path.join(SRC, path), encoding='latin-1') as f:
        return f.read()


def strip_comments(text):
    text = re.sub(r'/\*.*?\*/', '', text, flags=re.S)
    return re.sub(r'//[^\n]*', '', text)


def parse_structs(text):
    """typedef struct _X { fields } X, *PX; -> {X: [(type, name, arraylen)]}"""
    structs = {}
    text = strip_comments(text)
    for m in re.finditer(r'typedef\s+struct\s+_?(\w+)\s*\{(.*?)\}\s*([^;]*);', text, flags=re.S):
        body, names = m.group(2), m.group(3)
        fields = []
        depth_skip = False
        for line in body.split(';'):
            line = ' '.join(line.split())
            if not line or line.startswith('#'):
                continue
            # drop preprocessor lines glued to the field
            line = re.sub(r'#\w+[^\n]*', '', line).strip()
            if not line:
                continue
            if line.startswith('union') or line.startswith('struct') or '{' in line or '}' in line:
                depth_skip = True
                continue
            arr = None
            am = re.match(r'(.*?)\s*\[(.+)\]$', line)
            if am:
                line, arr = am.group(1), am.group(2)
            parts = line.split()
            if len(parts) == 1:
                # anonymous embedded structure (MS extension), e.g. "CONSOLE_PROPERTIES"
                fields.append((parts[0], None, None))
                continue
            typ, name = ' '.join(parts[:-1]), parts[-1]
            while name.startswith('*'):
                typ += '*'
                name = name[1:]
            typ = typ.replace('const ', '').replace('CONST ', '').strip()
            fields.append((typ, name, arr))
        for n in names.split(','):
            n = n.strip()
            if n and not n.startswith('*'):
                structs[n] = fields
    return structs


def is_pointer_type(typ):
    if typ.endswith('*'):
        return True
    if typ in DATA_TYPES:
        return False
    if typ in HANDLE_TYPES or typ in POINTER_TYPES:
        return True
    if typ.startswith('LP') or (typ.startswith('P') and typ[1:2].isupper()):
        return True
    return False


def flatten(structs, typ, prefix, out):
    """Leaves of a structure: (path, kind) with kind data/handle/pointer"""
    fields = KNOWN_STRUCTS.get(typ) or structs.get(typ)
    if fields is None:
        raise KeyError(typ)
    for ftyp, name, arr in fields:
        if name is None:
            # anonymous embedded structure: its members are reached directly
            flatten(structs, ftyp, prefix, out)
            continue
        path = prefix + name
        if is_pointer_type(ftyp):
            kind = 'Handle' if ftyp in HANDLE_TYPES else 'Pointer'
            if arr:
                n = int(eval(arr, {}, CONSTANTS))
                for i in range(n):
                    out.append(('%s[%d]' % (path, i), kind))
            else:
                out.append((path, kind))
        elif ftyp in KNOWN_STRUCTS or ftyp in structs:
            if arr:
                n = int(eval(arr, {}, CONSTANTS))
                for i in range(n):
                    flatten(structs, ftyp, '%s[%d].' % (path, i), out)
            else:
                flatten(structs, ftyp, path + '.', out)
        else:
            out.append((path, 'Data'))


CONSTANTS = {'MAX_INIT_EVENTS': 2}


def dispatch_table(path, table):
    text = strip_comments(read(path))
    m = re.search(re.escape(table) + r'\s*\[[^\]]*\]\s*=\s*\{(.*?)\};', text, flags=re.S)
    return [x.strip() for x in m.group(1).split(',') if x.strip()]


def server_sources(directory):
    srcs = []
    for root, _, files in os.walk(os.path.join(SRC, directory)):
        for f in files:
            if f.endswith('.c'):
                srcs.append(os.path.join(root, f))
    return srcs


def routine_members(directory, routines):
    """The Data member each CSR_API routine reads"""
    text = ''
    for path in server_sources(directory):
        with open(path, encoding='latin-1') as f:
            text += strip_comments(f.read()) + '\n'
    members = {}
    for r in routines:
        # consrv: CON_API(Name, TYPE, RequestName) names the request type itself
        cm = re.search(r'CON_API(?:_NOCONSOLE)?\(\s*' + re.escape(r) + r'\s*,\s*(\w+)\s*,\s*(\w+)\s*\)', text)
        if cm:
            members[r] = ('type', cm.group(1))
            continue
        m = re.search(r'CSR_API\(\s*' + re.escape(r) + r'\s*\)(.*?)(?=\nCSR_API\(|\nCON_API|\Z)', text, flags=re.S)
        if not m:
            members[r] = None
            continue
        dm = re.search(r'->\s*Data\s*\.\s*(\w+)', m.group(1))
        members[r] = ('member', dm.group(1)) if dm else None
    return members


def union_members(structs_text, message):
    text = strip_comments(structs_text)
    m = re.search(r'typedef\s+struct\s+_' + re.escape(message) + r'\s*\{.*?union\s*\{(.*?)\}\s*Data\s*;', text, flags=re.S)
    out = {}
    for line in m.group(1).split(';'):
        parts = line.split()
        if len(parts) == 2:
            out[parts[1]] = parts[0]
    return out


def enum_names(text, prefix):
    text = strip_comments(text)
    m = re.search(r'typedef\s+enum\s+_\w+\s*\{([^}]*' + re.escape(prefix) + r'[^}]*)\}', text, flags=re.S)
    names = []
    for item in m.group(1).split(','):
        item = item.split('=')[0].strip()
        if item and not item.endswith('MaxApiNumber'):
            names.append(item)
    return names


def compile_probe(build_dir, target_obj, probe_c, out_s, env):
    cmd = subprocess.run(['ninja', '-C', build_dir, '-t', 'commands', target_obj],
                         capture_output=True, text=True, check=True).stdout.strip().split('\n')[-1]
    argv = shlex.split(cmd)
    new = []
    skip = 0
    for i, a in enumerate(argv):
        if skip:
            skip -= 1
            continue
        if a in ('-o', '-MF', '-MT'):
            skip = 1
            continue
        if a in ('-c', '-MD') or a.endswith('.c'):
            continue
        new.append(a)
    new += ['-S', '-o', out_s, probe_c]
    subprocess.run(new, cwd=build_dir, check=True, env=env)
    values = []
    with open(out_s) as f:
        inside = False
        for line in f:
            if re.match(r'^_?wow64_probe:', line):
                inside = True
                continue
            if inside:
                m = re.match(r'\s*\.(long|quad|word)\s+(-?\d+)', line)
                if m:
                    values.append(int(m.group(2)))
                elif re.match(r'\s*\.(zero|space)\s+(\d+)', line):
                    n = int(re.match(r'\s*\.(?:zero|space)\s+(\d+)', line).group(1)) // 4
                    values += [0] * n
                elif values and not line.strip().startswith('.'):
                    break
    return values


def main():
    amd64_dir, i386_dir, output = sys.argv[1:4]

    structs = {}
    for h in HEADERS:
        structs.update(parse_structs(read(h)))

    messages = []   # (server, enum name, struct type or None)
    for server, disp, table, message, first, prefix, srcdir in SERVERS:
        routines = dispatch_table(disp, table)
        header = read(dict(Base='sdk/include/reactos/subsys/win/basemsg.h',
                           Console='sdk/include/reactos/subsys/win/conmsg.h',
                           User='sdk/include/reactos/subsys/win/winmsg.h')[server])
        names = enum_names(header, prefix)
        if len(names) != len(routines):
            raise SystemExit('%s: %d APIs but %d routines' % (server, len(names), len(routines)))
        members = routine_members(srcdir, routines)
        unions = union_members(header, message)
        for name, routine in zip(names, routines):
            member = members.get(routine)
            if member is None:
                typ = None
            elif member[0] == 'type':
                typ = member[1]
            else:
                typ = unions.get(member[1])
                if not typ:
                    raise SystemExit('%s uses Data.%s, not in %s' % (routine, member[1], message))
            messages.append((server, name, first, typ, routine))

    # The connection data of the servers, converted when a client connects
    connect_types = ['CSR_API_CONNECTINFO', 'CSR_CLIENT_CONNECT', 'CONSRV_API_CONNECTINFO',
                     'BASE_STATIC_SERVER_DATA']

    types = sorted({t for (_, _, _, t, _) in messages if t} | set(connect_types))
    layouts = {t: [] for t in types}
    for t in types:
        flatten(structs, t, '', layouts[t])

    # Probe: sizeof, then offset and size of every leaf
    probe = ['#include "consrv.h"', '#include <win/base.h>', '#include <win/basemsg.h>', '#include <win/winmsg.h>',
             '#include <stddef.h>', 'const unsigned long wow64_probe[] = {']
    for t in types:
        probe.append('    sizeof(%s),' % t)
        for path, kind in layouts[t]:
            probe.append('    offsetof(%s, %s), sizeof(((%s *)0)->%s),' % (t, path, t, path))
    for t, path in EXTRA_OFFSETS:
        probe.append('    offsetof(%s, %s),' % (t, path))
    probe.append('};')

    env = dict(os.environ)
    with tempfile.TemporaryDirectory() as tmp:
        probe_c = os.path.join(tmp, 'probe.c')
        with open(probe_c, 'w') as f:
            f.write('\n'.join(probe) + '\n')
        target = 'win32ss/user/winsrv/CMakeFiles/consrv.dir/consrv/init.c.obj'
        v64 = compile_probe(amd64_dir, target, probe_c, os.path.join(tmp, 'p64.s'), env)
        v32 = compile_probe(i386_dir, target, probe_c, os.path.join(tmp, 'p32.s'), env)

    # Read the numbers back
    pos = 0
    info = {}
    for t in types:
        size64, size32 = v64[pos], v32[pos]
        pos += 1
        fields = []
        for path, kind in layouts[t]:
            o64, s64, o32, s32 = v64[pos], v64[pos + 1], v32[pos], v32[pos + 1]
            pos += 2
            if kind == 'Data':
                if s64 != s32:
                    raise SystemExit('%s.%s: data field of %d/%d bytes' % (t, path, s32, s64))
            elif (s64, s32) != (8, 4):
                raise SystemExit('%s.%s: pointer field of %d/%d bytes' % (t, path, s32, s64))
            fields.append([o64, o32, s32, kind])
        # merge data fields that follow each other in both layouts
        merged = []
        for f in fields:
            if (merged and f[3] == 'Data' and merged[-1][3] == 'Data' and
                    merged[-1][0] + merged[-1][2] == f[0] and merged[-1][1] + merged[-1][2] == f[1]):
                merged[-1][2] += f[2]
            elif merged and f[3] == 'Data' and merged[-1][3] == 'Data' and \
                    f[0] - merged[-1][0] == f[1] - merged[-1][1] and f[0] >= merged[-1][0] + merged[-1][2]:
                # same distance in both layouts: copy the padding in between too
                merged[-1][2] = f[0] + f[2] - merged[-1][0]
            else:
                merged.append(list(f))
        info[t] = (size64, size32, merged)
    extra = []
    for t, path in EXTRA_OFFSETS:
        extra.append((t, path, v32[pos]))
        pos += 1
    assert pos == len(v64) == len(v32)

    out = []
    out.append('/*')
    out.append(' * Generated by tools/nt6/gen_csrwow64.py from basemsg.h, conmsg.h, winmsg.h')
    out.append(' * and csrmsg.h, with the offsets the i386 and amd64 compilers give. Do not edit.')
    out.append(' *')
    out.append(' * Every field: { amd64 offset, i386 offset, i386 size, kind }.')
    out.append(' */')
    out.append('')
    for t in types:
        size64, size32, fields = info[t]
        out.append('static const CSR_WOW64_FIELD CsrpWow64Fields_%s[] =' % t)
        out.append('{')
        for o64, o32, s32, kind in fields:
            out.append('    { 0x%03x, 0x%03x, 0x%03x, CsrWow64%s },' % (o64, o32, s32, kind))
        out.append('};')
        out.append('#define CSR_WOW64_LAYOUT_%s { CsrpWow64Fields_%s, RTL_NUMBER_OF(CsrpWow64Fields_%s), 0x%x, 0x%x }'
                   % (t, t, t, size64, size32))
        out.append('')
    for t, path, o32 in extra:
        out.append('#define CSR_WOW64_OFFSET32_%s_%s 0x%x' % (t, path.replace('.', '_'), o32))
    out.append('')
    for server in ('Base', 'Console', 'User'):
        first = dict(Base='BASESRV_FIRST_API_NUMBER', Console='CONSRV_FIRST_API_NUMBER',
                     User='USERSRV_FIRST_API_NUMBER')[server]
        maxname = dict(Base='BasepMaxApiNumber', Console='ConsolepMaxApiNumber', User='UserpMaxApiNumber')[server]
        out.append('static const CSR_WOW64_MESSAGE CsrpWow64%sMessages[%s - %s] =' % (server, maxname, first))
        out.append('{')
        for (srv, name, _, typ, routine) in messages:
            if srv != server:
                continue
            if typ:
                out.append('    [%s - %s] = CSR_WOW64_LAYOUT_%s, /* %s */' % (name, first, typ, routine))
            else:
                out.append('    /* %s: %s reads no request data */' % (name, routine))
        out.append('};')
        out.append('')

    with open(output, 'w') as f:
        f.write('\n'.join(out))
    print('%d types, %d APIs -> %s' % (len(types), len(messages), output))


if __name__ == '__main__':
    main()
