/*
 * COPYRIGHT:            See COPYING in the top level directory
 * PROJECT:              ReactOS kernel
 * FILE:                 lib/opengl32/icdload.c
 * PURPOSE:              OpenGL32 lib, ICD dll loader
 */

#include "opengl32.h"

#include <winreg.h>

WINE_DEFAULT_DEBUG_CHANNEL(opengl32);

/* based off https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/gallium/frontends/wgl/gldrv.h */
typedef struct
{
    ULONG Version;                    /*!< Driver interface version */
    ULONG DriverVersion;              /*!< Driver version */
    WCHAR DriverName[MAX_PATH + 1];   /*!< Driver name */
} Drv_Opengl_Info, *pDrv_Opengl_Info;

#ifndef OPENGL_GETINFO_DRVNAME
#define OPENGL_GETINFO_DRVNAME 0
#endif

typedef ULONG OGL_D3DKMT_HANDLE;

typedef struct _OGL_D3DKMT_OPENADAPTERFROMHDC
{
    HDC hDc;
    OGL_D3DKMT_HANDLE hAdapter;
    LUID AdapterLuid;
    ULONG VidPnSourceId;
} OGL_D3DKMT_OPENADAPTERFROMHDC;

typedef struct _OGL_D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME
{
    WCHAR DeviceName[32];
    OGL_D3DKMT_HANDLE hAdapter;
    LUID AdapterLuid;
    ULONG VidPnSourceId;
} OGL_D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME;

typedef struct _OGL_D3DKMT_QUERYADAPTERINFO
{
    OGL_D3DKMT_HANDLE hAdapter;
    ULONG Type;
    VOID *pPrivateDriverData;
    ULONG PrivateDriverDataSize;
} OGL_D3DKMT_QUERYADAPTERINFO;

typedef struct _OGL_D3DKMT_CLOSEADAPTER
{
    OGL_D3DKMT_HANDLE hAdapter;
} OGL_D3DKMT_CLOSEADAPTER;

typedef struct _OGL_D3DKMT_OPENGLINFO
{
    WCHAR UmdOpenGlIcdFileName[MAX_PATH];
    ULONG Version;
    ULONG Flags;
} OGL_D3DKMT_OPENGLINFO;

#define OGL_KMTQAITYPE_UMOPENGLINFO 2

static BOOL IntShouldSkipSoftwareMesa(void)
{
    WCHAR exePath[MAX_PATH];
    const WCHAR *baseName;
    DWORD len;

    if (GetEnvironmentVariableW(L"NT6_FORCE_MESA", NULL, 0) > 0)
        return FALSE;

    len = GetModuleFileNameW(NULL, exePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH)
        return FALSE;

    baseName = wcsrchr(exePath, L'\\');
    baseName = baseName ? (baseName + 1) : exePath;

    /* Chromium browsers use ANGLE -> D3D11 -> wined3d -> OpenGL; putting
     * software LLVMpipe underneath causes multi-second freezes and blank
     * pages, whereas Chromium's native Skia CPU compositor runs directly
     * on framebuf.dll at full speed. Real HW ICDs (e.g. nvoglv32.dll) are
     * still loaded above before this fallback is ever reached. */
    if (!_wcsicmp(baseName, L"chrome.exe") ||
        !_wcsicmp(baseName, L"chromium.exe") ||
        !_wcsicmp(baseName, L"msedge.exe") ||
        !_wcsicmp(baseName, L"brave.exe"))
    {
        return TRUE;
    }

    return FALSE;
}

