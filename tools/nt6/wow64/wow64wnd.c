/* What a program sees of its windows from user32: their data, coordinates,
   window procedures and default messages, and the mouse and the keyboard on the
   standard controls, scroll bars, menus, dialogs and MDI. An i386 user32 cannot
   read the structures of an amd64 win32k, so each of these has its own path
   there. The same source builds for amd64 as the native reference. */
#include <windows.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int failures;
static HWND window;
static HINSTANCE instance;
static jmp_buf next_group;

static struct
{
    int moves, commands, context, closes, scrolls, last_scroll, scroll_pos, in_destroy;
    WPARAM command, context_window;
    LPARAM context_pos;
    UINT last_moves;
} seen;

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
    if (!(ep->ExceptionRecord->ExceptionCode & 0x80000000)) return EXCEPTION_CONTINUE_SEARCH;
    if (ep->ExceptionRecord->ExceptionCode == 0xe06d7363) return EXCEPTION_CONTINUE_SEARCH;
    check(0, "exception %08lx at %p", ep->ExceptionRecord->ExceptionCode, ep->ExceptionRecord->ExceptionAddress);
    longjmp(next_group, 1);
}

static BOOL (WINAPI *pIsWindowInDestroy)(HWND);

static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_MOUSEMOVE: seen.moves++; break;
    case WM_COMMAND: seen.commands++; seen.command = wp; return 0;
    case WM_CONTEXTMENU: seen.context++; seen.context_window = wp; seen.context_pos = lp; return 0;
    case WM_CLOSE: seen.closes++; return 0;
    case WM_HSCROLL:
    case WM_VSCROLL:
        seen.scrolls++;
        seen.last_scroll = LOWORD(wp) == SB_ENDSCROLL ? seen.last_scroll : LOWORD(wp);
        if (LOWORD(wp) == SB_THUMBTRACK || LOWORD(wp) == SB_THUMBPOSITION) seen.scroll_pos = HIWORD(wp);
        return 0;
    case WM_NCDESTROY:
        if (pIsWindowInDestroy) seen.in_destroy = pIsWindowInDestroy(hwnd);
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void pump(DWORD ms)
{
    DWORD end = GetTickCount() + ms;
    MSG msg;

    do
    {
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(5);
    } while ((int)(end - GetTickCount()) > 0);
}

/* Input from another thread, for the loops inside user32 and win32k */
typedef struct { int what, x, y; } STEP;
enum { STEP_END, STEP_MOVE, STEP_DOWN, STEP_UP, STEP_RDOWN, STEP_RUP, STEP_KEY, STEP_WAIT };

static DWORD WINAPI input_thread(void *param)
{
    const STEP *step = param;
    INPUT input;

    for (; step->what != STEP_END; step++)
    {
        memset(&input, 0, sizeof(input));
        Sleep(step->what == STEP_WAIT ? step->x : 60);
        input.type = INPUT_MOUSE;
        switch (step->what)
        {
        case STEP_MOVE: SetCursorPos(step->x, step->y); continue;
        case STEP_DOWN: input.mi.dwFlags = MOUSEEVENTF_LEFTDOWN; break;
        case STEP_UP: input.mi.dwFlags = MOUSEEVENTF_LEFTUP; break;
        case STEP_RDOWN: input.mi.dwFlags = MOUSEEVENTF_RIGHTDOWN; break;
        case STEP_RUP: input.mi.dwFlags = MOUSEEVENTF_RIGHTUP; break;
        case STEP_KEY:
            input.type = INPUT_KEYBOARD;
            input.ki.wVk = step->x;
            input.ki.wScan = MapVirtualKeyW(step->x, MAPVK_VK_TO_VSC);
            SendInput(1, &input, sizeof(input));
            input.ki.dwFlags = KEYEVENTF_KEYUP;
            break;
        default: continue;
        }
        SendInput(1, &input, sizeof(input));
    }
    return 0;
}

static void play(const STEP *steps, DWORD ms)
{
    HANDLE thread = CreateThread(NULL, 0, input_thread, (void *)steps, 0, NULL);
    DWORD end = GetTickCount() + ms;

    while (WaitForSingleObject(thread, 0) == WAIT_TIMEOUT && (int)(end - GetTickCount()) > 0) pump(20);
    pump(150);
    CloseHandle(thread);
}

static void click(HWND hwnd, int x, int y)
{
    STEP steps[] = { { STEP_MOVE, x, y }, { STEP_DOWN }, { STEP_UP }, { STEP_END } };
    RECT rect;

    GetWindowRect(hwnd, &rect);
    steps[0].x += rect.left;
    steps[0].y += rect.top;
    play(steps, 3000);
}

static HWND create(const WCHAR *class, const WCHAR *text, DWORD style, DWORD ex, int x, int y, int cx, int cy, HWND parent, UINT id)
{
    return CreateWindowExW(ex, class, text, style, x, y, cx, cy, parent, (HMENU)(UINT_PTR)id, instance, NULL);
}

