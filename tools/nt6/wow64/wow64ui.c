/* i386 WoW64 check of menus, system parameters, input and window queries
   whose structures change size, or that the 32-bit user32 asks win32k for.
   The same source builds for amd64 as the native reference. */
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define ID_OPEN    101
#define ID_SUB     102
#define ID_ACCEL   103

static int failures;
static int accel_commands;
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

static LONG CALLBACK veh(EXCEPTION_POINTERS *ep)
{
    printf("exception %08lx at %p flags %lx params %lu: %p %p\n", ep->ExceptionRecord->ExceptionCode,
           ep->ExceptionRecord->ExceptionAddress, ep->ExceptionRecord->ExceptionFlags,
           ep->ExceptionRecord->NumberParameters, (void *)ep->ExceptionRecord->ExceptionInformation[0],
           (void *)ep->ExceptionRecord->ExceptionInformation[1]);
#ifdef _M_IX86
    {
        ULONG *frame = (ULONG *)ep->ContextRecord->Ebp;
        int i;

        printf("  eip %08lx stack:", ep->ContextRecord->Eip);
        for (i = 0; i < 12 && frame && !IsBadReadPtr(frame, 8); i++)
        {
            printf(" %08lx", frame[1]);
            frame = (ULONG *)frame[0];
        }
        printf("\n");
    }
#endif
    return EXCEPTION_CONTINUE_SEARCH;
}

static BOOL CALLBACK enum_proc(HWND hwnd, LPARAM param)
{
    if (hwnd == window) *(int *)param = 1;
    return TRUE;
}

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_COMMAND && LOWORD(wparam) == ID_ACCEL) accel_commands++;
    return DefWindowProcA(hwnd, message, wparam, lparam);
}