static BOOL IntQueryWddmOpenGlInfo(HDC hdc, pDrv_Opengl_Info pInfo, PULONG pFlags)
{
    typedef LONG (WINAPI *PFN_OPEN_HDC)(OGL_D3DKMT_OPENADAPTERFROMHDC *);
    typedef LONG (WINAPI *PFN_OPEN_GDI)(OGL_D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME *);
    typedef LONG (WINAPI *PFN_QUERY)(const OGL_D3DKMT_QUERYADAPTERINFO *);
    typedef LONG (WINAPI *PFN_CLOSE)(const OGL_D3DKMT_CLOSEADAPTER *);

    HMODULE hGdi32;
    PFN_OPEN_HDC pfnOpenHdc;
    PFN_OPEN_GDI pfnOpenGdi;
    PFN_QUERY pfnQuery;
    PFN_CLOSE pfnClose;
    OGL_D3DKMT_HANDLE hAdapter = 0;
    OGL_D3DKMT_QUERYADAPTERINFO Query;
    OGL_D3DKMT_OPENGLINFO OglInfo;
    OGL_D3DKMT_CLOSEADAPTER Close;
    LONG Status;

    hGdi32 = GetModuleHandleW(L"gdi32.dll");
    if (!hGdi32)
        return FALSE;

    pfnOpenHdc = (PFN_OPEN_HDC)GetProcAddress(hGdi32, "D3DKMTOpenAdapterFromHdc");
    pfnOpenGdi = (PFN_OPEN_GDI)GetProcAddress(hGdi32, "D3DKMTOpenAdapterFromGdiDisplayName");
    pfnQuery = (PFN_QUERY)GetProcAddress(hGdi32, "D3DKMTQueryAdapterInfo");
    pfnClose = (PFN_CLOSE)GetProcAddress(hGdi32, "D3DKMTCloseAdapter");
    if (!pfnQuery || !pfnClose || (!pfnOpenHdc && !pfnOpenGdi))
        return FALSE;

    if (pfnOpenHdc && hdc)
    {
        OGL_D3DKMT_OPENADAPTERFROMHDC OpenHdc;
        memset(&OpenHdc, 0, sizeof(OpenHdc));
        OpenHdc.hDc = hdc;
        Status = pfnOpenHdc(&OpenHdc);
        if (Status >= 0)
            hAdapter = OpenHdc.hAdapter;
        else
            ERR("D3DKMTOpenAdapterFromHdc(%p) failed: 0x%lx\n", hdc, Status);
    }

    if (!hAdapter && pfnOpenGdi)
    {
        OGL_D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME OpenGdi;
        memset(&OpenGdi, 0, sizeof(OpenGdi));
        wcscpy(OpenGdi.DeviceName, L"\\\\.\\DISPLAY1");
        Status = pfnOpenGdi(&OpenGdi);
        if (Status >= 0)
            hAdapter = OpenGdi.hAdapter;
        else
            ERR("D3DKMTOpenAdapterFromGdiDisplayName failed: 0x%lx\n", Status);
    }

    if (!hAdapter)
        return FALSE;

    memset(&OglInfo, 0, sizeof(OglInfo));
    memset(&Query, 0, sizeof(Query));
    Query.hAdapter = hAdapter;
    Query.Type = OGL_KMTQAITYPE_UMOPENGLINFO;
    Query.pPrivateDriverData = &OglInfo;
    Query.PrivateDriverDataSize = sizeof(OglInfo);

    Status = pfnQuery(&Query);
    TRACE("WDDM OpenGL query: adapter=0x%lx status=0x%lx name=%S version=0x%lx flags=0x%lx (pid=%lu)\n",
          hAdapter, Status, OglInfo.UmdOpenGlIcdFileName, OglInfo.Version, OglInfo.Flags,
          GetCurrentProcessId());
    Close.hAdapter = hAdapter;
    pfnClose(&Close);

    if (Status < 0 || !OglInfo.UmdOpenGlIcdFileName[0])
        return FALSE;

    memset(pInfo, 0, sizeof(*pInfo));
    pInfo->Version = OglInfo.Version;
    pInfo->DriverVersion = OglInfo.Version;
    wcsncpy(pInfo->DriverName, OglInfo.UmdOpenGlIcdFileName, MAX_PATH - 1);
    if (pFlags)
        *pFlags = OglInfo.Flags;
    return TRUE;
}

typedef enum
{
    OGL_CD_NOT_QUERIED,
    OGL_CD_NONE,
    OGL_CD_ROSSWI,
    OGL_CD_CUSTOM_ICD
} CUSTOM_DRIVER_STATE;

