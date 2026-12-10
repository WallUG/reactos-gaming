/* i386 WoW64 check of hooks: two CBT hooks chained with CallNextHookEx (the
   inner one changes the width of the window being created), WH_CALLWNDPROC,
   WH_GETMESSAGE changing a message, and an out-of-context WinEvent hook. */
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>

#define MARK ((LPVOID)0x5678)

static int failures;
static HHOOK cbt_outer, cbt_inner, cwp_hook, msg_hook, cwp_inner, ret_hook, ret_inner;
static int cwp_inner_calls, inner_winpos_cx, ret_calls, ret_inner_calls;
static LRESULT ret_inner_result;
static int cbt_outer_calls, cbt_inner_calls, cwp_calls, msg_calls, event_calls;
static int created_cx;
static WPARAM cwp_wparam;
static LPARAM cwp_lparam;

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

static LRESULT CALLBACK cbt_inner_proc(int code, WPARAM wparam, LPARAM lparam)
{
    if (code == HCBT_CREATEWND)
    {
        CBT_CREATEWNDA *cbt = (CBT_CREATEWNDA *)lparam;

        if (cbt->lpcs->lpCreateParams == MARK)
        {
            cbt_inner_calls++;
            created_cx = cbt->lpcs->cx;
            cbt->lpcs->cx = 333;
        }
    }
    return CallNextHookEx(cbt_inner, code, wparam, lparam);
}

static LRESULT CALLBACK cbt_outer_proc(int code, WPARAM wparam, LPARAM lparam)
{
    if (code == HCBT_CREATEWND && ((CBT_CREATEWNDA *)lparam)->lpcs->lpCreateParams == MARK)
        cbt_outer_calls++;
    return CallNextHookEx(cbt_outer, code, wparam, lparam);
}

static LRESULT CALLBACK cwp_proc(int code, WPARAM wparam, LPARAM lparam)
{
    const CWPSTRUCT *cwp = (const CWPSTRUCT *)lparam;

    if (code == HC_ACTION && cwp->message == WM_USER + 1)
    {
        cwp_calls++;
        cwp_wparam = cwp->wParam;
        cwp_lparam = cwp->lParam;
    }
    return CallNextHookEx(cwp_hook, code, wparam, lparam);
}

/* Under cwp_proc: reached only through its CallNextHookEx */
static LRESULT CALLBACK cwp_inner_proc(int code, WPARAM wparam, LPARAM lparam)
{
    const CWPSTRUCT *cwp = (const CWPSTRUCT *)lparam;

    if (code == HC_ACTION && cwp->message == WM_USER + 1 && cwp->wParam == 0x11 && cwp->lParam == 0x22)
        cwp_inner_calls++;
    if (code == HC_ACTION && cwp->message == WM_WINDOWPOSCHANGING)
        inner_winpos_cx = ((const WINDOWPOS *)cwp->lParam)->cx;
    return CallNextHookEx(cwp_inner, code, wparam, lparam);
}

static LRESULT CALLBACK ret_proc(int code, WPARAM wparam, LPARAM lparam)
{
    if (code == HC_ACTION && ((const CWPRETSTRUCT *)lparam)->message == WM_USER + 1) ret_calls++;
    return CallNextHookEx(ret_hook, code, wparam, lparam);
}

static LRESULT CALLBACK ret_inner_proc(int code, WPARAM wparam, LPARAM lparam)
{
    const CWPRETSTRUCT *cwpr = (const CWPRETSTRUCT *)lparam;

    if (code == HC_ACTION && cwpr->message == WM_USER + 1)
    {
        ret_inner_calls++;
        ret_inner_result = cwpr->lResult;
    }
    return CallNextHookEx(ret_inner, code, wparam, lparam);
}

static LRESULT CALLBACK getmsg_proc(int code, WPARAM wparam, LPARAM lparam)
{
    MSG *msg = (MSG *)lparam;

    if (code == HC_ACTION && msg->message == WM_USER + 2)
    {
        msg_calls++;
        msg->wParam = 99;
    }
    return CallNextHookEx(msg_hook, code, wparam, lparam);
}

static void CALLBACK event_proc(HWINEVENTHOOK hook, DWORD event, HWND hwnd, LONG object, LONG child,
                                DWORD thread, DWORD time)
{
    (void)hook; (void)hwnd; (void)object; (void)child; (void)thread; (void)time;
    if (event >= EVENT_OBJECT_CREATE && event <= EVENT_OBJECT_SHOW) event_calls++;
}

static LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_USER + 1) return 0x77;
    return DefWindowProcA(hwnd, message, wparam, lparam);
}

