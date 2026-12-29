/*
 * PROJECT:     ReactOS Gaming (NT6) tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The runtimes that games load: Visual C++, XAudio2, XACT, XInput,
 *              DirectMusic and DirectPlay
 *
 * x86_64-w64-mingw32-gcc -O1 -Wall -o runtime64.exe runtime.c -lole32 (and i686 for x86)
 */

#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>

static unsigned int Tests, Failures;

static void check(int ok, const char *what, ...)
{
    va_list args;

    Tests++;
    if (!ok)
        Failures++;
    printf("%s ", ok ? "ok   " : "FALLO");
    va_start(args, what);
    vprintf(what, args);
    va_end(args);
    printf("\n");
    fflush(stdout);
}

/* Every DLL has to load, with all that it imports */
static const char * const Libraries[] =
{
    "msvcirt", "msvcp60", "msvcp70", "msvcp71", "msvcp100", "msvcp110", "msvcp120",
    "msvcp140", "msvcp140_1", "msvcp140_2", "msvcp140_atomic_wait", "msvcp140_codecvt_ids",
    "msvcp_win", "msvcr70", "msvcr71", "msvcr100", "msvcr110", "msvcr120",
    "vcruntime140",
#ifdef _WIN64
    "vcruntime140_1",
#endif
    "concrt140", "ucrtbase", "vcomp", "vcomp90", "vcomp100", "vcomp110", "vcomp120", "vcomp140",
    "xinput1_1", "xinput1_2", "xinput1_3", "xinput1_4", "xinput9_1_0", "xinputuap", "gameinput",
    "x3daudio1_0", "x3daudio1_1", "x3daudio1_2", "x3daudio1_3", "x3daudio1_4", "x3daudio1_5",
    "x3daudio1_6", "x3daudio1_7",
    "xapofx1_1", "xapofx1_2", "xapofx1_3", "xapofx1_4", "xapofx1_5",
    "xaudio2_0", "xaudio2_1", "xaudio2_2", "xaudio2_3", "xaudio2_4", "xaudio2_5", "xaudio2_6",
    "xaudio2_7", "xaudio2_8", "xaudio2_9",
    "xactengine2_0", "xactengine2_4", "xactengine2_7", "xactengine2_9",
    "xactengine3_0", "xactengine3_1", "xactengine3_2", "xactengine3_3", "xactengine3_4",
    "xactengine3_5", "xactengine3_6", "xactengine3_7",
    "dmusic", "dmusic32", "dmband", "dmcompos", "dmime", "dmloader", "dmscript", "dmstyle",
    "dmsynth", "dswave", "dsdmo", "dpnet", "dpnaddr", "dpnlobby", "dpnhupnp", "dpwsockx",
    "dpvoice", "mp3dmod", "d3dim", "d3dim700", "d3dcompiler_43", "d3dcompiler_47",
    "d3dx9_24", "d3dx9_31", "d3dx9_43", "d3dx10_43", "d3dx11_43", "d3d8", "d3d9", "dsound",
    "dinput", "dinput8", "opengl32", "dwrite", "d2d1",
};

static void test_load(void)
{
    unsigned int i;

    for (i = 0; i < sizeof(Libraries) / sizeof(Libraries[0]); i++)
    {
        HMODULE module = LoadLibraryA(Libraries[i]);

        check(module != NULL, "LoadLibrary(%s) error %lu", Libraries[i], module ? 0 : GetLastError());
    }
}

/* The C runtime of each version: its own heap, its own format engine */
static void test_msvcr(const char *name, HMODULE module)
{
    int (__cdecl *p_sprintf_s)(char *, size_t, const char *, ...);
    void *(__cdecl *p_malloc)(size_t);
    void (__cdecl *p_free)(void *);
    double (__cdecl *p_strtod)(const char *, char **);
    void *(__cdecl *p_new)(size_t);
    char buffer[64] = "";
    void *block;

    if (!module)
        module = GetModuleHandleA(name);
    p_sprintf_s = (void *)GetProcAddress(module, "sprintf_s");
    p_malloc = (void *)GetProcAddress(module, "malloc");
    p_free = (void *)GetProcAddress(module, "free");
    p_strtod = (void *)GetProcAddress(module, "strtod");
#ifdef _WIN64
    p_new = (void *)GetProcAddress(module, "??2@YAPEAX_K@Z");
#else
    p_new = (void *)GetProcAddress(module, "??2@YAPAXI@Z");
#endif
    check(p_malloc && p_free && p_strtod && p_new, "%s exports", name);
    if (!p_malloc || !p_free || !p_strtod || !p_new)
        return;

    block = p_malloc(100);
    check(block != NULL, "%s malloc", name);
    p_free(block);
    check(p_strtod("2.5", NULL) == 2.5, "%s strtod", name);
    if (p_sprintf_s)
    {
        p_sprintf_s(buffer, sizeof(buffer), "%d %.2f %s", 42, 1.5, "x");
        check(!strcmp(buffer, "42 1.50 x"), "%s sprintf_s '%s'", name, buffer);
    }
}