static CRITICAL_SECTION icdload_cs = {NULL, -1, 0, 0, 0, 0};
static struct ICD_Data* ICD_Data_List = NULL;
static const WCHAR OpenGLDrivers_Key[] = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\OpenGLDrivers";
static const WCHAR CustomDrivers_Key[] = L"SOFTWARE\\ReactOS\\OpenGL";
static Drv_Opengl_Info CustomDrvInfo;
static CUSTOM_DRIVER_STATE CustomDriverState = OGL_CD_NOT_QUERIED;

static void APIENTRY wglSetCurrentValue(PVOID value)
{
    IntSetCurrentICDPrivate(value);
}

static PVOID APIENTRY wglGetCurrentValue()
{
    return IntGetCurrentICDPrivate();
}

static DHGLRC APIENTRY wglGetDHGLRC(struct wgl_context* context)
{
    return context ? context->dhglrc : NULL;
}

/* GDI entry points (win32k) */
extern INT APIENTRY GdiDescribePixelFormat(HDC hdc, INT ipfd, UINT cjpfd, PPIXELFORMATDESCRIPTOR ppfd);
extern BOOL APIENTRY GdiSetPixelFormat(HDC hdc, INT ipfd);
extern BOOL APIENTRY GdiSwapBuffers(HDC hdc);

/* Retrieves the ICD data (driver version + relevant DLL entry points) for a device context */
struct ICD_Data* IntGetIcdData(HDC hdc)
{
    int ret;
    DWORD dwInput, dwValueType, Version, DriverVersion, Flags;
    Drv_Opengl_Info DrvInfo;
    pDrv_Opengl_Info pDrvInfo;
    struct ICD_Data* data;
    HKEY OglKey = NULL;
    HKEY DrvKey, CustomKey;
    WCHAR DllName[MAX_PATH];
    BOOL IsWddmIcd = FALSE;
    BOOL (WINAPI *DrvValidateVersion)(DWORD);
    void (WINAPI *DrvSetCallbackProcs)(int nProcs, PROC* pProcs);

    /* The following code is ReactOS specific and allows us to easily load an arbitrary ICD:
     * It checks HKCU\Software\ReactOS\OpenGL for a custom ICD and will always load it
     * no matter what driver the DC is associated with. It can also force using the
     * built-in Software Implementation*/
    if(CustomDriverState == OGL_CD_NOT_QUERIED)
    {
        /* Only do this once so there's not any significant performance penalty */
        CustomDriverState = OGL_CD_NONE;
        memset(&CustomDrvInfo, 0, sizeof(Drv_Opengl_Info));

        ret = RegOpenKeyExW(HKEY_CURRENT_USER, CustomDrivers_Key, 0, KEY_READ, &CustomKey);
        if(ret != ERROR_SUCCESS)
            goto custom_end;

        dwInput = sizeof(CustomDrvInfo.DriverName);
        ret = RegQueryValueExW(CustomKey, L"", 0, &dwValueType, (LPBYTE)CustomDrvInfo.DriverName, &dwInput);
        RegCloseKey(CustomKey);

        if((ret != ERROR_SUCCESS) || (dwValueType != REG_SZ) || !wcslen(CustomDrvInfo.DriverName))
            goto custom_end;

        if(!_wcsicmp(CustomDrvInfo.DriverName, L"ReactOS Gaming Software Implementation"))
        {
            /* Always announce the fact that we're forcing ROSSWI */
            ERR("Forcing ReactOS Gaming Software Implementation\n");
            CustomDriverState = OGL_CD_ROSSWI;
            return NULL;
        }

        ret = RegOpenKeyExW(HKEY_LOCAL_MACHINE, OpenGLDrivers_Key, 0, KEY_READ, &OglKey);
        if(ret != ERROR_SUCCESS)
            goto custom_end;

        ret = RegOpenKeyExW(OglKey, CustomDrvInfo.DriverName, 0, KEY_READ, &OglKey);
        if(ret != ERROR_SUCCESS)
            goto custom_end;

        dwInput = sizeof(CustomDrvInfo.Version);
        ret = RegQueryValueExW(OglKey, L"Version", 0, &dwValueType, (LPBYTE)&CustomDrvInfo.Version, &dwInput);
        if((ret != ERROR_SUCCESS) || (dwValueType != REG_DWORD))
            goto custom_end;

        dwInput = sizeof(DriverVersion);
        ret = RegQueryValueExW(OglKey, L"DriverVersion", 0, &dwValueType, (LPBYTE)&CustomDrvInfo.DriverVersion, &dwInput);
        CustomDriverState = OGL_CD_CUSTOM_ICD;

        /* Always announce the fact that we're overriding the default driver */
        ERR("Overriding the default OGL ICD with %S\n", CustomDrvInfo.DriverName);

custom_end:
        if(OglKey)
            RegCloseKey(OglKey);
        RegCloseKey(CustomKey);
    }

