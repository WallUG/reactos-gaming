/* i386 WoW64 check of the USER services whose arguments carry a
   UNICODE_STRING, an OBJECT_ATTRIBUTES or a list with handles: display devices
   and modes, the clipboard, desktops and window stations, class data, window
   properties and the keyboard layout name. The same source builds for amd64 as
   the native reference. */
#include <windows.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int failures;
static int rendered;
static HWND window;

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

/* A service without its thunk raises an exception that nobody continues: count
   it as one failure and go on with the next group */
static jmp_buf next_group;

static LONG CALLBACK veh(EXCEPTION_POINTERS *ep)
{
    if (!(ep->ExceptionRecord->ExceptionCode & 0x80000000)) return EXCEPTION_CONTINUE_SEARCH;
    check(0, "exception %08lx", ep->ExceptionRecord->ExceptionCode);
    longjmp(next_group, 1);
}

static void test_display(void)
{
    struct { DEVMODEW mode; WCHAR guard[8]; } full;
    DISPLAY_DEVICEW device;
    DISPLAY_DEVICEA device_a;
    DEVMODEW mode;
    DEVMODEA mode_a;
    WCHAR name[32];
    LONG change;
    DWORD count, wrong = 0, current_found = 0;
    BOOL ret;

    memset(&device, 0, sizeof(device));
    device.cb = sizeof(device);
    ret = EnumDisplayDevicesW(NULL, 0, &device, 0);
    check(ret && (device.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) && !wcsncmp(device.DeviceName, L"\\\\.\\DISPLAY", 11),
          "EnumDisplayDevicesW %d '%ls' '%ls' flags %lx", ret, device.DeviceName, device.DeviceString, device.StateFlags);
    lstrcpynW(name, device.DeviceName, 32);

    memset(&device_a, 0, sizeof(device_a));
    device_a.cb = sizeof(device_a);
    ret = EnumDisplayDevicesA(NULL, 0, &device_a, 0);
    check(ret && device_a.DeviceName[4] == 'D', "EnumDisplayDevicesA %d '%s'", ret, device_a.DeviceName);

    memset(&device, 0, sizeof(device));
    device.cb = sizeof(device);
    ret = EnumDisplayDevicesW(name, 0, &device, 0);
    printf("info monitor of %ls: %d '%ls' '%ls'\n", name, ret, device.DeviceName, device.DeviceString);
    check(!EnumDisplayDevicesW(NULL, 1000, &device, 0), "EnumDisplayDevicesW past the last device");

    memset(&full, 0x5a, sizeof(full));
    memset(&full.mode, 0, sizeof(full.mode));
    full.mode.dmSize = sizeof(full.mode);
    ret = EnumDisplaySettingsW(NULL, ENUM_CURRENT_SETTINGS, &full.mode);
    check(ret && (int)full.mode.dmPelsWidth == GetSystemMetrics(SM_CXSCREEN) && (int)full.mode.dmPelsHeight == GetSystemMetrics(SM_CYSCREEN),
          "current mode %d %lux%lux%lu", ret, full.mode.dmPelsWidth, full.mode.dmPelsHeight, full.mode.dmBitsPerPel);
    check(full.guard[0] == 0x5a5a && full.guard[7] == 0x5a5a, "nothing written past DEVMODEW");

    memset(&mode, 0, sizeof(mode));
    mode.dmSize = sizeof(mode);
    ret = EnumDisplaySettingsExW(name, ENUM_REGISTRY_SETTINGS, &mode, 0);
    check(ret && mode.dmPelsWidth, "registry mode of %ls %d %lux%lu", name, ret, mode.dmPelsWidth, mode.dmPelsHeight);

    for (count = 0; count < 5000; count++)
    {
        memset(&mode, 0, sizeof(mode));
        mode.dmSize = sizeof(mode);
        if (!EnumDisplaySettingsW(name, count, &mode)) break;
        if (mode.dmPelsWidth < 320 || mode.dmPelsHeight < 200 || !mode.dmBitsPerPel) wrong++;
        if (mode.dmPelsWidth == full.mode.dmPelsWidth && mode.dmPelsHeight == full.mode.dmPelsHeight) current_found = 1;
    }
    check(count && count < 5000 && !wrong && current_found, "%lu modes, %lu wrong, current listed %lu", count, wrong, current_found);

    memset(&mode_a, 0, sizeof(mode_a));
    mode_a.dmSize = sizeof(mode_a);
    ret = EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &mode_a);
    check(ret && mode_a.dmPelsWidth == full.mode.dmPelsWidth, "EnumDisplaySettingsA %d %lux%lu", ret, mode_a.dmPelsWidth, mode_a.dmPelsHeight);

    full.mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
    change = ChangeDisplaySettingsExW(name, &full.mode, NULL, CDS_TEST, NULL);
    check(change == DISP_CHANGE_SUCCESSFUL, "CDS_TEST of the current mode %ld", change);
    check(!EnumDisplaySettingsW(L"\\\\.\\NOTADISPLAY", ENUM_CURRENT_SETTINGS, &mode), "mode of a device that does not exist");
}

