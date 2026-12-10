/* i386 WoW64 check of USER and GDI services whose 32-bit layouts differ or
   that only the 32-bit user32/gdi32 call: DC opening, window messages and
   searches, monitors, scroll bars, DIB sections, GetObject, drawing, fonts,
   palettes and icons. wow64gdi [ms]: keeps the window painted for that long. */
#include <windows.h>
#include <winternl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#define SIDE 64

static int failures;
static HDC scene_dc;
static HFONT font;
static HICON icon;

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

static BOOL CALLBACK monitor_proc(HMONITOR monitor, HDC hdc, LPRECT rect, LPARAM param)
{
    (void)monitor; (void)hdc; (void)rect;
    (*(int *)param)++;
    return TRUE;
}

static int CALLBACK family_proc(const LOGFONTA *lf, const TEXTMETRICA *tm, DWORD type, LPARAM param)
{
    (void)lf; (void)tm; (void)type;
    (*(int *)param)++;
    return 1;
}

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_PAINT)
    {
        static const char text[] = "wow64 gdi: DIB, Ellipse, Arc, AlphaBlend";
        PAINTSTRUCT ps;
        HGDIOBJ old;

        BeginPaint(hwnd, &ps);
        StretchBlt(ps.hdc, 10, 10, SIDE * 3, SIDE * 3, scene_dc, 0, 0, SIDE, SIDE, SRCCOPY);
        DrawIconEx(ps.hdc, 220, 10, icon, 32, 32, 0, NULL, DI_NORMAL);
        old = SelectObject(ps.hdc, font);
        TextOutA(ps.hdc, 10, 210, text, sizeof(text) - 1);
        SelectObject(ps.hdc, old);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (message == WM_TIMER)
    {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, message, wparam, lparam);
}

static HBITMAP make_dib(HDC hdc, int side, DWORD **bits)
{
    BITMAPINFO bmi;

    ZeroMemory(&bmi, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(bmi.bmiHeader);
    bmi.bmiHeader.biWidth = side;
    bmi.bmiHeader.biHeight = -side;   /* top-down */
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    *bits = NULL;
    return CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, (void **)bits, NULL, 0);
}

typedef HDC (WINAPI *OPEN_DC_W)(PUNICODE_STRING, DEVMODEW *, PUNICODE_STRING,
                                ULONG, BOOL, HANDLE, PVOID);

static void check_open_dc(void)
{
    HDC dc;
    HMODULE win32u;
    OPEN_DC_W open_dc;
    UNICODE_STRING device;
    HANDLE dhpdev = NULL;

    dc = CreateDCW(L"DISPLAY", NULL, NULL, NULL);
    check(dc != NULL, "CreateDCW DISPLAY -> %p", dc);
    if (dc)
    {
        check(GetDeviceCaps(dc, TECHNOLOGY) == DT_RASDISPLAY,
              "CreateDCW technology %d", GetDeviceCaps(dc, TECHNOLOGY));
        check(DeleteDC(dc), "DeleteDC CreateDCW");
    }

    /* gdi32 uses the static win32ksys stubs, so win32u need not be loaded yet. */
    win32u = LoadLibraryW(L"win32u.dll");
    check(win32u != NULL, "LoadLibrary win32u");
    if (!win32u) return;
    open_dc = (OPEN_DC_W)GetProcAddress(win32u, "NtGdiOpenDCW");
    check(open_dc != NULL, "NtGdiOpenDCW export");
    if (!open_dc)
    {
        FreeLibrary(win32u);
        return;
    }

    device.Buffer = L"DISPLAY";
    device.Length = sizeof(L"DISPLAY") - sizeof(WCHAR);
    device.MaximumLength = sizeof(L"DISPLAY");
    dc = open_dc(&device, NULL, NULL, 0, TRUE, NULL, &dhpdev);
    check(dc != NULL && dhpdev != NULL, "NtGdiOpenDCW DISPLAY -> %p dhpdev %p", dc, dhpdev);
    if (dc) check(DeleteDC(dc), "DeleteDC NtGdiOpenDCW");

    device.Buffer = (PWSTR)(ULONG_PTR)1;
    device.Length = sizeof(WCHAR);
    device.MaximumLength = sizeof(WCHAR);
    dc = open_dc(&device, NULL, NULL, 0, TRUE, NULL, NULL);
    check(dc == NULL, "NtGdiOpenDCW invalid buffer -> %p", dc);
    if (dc) DeleteDC(dc);
    FreeLibrary(win32u);
}