int main(void)
{
    HINSTANCE instance = GetModuleHandleA(NULL);
    WNDCLASSA wc;
    HMENU menu, sub;
    MENUITEMINFOA mii;
    MENUINFO mi;
    MENUBARINFO mbi;
    char text[64];
    RECT rect;
    NONCLIENTMETRICSA ncm;
    HIGHCONTRASTA hc;
    CURSORINFO ci;
    GUITHREADINFO gti;
    TRACKMOUSEEVENT tme;
    INPUT inputs[2];
    ACCEL accel;
    HACCEL table;
    MSG msg;
    HKL layouts[16];
    HWND combo;
    COMBOBOXINFO cbi;
    HDC hdc;
    HFONT font;
    BYTE otm_buf[1024];
    OUTLINETEXTMETRICA *otm = (OUTLINETEXTMETRICA *)otm_buf;
    GCP_RESULTSA gcp;
    int dx[8];
    int count, found;
    UINT ret;
    DWORD placement;
    BOOL ok;

    setvbuf(stdout, NULL, _IONBF, 0);
    AddVectoredExceptionHandler(1, veh);
    printf("wow64ui: start (sizeof(void*)=%u)\n", (unsigned)sizeof(void *));

    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance;
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "Wow64Ui";
    RegisterClassA(&wc);
    window = CreateWindowA("Wow64Ui", "wow64 ui", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 140, 140, 360, 240,
                           NULL, NULL, instance, NULL);
    check(window != NULL, "CreateWindow -> %p", window);
    if (!window) return 3;

    /* Menus: built, read back and changed through win32k */
    menu = CreateMenu();
    sub = CreatePopupMenu();
    AppendMenuA(sub, MF_STRING, ID_SUB, "Sub item");
    AppendMenuA(menu, MF_STRING, ID_OPEN, "&Open");
    AppendMenuA(menu, MF_POPUP, (UINT_PTR)sub, "&More");
    count = GetMenuItemCount(menu);
    check(count == 2 && IsMenu(menu) && IsMenu(sub), "GetMenuItemCount %d, IsMenu", count);
    check(GetSubMenu(menu, 1) == sub, "GetSubMenu -> %p", GetSubMenu(menu, 1));
    ret = GetMenuState(menu, ID_OPEN, MF_BYCOMMAND);
    check(ret == MF_STRING, "GetMenuState %x", ret);
    count = GetMenuStringA(menu, ID_OPEN, text, sizeof(text), MF_BYCOMMAND);
    check(count == 5 && !strcmp(text, "&Open"), "GetMenuString %d '%s'", count, text);
    count = GetMenuStringA(menu, ID_SUB, text, sizeof(text), MF_BYCOMMAND);
    check(count == 8 && !strcmp(text, "Sub item"), "GetMenuString in submenu %d '%s'", count, text);

    ZeroMemory(&mii, sizeof(mii));
    mii.cbSize = sizeof(mii);
    mii.fMask = MIIM_DATA;
    mii.dwItemData = 0x12345678;
    ok = SetMenuItemInfoA(menu, ID_OPEN, FALSE, &mii);
    check(ok, "SetMenuItemInfo data");
    ZeroMemory(&mii, sizeof(mii));
    mii.cbSize = sizeof(mii);
    mii.fMask = MIIM_STRING | MIIM_ID | MIIM_DATA | MIIM_SUBMENU;
    mii.dwTypeData = text;
    mii.cch = sizeof(text);
    ok = GetMenuItemInfoA(menu, 1, TRUE, &mii);
    check(ok && mii.wID == (UINT_PTR)sub && mii.hSubMenu == sub && !strcmp(text, "&More"),
          "GetMenuItemInfo id %x submenu %p '%s'", mii.wID, mii.hSubMenu, text);
    mii.fMask = MIIM_DATA;
    ok = GetMenuItemInfoA(menu, ID_OPEN, FALSE, &mii);
    check(ok && mii.dwItemData == 0x12345678, "GetMenuItemInfo data %lx", (unsigned long)mii.dwItemData);

    ZeroMemory(&mi, sizeof(mi));
    mi.cbSize = sizeof(mi);
    mi.fMask = MIM_MENUDATA;
    mi.dwMenuData = 0x2468;
    ok = SetMenuInfo(menu, &mi);
    mi.dwMenuData = 0;
    ok = ok && GetMenuInfo(menu, &mi);
    check(ok && mi.dwMenuData == 0x2468, "Set/GetMenuInfo data %lx", (unsigned long)mi.dwMenuData);

    check(SetMenu(window, menu) && GetMenu(window) == menu, "SetMenu/GetMenu");
    ZeroMemory(&mbi, sizeof(mbi));
    mbi.cbSize = sizeof(mbi);
    ok = GetMenuBarInfo(window, OBJID_MENU, 0, &mbi);
    check(ok && mbi.hMenu == menu, "GetMenuBarInfo menu %p", mbi.hMenu);

    /* System parameters */
    ok = SystemParametersInfoA(SPI_GETWORKAREA, 0, &rect, 0);
    check(ok && rect.right > rect.left, "SPI_GETWORKAREA %ldx%ld", rect.right - rect.left, rect.bottom - rect.top);
    ZeroMemory(&ncm, sizeof(ncm));
    ncm.cbSize = sizeof(ncm);
    ok = SystemParametersInfoA(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    check(ok && ncm.iCaptionHeight > 0 && ncm.lfCaptionFont.lfFaceName[0],
          "SPI_GETNONCLIENTMETRICS caption %d '%s'", ncm.iCaptionHeight, ncm.lfCaptionFont.lfFaceName);
    ZeroMemory(&hc, sizeof(hc));
    hc.cbSize = sizeof(hc);
    ok = SystemParametersInfoA(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0);
    check(ok, "SPI_GETHIGHCONTRAST flags %lx", hc.dwFlags);

    /* Window and input state */
    ZeroMemory(&ci, sizeof(ci));
    ci.cbSize = sizeof(ci);
    ok = GetCursorInfo(&ci);
    check(ok && ci.cbSize == sizeof(ci), "GetCursorInfo flags %lx cursor %p", ci.flags, ci.hCursor);
    ZeroMemory(&gti, sizeof(gti));
    gti.cbSize = sizeof(gti);
    ok = GetGUIThreadInfo(GetCurrentThreadId(), &gti);
    check(ok && gti.hwndActive == window, "GetGUIThreadInfo active %p", gti.hwndActive);
    ZeroMemory(&tme, sizeof(tme));
    tme.cbSize = sizeof(tme);
    tme.dwFlags = TME_QUERY;
    ok = TrackMouseEvent(&tme);
    check(ok && tme.cbSize == sizeof(tme), "TrackMouseEvent query flags %lx", tme.dwFlags);
    check(GetDesktopWindow() != NULL && GetShellWindow() != NULL, "GetDesktopWindow %p GetShellWindow %p",
          GetDesktopWindow(), GetShellWindow());
    found = 0;
    EnumWindows(enum_proc, (LPARAM)&found);
    check(found, "EnumWindows finds the window");
    count = GetKeyboardLayoutList(0, NULL);
    ret = GetKeyboardLayoutList(16, layouts);
    check(count > 0 && (int)ret == count && layouts[0] != NULL, "GetKeyboardLayoutList %d %p", count, layouts[0]);

    /* An accelerator and keyboard input */
    accel.fVirt = FVIRTKEY;
    accel.key = VK_F5;
    accel.cmd = ID_ACCEL;
    table = CreateAcceleratorTableA(&accel, 1);
    ZeroMemory(&msg, sizeof(msg));
    msg.hwnd = window;
    msg.message = WM_KEYDOWN;
    msg.wParam = VK_F5;
    msg.lParam = 1;
    ok = TranslateAcceleratorA(window, table, &msg);
    /* Not checked: it gives no WM_COMMAND in a native ReactOS process either */
    printf("info TranslateAccelerator %d -> WM_COMMAND %d\n", ok, accel_commands);
    DestroyAcceleratorTable(table);
    ZeroMemory(inputs, sizeof(inputs));
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = VK_SHIFT;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = VK_SHIFT;
    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
    ret = SendInput(2, inputs, sizeof(INPUT));
    check(ret == 2, "SendInput %u", ret);

    /* A combo box */
    combo = CreateWindowA("COMBOBOX", NULL, WS_CHILD | WS_VISIBLE | CBS_DROPDOWN, 10, 10, 150, 120,
                          window, NULL, instance, NULL);
    ZeroMemory(&cbi, sizeof(cbi));
    cbi.cbSize = sizeof(cbi);
    ok = combo && GetComboBoxInfo(combo, &cbi);
    check(ok && cbi.hwndCombo == combo && cbi.hwndList != NULL, "GetComboBoxInfo list %p", cbi.hwndList);

    /* Text metrics with names, and character placement */
    hdc = GetDC(window);
    font = CreateFontA(-16, 0, 0, 0, FW_NORMAL, 0, 0, 0, ANSI_CHARSET, 0, 0, 0, 0, "Arial");
    SelectObject(hdc, font);
    ret = GetOutlineTextMetricsA(hdc, sizeof(otm_buf), otm);
    check(ret > 0 && otm->otmpFaceName && ((UINT_PTR)otm->otmpFaceName < ret) &&
          ((char *)otm + (UINT_PTR)otm->otmpFaceName)[0],
          "GetOutlineTextMetrics %u face '%s'", ret, ret ? (char *)otm + (UINT_PTR)otm->otmpFaceName : "");
    ZeroMemory(&gcp, sizeof(gcp));
    gcp.lStructSize = sizeof(gcp);
    gcp.lpDx = dx;
    gcp.nGlyphs = 4;
    placement = GetCharacterPlacementA(hdc, "wow4", 4, 0, &gcp, 0);
    check(placement != 0 && dx[0] > 0, "GetCharacterPlacement %lx dx %d", placement, dx[0]);
    SelectObject(hdc, GetStockObject(SYSTEM_FONT));
    DeleteObject(font);
    ReleaseDC(window, hdc);

    check(DestroyWindow(window), "DestroyWindow");
    printf("wow64ui: done, %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