static HGLOBAL global_text(const WCHAR *text)
{
    SIZE_T size = (wcslen(text) + 1) * sizeof(WCHAR);
    HGLOBAL handle = GlobalAlloc(GMEM_MOVEABLE, size);

    memcpy(GlobalLock(handle), text, size);
    GlobalUnlock(handle);
    return handle;
}

static void test_clipboard(void)
{
    static const WCHAR text[] = L"texto de 32 y 64 bits \x20ac";
    UINT custom = RegisterClipboardFormatW(L"wow64usr format"), format, formats = 0;
    HGLOBAL data;
    HBITMAP bitmap;
    BITMAP info;
    WCHAR *str;
    char *ansi;
    ULONG *numbers;
    BOOL ret;

    SetLastError(0xdeadbeef);
    data = GetClipboardData(CF_UNICODETEXT);
    check(!data && GetLastError() == ERROR_CLIPBOARD_NOT_OPEN, "GetClipboardData without OpenClipboard %p %lu", data, GetLastError());

    ret = OpenClipboard(window) && EmptyClipboard();
    check(ret, "OpenClipboard and EmptyClipboard");
    data = SetClipboardData(CF_UNICODETEXT, global_text(text));
    check(data != NULL, "SetClipboardData CF_UNICODETEXT %p", data);

    data = GlobalAlloc(GMEM_MOVEABLE, 3 * sizeof(*numbers));
    numbers = GlobalLock(data);
    numbers[0] = 0x11111111; numbers[1] = 0x80000001; numbers[2] = 0xfffffffe;
    GlobalUnlock(data);
    data = SetClipboardData(custom, data);
    check(data != NULL, "SetClipboardData custom %x %p", custom, data);

    bitmap = CreateBitmap(21, 13, 1, 1, NULL);
    data = SetClipboardData(CF_BITMAP, bitmap);
    check(data == bitmap, "SetClipboardData CF_BITMAP %p %p", data, bitmap);

    data = SetClipboardData(CF_DSPTEXT, NULL);
    check(data == NULL, "SetClipboardData delayed %p", data);
    CloseClipboard();

    ret = OpenClipboard(window);
    check(ret && IsClipboardFormatAvailable(CF_UNICODETEXT) && IsClipboardFormatAvailable(CF_TEXT) && IsClipboardFormatAvailable(custom),
          "formats available");
    for (format = 0; (format = EnumClipboardFormats(format)) != 0; ) formats++;
    check(formats >= 4 && formats == (UINT)CountClipboardFormats(), "%u formats, counted %d", formats, CountClipboardFormats());

    data = GetClipboardData(CF_UNICODETEXT);
    str = data ? GlobalLock(data) : NULL;
    check(str && !wcscmp(str, text), "GetClipboardData CF_UNICODETEXT %p '%ls'", data, str ? str : L"");
    if (str) GlobalUnlock(data);

    data = GetClipboardData(CF_TEXT);
    ansi = data ? GlobalLock(data) : NULL;
    check(ansi && !strncmp(ansi, "texto de 32 y 64 bits ", 22), "GetClipboardData CF_TEXT %p '%s'", data, ansi ? ansi : "");
    if (ansi) GlobalUnlock(data);

    data = GetClipboardData(custom);
    numbers = data ? GlobalLock(data) : NULL;
    check(numbers && numbers[0] == 0x11111111 && numbers[1] == 0x80000001 && numbers[2] == 0xfffffffe,
          "GetClipboardData custom %p", data);
    if (numbers) GlobalUnlock(data);

    data = GetClipboardData(CF_BITMAP);
    memset(&info, 0, sizeof(info));
    ret = GetObjectW(data, sizeof(info), &info);
    check(ret && info.bmWidth == 21 && info.bmHeight == 13, "GetClipboardData CF_BITMAP %p %ldx%ld", data, info.bmWidth, info.bmHeight);

    data = GetClipboardData(CF_DSPTEXT);
    ansi = data ? GlobalLock(data) : NULL;
    check(rendered == 1 && ansi && !strcmp(ansi, "later"), "delayed format rendered %d %p '%s'", rendered, data, ansi ? ansi : "");
    if (ansi) GlobalUnlock(data);

    data = GetClipboardData(CF_WAVE);
    check(!data, "GetClipboardData of a format that is not there %p", data);
    CloseClipboard();
}

