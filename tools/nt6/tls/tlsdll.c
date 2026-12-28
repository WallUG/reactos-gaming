/*
 * DLL with static TLS for tools/nt6/tls/tls.c: 16 bytes of template and a zero
 * fill. The directory is written by hand because MinGW emulates __thread.
 *   gcc -shared -nostartfiles -Wl,-e,<DllMain> -o tlsa64.dll tlsdll.c
 * The program also wants copies called tlsb64.dll and tlsc64.dll, and tlsf64.dll,
 * which only has a forwarder (all of them end in 32.dll in 32 bits):
 *   echo "EXPORTS TlsBlock=tlsc64.TlsBlock" > f.def
 *   gcc -shared -nostdlib -Wl,-e,0 -o tlsf64.dll f.def
 */
#include <windows.h>

#define ZEROS 20000

static DWORD Template[4] = { 0x11111111, 0x22222222, 0x33333333, 0x44444444 };
ULONG _tls_index;

const IMAGE_TLS_DIRECTORY _tls_used =
{
    (ULONG_PTR)Template, (ULONG_PTR)(Template + 4), (ULONG_PTR)&_tls_index, 0, ZEROS, 0
};

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved)
{
    return TRUE;
}

__declspec(dllexport) BYTE *TlsBlock(DWORD *zeros)
{
#ifdef _WIN64
    BYTE **vector = (BYTE **)__readgsqword(0x58);
#else
    BYTE **vector = (BYTE **)__readfsdword(0x2C);
#endif

    *zeros = ZEROS;
    return vector ? vector[_tls_index] : NULL;
}
