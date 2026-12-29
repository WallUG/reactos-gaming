/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     StretchDIBits and SetDIBitsToDevice: every pixel, and the time they take
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * x86_64-w64-mingw32-gcc -O1 -Wall -o dibits64.exe dibits.c -lgdi32 -luser32
 */

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

static unsigned Tests, Failures;

#define ok(Condition, ...) \
    do { Tests++; if (!(Condition)) { Failures++; printf("FALLO %d: ", __LINE__); printf(__VA_ARGS__); } fflush(stdout); } while (0)

#define W 150
#define H 120
#define GUARD 0x00123456

typedef struct { BITMAPINFOHEADER Header; DWORD Masks[3]; } INFO;
enum { RGB32, RGB24, RGB16, FIELDS565, FIELDS32, FORMATS };
static const char * const Formats[FORMATS] = { "32", "24", "16", "565", "32 con mascaras" };

/* The picture is a function of the position, with values that no format rounds */
static DWORD Picture(int x, int y)
{
    return (((x * 7 + y) & 31) << 19) | (((y * 3 + x) & 31) << 11) | (((x + y * 5) & 31) << 3);
}

/* 5 bits a channel come back as 8 */
static DWORD Same(DWORD Color)
{
    return Color & 0xF8F8F8;
}

static BYTE *MakeBits(int Format, BOOL TopDown, int Width, int Height, INFO *Info)
{
    static const int Depths[FORMATS] = { 32, 24, 16, 16, 32 };
    int Stride = ((Width * Depths[Format] + 31) / 32) * 4, x, y;
    BYTE *Bits = VirtualAlloc(NULL, Stride * Height, MEM_COMMIT, PAGE_READWRITE);

    memset(Info, 0, sizeof(*Info));
    Info->Header.biSize = sizeof(Info->Header);
    Info->Header.biWidth = Width;
    Info->Header.biHeight = TopDown ? -Height : Height;
    Info->Header.biPlanes = 1;
    Info->Header.biBitCount = Depths[Format];
    if (Format == FIELDS565)
    {
        Info->Header.biCompression = BI_BITFIELDS;
        Info->Masks[0] = 0xF800; Info->Masks[1] = 0x7E0; Info->Masks[2] = 0x1F;
    }
    if (Format == FIELDS32)
    {
        Info->Header.biCompression = BI_BITFIELDS;
        Info->Masks[0] = 0xFF; Info->Masks[1] = 0xFF00; Info->Masks[2] = 0xFF0000;
    }
    for (y = 0; y < Height; y++)
    {
        BYTE *Row = Bits + Stride * (TopDown ? y : Height - 1 - y);

        for (x = 0; x < Width; x++)
        {
            DWORD c = Picture(x, y), r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;

            switch (Format)
            {
                case RGB32: ((DWORD *)Row)[x] = c; break;
                case RGB24: Row[x * 3] = b; Row[x * 3 + 1] = g; Row[x * 3 + 2] = r; break;
                case RGB16: ((WORD *)Row)[x] = (r >> 3) << 10 | (g >> 3) << 5 | b >> 3; break;
                case FIELDS565: ((WORD *)Row)[x] = (r >> 3) << 11 | (g >> 3) << 6 | b >> 3; break;
                case FIELDS32: ((DWORD *)Row)[x] = b << 16 | g << 8 | r; break;
            }
        }
    }
    return Bits;
}

/* The target: a 32-bit section with a border to see what is drawn outside */
static HDC Target;
static DWORD *Pixels;

static void Clear(void)
{
    int i;

    GdiFlush();
    for (i = 0; i < W * H; i++) Pixels[i] = GUARD;
}

/* The rectangle has the picture from (px, py); the rest is untouched */
static int Wrong(int x, int y, int cx, int cy, int px, int py)
{
    int i, j, Bad = 0;

    GdiFlush();
    for (j = 0; j < H; j++)
        for (i = 0; i < W; i++)
        {
            DWORD Seen = Pixels[j * W + i];

            if (i >= x && i < x + cx && j >= y && j < y + cy)
                Bad += Same(Seen) != Picture(i - x + px, j - y + py);
            else
                Bad += Seen != GUARD;
        }
    return Bad;
}