    /* If there's a custom ICD or ROSSWI was requested use it, otherwise proceed as usual */
    if(CustomDriverState == OGL_CD_CUSTOM_ICD)
    {
        pDrvInfo = &CustomDrvInfo;
    }
    else if(CustomDriverState == OGL_CD_ROSSWI)
    {
        return NULL;
    }
    else
    {
        /* First, see if the driver supports XDDM OPENGL_GETINFO */
        dwInput = OPENGL_GETINFO;
        ret = ExtEscape(hdc, QUERYESCSUPPORT, sizeof(DWORD), (LPCSTR)&dwInput, 0, NULL);

        if (ret > 0)
        {
            /* Query for the ICD DLL name and version */
            dwInput = OPENGL_GETINFO_DRVNAME;
            ret = ExtEscape(hdc, OPENGL_GETINFO, sizeof(DWORD), (LPCSTR)&dwInput, sizeof(DrvInfo), (LPSTR)&DrvInfo);

            if (ret <= 0)
            {
                ERR("Driver claims to support OPENGL_GETINFO escape code, but doesn't. ret: %X\n", ret);
                return NULL;
            }

            pDrvInfo = &DrvInfo;
        }
        else if (IntQueryWddmOpenGlInfo(hdc, &DrvInfo, &Flags))
        {
            IsWddmIcd = TRUE;
            pDrvInfo = &DrvInfo;
        }
        else if (!IntShouldSkipSoftwareMesa() &&
                 SearchPathW(NULL, L"mesa_llvmpipe.dll", NULL, 0, NULL, NULL) > 0)
        {
            /* Software fallback ICD (Mesa3D LLVMpipe): only used when neither
             * an XDDM nor a WDDM hardware driver (e.g. nvoglv32.dll) is active.
             * Force GALLIUM_DRIVER=llvmpipe unless already set so Mesa skips
             * Zink/Vulkan probing and never falls back to slow softpipe. */
            if (GetEnvironmentVariableW(L"GALLIUM_DRIVER", NULL, 0) == 0)
            {
                SetEnvironmentVariableW(L"GALLIUM_DRIVER", L"llvmpipe");
            }
            ZeroMemory(&DrvInfo, sizeof(DrvInfo));
            DrvInfo.Version = 2;
            DrvInfo.DriverVersion = 1;
            wcscpy(DrvInfo.DriverName, L"mesa_llvmpipe.dll");
            Flags = 0;
            IsWddmIcd = TRUE;
            pDrvInfo = &DrvInfo;
        }
        else
        {
            /* Driver doesn't support opengl */
            return NULL;
        }
    }

    /* Protect the list while we are loading*/
    EnterCriticalSection(&icdload_cs);

    /* Search for it in the list of already loaded modules */
    data = ICD_Data_List;
    while(data)
    {
        if(!_wcsicmp(data->DriverName, pDrvInfo->DriverName))
        {
            /* Found it */
            TRACE("Found already loaded %p.\n", data);
            LeaveCriticalSection(&icdload_cs);
            return data;
        }
        data = data->next;
    }