int main(int argc, char **argv)
{
    DWORD hold = argc > 1 ? (DWORD)atoi(argv[1]) : 0;
    HINSTANCE instance = GetModuleHandleA(NULL);
    WNDCLASSA wc;
    HWND hwnd, found;
    UINT message;
    HMONITOR monitor;
    MONITORINFO mi;
    POINT pt;
    int count, x;
    HDC screen;
    HBITMAP scene, alpha;
    DWORD *pixels, *alpha_pixels;
    DIBSECTION ds;
    BITMAP bm;
    HDC alpha_dc;
    HBRUSH brush;
    LOGBRUSH lb;
    HPEN pen, pen2, extpen;
    LOGPEN lp;
    BYTE penbuf[64];
    EXTLOGPEN *elp = (EXTLOGPEN *)penbuf;
    LOGFONTA lf;
    TEXTMETRICA tm;
    INT width;
    DWORD size;
    char face[LF_FACESIZE];
    HPALETTE palette;
    struct { WORD version, count; PALETTEENTRY entries[4]; } logpal;
    PALETTEENTRY entries[4];
    BLENDFUNCTION blend;
    MSG msg;
    BOOL red, ok;

    printf("wow64gdi: start\n");

    check_open_dc();

    message = RegisterWindowMessageA("wow64gdi-message");
    check(message >= 0xC000, "RegisterWindowMessage -> %04x", message);
    check(RegisterWindowMessageA("wow64gdi-message") == message, "RegisterWindowMessage again");

    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "Wow64Gdi";
    check(RegisterClassA(&wc) != 0, "RegisterClass");
    /* An error win32k sets must reach the 32-bit GetLastError */
    SetLastError(0);
    message = RegisterClassA(&wc);
    x = GetLastError();
    check(!message && x == ERROR_CLASS_ALREADY_EXISTS, "RegisterClass again: error %d", x);

    /* The scene the window shows, drawn into a DIB section */
    screen = GetDC(NULL);
    scene_dc = CreateCompatibleDC(screen);
    scene = make_dib(screen, SIDE, &pixels);
    check(scene && pixels, "CreateDIBSection -> %p bits %p", scene, pixels);
    if (!scene || !pixels) return 2;
    SelectObject(scene_dc, scene);
    pixels[0] = 0x00123456;   /* the 32-bit code writes the bits itself */

    /* Each call goes before the check: the arguments of check are evaluated in any order */
    count = GetObjectA(scene, sizeof(ds), &ds);
    check(count == sizeof(ds) && ds.dsBm.bmBits == pixels && ds.dsBmih.biWidth == SIDE &&
          ds.dsBm.bmBitsPixel == 32, "GetObject DIBSECTION %d: width %ld bits %p", count,
          ds.dsBmih.biWidth, ds.dsBm.bmBits);
    count = GetObjectA(scene, sizeof(bm), &bm);
    check(count == sizeof(bm) && bm.bmWidth == SIDE && bm.bmHeight == SIDE,
          "GetObject BITMAP %d: %ldx%ld", count, bm.bmWidth, bm.bmHeight);
    check(GetObjectA(scene, 0, NULL) == sizeof(BITMAP), "GetObject BITMAP size");

    PatBlt(scene_dc, 0, 0, SIDE, SIDE, WHITENESS);
    brush = CreateSolidBrush(RGB(0, 0, 255));
    count = GetObjectA(brush, sizeof(lb), &lb);
    check(count == sizeof(lb) && lb.lbStyle == BS_SOLID && lb.lbColor == RGB(0, 0, 255),
          "GetObject LOGBRUSH %d: %06lx", count, lb.lbColor);
    SelectObject(scene_dc, GetStockObject(NULL_PEN));
    SelectObject(scene_dc, brush);
    Ellipse(scene_dc, 16, 16, 48, 48);

    pen = CreatePen(PS_SOLID, 3, RGB(255, 0, 0));
    count = GetObjectA(pen, sizeof(lp), &lp);
    check(count == sizeof(lp) && lp.lopnWidth.x == 3 && lp.lopnColor == RGB(255, 0, 0),
          "GetObject LOGPEN %d: width %ld", count, lp.lopnWidth.x);
    SelectObject(scene_dc, pen);
    SelectObject(scene_dc, GetStockObject(NULL_BRUSH));
    Arc(scene_dc, 0, 0, SIDE, SIDE, SIDE, SIDE / 2, SIDE, SIDE / 2);

    /* A second pen, used and deselected in another DC */
    pen2 = CreatePen(PS_SOLID, 1, RGB(0, 0, 0));
    SelectObject(alpha_dc = CreateCompatibleDC(screen), pen2);
    MoveToEx(alpha_dc, 0, 0, NULL);
    LineTo(alpha_dc, 4, 4);
    SelectObject(alpha_dc, GetStockObject(BLACK_PEN));
    DeleteDC(alpha_dc);

    lb.lbStyle = BS_SOLID;
    lb.lbColor = RGB(0, 128, 0);
    lb.lbHatch = 0;
    extpen = ExtCreatePen(PS_GEOMETRIC | PS_DASH, 2, &lb, 0, NULL);
    count = GetObjectA(extpen, sizeof(penbuf), penbuf);
    check(count == (int)FIELD_OFFSET(EXTLOGPEN, elpStyleEntry) && elp->elpColor == RGB(0, 128, 0) &&
          elp->elpWidth == 2, "GetObject EXTLOGPEN %d: width %lu", count, elp->elpWidth);

    /* AlphaBlend of a red 50% square written by hand */
    alpha_dc = CreateCompatibleDC(screen);
    alpha = make_dib(screen, 16, &alpha_pixels);
    check(alpha && alpha_pixels, "CreateDIBSection 16x16");
    if (alpha_pixels)
        for (x = 0; x < 16 * 16; x++) alpha_pixels[x] = 0x00FF0000;
    SelectObject(alpha_dc, alpha);
    blend.BlendOp = AC_SRC_OVER;
    blend.BlendFlags = 0;
    blend.SourceConstantAlpha = 128;
    blend.AlphaFormat = 0;
    check(GdiAlphaBlend(scene_dc, 0, 0, 16, 16, alpha_dc, 0, 0, 16, 16, blend), "AlphaBlend");
    GdiFlush();

    check(pixels[32 * SIDE + 32] == 0x000000FF, "Ellipse center %06lx", pixels[32 * SIDE + 32]);
    for (red = FALSE, x = 0; x < 4; x++)
        if (pixels[32 * SIDE + x] == 0x00FF0000) red = TRUE;
    check(red, "Arc left edge %06lx", pixels[32 * SIDE + 1]);
    x = (pixels[4 * SIDE + 4] >> 8) & 0xFF;
    check(((pixels[4 * SIDE + 4] >> 16) & 0xFF) == 0xFF && x > 112 && x < 144, "AlphaBlend pixel %08lx",
          pixels[4 * SIDE + 4]);

    /* Fonts */
    ZeroMemory(&lf, sizeof(lf));
    lf.lfHeight = -16;
    lf.lfWeight = FW_BOLD;
    lstrcpyA(lf.lfFaceName, "Arial");
    font = CreateFontIndirectA(&lf);
    check(font != NULL, "CreateFontIndirect -> %p", font);
    ZeroMemory(&lf, sizeof(lf));
    count = GetObjectA(font, sizeof(lf), &lf);
    check(count == sizeof(lf) && lf.lfHeight == -16 && lf.lfWeight == FW_BOLD,
          "GetObject LOGFONT %d: %ld '%s'", count, lf.lfHeight, lf.lfFaceName);
    SelectObject(scene_dc, font);
    ok = GetTextMetricsA(scene_dc, &tm);
    check(ok && tm.tmHeight > 0, "GetTextMetrics height %ld", tm.tmHeight);
    width = 0;
    ok = GetCharWidth32A(scene_dc, 'W', 'W', &width);
    check(ok && width > 0, "GetCharWidth32 'W' %d", width);
    count = GetTextFaceA(scene_dc, sizeof(face), face);
    check(count > 0, "GetTextFace '%s'", face);
    size = GetFontData(scene_dc, 0, 0, NULL, 0);
    check(size != GDI_ERROR && size > 0, "GetFontData size %lu", size);
    count = 0;
    EnumFontFamiliesA(scene_dc, NULL, family_proc, (LPARAM)&count);
    check(count > 0, "EnumFontFamilies %d", count);
    SelectObject(scene_dc, GetStockObject(SYSTEM_FONT));

    /* Palettes */
    logpal.version = 0x300;
    logpal.count = 4;
    for (x = 0; x < 4; x++)
    {
        logpal.entries[x].peRed = (BYTE)(x * 10);
        logpal.entries[x].peGreen = (BYTE)(x * 20);
        logpal.entries[x].peBlue = (BYTE)(x * 30);
        logpal.entries[x].peFlags = 0;
    }
    palette = CreatePalette((LOGPALETTE *)&logpal);
    ZeroMemory(entries, sizeof(entries));
    count = palette ? (int)GetPaletteEntries(palette, 0, 4, entries) : 0;
    check(count == 4 && entries[3].peBlue == 90, "CreatePalette/GetPaletteEntries %d: blue %d",
          count, entries[3].peBlue);

    icon = LoadIconA(NULL, (LPCSTR)IDI_APPLICATION);
    check(icon && DrawIconEx(scene_dc, 0, 0, icon, 16, 16, 0, NULL, DI_NORMAL), "DrawIconEx");

    /* The window, the searches and the monitor it is on */
    hwnd = CreateWindowA("Wow64Gdi", "wow64 gdi", WS_OVERLAPPEDWINDOW | WS_VSCROLL | WS_VISIBLE,
                         120, 120, 440, 290, NULL, NULL, instance, NULL);
    check(hwnd != NULL, "CreateWindow -> %p", hwnd);
    if (!hwnd) return 3;
    found = FindWindowA("Wow64Gdi", "wow64 gdi");
    check(found == hwnd, "FindWindow -> %p", found);
    found = FindWindowExA(NULL, NULL, "Wow64Gdi", NULL);
    check(found == hwnd, "FindWindowEx -> %p", found);

    monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    mi.cbSize = sizeof(mi);
    ok = monitor && GetMonitorInfoA(monitor, &mi);
    check(ok && mi.rcMonitor.right > mi.rcMonitor.left,
          "MonitorFromWindow/GetMonitorInfo %ldx%ld", mi.rcMonitor.right - mi.rcMonitor.left,
          mi.rcMonitor.bottom - mi.rcMonitor.top);
    pt.x = 10;
    pt.y = 10;
    check(MonitorFromPoint(pt, MONITOR_DEFAULTTONULL) == monitor, "MonitorFromPoint");
    count = 0;
    ok = EnumDisplayMonitors(NULL, NULL, monitor_proc, (LPARAM)&count);
    check(ok && count > 0, "EnumDisplayMonitors %d", count);

    SetScrollRange(hwnd, SB_VERT, 0, 100, FALSE);
    SetScrollPos(hwnd, SB_VERT, 40, TRUE);
    x = GetScrollPos(hwnd, SB_VERT);
    check(x == 40, "SetScrollPos/GetScrollPos %d", x);

    UpdateWindow(hwnd);
    if (hold)
    {
        SetTimer(hwnd, 1, hold, NULL);
        while (GetMessageA(&msg, NULL, 0, 0) > 0)
        {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }

    check(DestroyWindow(hwnd), "DestroyWindow");
    check(UnregisterClassA("Wow64Gdi", instance), "UnregisterClass");
    /* Another instance may still have its window: only ours must be gone */
    found = FindWindowA("Wow64Gdi", NULL);
    check(!IsWindow(hwnd) && found != hwnd, "FindWindow after destroy -> %p", found);

    SetLastError(0);
    ok = DeleteObject(palette);
    check(ok, "DeleteObject palette (error %lu)", GetLastError());
    ok = DeleteObject(font);
    check(ok, "DeleteObject font (error %lu)", GetLastError());
    ok = DeleteObject(extpen);
    check(ok, "DeleteObject extpen (error %lu)", GetLastError());
    ok = DeleteObject(pen2);
    check(ok, "DeleteObject deselected pen (error %lu)", GetLastError());
    ok = DeleteObject(brush);
    check(ok, "DeleteObject brush (error %lu)", GetLastError());
    /* Deleting a selected object fails on Windows: deselect it first */
    SelectObject(scene_dc, GetStockObject(BLACK_PEN));
    ok = DeleteObject(pen);
    check(ok, "DeleteObject pen (error %lu)", GetLastError());
    /*
     * A handle whose reuse count reached 0x80 has bit 31 set: 32-bit code
     * widens it with sign extension, and win32k must take it the same way.
     * Reusing a slot of the handle table gets there.
     */
    for (count = 0, x = 0; x < 600 && !count; x++)
    {
        HPEN high = CreatePen(PS_SOLID, 1, RGB(0, 0, 255));

        if (!high) break;
        if ((ULONG_PTR)high & 0x80000000)
        {
            count = 1;
            SelectObject(scene_dc, high);
            MoveToEx(scene_dc, 0, SIDE - 1, NULL);
            ok = LineTo(scene_dc, SIDE, SIDE - 1);
            SelectObject(scene_dc, GetStockObject(BLACK_PEN));
            GdiFlush();
            check(ok && pixels[(SIDE - 1) * SIDE + 8] == 0x000000FF, "pen with bit 31 %p draws %06lx",
                  high, pixels[(SIDE - 1) * SIDE + 8]);
        }
        ok = DeleteObject(high);
        if (!ok)
        {
            check(FALSE, "DeleteObject of pen %p, try %d (error %lu)", high, x, GetLastError());
            break;
        }
    }
    check(count, "handle with bit 31 reached after %d pens", x);

    DeleteDC(alpha_dc);
    DeleteObject(alpha);
    DeleteDC(scene_dc);
    DeleteObject(scene);
    ReleaseDC(NULL, screen);

    printf("wow64gdi: done, %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
