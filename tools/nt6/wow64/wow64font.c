/* Native and WoW64 checks of font and enumeration services. Real native
   functionality and native stubs are reported separately. */
#include <windows.h>
#include <winternl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

typedef struct _REALIZATION_INFO
{
    DWORD iTechnology;
    DWORD iUniq;
    DWORD dwUnknown;
} REALIZATION_INFO, *PREALIZATION_INFO;

typedef struct _FONT_REALIZATION_INFO
{
    DWORD size;
    DWORD flags;
    DWORD cache_num;
    DWORD instance_id;
    DWORD file_count;
    WORD face_index;
    WORD simulations;
} FONT_REALIZATION_INFO, *PFONT_REALIZATION_INFO;

typedef struct _FONT_FILE_INFO
{
    FILETIME writetime;
    LARGE_INTEGER size;
    WCHAR path[1];
} FONT_FILE_INFO, *PFONT_FILE_INFO;

typedef struct _EXTTEXTMETRIC
{
    SHORT emSize, emPointSize, emOrientation, emMasterHeight, emMinScale;
    SHORT emMaxScale, emMasterUnits, emCapHeight, emXHeight;
    SHORT emLowerCaseAscent, emLowerCaseDescent, emSlant, emSuperScript;
    SHORT emSubScript, emSuperScriptSize, emSubScriptSize, emUnderlineOffset;
    SHORT emUnderlineWidth, emDoubleUpperUnderlineOffset;
    SHORT emDoubleLowerUnderlineOffset, emDoubleUpperUnderlineWidth;
    SHORT emDoubleLowerUnderlineWidth, emStrikeOutOffset, emStrikeOutWidth;
    WORD emKernPairs, emKernTracks;
} EXTTEXTMETRIC, *PEXTTEXTMETRIC;

BOOL WINAPI GdiRealizationInfo(HDC, PREALIZATION_INFO);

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

typedef ULONG (WINAPI *ENUM_OBJECTS)(HDC, INT, ULONG, PVOID);
typedef INT (WINAPI *ADD_FONT_RESOURCE_W)(PCWCH, ULONG, ULONG, FLONG, DWORD, const void *);
typedef BOOL (WINAPI *GET_REALIZATION_INFO)(HDC, PREALIZATION_INFO, HFONT);
typedef BOOL (WINAPI *GET_ETM)(HDC, EXTTEXTMETRIC *);
typedef DWORD (WINAPI *GET_FONT_FILE_DATA)(DWORD, DWORD, UINT64, PVOID, SIZE_T);
typedef DWORD (WINAPI *GET_FONT_FILE_INFO)(DWORD, DWORD, PFONT_FILE_INFO, SIZE_T, PSIZE_T);
typedef BOOL (WINAPI *GET_FONT_REALIZATION_INFO)(HDC, FONT_REALIZATION_INFO *);

static struct
{
    HMODULE module;
    ENUM_OBJECTS enum_objects;
    ADD_FONT_RESOURCE_W add_font_resource_w;
    GET_REALIZATION_INFO get_realization_info;
    GET_ETM get_etm;
    GET_FONT_FILE_DATA get_font_file_data;
    GET_FONT_FILE_INFO get_font_file_info;
    GET_FONT_REALIZATION_INFO get_font_realization_info;
} user;

static int CALLBACK font_enum_proc(const LOGFONTA *lf, const TEXTMETRICA *tm,
                                   DWORD type, LPARAM param)
{
    (void)lf; (void)tm; (void)type;
    (*(int *)param)++;
    return 1;
}

static void check_add_font(void)
{
    WCHAR directory[MAX_PATH], path[MAX_PATH];
    INT added;

    if (!GetWindowsDirectoryW(directory, MAX_PATH)) directory[0] = 0;
    wsprintfW(path, L"%s\\Fonts\\arial.ttf", directory);
    added = AddFontResourceExW(path, FR_PRIVATE, NULL);
    check(added > 0, "AddFontResourceExW private arial -> %d", added);
    if (added > 0)
        check(RemoveFontResourceExW(path, FR_PRIVATE, NULL) == TRUE,
              "RemoveFontResourceExW private arial");
}

