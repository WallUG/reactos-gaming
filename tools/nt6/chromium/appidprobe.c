#define _WIN32_WINNT 0x0A00
#define COBJMACROS
#include <windows.h>
#include <propsys.h>
#include <shobjidl.h>
#include <stdio.h>

typedef HRESULT (WINAPI *PSET)(PCWSTR);
typedef HRESULT (WINAPI *PGET)(PWSTR *);
typedef HRESULT (WINAPI *PSTORE)(HWND, REFIID, void **);

static const PROPERTYKEY KeyAppId = { { 0x9F4C2855, 0x9F79, 0x4B39, { 0xA8, 0xD0, 0xE1, 0xD4, 0x2D, 0xE1, 0xD5, 0xF3 } }, 5 };
static const IID IidPropertyStore = { 0x886d8eeb, 0x8cf2, 0x4446, { 0x8d, 0x02, 0xcd, 0xba, 0x1d, 0xbd, 0xcf, 0x99 } };

static void out(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    OutputDebugStringA(buf);
    fputs(buf, stdout);
}

int main(void)
{
    HMODULE shell = LoadLibraryA("shell32.dll");
    PSET set = (PSET)GetProcAddress(shell, "SetCurrentProcessExplicitAppUserModelID");
    PGET get = (PGET)GetProcAddress(shell, "GetCurrentProcessExplicitAppUserModelID");
    PSTORE store = (PSTORE)GetProcAddress(shell, "SHGetPropertyStoreForWindow");
    WCHAR longid[200];
    PWSTR id = NULL;
    IPropertyStore *ps1 = NULL, *ps2 = NULL;
    PROPVARIANT pv;
    HWND hwnd;
    HRESULT hr;

    out("APPIDPROBE exports set=%d get=%d store=%d\n", set != NULL, get != NULL, store != NULL);
    if (!set || !get || !store)
        return 1;
    CoInitialize(NULL);

    hr = get(&id);
    out("APPIDPROBE get_sin_fijar=0x%08lx\n", hr);
    out("APPIDPROBE set=0x%08lx\n", set(L"ReactOS.Prueba.AppId"));
    hr = get(&id);
    out("APPIDPROBE get=0x%08lx igual=%d\n", hr, SUCCEEDED(hr) && !lstrcmpW(id, L"ReactOS.Prueba.AppId"));
    CoTaskMemFree(id);
    for (int i = 0; i < 199; i++) longid[i] = L'a';
    longid[199] = 0;
    out("APPIDPROBE set_largo=0x%08lx\n", set(longid));

    hwnd = CreateWindowExW(0, L"STATIC", L"prueba", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, NULL, NULL, NULL, NULL);
    hr = store(hwnd, &IidPropertyStore, (void **)&ps1);
    out("APPIDPROBE store1=0x%08lx\n", hr);
    if (SUCCEEDED(hr))
    {
        PropVariantInit(&pv);
        pv.vt = VT_LPWSTR;
        pv.pwszVal = L"ReactOS.Ventana";
        out("APPIDPROBE SetValue=0x%08lx Commit=0x%08lx\n", IPropertyStore_SetValue(ps1, &KeyAppId, &pv), IPropertyStore_Commit(ps1));
        IPropertyStore_Release(ps1);
        hr = store(hwnd, &IidPropertyStore, (void **)&ps2);
        PropVariantInit(&pv);
        if (SUCCEEDED(hr) && SUCCEEDED(IPropertyStore_GetValue(ps2, &KeyAppId, &pv)))
            out("APPIDPROBE store2 vt=%u igual=%d\n", pv.vt, pv.vt == VT_LPWSTR && !lstrcmpW(pv.pwszVal, L"ReactOS.Ventana"));
        else
            out("APPIDPROBE store2=0x%08lx sin valor\n", hr);
        PropVariantClear(&pv);
        if (ps2)
            IPropertyStore_Release(ps2);
    }
    out("APPIDPROBE store_hwnd_invalida=0x%08lx\n", store((HWND)0x1234, &IidPropertyStore, (void **)&ps1));
    DestroyWindow(hwnd);
    out("APPIDPROBE fin\n");
    return 0;
}
