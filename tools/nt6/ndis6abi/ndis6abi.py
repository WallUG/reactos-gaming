#!/usr/bin/env python3
"""Compara el ABI de las estructuras NDIS 6 de sdk/include/ddk/ndis.h con las del WDK.

Extrae del WDK (km/ndis.h y shared/ntddndis.h) las definiciones de las estructuras
listadas en fields.txt, compila un objeto con sizeof/offsetof de cada campo con esas
definiciones y otro con las de ReactOS, para x86 y amd64 y para NDIS 6.0, 6.1 y 6.20
(esta ultima como la ve ndis.sys, con NDIS_WRAPPER), y compara los valores.

Uso: ndis6abi.py --wdk "<WDK>/Include" --src <reactos> --build <build-dir> \
                 --rosbe <RosBE> [--work <dir>] [--emit-asserts <fichero>]
"""
import argparse, os, re, struct, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))

WDK_NAMES = [
    ('NDIS_LINK_STATE', 'shared/ntddndis.h'), ('NET_BUFFER_DATA', 'km/ndis.h'),
    ('NET_BUFFER_HEADER', 'km/ndis.h'), ('NET_BUFFER', 'km/ndis.h'),
    ('NET_BUFFER_LIST_CONTEXT', 'km/ndis.h'), ('NDIS_NET_BUFFER_LIST_INFO', 'km/ndis.h'),
    ('NET_BUFFER_LIST_DATA', 'km/ndis.h'), ('NET_BUFFER_LIST_HEADER', 'km/ndis.h'),
    ('NET_BUFFER_LIST', 'km/ndis.h'), ('NET_BUFFER_LIST_POOL_PARAMETERS', 'km/ndis.h'),
    ('NDIS_CONFIGURATION_OBJECT', 'km/ndis.h'), ('NDIS_TIMER_CHARACTERISTICS', 'km/ndis.h'),
    ('NDIS_PROCESSOR_INFO', 'km/ndis.h'), ('NDIS_SYSTEM_PROCESSOR_INFO', 'km/ndis.h'),
    ('NDIS_OID_REQUEST', 'km/ndis.h'), ('NDIS_STATUS_INDICATION', 'km/ndis.h'),
    ('NDIS_MINIPORT_INTERRUPT_CHARACTERISTICS', 'km/ndis.h'),
    ('NDIS_MINIPORT_PNP_CHARACTERISTICS', 'km/ndis.h'), ('NDIS_SG_DMA_DESCRIPTION', 'km/ndis.h'),
    ('NDIS_MINIPORT_INIT_PARAMETERS', 'km/ndis.h'), ('NDIS_RESTART_ATTRIBUTES', 'km/ndis.h'),
    ('NDIS_MINIPORT_RESTART_PARAMETERS', 'km/ndis.h'), ('NDIS_MINIPORT_PAUSE_PARAMETERS', 'km/ndis.h'),
    ('NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES', 'km/ndis.h'),
    ('NDIS_MINIPORT_ADD_DEVICE_REGISTRATION_ATTRIBUTES', 'km/ndis.h'),
    ('NDIS_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES', 'km/ndis.h'),
    ('NDIS_MINIPORT_ADAPTER_OFFLOAD_ATTRIBUTES', 'km/ndis.h'), ('NET_DEVICE_PNP_EVENT', 'km/ndis.h'),
    ('NDIS_MINIPORT_DRIVER_CHARACTERISTICS', 'km/ndis.h'),
]