static void test_data(void)
{
    WINDOWINFO info;
    RECT rect, client;
    POINT points[2], point;
    LASTINPUTINFO last;
    DWORD tid, pid = 0, error;
    HWND child, rtl;
    HRGN region, copy;
    WCHAR path[MAX_PATH], exe[MAX_PATH];
    char path_a[MAX_PATH];
    UINT length;
    int ret;
    BOOL ok;

    GetWindowRect(window, &rect);
    GetClientRect(window, &client);
    memset(&info, 0xcc, sizeof(info));
    info.cbSize = sizeof(info);
    ok = GetWindowInfo(window, &info);
    check(ok && EqualRect(&info.rcWindow, &rect) && info.rcClient.right - info.rcClient.left == client.right &&
          info.rcClient.bottom - info.rcClient.top == client.bottom && info.rcClient.left > rect.left && info.rcClient.top > rect.top,
          "GetWindowInfo %d: window %ld,%ld-%ld,%ld client %ld,%ld-%ld,%ld", ok, info.rcWindow.left, info.rcWindow.top, info.rcWindow.right,
          info.rcWindow.bottom, info.rcClient.left, info.rcClient.top, info.rcClient.right, info.rcClient.bottom);
    check(ok && info.dwStyle == (DWORD)GetWindowLongW(window, GWL_STYLE) && info.dwExStyle == (DWORD)GetWindowLongW(window, GWL_EXSTYLE) &&
          info.cxWindowBorders && info.cyWindowBorders && info.dwWindowStatus == WS_ACTIVECAPTION && info.atomWindowType == GetClassLongW(window, GCW_ATOM),
          "style %lx %lx borders %u,%u status %lx class %x version %x", info.dwStyle, info.dwExStyle, info.cxWindowBorders, info.cyWindowBorders,
          info.dwWindowStatus, info.atomWindowType, info.wCreatorVersion);
    SetLastError(0xdeadbeef);
    ok = GetWindowInfo((HWND)(ULONG_PTR)0xbadbad, &info);
    error = GetLastError();
    check(!ok && error == ERROR_INVALID_WINDOW_HANDLE, "GetWindowInfo of a bad handle %d error %lu", ok, error);

    tid = GetWindowThreadProcessId(window, &pid);
    check(tid == GetCurrentThreadId() && pid == GetCurrentProcessId(), "GetWindowThreadProcessId %lx %lx", tid, pid);
    pid = 0;
    tid = GetWindowThreadProcessId(GetDesktopWindow(), &pid);
    check(tid && pid && pid != GetCurrentProcessId(), "of the desktop %lx %lx", tid, pid);
    pid = 0x1234;
    SetLastError(0xdeadbeef);
    tid = GetWindowThreadProcessId((HWND)(ULONG_PTR)0xbadbad, &pid);
    error = GetLastError();
    check(!tid && pid == 0x1234 && error == ERROR_INVALID_WINDOW_HANDLE, "of a bad handle %lx %lx error %lu", tid, pid, error);

    child = create(L"static", L"child", WS_CHILD | WS_VISIBLE, 0, 30, 20, 60, 40, window, 7);
    GetWindowInfo(window, &info);
    point.x = point.y = 5;
    ok = ClientToScreen(child, &point);
    check(ok && point.x == info.rcClient.left + 35 && point.y == info.rcClient.top + 25, "ClientToScreen %d %ld,%ld", ok, point.x, point.y);
    ok = ScreenToClient(window, &point);
    check(ok && point.x == 35 && point.y == 25, "ScreenToClient %d %ld,%ld", ok, point.x, point.y);
    SetLastError(0xdeadbeef);
    ok = ScreenToClient((HWND)(ULONG_PTR)0xbadbad, &point);
    check(!ok && GetLastError() == ERROR_INVALID_WINDOW_HANDLE, "ScreenToClient of a bad handle %d error %lu", ok, GetLastError());
    points[0].x = points[0].y = 0;
    points[1].x = 60;
    points[1].y = 40;
    ret = MapWindowPoints(child, window, points, 2);
    check(points[0].x == 30 && points[0].y == 20 && points[1].x == 90 && points[1].y == 60 && ret == MAKELONG(30, 20),
          "MapWindowPoints to the parent %x %ld,%ld-%ld,%ld", ret, points[0].x, points[0].y, points[1].x, points[1].y);
    ret = MapWindowPoints(HWND_DESKTOP, child, points, 1);
    check((short)LOWORD(ret) == -(info.rcClient.left + 30) && (short)HIWORD(ret) == -(info.rcClient.top + 20), "MapWindowPoints from the desktop %x", ret);

    rtl = create(L"static", L"rtl", WS_CHILD | WS_VISIBLE, WS_EX_LAYOUTRTL, 100, 20, 80, 40, window, 8);
    points[0].x = 0;
    points[0].y = 0;
    points[1].x = 10;
    points[1].y = 10;
    MapWindowPoints(rtl, window, points, 2);
    check(points[0].x == 170 && points[1].x == 180 && points[0].y == 20 && points[1].y == 30, "of a mirrored window %ld,%ld-%ld,%ld",
          points[0].x, points[0].y, points[1].x, points[1].y);
    DestroyWindow(rtl);

    region = CreateRectRgn(2, 3, 40, 30);
    copy = CreateRectRgn(0, 0, 0, 0);
    ret = GetWindowRgn(child, copy);
    check(ret == ERROR, "GetWindowRgn without a region %d", ret);
    SetWindowRgn(child, region, FALSE);
    ret = GetWindowRgn(child, copy);
    GetRgnBox(copy, &rect);
    check(ret == SIMPLEREGION && rect.left == 2 && rect.top == 3 && rect.right == 40 && rect.bottom == 30, "GetWindowRgn %d %ld,%ld-%ld,%ld",
          ret, rect.left, rect.top, rect.right, rect.bottom);
    memset(&rect, 0, sizeof(rect));
    ret = GetWindowRgnBox(child, &rect);
    check(ret == SIMPLEREGION && rect.left == 2 && rect.top == 3 && rect.right == 40 && rect.bottom == 30, "GetWindowRgnBox %d %ld,%ld-%ld,%ld",
          ret, rect.left, rect.top, rect.right, rect.bottom);
    DeleteObject(copy);
    DestroyWindow(child);

    GetModuleFileNameW(NULL, exe, MAX_PATH);
    length = GetWindowModuleFileNameW(window, path, MAX_PATH);
    check(length && !lstrcmpiW(path, exe), "GetWindowModuleFileNameW %u '%ls'", length, length ? path : L"");
    length = GetWindowModuleFileNameA(window, path_a, MAX_PATH);
    check(length == (UINT)lstrlenW(exe), "GetWindowModuleFileNameA %u '%s'", length, length ? path_a : "");

    memset(&last, 0, sizeof(last));
    last.cbSize = sizeof(last);
    mouse_event(MOUSEEVENTF_MOVE, 1, 0, 0, 0);
    pump(30);
    ok = GetLastInputInfo(&last);
    check(ok && last.dwTime && GetTickCount() - last.dwTime < 2000, "GetLastInputInfo %d, %lu ms ago", ok, GetTickCount() - last.dwTime);
}