    if (IsWddmIcd)
    {
        wcsncpy(DllName, pDrvInfo->DriverName, MAX_PATH - 1);
        DllName[MAX_PATH - 1] = L'\0';
        Version = pDrvInfo->Version;
        DriverVersion = pDrvInfo->DriverVersion;
        ERR("Loading WDDM OpenGL ICD: %S (Version 0x%lx, Flags 0x%lx, pid=%lu)\n",
            DllName, Version, Flags, GetCurrentProcessId());
    }
    else
    {
    /* It was still not loaded, look for it in the registry */
    ret = RegOpenKeyExW(HKEY_LOCAL_MACHINE, OpenGLDrivers_Key, 0, KEY_READ, &OglKey);
    if(ret != ERROR_SUCCESS)
    {
        ERR("Failed to open the OpenGLDrivers key.\n");
        goto end;
    }
    ret = RegOpenKeyExW(OglKey, pDrvInfo->DriverName, 0, KEY_READ, &DrvKey);
    if(ret != ERROR_SUCCESS)
    {
        /* Some driver installer just provide the DLL name, like the Matrox G400 */
        TRACE("No driver subkey for %S, trying to get DLL name directly.\n", pDrvInfo->DriverName);
        dwInput = sizeof(DllName);
        ret = RegQueryValueExW(OglKey, pDrvInfo->DriverName, 0, &dwValueType, (LPBYTE)DllName, &dwInput);
        if((ret != ERROR_SUCCESS) || (dwValueType != REG_SZ))
        {
            ERR("Unable to get ICD DLL name!\n");
            RegCloseKey(OglKey);
            goto end;
        }
        Version = DriverVersion = Flags = 0;
        TRACE("DLL name is %S.\n", DllName);
    }
    else
    {
        /* The driver have a subkey for the ICD */
        TRACE("Querying details from registry for %S.\n", pDrvInfo->DriverName);
        dwInput = sizeof(DllName);
        ret = RegQueryValueExW(DrvKey, L"Dll", 0, &dwValueType, (LPBYTE)DllName, &dwInput);
        if((ret != ERROR_SUCCESS) || (dwValueType != REG_SZ))
        {
            ERR("Unable to get ICD DLL name!.\n");
            RegCloseKey(DrvKey);
            RegCloseKey(OglKey);
            goto end;
        }

        dwInput = sizeof(Version);
        ret = RegQueryValueExW(DrvKey, L"Version", 0, &dwValueType, (LPBYTE)&Version, &dwInput);
        if((ret != ERROR_SUCCESS) || (dwValueType != REG_DWORD))
        {
            WARN("No version in driver subkey\n");
        }
        else if(Version != pDrvInfo->Version)
        {
            ERR("Version mismatch between registry (%lu) and display driver (%lu).\n", Version, pDrvInfo->Version);
            RegCloseKey(DrvKey);
            RegCloseKey(OglKey);
            goto end;
        }

        dwInput = sizeof(DriverVersion);
        ret = RegQueryValueExW(DrvKey, L"DriverVersion", 0, &dwValueType, (LPBYTE)&DriverVersion, &dwInput);
        if((ret != ERROR_SUCCESS) || (dwValueType != REG_DWORD))
        {
            WARN("No driver version in driver subkey\n");
        }
        else if(DriverVersion != pDrvInfo->DriverVersion)
        {
            ERR("Driver version mismatch between registry (%lu) and display driver (%lu).\n", DriverVersion, pDrvInfo->DriverVersion);
            RegCloseKey(DrvKey);
            RegCloseKey(OglKey);
            goto end;
        }

        dwInput = sizeof(Flags);
        ret = RegQueryValueExW(DrvKey, L"Flags", 0, &dwValueType, (LPBYTE)&Flags, &dwInput);
        if((ret != ERROR_SUCCESS) || (dwValueType != REG_DWORD))
        {
            WARN("No driver version in driver subkey\n");
            Flags = 0;
        }

        /* We're done */
        RegCloseKey(DrvKey);
        TRACE("DLL name is %S, Version %lx, DriverVersion %lx, Flags %lx.\n", DllName, Version, DriverVersion, Flags);
    }
    /* No need for this anymore */
    RegCloseKey(OglKey);
    }