WDK_PRELUDE = r'''
#include <ntddk.h>
#include <ifdef.h>
#include <ntddndis.h>
#define NDIS_WRAPPER 0
typedef unsigned int UINT;
#define NDIS_OID_REQUEST_NDIS_RESERVED_SIZE 16
typedef PVOID NDIS_HANDLE, *PNDIS_HANDLE;
typedef int NDIS_STATUS;
typedef enum { R0 } NDIS_REQUEST_TYPE;
typedef enum { I0 } NDIS_INTERFACE_TYPE;
typedef enum { P0 } NDIS_DEVICE_PNP_EVENT;
typedef CM_PARTIAL_RESOURCE_LIST NDIS_RESOURCE_LIST, *PNDIS_RESOURCE_LIST;
typedef PHYSICAL_ADDRESS NDIS_PHYSICAL_ADDRESS, *PNDIS_PHYSICAL_ADDRESS;
typedef ULONG NDIS_PORT_NUMBER;
typedef NET_IF_MEDIA_CONNECT_STATE NDIS_MEDIA_CONNECT_STATE;
typedef NET_IF_MEDIA_DUPLEX_STATE NDIS_MEDIA_DUPLEX_STATE;
typedef enum { PF0 } NDIS_SUPPORTED_PAUSE_FUNCTIONS;
typedef enum { V0 } NDIS_PROCESSOR_VENDOR;
typedef enum { IT0 = 1 } NDIS_INTERRUPT_TYPE;
#define NDIS_MAX_PHYS_ADDRESS_LENGTH IF_MAX_PHYS_ADDRESS_LENGTH
typedef struct _NET_BUFFER NET_BUFFER, *PNET_BUFFER;
typedef struct _NET_BUFFER_LIST_CONTEXT NET_BUFFER_LIST_CONTEXT, *PNET_BUFFER_LIST_CONTEXT;
typedef struct _NET_BUFFER_LIST NET_BUFFER_LIST, *PNET_BUFFER_LIST;
typedef struct _NDIS_RESTART_ATTRIBUTES NDIS_RESTART_ATTRIBUTES, *PNDIS_RESTART_ATTRIBUTES;
typedef PVOID PNET_BUFFER_SHARED_MEMORY, PNDIS_TIMER_FUNCTION, PNDIS_RECEIVE_SCALE_CAPABILITIES,
  PNDIS_PORT_AUTHENTICATION_PARAMETERS, PNDIS_PCI_DEVICE_CUSTOM_PROPERTIES, PNDIS_OFFLOAD,
  PNDIS_TCP_CONNECTION_OFFLOAD, PNDIS_PM_CAPABILITIES,
  MINIPORT_ISR_HANDLER, MINIPORT_INTERRUPT_DPC_HANDLER, MINIPORT_DISABLE_INTERRUPT_HANDLER,
  MINIPORT_ENABLE_INTERRUPT_HANDLER, MINIPORT_MSI_ISR_HANDLER, MINIPORT_MSI_INTERRUPT_DPC_HANDLER,
  MINIPORT_DISABLE_MSI_INTERRUPT_HANDLER, MINIPORT_ENABLE_MSI_INTERRUPT_HANDLER,
  MINIPORT_ADD_DEVICE_HANDLER, MINIPORT_REMOVE_DEVICE_HANDLER,
  MINIPORT_FILTER_RESOURCE_REQUIREMENTS_HANDLER, MINIPORT_START_DEVICE_HANDLER,
  MINIPORT_PROCESS_SG_LIST_HANDLER, MINIPORT_ALLOCATE_SHARED_MEM_COMPLETE_HANDLER,
  SET_OPTIONS_HANDLER, MINIPORT_INITIALIZE_HANDLER, MINIPORT_HALT_HANDLER, MINIPORT_DRIVER_UNLOAD,
  MINIPORT_PAUSE_HANDLER, MINIPORT_RESTART_HANDLER, MINIPORT_OID_REQUEST_HANDLER,
  MINIPORT_SEND_NET_BUFFER_LISTS_HANDLER, MINIPORT_RETURN_NET_BUFFER_LISTS_HANDLER,
  MINIPORT_CANCEL_SEND_HANDLER, MINIPORT_CHECK_FOR_HANG_HANDLER, MINIPORT_RESET_HANDLER,
  MINIPORT_DEVICE_PNP_EVENT_NOTIFY_HANDLER, MINIPORT_SHUTDOWN_HANDLER,
  MINIPORT_CANCEL_OID_REQUEST_HANDLER, MINIPORT_DIRECT_OID_REQUEST_HANDLER,
  MINIPORT_CANCEL_DIRECT_OID_REQUEST_HANDLER;
#include "wdk_structs.h"
'''