/* Default messages */
static void test_defwindowproc(void)
{
    WCHAR text[40];
    char text_a[40];
    RECT rect;
    LRESULT ret;

    GetWindowRect(window, &rect);
    ret = DefWindowProcW(window, WM_NCHITTEST, 0, MAKELPARAM(rect.left + 100, rect.top + 100));
    check(ret == HTCLIENT, "WM_NCHITTEST in the client area %d", (int)ret);
    ret = DefWindowProcW(window, WM_NCHITTEST, 0, MAKELPARAM(rect.left + 100, rect.top + 12));
    check(ret == HTCAPTION, "in the title bar %d", (int)ret);
    ret = DefWindowProcW(window, WM_NCHITTEST, 0, MAKELPARAM(rect.left, rect.top + 100));
    check(ret == HTLEFT, "in the border %d", (int)ret);
    ret = DefWindowProcW(window, WM_NCHITTEST, 0, MAKELPARAM(rect.left - 5, rect.top + 100));
    check(ret == HTNOWHERE, "outside %d", (int)ret);

    check(DefWindowProcW(window, WM_VKEYTOITEM, 0, 0) == -1 && DefWindowProcW(window, WM_CHARTOITEM, 0, 0) == -1, "WM_VKEYTOITEM and WM_CHARTOITEM");
    check(DefWindowProcW(window, WM_QUERYOPEN, 0, 0) == 1 && DefWindowProcW(window, WM_QUERYENDSESSION, 0, 0) == 1, "WM_QUERYOPEN and WM_QUERYENDSESSION");
    ret = DefWindowProcW(window, WM_NOTIFYFORMAT, (WPARAM)window, NF_QUERY);
    check(ret == NFR_UNICODE, "WM_NOTIFYFORMAT %d", (int)ret);
    ret = DefWindowProcW(window, WM_QUERYDRAGICON, 0, 0);
    check(ret != 0, "WM_QUERYDRAGICON %lx", (long)ret);
    check(DefWindowProcW(window, WM_NCACTIVATE, FALSE, 0) == TRUE && DefWindowProcW(window, WM_NCACTIVATE, TRUE, 0) == TRUE, "WM_NCACTIVATE");

    ret = DefWindowProcW(window, WM_SETTEXT, 0, (LPARAM)L"t\x00edtulo");
    check(ret == 1, "WM_SETTEXT %d", (int)ret);
    ret = DefWindowProcW(window, WM_GETTEXTLENGTH, 0, 0);
    check(ret == 6, "WM_GETTEXTLENGTH %d", (int)ret);
    memset(text, 0x55, sizeof(text));
    ret = DefWindowProcW(window, WM_GETTEXT, 4, (LPARAM)text);
    check(ret == 3 && !wcscmp(text, L"t\x00edt"), "WM_GETTEXT with room for four %d", (int)ret);
    memset(text_a, 0x55, sizeof(text_a));
    ret = DefWindowProcA(window, WM_GETTEXT, sizeof(text_a), (LPARAM)text_a);
    check(ret == 6 && (BYTE)text_a[1] == 0xed && !strcmp(text_a + 2, "tulo"), "ANSI WM_GETTEXT %d '%.10s'", (int)ret, text_a);
    ret = DefWindowProcA(window, WM_SETTEXT, 0, (LPARAM)"wow64wnd");
    GetWindowTextW(window, text, 40);
    check(ret == 1 && !wcscmp(text, L"wow64wnd"), "ANSI WM_SETTEXT %d '%ls'", (int)ret, text);

    SetLastError(0xdeadbeef);
    ret = DefWindowProcW((HWND)(ULONG_PTR)0xbadbad, WM_NCHITTEST, 0, 0);
    check(!ret && GetLastError() == ERROR_INVALID_WINDOW_HANDLE, "DefWindowProcW of a bad handle %d error %lu", (int)ret, GetLastError());
}