static BOOL CALLBACK find_name(LPWSTR name, LPARAM param)
{
    const WCHAR **wanted = (const WCHAR **)param;

    if (*wanted && !lstrcmpiW(name, *wanted)) *wanted = NULL;
    return TRUE;
}

static void test_desktops(void)
{
    static const WCHAR name[] = L"wow64usr desktop";
    BYTE sd_buffer[SECURITY_DESCRIPTOR_MIN_LENGTH];
    SECURITY_DESCRIPTOR *sd = (SECURITY_DESCRIPTOR *)sd_buffer;
    SECURITY_ATTRIBUTES attributes = { sizeof(attributes), sd, TRUE };
    const WCHAR *wanted = name;
    HDESK desktop, second;
    HWINSTA station, current = GetProcessWindowStation();
    WCHAR object_name[64];
    DWORD length = 0, flags = 0;
    BOOL ret;

    InitializeSecurityDescriptor(sd, SECURITY_DESCRIPTOR_REVISION);
    SetSecurityDescriptorDacl(sd, TRUE, NULL, FALSE);
    desktop = CreateDesktopW(name, NULL, NULL, 0, GENERIC_ALL, &attributes);
    check(desktop != NULL, "CreateDesktopW %p error %lu", desktop, GetLastError());
    ret = GetUserObjectInformationW(desktop, UOI_NAME, object_name, sizeof(object_name), &length);
    check(ret && !lstrcmpiW(object_name, name), "name of the desktop %d '%ls'", ret, ret ? object_name : L"");
    ret = GetHandleInformation(desktop, &flags);
    check(ret && (flags & HANDLE_FLAG_INHERIT), "the handle can be inherited %d %lx", ret, flags);

    second = OpenDesktopW(name, 0, FALSE, GENERIC_ALL);
    check(second != NULL && second != desktop, "OpenDesktopW %p error %lu", second, GetLastError());
    ret = EnumDesktopsW(current, find_name, (LPARAM)&wanted);
    check(ret && !wanted, "EnumDesktopsW finds it %d", ret);
    if (second) CloseDesktop(second);
    ret = CloseDesktop(desktop);
    check(ret, "CloseDesktop");
    desktop = OpenDesktopW(L"wow64usr not there", 0, FALSE, GENERIC_ALL);
    check(!desktop, "OpenDesktopW of a desktop that does not exist %p", desktop);

    ret = GetUserObjectInformationW(current, UOI_NAME, object_name, sizeof(object_name), &length);
    station = OpenWindowStationW(ret ? object_name : L"WinSta0", FALSE, WINSTA_ENUMDESKTOPS | WINSTA_READATTRIBUTES);
    check(station != NULL, "OpenWindowStationW %ls %p error %lu", ret ? object_name : L"WinSta0", station, GetLastError());
    if (station) CloseWindowStation(station);
    station = CreateWindowStationW(L"wow64usr station", 0, GENERIC_ALL, &attributes);
    ret = station && GetUserObjectInformationW(station, UOI_NAME, object_name, sizeof(object_name), &length);
    check(ret && !lstrcmpiW(object_name, L"wow64usr station"), "CreateWindowStationW %p '%ls' error %lu",
          station, ret ? object_name : L"", GetLastError());
    if (station) CloseWindowStation(station);
}

static int properties, atoms, numbers_seen;

static BOOL CALLBACK property(HWND hwnd, LPWSTR name, HANDLE data, ULONG_PTR param)
{
    if (hwnd != window || param != 0x1234) return FALSE;
    if (IS_INTRESOURCE(name)) atoms += (data == (HANDLE)0x77);
    else if (!lstrcmpiW(name, L"wow64usr one")) numbers_seen += (data == (HANDLE)0x11);
    else if (!lstrcmpiW(name, L"wow64usr two")) numbers_seen += (data == LongToHandle(-2));
    properties++;
    return TRUE;
}