CONFIGS = {
    '60':  {'wdk': '-DNDIS_SUPPORT_NDIS6=1 -DNDIS_SUPPORT_NDIS61=0 -DNDIS_SUPPORT_NDIS620=0',
            'ros': '-DNDIS_MINIPORT_DRIVER -DNDIS60_MINIPORT -DNDIS_LEGACY_DRIVER=1 -DNDIS_LEGACY_MINIPORT=1 -DNDIS_LEGACY_PROTOCOL=1'},
    '61':  {'wdk': '-DNDIS_SUPPORT_NDIS6=1 -DNDIS_SUPPORT_NDIS61=1 -DNDIS_SUPPORT_NDIS620=0',
            'ros': '-DNDIS_MINIPORT_DRIVER -DNDIS61_MINIPORT -DNDIS_LEGACY_DRIVER=1 -DNDIS_LEGACY_MINIPORT=1 -DNDIS_LEGACY_PROTOCOL=1'},
    '620': {'wdk': '-DNDIS_SUPPORT_NDIS6=1 -DNDIS_SUPPORT_NDIS61=1 -DNDIS_SUPPORT_NDIS620=1',
            'ros': '-DNDIS_WRAPPER -DNDIS51 -DNDIS51_MINIPORT -DNDIS_MINIPORT_DRIVER -DNDIS_LEGACY_DRIVER=1 -DNDIS_LEGACY_MINIPORT=1 -DNDIS_LEGACY_PROTOCOL=1'},
}


def extract(lines, name):
    for i, l in enumerate(lines):
        if re.match(r'^\s*typedef\s+(struct|union|enum)\s+_%s\s*(\{.*)?$' % name, l):
            out, depth, started = [], 0, False
            for l2 in lines[i:]:
                out.append(l2)
                depth += l2.count('{') - l2.count('}')
                started = started or '{' in l2
                if started and depth == 0 and ';' in l2:
                    break
            text = '\n'.join(out)
            text = text.replace('#ifdef __cplusplus\n    NET_BUFFER_DATA_LENGTH NbDataLength;\n#else\n    NET_BUFFER_DATA_LENGTH;\n#endif',
                                '    union { ULONG DataLength; SIZE_T stDataLength; };')
            return re.sub(r'#ifdef __cplusplus\n(.*)\n#else\n(.*)\n#endif', r'\1', text)
    raise SystemExit('no encuentro %s en el WDK' % name)