/* The only float function that the 32-bit one exports: programs of llvm-mingw need it */
static void test_ucrt(void)
{
    float (__cdecl *p_powf)(float, float) = (void *)GetProcAddress(LoadLibraryA("ucrtbase"), "powf");

    check(p_powf != NULL, "ucrtbase powf");
    if (p_powf) check(p_powf(1.5f, 2.0f) == 2.25f, "powf(1.5, 2) = %f", p_powf(1.5f, 2.0f));
}

/* The side-by-side ones only load through a manifest */
static void test_assembly(const char *version, const char *full, const char *crt, const char *cpp)
{
    static const char Manifest[] =
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\r\n"
        "<assembly xmlns=\"urn:schemas-microsoft-com:asm.v1\" manifestVersion=\"1.0\">\r\n"
        "<dependency><dependentAssembly><assemblyIdentity type=\"win32\" name=\"Microsoft.%s.CRT\" "
        "version=\"%s\" processorArchitecture=\"%s\" publicKeyToken=\"1fc8b3b9a1e18e3b\"/>"
        "</dependentAssembly></dependency></assembly>\r\n";
    char path[MAX_PATH], text[1024];
    ACTCTXA context = { sizeof(context) };
    HMODULE module;
    ULONG_PTR cookie = 0;
    HANDLE file, handle;
    DWORD written;
    int length;

    GetTempPathA(MAX_PATH, path);
    strcat(path, "nt6rt.manifest");
#ifdef _WIN64
    length = snprintf(text, sizeof(text), Manifest, version, full, "amd64");
#else
    length = snprintf(text, sizeof(text), Manifest, version, full, "x86");
#endif
    file = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(file, text, length, &written, NULL);
    CloseHandle(file);

    context.lpSource = path;
    handle = CreateActCtxA(&context);
    check(handle != INVALID_HANDLE_VALUE, "%s %s: CreateActCtx error %lu", version, full,
          handle == INVALID_HANDLE_VALUE ? GetLastError() : 0);
    if (handle == INVALID_HANDLE_VALUE)
        return;

    ActivateActCtx(handle, &cookie);
    module = LoadLibraryA(crt);
    check(module != NULL, "%s: LoadLibrary(%s) error %lu", version, crt, module ? 0 : GetLastError());
    if (module)
    {
        GetModuleFileNameA(module, path, sizeof(path));
        printf("     %s\n", path);
        test_msvcr(crt, module);
    }
    module = LoadLibraryA(cpp);
    check(module != NULL, "%s: LoadLibrary(%s) error %lu", version, cpp, module ? 0 : GetLastError());
    DeactivateActCtx(0, cookie);
    ReleaseActCtx(handle);
}

typedef struct
{
    const char *Name;
    CLSID Clsid;
} CLASS;

static const CLASS Classes[] =
{
    { "XAudio2 2.0", { 0xfac23f48, 0x31f5, 0x45a8, { 0xb4, 0x9b, 0x52, 0x25, 0xd6, 0x14, 0x01, 0xaa } } },
    { "XAudio2 2.7", { 0x5a508685, 0xa254, 0x4fba, { 0x9b, 0x82, 0x9a, 0x24, 0xb0, 0x03, 0x06, 0xaf } } },
    { "XACT 3.7", { 0xbcc782bc, 0x6492, 0x4c22, { 0x8c, 0x35, 0xf5, 0xd7, 0x2f, 0xe7, 0x3c, 0x6e } } },
    { "DirectMusicPerformance", { 0xd2ac2881, 0xb39b, 0x11d1, { 0x87, 0x04, 0x00, 0x60, 0x08, 0x93, 0xb1, 0xbd } } },
    { "DirectMusicLoader", { 0xd2ac2892, 0xb39b, 0x11d1, { 0x87, 0x04, 0x00, 0x60, 0x08, 0x93, 0xb1, 0xbd } } },
    { "DirectPlay8Client", { 0x743f1dc6, 0x5aba, 0x429f, { 0x8b, 0xdf, 0xc5, 0x4d, 0x03, 0x25, 0x3d, 0xc2 } } },
    { "MMDeviceEnumerator", { 0xbcde0395, 0xe52f, 0x467c, { 0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e } } },
    { "FilterGraph", { 0xe436ebb3, 0x524f, 0x11ce, { 0x9f, 0x53, 0x00, 0x20, 0xaf, 0x0b, 0xa7, 0x70 } } },
    { "DirectInput8", { 0x25e609e4, 0xb259, 0x11cf, { 0xbf, 0xc7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00 } } },
    { "DirectSound8", { 0x3901cc3f, 0x84b5, 0x4fa4, { 0xba, 0x35, 0xaa, 0x81, 0x72, 0xb8, 0xa0, 0x9b } } },
    { "DOMDocument", { 0x2933bf90, 0x7b36, 0x11d2, { 0xb2, 0x0e, 0x00, 0xc0, 0x4f, 0x98, 0x3e, 0x60 } } },
};