static void test_class(void)
{
    WNDCLASSEXW info = { sizeof(info) };
    HBRUSH brush = GetStockObject(BLACK_BRUSH);
    ULONG_PTR old;
    int ret;

    old = SetClassLongW(window, GCL_STYLE, GetClassLongW(window, GCL_STYLE) | CS_DBLCLKS);
    check(!(old & CS_DBLCLKS) && (GetClassLongW(window, GCL_STYLE) & CS_DBLCLKS), "SetClassLongW GCL_STYLE %lx", (ULONG)old);
    old = SetClassLongW(window, GCL_CBWNDEXTRA, 24);
    check(GetClassLongW(window, GCL_CBWNDEXTRA) == 24, "SetClassLongW GCL_CBWNDEXTRA %lu", (ULONG)old);
    SetClassLongPtrW(window, GCLP_HBRBACKGROUND, (LONG_PTR)brush);
    check((HBRUSH)GetClassLongPtrW(window, GCLP_HBRBACKGROUND) == brush, "SetClassLongPtrW GCLP_HBRBACKGROUND");

    SetClassLongPtrW(window, GCLP_MENUNAME, (LONG_PTR)L"wow64usr menu");
    ret = GetClassInfoExW(GetModuleHandleW(NULL), L"wow64usr", &info);
    check(ret && !IS_INTRESOURCE(info.lpszMenuName) && !wcscmp(info.lpszMenuName, L"wow64usr menu"),
          "SetClassLongPtrW GCLP_MENUNAME, a string: %d '%ls'", ret,
          ret && !IS_INTRESOURCE(info.lpszMenuName) ? info.lpszMenuName : L"");
    SetClassLongPtrA(window, GCLP_MENUNAME, (LONG_PTR)"wow64usr ansi");
    ret = GetClassInfoExW(GetModuleHandleW(NULL), L"wow64usr", &info);
    check(ret && !IS_INTRESOURCE(info.lpszMenuName) && !wcscmp(info.lpszMenuName, L"wow64usr ansi"),
          "SetClassLongPtrA GCLP_MENUNAME, a string: %d '%ls'", ret,
          ret && !IS_INTRESOURCE(info.lpszMenuName) ? info.lpszMenuName : L"");
    SetClassLongPtrW(window, GCLP_MENUNAME, (LONG_PTR)MAKEINTRESOURCEW(55));
    ret = GetClassInfoExW(GetModuleHandleW(NULL), L"wow64usr", &info);
    check(ret && info.lpszMenuName == MAKEINTRESOURCEW(55), "SetClassLongPtrW GCLP_MENUNAME, a number: %d %p", ret, info.lpszMenuName);
}

static void test_properties(void)
{
    ATOM atom = GlobalAddAtomW(L"wow64usr atom");
    WCHAR layout[KL_NAMELENGTH + 4];
    char layout_a[KL_NAMELENGTH + 4];
    int ret;

    SetPropW(window, L"wow64usr one", (HANDLE)0x11);
    SetPropW(window, L"wow64usr two", LongToHandle(-2));
    SetPropW(window, (LPCWSTR)(ULONG_PTR)atom, (HANDLE)0x77);
    ret = EnumPropsExW(window, property, 0x1234);
    check(ret != -1 && numbers_seen == 2 && properties >= 3, "EnumPropsExW %d, %d properties, %d by name, %d by atom",
          ret, properties, numbers_seen, atoms);
    RemovePropW(window, L"wow64usr one");
    RemovePropW(window, L"wow64usr two");
    RemovePropW(window, (LPCWSTR)(ULONG_PTR)atom);
    GlobalDeleteAtom(atom);

    memset(layout, 0x5a, sizeof(layout));
    ret = GetKeyboardLayoutNameW(layout);
    check(ret && wcslen(layout) == 8 && wcstoul(layout, NULL, 16) && layout[KL_NAMELENGTH] == 0x5a5a,
          "GetKeyboardLayoutNameW %d '%.8ls'", ret, layout);
    ret = GetKeyboardLayoutNameA(layout_a);
    check(ret && strlen(layout_a) == 8, "GetKeyboardLayoutNameA %d '%.8s'", ret, layout_a);
}

static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_RENDERFORMAT && wp == CF_DSPTEXT)
    {
        HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, 6);

        memcpy(GlobalLock(data), "later", 6);
        GlobalUnlock(data);
        SetClipboardData(CF_DSPTEXT, data);
        rendered++;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int main(void)
{
    WNDCLASSW wc = { 0 };

    setvbuf(stdout, NULL, _IONBF, 0);
    printf("wow64usr: start (sizeof(void*)=%u)\n", (unsigned)sizeof(void *));
    AddVectoredExceptionHandler(1, veh);

    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"wow64usr";
    RegisterClassW(&wc);
    window = CreateWindowExW(0, L"wow64usr", L"wow64usr", WS_OVERLAPPEDWINDOW, 10, 10, 200, 100, NULL, NULL, wc.hInstance, NULL);
    check(window != NULL, "CreateWindowExW %p", window);

    if (!setjmp(next_group)) test_display();
    if (!setjmp(next_group)) test_clipboard();
    CloseClipboard();
    if (!setjmp(next_group)) test_desktops();
    if (!setjmp(next_group)) test_class();
    if (!setjmp(next_group)) test_properties();

    DestroyWindow(window);
    printf("wow64usr: done, %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