static void check_realization(void)
{
    HDC screen = GetDC(NULL), dc = CreateCompatibleDC(screen);
    LOGFONTA lf;
    HFONT font, old;
    REALIZATION_INFO info = { 0, 0, 0 };
    BOOL ret = FALSE;

    memset(&lf, 0, sizeof(lf));
    lf.lfHeight = -16;
    strcpy(lf.lfFaceName, "Arial");
    font = CreateFontIndirectA(&lf);
    if (dc && font)
    {
        old = SelectObject(dc, font);
        memset(&info, 0, sizeof(info));
        ret = GdiRealizationInfo(dc, &info);
        SelectObject(dc, old);
    }
    check(ret == TRUE && info.iTechnology != 0,
          "GdiRealizationInfo ret %d technology %lu", ret, info.iTechnology);
    if (font) DeleteObject(font);
    if (dc) DeleteDC(dc);
    if (screen) ReleaseDC(NULL, screen);
}

static void check_native_stubs(HDC dc)
{
    FONT_REALIZATION_INFO realization;
    FONT_FILE_INFO file_info;
    EXTTEXTMETRIC etm;
    SIZE_T needed;
    BYTE data[4];

    check(user.enum_objects(dc, OBJ_BRUSH, 0, NULL) == 0,
          "NtGdiEnumObjects native stub returns zero");

    memset(&etm, 0, sizeof(etm));
    check(user.get_etm(dc, &etm) == FALSE, "GetETM native stub returns FALSE");

    memset(data, 0, sizeof(data));
    check(user.get_font_file_data(0, 0, 0, data, sizeof(data)) == 0,
          "GetFontFileData native stub returns zero");

    memset(&file_info, 0, sizeof(file_info));
    needed = (SIZE_T)-1;
    check(user.get_font_file_info(0, 0, &file_info, sizeof(file_info), &needed) == 0 &&
          needed == (SIZE_T)-1,
          "GetFontFileInfo native stub and unchanged size %p", (void *)needed);

    memset(&realization, 0, sizeof(realization));
    check(user.get_font_realization_info(dc, &realization) == FALSE,
          "GetFontRealizationInfo native stub returns FALSE");
}

int main(void)
{
    HDC dc;
    INT enum_result;
    int count = 0;

    printf("wow64font: start (sizeof(void*)=%u)\n", (unsigned)sizeof(void *));
    user.module = LoadLibraryW(L"win32u.dll");
    check(user.module != NULL, "LoadLibrary win32u");
    if (!user.module) goto Done;
    user.enum_objects = (void *)GetProcAddress(user.module, "NtGdiEnumObjects");
    user.add_font_resource_w = (void *)GetProcAddress(user.module, "NtGdiAddFontResourceW");
    user.get_realization_info = (void *)GetProcAddress(user.module, "NtGdiGetRealizationInfo");
    check(user.enum_objects != NULL, "NtGdiEnumObjects export");
    check(user.add_font_resource_w != NULL, "NtGdiAddFontResourceW export");
    check(user.get_realization_info != NULL, "NtGdiGetRealizationInfo export");

    user.get_etm = (void *)GetProcAddress(GetModuleHandleW(L"gdi32.dll"), "GetETM");
    user.get_font_file_data = (void *)GetProcAddress(GetModuleHandleW(L"gdi32.dll"), "GetFontFileData");
    user.get_font_file_info = (void *)GetProcAddress(GetModuleHandleW(L"gdi32.dll"), "GetFontFileInfo");
    user.get_font_realization_info = (void *)GetProcAddress(GetModuleHandleW(L"gdi32.dll"), "GetFontRealizationInfo");
    check(user.get_etm != NULL, "GetETM gdi32 export");
    check(user.get_font_file_data != NULL, "GetFontFileData gdi32 export");
    check(user.get_font_file_info != NULL, "GetFontFileInfo gdi32 export");
    check(user.get_font_realization_info != NULL, "GetFontRealizationInfo gdi32 export");

    enum_result = EnumFontsA(NULL, NULL, font_enum_proc, (LPARAM)&count);
    check(enum_result != 0 && count > 0, "EnumFontsA existing route %d fonts", count);
    check_add_font();
    check_realization();

    dc = GetDC(NULL);
    check(dc != NULL, "GetDC for native stubs");
    if (dc)
    {
        if (user.enum_objects && user.get_etm && user.get_font_file_data &&
            user.get_font_file_info && user.get_font_realization_info)
            check_native_stubs(dc);
        ReleaseDC(NULL, dc);
    }

Done:
    if (user.module) FreeLibrary(user.module);
    printf("wow64font: done, %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
