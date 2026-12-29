/*
 * PROJECT:     ReactOS Gaming, NT 6.0
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The count of pending paints of a thread follows the visibility
 *              of its windows: a window hidden with a pending update region
 *              must not leave QS_PAINT set, or a loop that waits for messages
 *              spins for ever; and it must not take the paint of another one.
 *
 *   x86_64-w64-mingw32-gcc -O2 -Wall -o pcnt64.exe paintcount.c -lgdi32
 *   i686-w64-mingw32-gcc -O2 -Wall -o pcnt32.exe paintcount.c -lgdi32
 */
#include <windows.h>
#include <stdio.h>

static int Tests, Failures;
static HWND A, B;
static unsigned PaintsA, PaintsB;

#define ok(c, ...) do { Tests++; if (!(c)) { Failures++; \
    printf("FALLO %d: ", __LINE__); printf(__VA_ARGS__); } } while (0)

static LRESULT CALLBACK WndProc(HWND Wnd, UINT Msg, WPARAM wParam, LPARAM lParam)
{
    if (Msg == WM_PAINT)
    {
        PAINTSTRUCT Ps;

        if (Wnd == A) PaintsA++; else PaintsB++;
        BeginPaint(Wnd, &Ps);
        EndPaint(Wnd, &Ps);
        return 0;
    }
    return DefWindowProcA(Wnd, Msg, wParam, lParam);
}

/* Reads every message; FALSE if they never end */
static BOOL Drain(void)
{
    DWORD Start = GetTickCount();
    MSG Msg;

    while (GetTickCount() - Start < 5000)
    {
        while (PeekMessageA(&Msg, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&Msg);
        if (MsgWaitForMultipleObjects(0, NULL, FALSE, 200, QS_ALLINPUT) == WAIT_TIMEOUT)
            return TRUE;
    }
    return FALSE;
}

static DWORD WINAPI Invalidate(LPVOID Wnd)
{
    InvalidateRect(Wnd, NULL, TRUE);
    return 0;
}

/* The region set by another thread survives the validation done on hiding */
static void InvalidateFromThread(HWND Wnd)
{
    HANDLE Thread = CreateThread(NULL, 0, Invalidate, Wnd, 0, NULL);

    WaitForSingleObject(Thread, INFINITE);
    CloseHandle(Thread);
}

static void SetVisible(HWND Wnd, BOOL Visible)
{
    LONG Style = GetWindowLongA(Wnd, GWL_STYLE);

    SetWindowLongA(Wnd, GWL_STYLE, Visible ? Style | WS_VISIBLE : Style & ~WS_VISIBLE);
}

static void Hide(HWND Wnd, unsigned Way)
{
    if (Way == 0) ShowWindow(Wnd, SW_HIDE);
    else if (Way == 1) SetVisible(Wnd, FALSE);
    else SendMessageA(Wnd, WM_SETREDRAW, FALSE, 0);
}

static void Show(HWND Wnd, unsigned Way)
{
    if (Way == 0) ShowWindow(Wnd, SW_SHOWNA);
    else if (Way == 1) SetVisible(Wnd, TRUE);
    else SendMessageA(Wnd, WM_SETREDRAW, TRUE, 0);
}

#define PENDING() (HIWORD(GetQueueStatus(QS_PAINT)) & QS_PAINT)

int main(void)
{
    static const char *const Ways[] = { "ShowWindow", "SetWindowLong", "WM_SETREDRAW" };
    WNDCLASSA Class = { 0, WndProc };
    unsigned Way;

    Class.lpszClassName = "paintcount";
    Class.hInstance = GetModuleHandleA(NULL);
    Class.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClassA(&Class);

    for (Way = 0; Way < 3; Way++)
    {
        A = CreateWindowA("paintcount", "a", WS_POPUP | WS_VISIBLE, 10, 10, 100, 100, NULL, NULL, Class.hInstance, NULL);
        B = CreateWindowA("paintcount", "b", WS_POPUP | WS_VISIBLE, 200, 10, 100, 100, NULL, NULL, Class.hInstance, NULL);
        ok(Drain(), "%s: los mensajes no acaban al crear\n", Ways[Way]);
        ok(!PENDING(), "%s: pintado pendiente al empezar\n", Ways[Way]);

        /* Hidden with a pending region: nothing left to paint */
        InvalidateFromThread(A);
        ok(PENDING(), "%s: la ventana sucia no pide pintado\n", Ways[Way]);
        Hide(A, Way);
        PaintsA = 0;
        ok(!PENDING(), "%s: la ventana oculta pide pintado\n", Ways[Way]);
        ok(Drain(), "%s: la espera gira en vacio\n", Ways[Way]);
        ok(!PaintsA, "%s: la ventana oculta recibe WM_PAINT\n", Ways[Way]);

        /* The hidden one does not take the paint of the visible one */
        InvalidateFromThread(B);
        PaintsB = 0;
        ok(PENDING(), "%s: la otra ventana no pide pintado\n", Ways[Way]);
        ok(Drain(), "%s: la espera gira en vacio tras pintar la otra\n", Ways[Way]);
        ok(PaintsB == 1, "%s: la otra ventana recibe %u WM_PAINT\n", Ways[Way], PaintsB);

        /* Shown again, it is painted */
        Show(A, Way);
        InvalidateRect(A, NULL, TRUE);
        PaintsA = 0;
        ok(PENDING(), "%s: mostrada de nuevo no pide pintado\n", Ways[Way]);
        ok(Drain(), "%s: la espera gira en vacio al mostrar\n", Ways[Way]);
        ok(PaintsA == 1, "%s: mostrada de nuevo recibe %u WM_PAINT\n", Ways[Way], PaintsA);

        /* Destroyed while hidden and dirty, with the other one dirty */
        InvalidateFromThread(A);
        InvalidateFromThread(B);
        Hide(A, Way);
        DestroyWindow(A);
        PaintsB = 0;
        ok(PENDING(), "%s: al destruir la oculta se pierde el pintado de la otra\n", Ways[Way]);
        ok(Drain(), "%s: la espera gira en vacio al destruir\n", Ways[Way]);
        ok(PaintsB == 1, "%s: tras destruir, la otra recibe %u WM_PAINT\n", Ways[Way], PaintsB);
        DestroyWindow(B);
        Drain();
    }

    printf("cuenta de pintados: %d pruebas, %d fallos\n", Tests, Failures);
    return Failures != 0;
}