int main(void)
{
    HINSTANCE instance = GetModuleHandleA(NULL);
    DWORD thread = GetCurrentThreadId();
    HWINEVENTHOOK event_hook;
    WNDCLASSA wc;
    HWND hwnd;
    RECT rect;
    LRESULT result;
    MSG msg;
    BOOL got;
    int i;

    printf("wow64hook: start\n");

    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance;
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "Wow64Hook";
    check(RegisterClassA(&wc) != 0, "RegisterClass");

    /* Hooks are called newest first: the outer one, then through CallNextHookEx the inner one */
    cbt_inner = SetWindowsHookExA(WH_CBT, cbt_inner_proc, NULL, thread);
    cbt_outer = SetWindowsHookExA(WH_CBT, cbt_outer_proc, NULL, thread);
    cwp_inner = SetWindowsHookExA(WH_CALLWNDPROC, cwp_inner_proc, NULL, thread);
    cwp_hook = SetWindowsHookExA(WH_CALLWNDPROC, cwp_proc, NULL, thread);
    ret_inner = SetWindowsHookExA(WH_CALLWNDPROCRET, ret_inner_proc, NULL, thread);
    ret_hook = SetWindowsHookExA(WH_CALLWNDPROCRET, ret_proc, NULL, thread);
    msg_hook = SetWindowsHookExA(WH_GETMESSAGE, getmsg_proc, NULL, thread);
    check(cbt_inner && cbt_outer && cwp_hook && msg_hook, "SetWindowsHookEx %p %p %p %p",
          cbt_inner, cbt_outer, cwp_hook, msg_hook);
    event_hook = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_SHOW, NULL, event_proc,
                                 GetCurrentProcessId(), 0, WINEVENT_OUTOFCONTEXT);
    check(event_hook != NULL, "SetWinEventHook %p", event_hook);

    hwnd = CreateWindowA("Wow64Hook", "wow64 hook", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                         100, 100, 200, 150, NULL, NULL, instance, MARK);
    check(hwnd != NULL, "CreateWindow -> %p", hwnd);
    if (!hwnd) return 3;
    check(cbt_outer_calls == 1 && cbt_inner_calls == 1, "HCBT_CREATEWND outer %d inner %d",
          cbt_outer_calls, cbt_inner_calls);
    check(created_cx == 200, "HCBT_CREATEWND cx seen %d", created_cx);
    GetWindowRect(hwnd, &rect);
    check(rect.right - rect.left == 333, "width set by the inner hook %ld", rect.right - rect.left);

    result = SendMessageA(hwnd, WM_USER + 1, 0x11, 0x22);
    check(result == 0x77 && cwp_calls >= 1 && cwp_wparam == 0x11 && cwp_lparam == 0x22,
          "WH_CALLWNDPROC calls %d wParam %lx lParam %lx result %lx", cwp_calls,
          (unsigned long)cwp_wparam, (unsigned long)cwp_lparam, (unsigned long)result);

    check(cwp_inner_calls >= 1, "WH_CALLWNDPROC chain: inner hook calls %d", cwp_inner_calls);
    check(ret_calls >= 1 && ret_inner_calls >= 1 && ret_inner_result == 0x77,
          "WH_CALLWNDPROCRET chain: outer %d inner %d result %lx", ret_calls, ret_inner_calls,
          (unsigned long)ret_inner_result);
    SetWindowPos(hwnd, NULL, 0, 0, 280, 150, SWP_NOMOVE | SWP_NOZORDER);
    check(inner_winpos_cx == 280, "WH_CALLWNDPROC chain: WINDOWPOS cx %d", inner_winpos_cx);

    PostMessageA(hwnd, WM_USER + 2, 1, 0);
    got = GetMessageA(&msg, hwnd, WM_USER + 2, WM_USER + 2);
    check(got > 0 && msg_calls >= 1 && msg.wParam == 99, "WH_GETMESSAGE calls %d wParam %lu",
          msg_calls, (unsigned long)msg.wParam);

    for (i = 0; i < 20 && !event_calls; i++)
    {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);
        Sleep(50);
    }
    check(event_calls > 0, "WinEvent calls %d", event_calls);

    check(UnhookWinEvent(event_hook), "UnhookWinEvent");
    check(UnhookWindowsHookEx(ret_hook) && UnhookWindowsHookEx(ret_inner) && UnhookWindowsHookEx(cwp_inner), "UnhookWindowsHookEx chains");
    check(UnhookWindowsHookEx(msg_hook) && UnhookWindowsHookEx(cwp_hook) &&
          UnhookWindowsHookEx(cbt_outer) && UnhookWindowsHookEx(cbt_inner), "UnhookWindowsHookEx");
    check(DestroyWindow(hwnd), "DestroyWindow");

    printf("wow64hook: done, %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