static void test_mouse(void)
{
    HWND button, edit, list, combo;
    WCHAR text[64];
    RECT rect;
    POINT point;
    int ret;

    memset(&seen, 0, sizeof(seen));
    click(window, 200, 200);
    check(seen.moves >= 1, "%d WM_MOUSEMOVE", seen.moves);
    {
        STEP steps[] = { { STEP_RDOWN }, { STEP_RUP }, { STEP_END } };
        play(steps, 2000);
    }
    GetCursorPos(&point);
    check(seen.context == 1 && seen.context_window == (WPARAM)window && seen.context_pos == MAKELPARAM(point.x, point.y),
          "WM_CONTEXTMENU %d at %lx, cursor at %ld,%ld", seen.context, (long)seen.context_pos, point.x, point.y);

    button = create(L"button", L"push", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0, 20, 20, 80, 24, window, 101);
    memset(&seen, 0, sizeof(seen));
    click(button, 30, 10);
    check(seen.commands == 1 && seen.command == MAKEWPARAM(101, BN_CLICKED), "click on a button: %d WM_COMMAND %lx", seen.commands, (long)seen.command);
    DestroyWindow(button);
    button = create(L"button", L"check", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 0, 20, 20, 80, 24, window, 102);
    click(button, 6, 12);
    ret = SendMessageW(button, BM_GETCHECK, 0, 0);
    check(ret == BST_CHECKED, "click on a check box %d", ret);
    DestroyWindow(button);

    edit = create(L"edit", L"abcd", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL, 0, 20, 60, 120, 22, window, 103);
    click(edit, 110, 10);
    check(GetFocus() == edit, "click on an edit control: focus %p", GetFocus());
    {
        STEP steps[] = { { STEP_KEY, 'X' }, { STEP_KEY, VK_BACK }, { STEP_KEY, '7' }, { STEP_KEY, VK_HOME }, { STEP_KEY, '3' }, { STEP_END } };
        play(steps, 3000);
    }
    GetWindowTextW(edit, text, 64);
    check(!wcscmp(text, L"3abcd7"), "typed '%ls'", text);
    {
        STEP steps[] = { { STEP_MOVE, 0, 0 }, { STEP_DOWN }, { STEP_MOVE, 0, 0 }, { STEP_UP }, { STEP_END } };
        DWORD start = 0, end = 0;

        GetWindowRect(edit, &rect);
        steps[0].x = rect.left + 3;
        steps[2].x = rect.right - 3;
        steps[0].y = steps[2].y = rect.top + 10;
        play(steps, 3000);
        SendMessageW(edit, EM_GETSEL, (WPARAM)&start, (LPARAM)&end);
        check(start == 0 && end == 6, "selected with the mouse %lu-%lu", start, end);
    }
    DestroyWindow(edit);

    list = create(L"listbox", NULL, WS_CHILD | WS_VISIBLE | WS_BORDER | LBS_NOTIFY, 0, 20, 60, 120, 90, window, 104);
    SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)L"one");
    SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)L"two");
    SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)L"three");
    ret = SendMessageW(list, LB_GETITEMHEIGHT, 0, 0);
    memset(&seen, 0, sizeof(seen));
    click(list, 20, ret + ret / 2 + 1);
    ret = SendMessageW(list, LB_GETCURSEL, 0, 0);
    check(ret == 1 && seen.commands >= 1 && HIWORD(seen.command) == LBN_SELCHANGE, "click on a list box: item %d, notification %lx", ret, (long)seen.command);
    DestroyWindow(list);

    combo = create(L"combobox", NULL, WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST, 0, 20, 60, 120, 150, window, 105);
    SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)L"one");
    SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)L"two");
    SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)L"three");
    click(combo, 60, 10);
    ret = SendMessageW(combo, CB_GETDROPPEDSTATE, 0, 0);
    check(ret, "click on a combo box opens it %d", ret);
    {
        COMBOBOXINFO info;

        memset(&info, 0, sizeof(info));
        info.cbSize = sizeof(info);
        GetComboBoxInfo(combo, &info);
        ret = SendMessageW(combo, CB_GETITEMHEIGHT, 0, 0);
        click(info.hwndList, 20, 2 * ret + ret / 2 + 1);
    }
    ret = SendMessageW(combo, CB_GETCURSEL, 0, 0);
    check(ret == 2 && !SendMessageW(combo, CB_GETDROPPEDSTATE, 0, 0), "click on its list: item %d", ret);
    DestroyWindow(combo);

    memset(&seen, 0, sizeof(seen));
    GetWindowRect(window, &rect);
    click(window, rect.right - rect.left - 16, 14);
    check(seen.closes == 1, "click on the close button: %d WM_CLOSE", seen.closes);
}

static WNDPROC old_proc;
static char last_text[64];
static int sub_calls, sub_unicode;

static LRESULT CALLBACK ansi_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_SETTEXT)
    {
        sub_calls++;
        lstrcpynA(last_text, (char *)lp, 64);
    }
    return CallWindowProcA(old_proc, hwnd, msg, wp, lp);
}

static LRESULT CALLBACK unicode_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_SETTEXT)
    {
        sub_calls++;
        sub_unicode = !wcscmp((WCHAR *)lp, L"\x00f1" L"and\x00fa");
    }
    return CallWindowProcW(old_proc, hwnd, msg, wp, lp);
}

