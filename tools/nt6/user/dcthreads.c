/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Windows and their device contexts from several threads at once
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * x86_64-w64-mingw32-gcc -O1 -Wall -o dcthreads64.exe dcthreads.c -lgdi32 -luser32
 */

#include <windows.h>
#include <stdio.h>

#define THREADS 4
#define ROUNDS 300

enum { WINDOW, DC, TYPE, OWNER, PIXEL, RELEASE, DESTROY, KINDS };
static const char * const Names[KINDS] =
    { "CreateWindow", "GetDC", "GetObjectType", "WindowFromDC", "GetPixel", "ReleaseDC", "DestroyWindow" };
static LONG Bad[KINDS], Errors[KINDS], Value[KINDS];

static void Check(BOOL Good, int Kind, LONG Seen)
{
    if (Good) return;
    if (InterlockedIncrement(&Bad[Kind]) == 1)
    {
        Errors[Kind] = GetLastError();
        Value[Kind] = Seen;
    }
}

static LONG Column;

static DWORD WINAPI Thread(void *Class)
{
    int i, X = 300 + 30 * (InterlockedIncrement(&Column) % THREADS);

    for (i = 0; i < ROUNDS; i++)
    {
        HWND Window, Owner;
        COLORREF Color;
        DWORD Type;
        HDC Dc;

        SetLastError(0);
        Window = CreateWindowA(Class, "dc", WS_POPUP | WS_VISIBLE, X, 300 + i % 50, 20, 20, NULL, NULL, NULL, NULL);
        Check(Window != NULL, WINDOW, i);
        if (!Window) continue;
        Dc = GetDC(Window);
        Check(Dc != NULL, DC, i);
        Type = GetObjectType(Dc);
        Check(Type == OBJ_DC, TYPE, Type);
        Owner = WindowFromDC(Dc);
        Check(Owner == Window, OWNER, (LONG)(LONG_PTR)Owner);
        SetPixel(Dc, 5, 5, RGB(0, 0, 255));
        Color = GetPixel(Dc, 5, 5);
        Check(Color == RGB(0, 0, 255), PIXEL, Color);
        Check(ReleaseDC(Window, Dc), RELEASE, i);
        Check(DestroyWindow(Window), DESTROY, i);
    }
    return 0;
}

int main(void)
{
    static const struct { const char *Name; UINT Style; } Classes[] = { { "nt6cache", 0 }, { "nt6own", CS_OWNDC } };
    int c, i, Tests = 0, Failures = 0;

    for (c = 0; c < 2; c++)
    {
        WNDCLASSA Class = { Classes[c].Style, DefWindowProcA, 0, 0, NULL, NULL, NULL, NULL, NULL, Classes[c].Name };
        HANDLE Threads[THREADS];
        DWORD Start = GetTickCount();

        RegisterClassA(&Class);
        memset(Bad, 0, sizeof(Bad));
        for (i = 0; i < THREADS; i++)
            Threads[i] = CreateThread(NULL, 0, Thread, (void *)Classes[c].Name, 0, NULL);
        Tests++;
        if (WaitForMultipleObjects(THREADS, Threads, TRUE, 120000) != WAIT_OBJECT_0)
        {
            Failures++;
            printf("FALLO %s: los hilos no terminan\n", Classes[c].Name);
        }
        for (i = 0; i < KINDS; i++)
        {
            Tests++;
            if (!Bad[i]) continue;
            Failures++;
            printf("FALLO %s: %s, %ld de %d, el primero error %ld, valor %lx\n", Classes[c].Name, Names[i],
                   Bad[i], THREADS * ROUNDS, Errors[i], Value[i]);
        }
        printf("  %s: %lu ms\n", Classes[c].Name, GetTickCount() - Start);
        fflush(stdout);
    }
    printf("dcthreads: %d pruebas, %d fallos\n", Tests, Failures);
    return Failures != 0;
}
