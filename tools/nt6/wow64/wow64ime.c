/* Native and WoW64 checks of the USER services whose IME layouts differ.
   The same source builds for amd64 and i386. Temporary state is removed. */
#include <windows.h>
#include <winternl.h>
#include <imm.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#ifndef STATUS_SUCCESS
#define STATUS_SUCCESS ((NTSTATUS)0)
#endif
#ifndef STATUS_BUFFER_TOO_SMALL
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xC0000023)
#endif
#ifndef KL_NAMELENGTH
#define KL_NAMELENGTH 9
#endif
#ifndef SETIMEHOTKEY_DELETE
#define SETIMEHOTKEY_DELETE 1
#define SETIMEHOTKEY_ADD 2
#endif

typedef struct _tagIMEINFO
{
    DWORD dwPrivateDataSize;
    DWORD fdwProperty;
    DWORD fdwConversionCaps;
    DWORD fdwSentenceCaps;
    DWORD fdwUICaps;
    DWORD fdwSCSCaps;
    DWORD fdwSelectCaps;
} IMEINFO, *PIMEINFO;

typedef struct tagIMEINFOEX
{
    HKL hkl;
    IMEINFO ImeInfo;
    WCHAR wszUIClass[16];
    ULONG fdwInitConvMode;
    INT fInitOpen;
    INT fLoadFlag;
    DWORD dwProdVersion;
    DWORD dwImeWinVersion;
    WCHAR wszImeDescription[50];
    WCHAR wszImeFile[80];
    struct
    {
        INT fSysWow64Only:1;
        INT fCUASLayer:1;
    };
} IMEINFOEX, *PIMEINFOEX;

typedef enum IMEINFOEXCLASS
{
    ImeInfoExKeyboardLayout,
    ImeInfoExKeyboardLayoutTFS,
    ImeInfoExImeWindow,
    ImeInfoExImeFileName
} IMEINFOEXCLASS;

static int failures;

static void check(int ok, const char *format, ...)
{
    va_list args;

    va_start(args, format);
    printf(ok ? "ok   " : "FAIL ");
    vprintf(format, args);
    printf("\n");
    va_end(args);
    if (!ok) failures++;
}

typedef NTSTATUS (WINAPI *BUILD_HIMC_LIST)(DWORD, DWORD, HIMC *, PDWORD);
typedef BOOL (WINAPI *GET_IME_HOT_KEY)(DWORD, PUINT, PUINT, LPHKL);
typedef BOOL (WINAPI *SET_IME_HOT_KEY)(DWORD, UINT, UINT, HKL, DWORD);
typedef BOOL (WINAPI *GET_IME_INFO_EX)(PIMEINFOEX, IMEINFOEXCLASS);
typedef BOOL (WINAPI *SET_IME_INFO_EX)(const IMEINFOEX *);
typedef HKL (WINAPI *LOAD_KEYBOARD_LAYOUT_EX)(HANDLE, DWORD, PVOID, HKL,
                                               PUNICODE_STRING, DWORD, UINT);
typedef BOOL (WINAPI *VALIDATE_HANDLE_SECURE)(HANDLE);

static struct
{
    HMODULE module;
    BUILD_HIMC_LIST build_himc_list;
    GET_IME_HOT_KEY get_ime_hot_key;
    SET_IME_HOT_KEY set_ime_hot_key;
    GET_IME_INFO_EX get_ime_info_ex;
    SET_IME_INFO_EX set_ime_info_ex;
    LOAD_KEYBOARD_LAYOUT_EX load_keyboard_layout_ex;
    VALIDATE_HANDLE_SECURE validate_handle_secure;
} user;

#define RESOLVE(field, name) do { \
    user.field = (void *)GetProcAddress(user.module, name); \
    check(user.field != NULL, "%s export", name); \
} while (0)

static int resolve_services(void)
{
    user.module = LoadLibraryW(L"win32u.dll");
    check(user.module != NULL, "LoadLibrary win32u");
    if (!user.module) return FALSE;

    RESOLVE(build_himc_list, "NtUserBuildHimcList");
    RESOLVE(get_ime_hot_key, "NtUserGetImeHotKey");
    RESOLVE(set_ime_hot_key, "NtUserSetImeHotKey");
    RESOLVE(get_ime_info_ex, "NtUserGetImeInfoEx");
    RESOLVE(set_ime_info_ex, "NtUserSetImeInfoEx");
    RESOLVE(load_keyboard_layout_ex, "NtUserLoadKeyboardLayoutEx");
    RESOLVE(validate_handle_secure, "NtUserValidateHandleSecure");
    return user.build_himc_list && user.get_ime_hot_key && user.set_ime_hot_key &&
           user.get_ime_info_ex && user.set_ime_info_ex && user.load_keyboard_layout_ex;
}

typedef struct
{
    HIMC target;
    BOOL found;
} HIMC_ENUM;

static BOOL CALLBACK enum_himc(HIMC himc, LPARAM param)
{
    HIMC_ENUM *context = (HIMC_ENUM *)param;

    if (himc == context->target) context->found = TRUE;
    return TRUE;
}