static int hook_calls;
static LRESULT CALLBACK callwnd_hook(int code, WPARAM wp, LPARAM lp)
{
    if (code == HC_ACTION && ((CWPSTRUCT *)lp)->message == WM_APP + 5) hook_calls++;
    return CallNextHookEx(NULL, code, wp, lp);
}

static int depth_reached;
static LRESULT CALLBACK nest_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_APP + 5)
    {
        if ((int)wp > depth_reached) depth_reached = wp;
        if ((LPARAM)wp < lp) return SendMessageW(hwnd, msg, wp + 1, lp) + 1;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static int CALLBACK prop_enum(HWND hwnd, LPWSTR name, HANDLE data, ULONG_PTR param)
{
    if (((ULONG_PTR)name >> 16) && !wcscmp(name, L"wow64wnd property") && data == (HANDLE)0x1234567) ++*(int *)param;
    return TRUE;
}

static void test_props(void)
{
    ATOM atom = GlobalAddAtomW(L"wow64wnd property");
    int found = 0;
    HANDLE data;

    check(SetPropW(window, L"wow64wnd property", (HANDLE)0x1234567), "SetPropW");
    data = GetPropW(window, L"wow64wnd property");
    check(data == (HANDLE)0x1234567, "GetPropW %p", data);
    data = GetPropA(window, "wow64wnd property");
    check(data == (HANDLE)0x1234567, "GetPropA %p", data);
    data = GetPropW(window, (LPCWSTR)(ULONG_PTR)atom);
    check(data == (HANDLE)0x1234567, "GetPropW by atom %p", data);
    EnumPropsExW(window, prop_enum, (LPARAM)&found);
    check(found == 1, "EnumPropsExW finds it %d", found);
    data = RemovePropW(window, L"wow64wnd property");
    check(data == (HANDLE)0x1234567 && !GetPropW(window, L"wow64wnd property"), "RemovePropW %p", data);
    SetLastError(0);
    data = GetPropW((HWND)0x12345678, (LPCWSTR)(ULONG_PTR)atom);
    check(!data && GetLastError() == ERROR_INVALID_WINDOW_HANDLE, "GetPropW of a bad handle %p error %lu", data, GetLastError());
    GlobalDeleteAtom(atom);
}

static void test_procs(void)
{
    WNDCLASSW wc = { 0 };
    WCHAR text[64];
    char text_a[64];
    HWND edit, nest;
    HHOOK hook;
    LRESULT ret;

    /* An ANSI procedure over a Unicode control, and a Unicode one over an ANSI control */
    edit = create(L"edit", L"", WS_CHILD, 0, 0, 0, 100, 20, window, 1);
    old_proc = (WNDPROC)SetWindowLongPtrA(edit, GWLP_WNDPROC, (LONG_PTR)ansi_proc);
    check(old_proc && !IsWindowUnicode(edit), "subclass with SetWindowLongPtrA %p", old_proc);
    sub_calls = 0;
    ret = SendMessageW(edit, WM_SETTEXT, 0, (LPARAM)L"\x00f1" L"and\x00fa");
    check(ret && sub_calls == 1 && !strcmp(last_text, "\xf1" "and\xfa"), "it gets ANSI text: %d calls, '%s'", sub_calls, last_text);
    ret = GetWindowTextW(edit, text, 64);
    check(ret == 5 && !wcscmp(text, L"\x00f1" L"and\x00fa"), "and CallWindowProcA gives it back %d", (int)ret);
    DestroyWindow(edit);

    edit = CreateWindowExA(0, "edit", "", WS_CHILD, 0, 0, 100, 20, window, (HMENU)1, instance, NULL);
    old_proc = (WNDPROC)SetWindowLongPtrW(edit, GWLP_WNDPROC, (LONG_PTR)unicode_proc);
    check(old_proc && IsWindowUnicode(edit), "subclass with SetWindowLongPtrW %p", old_proc);
    sub_calls = sub_unicode = 0;
    ret = SendMessageA(edit, WM_SETTEXT, 0, (LPARAM)"\xf1" "and\xfa");
    check(ret && sub_calls == 1 && sub_unicode, "it gets Unicode text: %d calls", sub_calls);
    ret = GetWindowTextA(edit, text_a, 64);
    check(ret == 5 && !strcmp(text_a, "\xf1" "and\xfa"), "and CallWindowProcW gives it back %d", (int)ret);
    DestroyWindow(edit);

    wc.lpfnWndProc = nest_proc;
    wc.hInstance = instance;
    wc.lpszClassName = L"wow64nest";
    RegisterClassW(&wc);
    nest = create(L"wow64nest", NULL, WS_POPUP, 0, 0, 0, 10, 10, NULL, 0);
    depth_reached = 0;
    ret = SendMessageW(nest, WM_APP + 5, 1, 300);
    check(ret == 299 && depth_reached == 300, "SendMessageW nested %d times: %d", depth_reached, (int)ret);
    hook = SetWindowsHookExW(WH_CALLWNDPROC, callwnd_hook, NULL, GetCurrentThreadId());
    hook_calls = 0;
    ret = SendMessageW(nest, WM_APP + 5, 1, 3);
    check(ret == 2 && hook_calls == 3, "with a WH_CALLWNDPROC hook: %d, %d calls", (int)ret, hook_calls);
    UnhookWindowsHookEx(hook);
    DestroyWindow(nest);
}

/* Dialogs: a template in memory, with a child dialog that holds two of the controls */
static WORD *item(WORD *p, DWORD style, short x, short y, short cx, short cy, WORD id, WORD class, const WCHAR *text)
{
    p = (WORD *)(((UINT_PTR)p + 3) & ~(UINT_PTR)3);
    ((DWORD *)p)[0] = style;
    ((DWORD *)p)[1] = 0;
    p += 4;
    *p++ = x; *p++ = y; *p++ = cx; *p++ = cy;
    *p++ = id;
    *p++ = 0xffff;
    *p++ = class;
    while ((*p++ = *text++));
    *p++ = 0;
    return p;
}

static WORD *header(WORD *p, DWORD style, DWORD ex, WORD count, short x, short y, short cx, short cy, const WCHAR *title)
{
    ((DWORD *)p)[0] = style;
    ((DWORD *)p)[1] = ex;
    p += 4;
    *p++ = count;
    *p++ = x; *p++ = y; *p++ = cx; *p++ = cy;
    *p++ = 0;
    *p++ = 0;
    while ((*p++ = *title++));
    return p;
}

static int dialog_inits, dialog_commands;
static INT_PTR CALLBACK dialog_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_INITDIALOG:
        dialog_inits++;
        SetWindowLongPtrW(hwnd, DWLP_USER, lp);
        return TRUE;
    case WM_APP + 1:
        SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, 0x1234);
        return TRUE;
    case WM_COMMAND:
        dialog_commands++;
        if (lp && GetWindowLongPtrW(hwnd, DWLP_USER) == 77) EndDialog(hwnd, LOWORD(wp) + 1000);
        return TRUE;
    }
    return FALSE;
}