def body(fields):
    s = ['__attribute__((section(".offs"),used)) const unsigned int offs[] = {']
    for f in fields:
        s.append('  sizeof(%s),' % f[0])
        s += ['  (unsigned int)__builtin_offsetof(%s, %s),' % (f[0], x) for x in f[1:]]
    s.append('  MaxNetBufferListInfo,\n};')
    return '\n'.join(s) + '\n'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--wdk', required=True)
    ap.add_argument('--src', required=True)
    ap.add_argument('--build', required=True)
    ap.add_argument('--rosbe', required=True)
    ap.add_argument('--work', default='/tmp/ndis6abi')
    ap.add_argument('--emit-asserts')
    a = ap.parse_args()
    os.makedirs(a.work, exist_ok=True)
    fields = [l.split() for l in open(os.path.join(HERE, 'fields.txt')) if l.strip()]
    cache = {}
    parts = []
    for n, f in WDK_NAMES:
        if f not in cache:
            cache[f] = open(os.path.join(a.wdk, f), encoding='latin-1').read().split('\n')
        parts.append(extract(cache[f], n))
    open(os.path.join(a.work, 'wdk_structs.h'), 'w').write('\n\n'.join(parts) + '\n')
    open(os.path.join(a.work, 'wdk_side.c'), 'w').write(WDK_PRELUDE + body(fields))
    open(os.path.join(a.work, 'ros_side.c'), 'w').write('#include <ndis.h>\n' + body(fields))
    R, B = a.src, a.build
    inc = ('-I{R}/sdk/include -I{R}/sdk/include/crt -I{R}/sdk/include/ddk -I{R}/sdk/include/ndk '
           '-I{R}/sdk/include/psdk -I{R}/sdk/include/reactos -I{R}/sdk/include/vcruntime '
           '-I{R}/sdk/lib/pseh/include -D_USE_PSEH3=1 -I{B}/sdk/include -I{B}/sdk/include/psdk '
           '-I{B}/sdk/include/ddk -I{B}/sdk/include/reactos -I{B}/sdk/include/reactos/mc -I{W} '
           '-nostdinc -fms-extensions -D__REACTOS__ -DWINVER=0x600 -D_WIN32_WINNT=0x600').format(R=R, B=B, W=a.work)
    arches = {
        'x86': ('i386/bin/i686-w64-mingw32-', '-D_M_IX86 -D_X86_ -D__i386__ -Di386'),
        'amd64': ('amd64/bin/x86_64-w64-mingw32-', '-D_M_AMD64 -D_AMD64_ -D__x86_64__ -D_WIN64'),
    }
    results, ok = {}, True
    for arch, (prefix, adefs) in arches.items():
        for cfg, d in CONFIGS.items():
            for side in ('wdk', 'ros'):
                obj = os.path.join(a.work, '%s_%s_%s.o' % (side, arch, cfg))
                cmd = '%sgcc %s %s %s -c %s -o %s' % (os.path.join(a.rosbe, prefix), inc, adefs, d[side],
                                                      os.path.join(a.work, side + '_side.c'), obj)
                subprocess.run(cmd, shell=True, check=True)
                subprocess.run('%sobjcopy -O binary --only-section=.offs %s %s.bin' % (
                    os.path.join(a.rosbe, prefix), obj, obj), shell=True, check=True)
                raw = open(obj + '.bin', 'rb').read()
                results[(side, arch, cfg)] = struct.unpack('<%dI' % (len(raw) // 4), raw)
            same = results[('wdk', arch, cfg)] == results[('ros', arch, cfg)]
            ok &= same
            print('%-5s NDIS %-3s %s' % (arch, cfg, 'IGUAL' if same else 'DIFIERE'))
            if not same:
                i = 0
                w, r = results[('wdk', arch, cfg)], results[('ros', arch, cfg)]
                for f in fields:
                    for x in [None] + f[1:]:
                        if w[i] != r[i]:
                            print('   %s.%s: WDK %d, ReactOS %d' % (f[0], x or 'sizeof', w[i], r[i]))
                        i += 1
    if a.emit_asserts:
        out = []
        for arch, cond in (('amd64', '#ifdef _WIN64'), ('x86', '#else')):
            out.append(cond)
            i = 0
            for f in fields:
                sizes = {c: results[('wdk', arch, c)][i] for c in CONFIGS}
                i += 1
                for x in f[1:]:
                    vals = {results[('wdk', arch, c)][i] for c in CONFIGS}
                    assert len(vals) == 1
                    out.append('C_ASSERT(FIELD_OFFSET(%s, %s) == %d);' % (f[0], x, vals.pop()))
                    i += 1
                if len(set(sizes.values())) == 1:
                    out.append('C_ASSERT(sizeof(%s) == %d);' % (f[0], sizes['60']))
                else:
                    out.append('#if NDIS_SUPPORT_NDIS620\nC_ASSERT(sizeof({t}) == {a});\n#elif NDIS_SUPPORT_NDIS61\n'
                               'C_ASSERT(sizeof({t}) == {b});\n#else\nC_ASSERT(sizeof({t}) == {c});\n#endif'.format(
                                   t=f[0], a=sizes['620'], b=sizes['61'], c=sizes['60']))
        out.append('#endif')
        open(a.emit_asserts, 'w').write('\n'.join(out) + '\n')
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