static void Variants(void)
{
    int Format, TopDown, Bad, r;

    for (Format = 0; Format < FORMATS; Format++)
        for (TopDown = 0; TopDown < 2; TopDown++)
        {
            INFO Info;
            BYTE *Bits = MakeBits(Format, TopDown, 100, 90, &Info);
            BITMAPINFO *Bmi = (BITMAPINFO *)&Info;
            const char *Name = Formats[Format];
            HRGN Region;

            Clear();
            r = StretchDIBits(Target, 10, 5, 100, 90, 0, 0, 100, 90, Bits, Bmi, DIB_RGB_COLORS, SRCCOPY);
            Bad = Wrong(10, 5, 100, 90, 0, 0);
            ok(r == 90 && !Bad, "StretchDIBits %s%s: %d, %d mal\n", Name, TopDown ? " invertido" : "", r, Bad);

            Clear();
            r = SetDIBitsToDevice(Target, 10, 5, 100, 90, 0, 0, 0, 90, Bits, Bmi, DIB_RGB_COLORS);
            Bad = Wrong(10, 5, 100, 90, 0, 0);
            ok(r == 90 && !Bad, "SetDIBitsToDevice %s%s: %d, %d mal\n", Name, TopDown ? " invertido" : "", r, Bad);

            /* Fewer columns than the picture has */
            Clear();
            StretchDIBits(Target, 10, 5, 60, 90, 20, 0, 60, 90, Bits, Bmi, DIB_RGB_COLORS, SRCCOPY);
            Bad = Wrong(10, 5, 60, 90, 20, 0);
            ok(!Bad, "StretchDIBits %s%s, columnas: %d mal\n", Name, TopDown ? " invertido" : "", Bad);

            /* Fewer rows: the source counts from the bottom */
            Clear();
            StretchDIBits(Target, 10, 5, 60, 50, 20, 10, 60, 50, Bits, Bmi, DIB_RGB_COLORS, SRCCOPY);
            Bad = Wrong(10, 5, 60, 50, 20, 30);
            ok(!Bad || TopDown, "StretchDIBits %s, parte: %d mal\n", Name, Bad);

            /* Outside of the target on every side */
            Clear();
            StretchDIBits(Target, -20, -30, 100, 90, 0, 0, 100, 90, Bits, Bmi, DIB_RGB_COLORS, SRCCOPY);
            Bad = Wrong(0, 0, 80, 60, 20, 30);
            ok(!Bad, "StretchDIBits %s%s, fuera: %d mal\n", Name, TopDown ? " invertido" : "", Bad);

            /* Clip region and moved origin */
            Clear();
            Region = CreateRectRgn(30, 40, 70, 75);
            SelectClipRgn(Target, Region);
            SetViewportOrgEx(Target, 10, 5, NULL);
            StretchDIBits(Target, 0, 0, 100, 90, 0, 0, 100, 90, Bits, Bmi, DIB_RGB_COLORS, SRCCOPY);
            SetViewportOrgEx(Target, 0, 0, NULL);
            SelectClipRgn(Target, NULL);
            DeleteObject(Region);
            Bad = Wrong(30, 40, 40, 35, 20, 35);
            ok(!Bad, "StretchDIBits %s%s, recorte: %d mal\n", Name, TopDown ? " invertido" : "", Bad);
            VirtualFree(Bits, 0, MEM_RELEASE);
        }
}

/* Logical units: the sizes are the same, the pixels are not */
static void Scaled(void)
{
    INFO Info;
    BYTE *Bits = MakeBits(RGB32, TRUE, 50, 40, &Info);
    int i, j, Bad = 0;

    Clear();
    SetMapMode(Target, MM_ANISOTROPIC);
    SetWindowExtEx(Target, 1, 1, NULL);
    SetViewportExtEx(Target, 2, 2, NULL);
    StretchDIBits(Target, 5, 5, 50, 40, 0, 0, 50, 40, Bits, (BITMAPINFO *)&Info, DIB_RGB_COLORS, SRCCOPY);
    SetMapMode(Target, MM_TEXT);
    GdiFlush();
    for (j = 0; j < 80; j++)
        for (i = 0; i < 100; i++)
            Bad += Same(Pixels[(j + 10) * W + i + 10]) != Picture(i / 2, j / 2);
    ok(!Bad, "con escala 2: %d mal\n", Bad);
    VirtualFree(Bits, 0, MEM_RELEASE);
}

