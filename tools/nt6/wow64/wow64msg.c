/* i386 WoW64 message-loop check: WM_PAINT, a child BUTTON and a WM_TIMER
   which ends the loop through PostQuitMessage.
   wow64msg [ticks]: timer ticks (250 ms each, at least 3) before quitting. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

#define ID_BUTTON 1001
#define ID_TIMER  1

static DWORD timer_ticks;
static DWORD ticks_wanted = 3;
static HWND button;

static LRESULT CALLBACK
WindowProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message)
    {
        case WM_CREATE:
            button = CreateWindowA("BUTTON", "Salir", WS_CHILD | WS_VISIBLE,
                                   10, 10, 100, 30, hwnd, (HMENU)ID_BUTTON,
                                   GetModuleHandleA(NULL), NULL);
            return button ? 0 : -1;

        case WM_COMMAND:
            if (LOWORD(wparam) == ID_BUTTON) PostQuitMessage(0);
            return 0;

        case WM_TIMER:
            timer_ticks++;
            if (timer_ticks >= ticks_wanted) PostQuitMessage(0);
            return 0;

        case WM_PAINT:
        {
            PAINTSTRUCT ps;
            static const char text[] = "wow64 messages";

            BeginPaint(hwnd, &ps);
            FillRect(ps.hdc, &ps.rcPaint, (HBRUSH)(COLOR_WINDOW + 1));
            TextOutA(ps.hdc, 20, 60, text, sizeof(text) - 1);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_DESTROY:
            KillTimer(hwnd, ID_TIMER);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcA(hwnd, message, wparam, lparam);
}

int main(int argc, char **argv)
{
    WNDCLASSA wc = {0};
    HWND hwnd;
    MSG msg;
    BOOL destroyed;

    if (argc > 1 && atoi(argv[1]) > 3) ticks_wanted = atoi(argv[1]);
    printf("wow64msg: start\n");
    fflush(stdout);

    wc.lpfnWndProc = WindowProc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "Wow64Msg";
    if (!RegisterClassA(&wc)) return 2;

    hwnd = CreateWindowA("Wow64Msg", "wow64 messages",
                         WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                         100, 100, 360, 220, NULL, NULL, wc.hInstance, NULL);
    if (!hwnd) return 3;
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    if (!SetTimer(hwnd, ID_TIMER, 250, NULL)) return 4;

    while (GetMessageA(&msg, NULL, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    destroyed = DestroyWindow(hwnd);
    printf("wow64msg: timer=%lu button=%p destroyed=%d\n",
           timer_ticks, button, destroyed);
    fflush(stdout);
    return (timer_ticks >= ticks_wanted && button && destroyed) ? 0 : 1;
}