static void check_himc_list(void)
{
    HIMC himc, list[16];
    HIMC_ENUM context;
    NTSTATUS status;
    DWORD count;
    UINT i;
    int found = FALSE;

    himc = ImmCreateContext();
    check(himc != NULL, "ImmCreateContext -> %p", himc);
    if (!himc) return;
    if (user.validate_handle_secure)
        check(user.validate_handle_secure(himc) == TRUE, "ValidateHandleSecure new HIMC");

    memset(list, 0, sizeof(list));
    count = 0;
    status = user.build_himc_list(GetCurrentThreadId(), 16, list, &count);
    for (i = 0; i < count && i < 16; i++)
        if (list[i] == himc) found = TRUE;
    check(status == STATUS_SUCCESS && found,
          "BuildHimcList status %08x count %lu new HIMC %s", status, count,
          found ? "present" : "missing");

    count = 0;
    status = user.build_himc_list(GetCurrentThreadId(), 0, list, &count);
    check(status == STATUS_BUFFER_TOO_SMALL && count > 0,
          "BuildHimcList zero capacity status %08x count %lu", status, count);

    context.target = himc;
    context.found = FALSE;
    check(ImmEnumInputContext(GetCurrentThreadId(), enum_himc, (LPARAM)&context) == TRUE &&
          context.found, "ImmEnumInputContext finds the new HIMC");
    check(ImmDestroyContext(himc) == TRUE, "ImmDestroyContext");
    if (user.validate_handle_secure)
        check(user.validate_handle_secure(himc) == FALSE, "ValidateHandleSecure destroyed HIMC");
}

static void check_ime_hot_key(void)
{
    const DWORD hotkey_id = 0xF123;
    const UINT modifiers = MOD_CONTROL | MOD_SHIFT;
    const UINT virtual_key = VK_F24;
    HKL hkl = GetKeyboardLayout(0), returned_hkl = NULL;
    UINT returned_modifiers = 0, returned_key = 0;
    BOOL added, ret;

    added = user.set_ime_hot_key(hotkey_id, modifiers, virtual_key, hkl, SETIMEHOTKEY_ADD);
    check(added == TRUE, "SetImeHotKey add temporary id %08x", hotkey_id);
    if (added != TRUE) return;

    ret = user.get_ime_hot_key(hotkey_id, &returned_modifiers, &returned_key, &returned_hkl);
    check(ret == TRUE && returned_modifiers == modifiers && returned_key == virtual_key &&
          returned_hkl == hkl,
          "GetImeHotKey ret %d modifiers %x key %x HKL %p", ret,
          returned_modifiers, returned_key, returned_hkl);
    check(user.set_ime_hot_key(hotkey_id, 0, 0, NULL, SETIMEHOTKEY_DELETE) == TRUE,
          "SetImeHotKey delete temporary id");
}

static void check_ime_info_ex(void)
{
    IMEINFOEX info, roundtrip;
    HKL hkl = GetKeyboardLayout(0);
    BOOL ret;

    memset(&info, 0, sizeof(info));
    info.hkl = hkl;
    ret = user.get_ime_info_ex(&info, ImeInfoExKeyboardLayout);
    if (ret == FALSE)
    {
        printf("info GetImeInfoEx has no native data for HKL %p\n", hkl);
        check(user.set_ime_info_ex(&info) == FALSE,
              "SetImeInfoEx unavailable also returns FALSE");
        return;
    }
    check(ret == TRUE && info.hkl == hkl && info.wszUIClass[0] != 0 && info.wszImeFile[0] != 0,
          "GetImeInfoEx ret %d HKL %p class '%S' file '%S'", ret, info.hkl,
          info.wszUIClass, info.wszImeFile);
    if (ret != TRUE) return;

    check(user.set_ime_info_ex(&info) == TRUE, "SetImeInfoEx unchanged round-trip");

    memset(&roundtrip, 0, sizeof(roundtrip));
    roundtrip.hkl = hkl;
    ret = user.get_ime_info_ex(&roundtrip, ImeInfoExKeyboardLayout);
    check(ret == TRUE && roundtrip.hkl == info.hkl &&
          !memcmp(&roundtrip.ImeInfo, &info.ImeInfo, sizeof(info.ImeInfo)) &&
          !wcscmp(roundtrip.wszUIClass, info.wszUIClass) &&
          !wcscmp(roundtrip.wszImeDescription, info.wszImeDescription) &&
          !wcscmp(roundtrip.wszImeFile, info.wszImeFile) &&
          roundtrip.fdwInitConvMode == info.fdwInitConvMode &&
          roundtrip.fInitOpen == info.fInitOpen &&
          roundtrip.fLoadFlag == info.fLoadFlag &&
          roundtrip.dwProdVersion == info.dwProdVersion &&
          roundtrip.dwImeWinVersion == info.dwImeWinVersion &&
          roundtrip.fSysWow64Only == info.fSysWow64Only &&
          roundtrip.fCUASLayer == info.fCUASLayer,
          "Get/SetImeInfoEx preserves the 32-bit tail");
}

static void check_load_keyboard_layout(void)
{
    HKL hkl = GetKeyboardLayout(0), loaded;
    WCHAR klid[KL_NAMELENGTH];
    UNICODE_STRING string;

    wsprintfW(klid, L"%08x", LOWORD(hkl));
    string.Buffer = klid;
    string.Length = (KL_NAMELENGTH - 1) * sizeof(WCHAR);
    string.MaximumLength = sizeof(klid);
    loaded = user.load_keyboard_layout_ex(NULL, 0, NULL, NULL, &string,
                                          (DWORD)(ULONG_PTR)hkl, KLF_NOTELLSHELL);
    check(loaded == hkl, "LoadKeyboardLayoutEx KLID %S -> %p (expected %p)",
          klid, loaded, hkl);
}

int main(void)
{
    printf("wow64ime: start (sizeof(void*)=%u)\n", (unsigned)sizeof(void *));
    check(sizeof(IMEINFOEX) == (sizeof(void *) == 4 ? 348 : 352),
          "IMEINFOEX size %u", (unsigned)sizeof(IMEINFOEX));
    if (resolve_services())
    {
        check_himc_list();
        check_ime_hot_key();
        check_ime_info_ex();
        check_load_keyboard_layout();
    }
    if (user.module) FreeLibrary(user.module);
    printf("wow64ime: done, %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