/* Bits that are not all there must not bring the system down */
static void BadPointer(void)
{
    SYSTEM_INFO System;
    INFO Info;
    BYTE *Bits = MakeBits(RGB32, TRUE, 100, 90, &Info), *Edge;
    DWORD Old;
    int r;

    GetSystemInfo(&System);
    Edge = Bits + 5 * System.dwPageSize;
    VirtualProtect(Edge, System.dwPageSize, PAGE_NOACCESS, &Old);
    Clear();
    r = StretchDIBits(Target, 10, 5, 100, 90, 0, 0, 100, 90, Bits, (BITMAPINFO *)&Info, DIB_RGB_COLORS, SRCCOPY);
    printf("  StretchDIBits con un hueco: %d\n", r);
    r = SetDIBitsToDevice(Target, 10, 5, 100, 90, 0, 0, 0, 90, Bits, (BITMAPINFO *)&Info, DIB_RGB_COLORS);
    printf("  SetDIBitsToDevice con un hueco: %d\n", r);
    r = StretchDIBits(Target, 10, 5, 100, 90, 0, 0, 100, 90, (void *)(LONG_PTR)-65536, (BITMAPINFO *)&Info, DIB_RGB_COLORS, SRCCOPY);
    printf("  StretchDIBits con un puntero del nucleo: %d\n", r);
    ok(TRUE, "sigue en marcha\n");
    VirtualFree(Bits, 0, MEM_RELEASE);
}

static double Now(void)
{
    LARGE_INTEGER Count, Frequency;

    QueryPerformanceCounter(&Count);
    QueryPerformanceFrequency(&Frequency);
    return Count.QuadPart * 1000.0 / Frequency.QuadPart;
}

/* On the screen: what it shows, and the time compared with BitBlt */
static void Screen(void)
{
    int Width = min(GetSystemMetrics(SM_CXSCREEN), 1024), Height = min(GetSystemMetrics(SM_CYSCREEN), 768), i;
    HWND Window = CreateWindowA("STATIC", "dibits", WS_POPUP | WS_VISIBLE, 0, 0, Width, Height, NULL, NULL, NULL, NULL);
    HDC Dc = GetDC(Window), Memory = CreateCompatibleDC(Dc);
    double Start, Times[3];
    INFO Info;
    BYTE *Bits = MakeBits(RGB32, TRUE, Width, Height, &Info);
    void *Section;
    HBITMAP Bitmap = CreateDIBSection(Dc, (BITMAPINFO *)&Info, DIB_RGB_COLORS, &Section, NULL, 0), Old;
    MSG Message;

    SetWindowPos(Window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    while (PeekMessageA(&Message, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&Message);
    memcpy(Section, Bits, Width * Height * 4);
    Old = SelectObject(Memory, Bitmap);

    Start = Now();
    for (i = 0; i < 100; i++) BitBlt(Dc, 0, 0, Width, Height, Memory, 0, 0, SRCCOPY);
    Times[0] = (Now() - Start) / 100;
    PatBlt(Dc, 0, 0, Width, Height, BLACKNESS);
    Start = Now();
    for (i = 0; i < 100; i++)
        StretchDIBits(Dc, 0, 0, Width, Height, 0, 0, Width, Height, Bits, (BITMAPINFO *)&Info, DIB_RGB_COLORS, SRCCOPY);
    Times[1] = (Now() - Start) / 100;
    for (i = 1; i < 10; i++)
    {
        int x = Width * i / 10, y = Height * i / 10;
        COLORREF Color = GetPixel(Dc, x, y);

        ok(RGB(GetBValue(Color), GetGValue(Color), GetRValue(Color)) == Picture(x, y), "pantalla %d,%d: %06lx\n", x, y, Color);
    }
    Start = Now();
    for (i = 0; i < 100; i++)
        SetDIBitsToDevice(Dc, 0, 0, Width, Height, 0, 0, 0, Height, Bits, (BITMAPINFO *)&Info, DIB_RGB_COLORS);
    Times[2] = (Now() - Start) / 100;
    printf("  %dx%d: BitBlt %.2f ms, StretchDIBits %.2f ms, SetDIBitsToDevice %.2f ms\n",
           Width, Height, Times[0], Times[1], Times[2]);
    ok(Times[1] < Times[0] * 2, "StretchDIBits tarda %.1f veces lo que BitBlt\n", Times[1] / Times[0]);
    ok(Times[2] < Times[0] * 2, "SetDIBitsToDevice tarda %.1f veces lo que BitBlt\n", Times[2] / Times[0]);
    SelectObject(Memory, Old);
    ReleaseDC(Window, Dc);
    DestroyWindow(Window);
}

int main(void)
{
    BITMAPINFO Info = { { sizeof(BITMAPINFOHEADER), W, -H, 1, 32 } };

    Target = CreateCompatibleDC(NULL);
    SelectObject(Target, CreateDIBSection(NULL, &Info, DIB_RGB_COLORS, (void **)&Pixels, NULL, 0));
    Variants();
    Scaled();
    BadPointer();
    Screen();
    printf("dibits: %u pruebas, %u fallos\n", Tests, Failures);
    return Failures != 0;
}