static void test_com(void)
{
    static const IID Unknown = { 0, 0, 0, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
    unsigned int i;

    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    for (i = 0; i < sizeof(Classes) / sizeof(Classes[0]); i++)
    {
        IUnknown *object = NULL;
        HRESULT hr = CoCreateInstance(&Classes[i].Clsid, NULL, CLSCTX_INPROC_SERVER, &Unknown, (void **)&object);

        check(hr == S_OK && object, "CoCreateInstance(%s) 0x%08lx", Classes[i].Name, (unsigned long)hr);
        if (hr == S_OK && object)
            IUnknown_Release(object);
    }
    CoUninitialize();
}

static void test_xinput(const char *name)
{
    HMODULE module = LoadLibraryA(name);
    DWORD (WINAPI *p_GetState)(DWORD, void *) = (void *)GetProcAddress(module, "XInputGetState");
    DWORD (WINAPI *p_GetCapabilities)(DWORD, DWORD, void *) = (void *)GetProcAddress(module, "XInputGetCapabilities");
    BYTE buffer[64];
    DWORD error, i;

    check(p_GetState && p_GetCapabilities, "%s exports", name);
    if (!p_GetState || !p_GetCapabilities)
        return;
    for (i = 0; i < 4; i++)
    {
        error = p_GetState(i, buffer);
        check(error == ERROR_SUCCESS || error == ERROR_DEVICE_NOT_CONNECTED, "%s XInputGetState(%lu) %lu", name, i, error);
    }
    check(p_GetState(4, buffer) == ERROR_BAD_ARGUMENTS, "%s XInputGetState(4)", name);
}

/* XAudio2 without audio hardware: the engine starts, a mastering voice may not */
static void test_xaudio2(const char *name)
{
    typedef struct XAudio2 { void **vtbl; } XAudio2;
    HRESULT (WINAPI *p_Create)(XAudio2 **, UINT32, UINT32);
    HMODULE module = LoadLibraryA(name);
    XAudio2 *engine = NULL;
    void *voice = NULL;
    HRESULT hr;

    p_Create = (void *)GetProcAddress(module, "XAudio2Create");
    check(p_Create != NULL, "%s XAudio2Create export", name);
    if (!p_Create)
        return;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    hr = p_Create(&engine, 0, 1);
    check(hr == S_OK, "%s XAudio2Create 0x%08lx", name, (unsigned long)hr);
    if (hr == S_OK)
    {
        /* CreateMasteringVoice */
        hr = ((HRESULT (WINAPI *)(XAudio2 *, void **, UINT32, UINT32, UINT32, LPCWSTR, void *, int))engine->vtbl[7])
             (engine, &voice, 2, 48000, 0, NULL, NULL, 6);
        printf("     %s CreateMasteringVoice 0x%08lx\n", name, (unsigned long)hr);
        if (hr == S_OK)
        {
            Sleep(500);
            check(1, "%s mastering voice", name);
        }
        ((ULONG (WINAPI *)(XAudio2 *))engine->vtbl[2])(engine);
    }
    CoUninitialize();
}

int main(void)
{
    printf("runtime %s\n", sizeof(void *) == 8 ? "x64" : "x86");
    test_load();
    test_ucrt();
    test_msvcr("msvcr70", NULL);
    test_msvcr("msvcr71", NULL);
    test_msvcr("msvcr100", NULL);
    test_msvcr("msvcr110", NULL);
    test_msvcr("msvcr120", NULL);
    test_assembly("VC80", "8.0.50727.6195", "msvcr80", "msvcp80");
    test_assembly("VC90", "9.0.21022.8", "msvcr90", "msvcp90");
    test_xinput("xinput1_3");
    test_xinput("xinput1_4");
    test_com();
    test_xaudio2("xaudio2_8");
    test_xaudio2("xaudio2_9");
    printf("%u pruebas, %u fallos\n", Tests, Failures);
    return Failures != 0;
}