static INT_PTR CALLBACK other_dialog_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_APP + 1) SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, 0x4321);
    return msg == WM_APP + 1;
}

static void send_tab(HWND dialog, BOOL shift)
{
    MSG msg = { GetFocus(), WM_KEYDOWN, VK_TAB, 0x000f0001 };
    BYTE keys[256];

    GetKeyboardState(keys);
    keys[VK_SHIFT] = shift ? 0x80 : 0;
    SetKeyboardState(keys);
    IsDialogMessageW(dialog, &msg);
    keys[VK_SHIFT] = 0;
    SetKeyboardState(keys);
}

static void test_dialogs(void)
{
    DWORD template[256], inner[256];
    HWND dialog, child, first, second, third;
    LRESULT ret;
    INT_PTR result;
    WORD *p;

    memset(template, 0, sizeof(template));
    p = header((WORD *)template, WS_POPUP | WS_CAPTION | WS_VISIBLE | WS_SYSMENU, 0, 2, 10, 10, 150, 100, L"dialog");
    p = item(p, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 5, 5, 40, 14, 11, 0x80, L"first");
    p = item(p, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 5, 70, 40, 14, 14, 0x80, L"last");
    memset(inner, 0, sizeof(inner));
    p = header((WORD *)inner, WS_CHILD | WS_VISIBLE | DS_CONTROL, WS_EX_CONTROLPARENT, 2, 5, 25, 100, 40, L"");
    p = item(p, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 40, 14, 12, 0x80, L"inner 1");
    p = item(p, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 20, 40, 14, 13, 0x80, L"inner 2");

    dialog_inits = 0;
    dialog = CreateDialogIndirectParamW(instance, (DLGTEMPLATE *)template, window, dialog_proc, 5);
    check(dialog && dialog_inits == 1 && GetWindowLongPtrW(dialog, DWLP_USER) == 5, "CreateDialogIndirectParamW %p, %d WM_INITDIALOG", dialog, dialog_inits);
    if (!dialog) return;
    child = CreateDialogIndirectParamW(instance, (DLGTEMPLATE *)inner, dialog, dialog_proc, 6);
    first = GetDlgItem(dialog, 11);
    SetWindowPos(child, first, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    second = GetDlgItem(child, 12);
    third = GetDlgItem(child, 13);
    check(first && second && third, "GetDlgItem %p %p %p", first, second, third);

    ret = SendMessageW(dialog, WM_APP + 1, 0, 0);
    check(ret == 0x1234, "DWLP_MSGRESULT %lx", (long)ret);
    result = SetWindowLongPtrW(dialog, DWLP_DLGPROC, (LONG_PTR)other_dialog_proc);
    ret = SendMessageW(dialog, WM_APP + 1, 0, 0);
    check(result == (INT_PTR)dialog_proc && ret == 0x4321, "DWLP_DLGPROC: another procedure %lx", (long)ret);
    SetWindowLongPtrW(dialog, DWLP_DLGPROC, (LONG_PTR)dialog_proc);

    SetForegroundWindow(dialog);
    pump(100);
    SetFocus(first);
    send_tab(dialog, FALSE);
    check(GetFocus() == second, "TAB enters the child dialog: %p", GetFocus());
    send_tab(child, FALSE);
    check(GetFocus() == third, "TAB inside it: %p", GetFocus());
    send_tab(child, FALSE);
    check(GetFocus() == GetDlgItem(dialog, 14), "TAB leaves it: %p", GetFocus());
    send_tab(dialog, TRUE);
    check(GetFocus() == third, "shift+TAB goes back: %p", GetFocus());

    dialog_commands = 0;
    click(second, 20, 8);
    check(dialog_commands == 1, "click on a button of the child dialog: %d WM_COMMAND", dialog_commands);
    check(DestroyWindow(dialog), "DestroyWindow");

    {
        STEP steps[] = { { STEP_WAIT, 400 }, { STEP_KEY, VK_TAB }, { STEP_KEY, VK_SPACE }, { STEP_WAIT, 300 }, { STEP_KEY, VK_ESCAPE }, { STEP_END } };
        HANDLE thread = CreateThread(NULL, 0, input_thread, steps, 0, NULL);

        result = DialogBoxIndirectParamW(instance, (DLGTEMPLATE *)template, window, dialog_proc, 77);
        check(result == 1014, "DialogBoxIndirectParamW: TAB and space on the last button %d", (int)result);
        WaitForSingleObject(thread, 5000);
        CloseHandle(thread);
        pump(100);
    }
}

static void test_scroll(void)
{
    SCROLLINFO info = { sizeof(info), SIF_ALL, 0, 99, 10, 0, 0 };
    SCROLLBARINFO bar;
    HWND view, control;
    RECT rect;
    int vx, vy, height;

    view = create(L"wow64wnd", NULL, WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL, 0, 10, 10, 200, 160, window, 0);
    SetScrollInfo(view, SB_VERT, &info, TRUE);
    SetScrollInfo(view, SB_HORZ, &info, TRUE);
    memset(&bar, 0, sizeof(bar));
    bar.cbSize = sizeof(bar);
    GetScrollBarInfo(view, OBJID_VSCROLL, &bar);
    vx = (bar.rcScrollBar.left + bar.rcScrollBar.right) / 2;
    height = bar.rcScrollBar.bottom - bar.rcScrollBar.top;
    vy = bar.rcScrollBar.top;
    GetWindowRect(view, &rect);
    check(height > 50 && bar.xyThumbBottom > bar.xyThumbTop, "vertical bar of %d, thumb %d-%d", height, bar.xyThumbTop, bar.xyThumbBottom);

    memset(&seen, 0, sizeof(seen));
    click(view, vx - rect.left, bar.rcScrollBar.bottom - rect.top - 5);
    check(seen.scrolls >= 1 && seen.last_scroll == SB_LINEDOWN, "click on the arrow: %d WM_VSCROLL, code %d", seen.scrolls, seen.last_scroll);
    memset(&seen, 0, sizeof(seen));
    click(view, vx - rect.left, vy - rect.top + height * 2 / 3);
    check(seen.scrolls >= 1 && seen.last_scroll == SB_PAGEDOWN, "click on the bar: %d WM_VSCROLL, code %d", seen.scrolls, seen.last_scroll);
    {
        STEP steps[] = { { STEP_MOVE }, { STEP_DOWN }, { STEP_MOVE }, { STEP_MOVE }, { STEP_UP }, { STEP_END } };

        steps[0].x = steps[2].x = steps[3].x = vx;
        steps[0].y = vy + (bar.xyThumbTop + bar.xyThumbBottom) / 2;
        steps[2].y = steps[0].y + 10;
        steps[3].y = vy + height / 2;
        memset(&seen, 0, sizeof(seen));
        play(steps, 3000);
        check(seen.last_scroll == SB_THUMBPOSITION && seen.scroll_pos > 25 && seen.scroll_pos < 65, "drag of the thumb to the middle: position %d, code %d",
              seen.scroll_pos, seen.last_scroll);
    }
    DestroyWindow(view);

    control = create(L"scrollbar", NULL, WS_CHILD | WS_VISIBLE | SBS_VERT, 0, 230, 10, 18, 150, window, 0);
    SetScrollInfo(control, SB_CTL, &info, TRUE);
    memset(&seen, 0, sizeof(seen));
    click(control, 9, 145);
    check(seen.scrolls >= 1 && seen.last_scroll == SB_LINEDOWN, "arrow of a scroll bar control: %d WM_VSCROLL, code %d", seen.scrolls, seen.last_scroll);
    {
        int low = -1, high = -1, pos;

        SendMessageW(control, SBM_GETRANGE, (WPARAM)&low, (LPARAM)&high);
        SendMessageW(control, SBM_SETPOS, 33, TRUE);
        pos = SendMessageW(control, SBM_GETPOS, 0, 0);
        check(low == 0 && high == 99 && pos == 33, "SBM_GETRANGE %d-%d, SBM_GETPOS %d", low, high, pos);
    }
    DestroyWindow(control);
}

static void test_menu(void)
{
    HMENU system = GetSystemMenu(window, FALSE);
    STEP steps[] = { { STEP_WAIT, 500 }, { STEP_MOVE }, { STEP_MOVE }, { STEP_DOWN }, { STEP_UP }, { STEP_WAIT, 800 }, { STEP_KEY, VK_ESCAPE }, { STEP_KEY, VK_ESCAPE }, { STEP_END } };
    STEP keys[] = { { STEP_WAIT, 500 }, { STEP_KEY, VK_DOWN }, { STEP_KEY, VK_DOWN }, { STEP_KEY, VK_RETURN }, { STEP_WAIT, 500 }, { STEP_KEY, VK_ESCAPE }, { STEP_END } };
    HMENU menu = CreatePopupMenu();
    HANDLE thread;
    RECT rect;
    int ret, line = GetSystemMetrics(SM_CYMENU);

    check(GetMenuItemCount(system) == 7 && GetMenuItemID(system, 6) == SC_CLOSE,
          "GetSystemMenu %p: %d items, the last one %x", system, GetMenuItemCount(system), GetMenuItemID(system, 6));

    AppendMenuW(menu, MF_STRING, 501, L"First item");
    AppendMenuW(menu, MF_STRING, 502, L"Second item");
    AppendMenuW(menu, MF_STRING, 503, L"Third item");
    GetWindowRect(window, &rect);
    steps[1].x = rect.left + 60;
    steps[1].y = rect.top + 62;
    steps[2].x = steps[1].x + 5;
    steps[2].y = rect.top + 60 + line + line / 2;

    thread = CreateThread(NULL, 0, input_thread, steps, 0, NULL);
    ret = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, rect.left + 50, rect.top + 60, 0, window, NULL);
    check(ret == 502, "TrackPopupMenu with the mouse %d", ret);
    WaitForSingleObject(thread, 5000);
    CloseHandle(thread);
    pump(100);

    /* Away from the menu: an item below the cursor would be the selected one */
    SetCursorPos(rect.left + 10, rect.top + 10);
    pump(100);

    thread = CreateThread(NULL, 0, input_thread, keys, 0, NULL);
    ret = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, rect.left + 50, rect.top + 60, 0, window, NULL);
    check(ret == 502, "TrackPopupMenu with the keyboard %d", ret);
    WaitForSingleObject(thread, 5000);
    CloseHandle(thread);
    DestroyMenu(menu);
    pump(100);
}