    /* So far so good, allocate data */
    data = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(*data));
    if(!data)
    {
        ERR("Unable to allocate ICD data!\n");
        goto end;
    }

    /* Load the library */
    data->hModule = LoadLibraryW(DllName);
    if(!data->hModule)
    {
        ERR("Could not load the ICD DLL: %S.\n", DllName);
        HeapFree(GetProcessHeap(), 0, data);
        data = NULL;
        goto end;
    }

    /*
     * Validate version, if needed.
     * Some drivers (at least VBOX), initialize stuff upon this call.
     */
    DrvValidateVersion = (void*)GetProcAddress(data->hModule, "DrvValidateVersion");
    if(DrvValidateVersion)
    {
        if(!DrvValidateVersion(pDrvInfo->DriverVersion))
        {
            ERR("DrvValidateVersion failed!.\n");
            goto fail;
        }
    }

    /* Pass the callbacks */
    DrvSetCallbackProcs = (void*)GetProcAddress(data->hModule, "DrvSetCallbackProcs");
    if(DrvSetCallbackProcs)
    {
        PROC callbacks[] = {
            (PROC)wglSetCurrentValue,
            (PROC)wglGetCurrentValue,
            (PROC)wglGetDHGLRC};
        DrvSetCallbackProcs(ARRAYSIZE(callbacks), callbacks);
    }

    /* Get the DLL exports */
#define DRV_LOAD(x) do                                  \
{                                                       \
    data->x = (void*)GetProcAddress(data->hModule, #x); \
    if(!data->x) {                                      \
        ERR("%S lacks " #x "!\n", DllName);             \
        goto fail;                                      \
    }                                                   \
} while(0)
    DRV_LOAD(DrvCopyContext);
    DRV_LOAD(DrvCreateContext);
    DRV_LOAD(DrvCreateLayerContext);
    DRV_LOAD(DrvDeleteContext);
    DRV_LOAD(DrvDescribeLayerPlane);
    DRV_LOAD(DrvDescribePixelFormat);
    DRV_LOAD(DrvGetLayerPaletteEntries);
    DRV_LOAD(DrvGetProcAddress);
    DRV_LOAD(DrvReleaseContext);
    DRV_LOAD(DrvRealizeLayerPalette);
    DRV_LOAD(DrvSetContext);
    DRV_LOAD(DrvSetLayerPaletteEntries);
    DRV_LOAD(DrvSetPixelFormat);
    DRV_LOAD(DrvShareLists);
    DRV_LOAD(DrvSwapBuffers);
    DRV_LOAD(DrvSwapLayerBuffers);
#undef DRV_LOAD

    /* Let's see if GDI should handle this instead of the ICD DLL */
    // FIXME: maybe there is a better way
    if (GdiDescribePixelFormat(hdc, 0, 0, NULL) != 0)
    {
        /* GDI knows what to do with that. Override */
        TRACE("Forwarding WGL calls to win32k!\n");
        data->DrvDescribePixelFormat = GdiDescribePixelFormat;
        data->DrvSetPixelFormat = GdiSetPixelFormat;
        data->DrvSwapBuffers = GdiSwapBuffers;
    }

    /* Copy the DriverName */
    wcscpy(data->DriverName, pDrvInfo->DriverName);

    /* Push the list */
    data->next = ICD_Data_List;
    ICD_Data_List = data;

    TRACE("Returning %p.\n", data);
    TRACE("ICD driver %S (%S) successfully loaded.\n", pDrvInfo->DriverName, DllName);

end:
    /* Unlock and return */
    LeaveCriticalSection(&icdload_cs);
    return data;

fail:
    LeaveCriticalSection(&icdload_cs);
    FreeLibrary(data->hModule);
    HeapFree(GetProcessHeap(), 0, data);
    return NULL;
}

void IntDeleteAllICDs(void)
{
    struct ICD_Data* data;

    EnterCriticalSection(&icdload_cs);

    while (ICD_Data_List != NULL)
    {
        data = ICD_Data_List;
        ICD_Data_List = data->next;

        FreeLibrary(data->hModule);
        HeapFree(GetProcessHeap(), 0, data);
    }
}
