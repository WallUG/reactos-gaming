/*
 * PROJECT:     ReactOS Gaming tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Cambios de modo de la pantalla: tamano, dibujo y vuelta al inicial
 *
 * x86_64-w64-mingw32-gcc -O1 -Wall -municode -o modes64.exe modes.c -lgdi32
 * modes64.exe [milisegundos que se deja ver cada modo]
 */

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

static int tests, failures;

static void check(int good, const char *format, ...)
{
    va_list args;

    tests++;
    if (good) return;
    failures++;
    printf("FALLO ");
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    printf(" (error %lu)\n", GetLastError());
}

/* Cuatro cuartos de color y un borde: se ve si el paso de linea es otro */
static void draw(HWND window, int width, int height, const char *step)
{
    static const COLORREF colors[] = { RGB(200, 30, 40), RGB(30, 160, 60), RGB(40, 60, 210), RGB(230, 200, 30) };
    HDC dc = GetDC(window);
    int i;

    for (i = 0; i < 4; i++)
    {
        RECT rect = { (i & 1) * width / 2, (i >> 1) * height / 2,
                      ((i & 1) + 1) * width / 2, ((i >> 1) + 1) * height / 2 };
        HBRUSH brush = CreateSolidBrush(colors[i]);

        FillRect(dc, &rect, brush);
        DeleteObject(brush);
    }
    SelectObject(dc, GetStockObject(NULL_BRUSH));
    SelectObject(dc, GetStockObject(WHITE_PEN));
    Rectangle(dc, 0, 0, width, height);
    GdiFlush();
    for (i = 0; i < 4; i++)
    {
        COLORREF pixel = GetPixel(dc, (i & 1) * width / 2 + width / 4, (i >> 1) * height / 2 + height / 4);

        check(pixel == colors[i], "%s: cuarto %d %06lx", step, i, pixel);
    }
    check(GetPixel(dc, width - 1, height - 1) == RGB(255, 255, 255), "%s: esquina", step);
    ReleaseDC(window, dc);
}

int wmain(int argc, WCHAR **argv)
{
    static const struct { DWORD width, height; } wanted[] =
        { { 800, 600 }, { 1280, 1024 }, { 640, 480 }, { 1280, 720 }, { 1024, 768 } };
    static DEVMODEW list[256];
    DWORD pause = argc > 1 ? _wtoi(argv[1]) : 0;
    DEVMODEW start = { .dmSize = sizeof(start) }, mode = { .dmSize = sizeof(mode) }, now = { .dmSize = sizeof(now) };
    LARGE_INTEGER frequency, before, after;
    HWND window;
    DWORD count, i, n;
    LONG result;
    char step[64];

    QueryPerformanceFrequency(&frequency);
    check(EnumDisplaySettingsW(NULL, ENUM_CURRENT_SETTINGS, &start), "modo actual");
    for (count = 0; count < ARRAYSIZE(list) && (list[count].dmSize = sizeof(mode),
                                                EnumDisplaySettingsW(NULL, count, &list[count])); count++)
    {
        printf("%lux%lux%lu@%lu ", list[count].dmPelsWidth, list[count].dmPelsHeight,
               list[count].dmBitsPerPel, list[count].dmDisplayFrequency);
        for (i = 0; i < count; i++)
        {
            check(list[i].dmPelsWidth != list[count].dmPelsWidth || list[i].dmPelsHeight != list[count].dmPelsHeight ||
                  list[i].dmBitsPerPel != list[count].dmBitsPerPel ||
                  list[i].dmDisplayFrequency != list[count].dmDisplayFrequency,
                  "repetido: %lu (%ls, %lx) y %lu (%ls, %lx)", i, list[i].dmDeviceName, list[i].dmDisplayFlags,
                  count, list[count].dmDeviceName, list[count].dmDisplayFlags);
        }
    }
    printf("\n%lu modos, actual %lux%lu\n", count, start.dmPelsWidth, start.dmPelsHeight);
    check(count != 0, "sin modos");
    for (i = 0; i < count; i++)
        check(list[i].dmDisplayOrientation == start.dmDisplayOrientation, "modo %lu girado", i);

    window = CreateWindowExW(WS_EX_TOPMOST, L"STATIC", L"modes", WS_POPUP | WS_VISIBLE,
                             0, 0, start.dmPelsWidth, start.dmPelsHeight, NULL, NULL, NULL, NULL);
    check(window != NULL, "ventana");
    for (i = 0; i <= ARRAYSIZE(wanted); i++)
    {
        BOOL last = i == ARRAYSIZE(wanted);

        ZeroMemory(&mode, sizeof(mode));
        mode.dmSize = sizeof(mode);
        mode.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
        mode.dmPelsWidth = last ? start.dmPelsWidth : wanted[i].width;
        mode.dmPelsHeight = last ? start.dmPelsHeight : wanted[i].height;
        mode.dmBitsPerPel = 32;
        sprintf(step, "%lux%lu", mode.dmPelsWidth, mode.dmPelsHeight);
        for (n = 0; n < count && (list[n].dmPelsWidth != mode.dmPelsWidth || list[n].dmPelsHeight != mode.dmPelsHeight ||
                                  list[n].dmBitsPerPel != 32); n++);
        if (n == count)
        {
            printf("%s: no esta en la lista\n", step);
            check(!last, "el modo inicial no esta en la lista");
            continue;
        }
        check(ChangeDisplaySettingsExW(NULL, &mode, NULL, CDS_TEST | CDS_FULLSCREEN, NULL) == DISP_CHANGE_SUCCESSFUL,
              "%s: CDS_TEST", step);
        QueryPerformanceCounter(&before);
        result = ChangeDisplaySettingsExW(NULL, last ? NULL : &mode, NULL, last ? 0 : CDS_FULLSCREEN, NULL);
        QueryPerformanceCounter(&after);
        check(result == DISP_CHANGE_SUCCESSFUL, "%s: cambio %ld", step, result);
        check(EnumDisplaySettingsW(NULL, ENUM_CURRENT_SETTINGS, &now), "%s: modo actual", step);
        check(now.dmDisplayOrientation == start.dmDisplayOrientation, "%s: girado", step);
        check(now.dmPelsWidth == mode.dmPelsWidth &&
              now.dmPelsHeight == mode.dmPelsHeight, "%s: queda %lux%lu", step, now.dmPelsWidth, now.dmPelsHeight);
        check(GetSystemMetrics(SM_CXSCREEN) == (int)mode.dmPelsWidth &&
              GetSystemMetrics(SM_CYSCREEN) == (int)mode.dmPelsHeight, "%s: metricas %dx%d", step,
              GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
        SetWindowPos(window, HWND_TOPMOST, 0, 0, mode.dmPelsWidth, mode.dmPelsHeight, SWP_SHOWWINDOW);
        draw(window, mode.dmPelsWidth, mode.dmPelsHeight, step);
        printf("%s: %.0f ms\n", step, (after.QuadPart - before.QuadPart) * 1000.0 / frequency.QuadPart);
        fflush(stdout);
        Sleep(pause);
    }
    DestroyWindow(window);
    printf("%d pruebas, %d fallos\n", tests, failures);
    return failures != 0;
}