static LRESULT CALLBACK mdi_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    return DefMDIChildProcW(hwnd, msg, wp, lp);
}

static void test_mdi(void)
{
    CLIENTCREATESTRUCT create_client = { NULL, 900 };
    WNDCLASSW wc = { 0 };
    HWND client, one, two;
    RECT a, b;
    BOOL maximized = FALSE;

    wc.lpfnWndProc = mdi_proc;
    wc.hInstance = instance;
    wc.lpszClassName = L"wow64mdi";
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassW(&wc);
    client = CreateWindowExW(0, L"mdiclient", NULL, WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 380, 260, window, (HMENU)1, instance, &create_client);
    one = CreateMDIWindowW(L"wow64mdi", L"one", 0, CW_USEDEFAULT, CW_USEDEFAULT, 200, 120, client, instance, 0);
    two = CreateMDIWindowW(L"wow64mdi", L"two", 0, CW_USEDEFAULT, CW_USEDEFAULT, 200, 120, client, instance, 0);
    check(client && one && two && GetWindowLongW(one, GWL_ID) == 900 && GetWindowLongW(two, GWL_ID) == 901, "MDI client %p and children %p %p", client, one, two);
    check((HWND)SendMessageW(client, WM_MDIGETACTIVE, 0, (LPARAM)&maximized) == two && !maximized, "the last one is active");
    SendMessageW(client, WM_MDITILE, MDITILE_VERTICAL, 0);
    GetWindowRect(one, &a);
    GetWindowRect(two, &b);
    check(a.right - a.left > 100 && a.top == b.top && (a.left >= b.right || b.left >= a.right), "WM_MDITILE %ld,%ld-%ld and %ld,%ld-%ld", a.left, a.top, a.right, b.left, b.top, b.right);
    GetWindowRect(one, &a);
    click(one, (a.right - a.left) / 2, 60);
    check((HWND)SendMessageW(client, WM_MDIGETACTIVE, 0, 0) == one, "a click activates the other one");
    SendMessageW(client, WM_MDIDESTROY, (WPARAM)one, 0);
    check(!IsWindow(one) && (HWND)SendMessageW(client, WM_MDIGETACTIVE, 0, 0) == two, "WM_MDIDESTROY");
    DestroyWindow(client);
}

int main(void)
{
    WNDCLASSW wc = { 0 };

    setvbuf(stdout, NULL, _IONBF, 0);
    printf("wow64wnd: start (sizeof(void*)=%u)\n", (unsigned)sizeof(void *));
    AddVectoredExceptionHandler(1, veh);
    instance = GetModuleHandleW(NULL);
    pIsWindowInDestroy = (void *)GetProcAddress(GetModuleHandleA("user32.dll"), "IsWindowInDestroy");

    wc.lpfnWndProc = wndproc;
    wc.hInstance = instance;
    wc.lpszClassName = L"wow64wnd";
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hIcon = LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
    RegisterClassW(&wc);
    window = CreateWindowExW(WS_EX_TOPMOST, L"wow64wnd", L"wow64wnd", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 40, 420, 320, NULL, NULL, instance, NULL);
    SetForegroundWindow(window);
    pump(500);
    check(window && GetForegroundWindow() == window, "window %p in the foreground", window);

    if (!setjmp(next_group)) test_data();
    if (!setjmp(next_group)) test_defwindowproc();
    if (!setjmp(next_group)) test_mouse();
    if (!setjmp(next_group)) test_props();
    if (!setjmp(next_group)) test_procs();
    if (!setjmp(next_group)) test_dialogs();
    if (!setjmp(next_group)) test_scroll();
    if (!setjmp(next_group)) test_menu();
    if (!setjmp(next_group)) test_mdi();

    memset(&seen, 0, sizeof(seen));
    DestroyWindow(window);
    check(!pIsWindowInDestroy || seen.in_destroy, "IsWindowInDestroy inside WM_NCDESTROY %d", seen.in_destroy);
    printf("wow64wnd: done, %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
