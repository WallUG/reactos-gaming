/* i386 GUI check for WoW64: register a class, create a window and destroy it.
   "wow64gui [ms]" keeps the window that long (3000 ms by default). Exit code 0
   when the class, the window and its destruction all worked. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    WNDCLASSA wc = {0};
    DWORD hold = argc > 1 ? (DWORD)atoi(argv[1]) : 3000;
    char text[64] = "";
    HWND hwnd;
    ATOM atom;
    BOOL destroyed = FALSE;

    printf("wow64gui: start\n"); fflush(stdout);
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "Wow64Gui";
    atom = RegisterClassA(&wc);
    printf("RegisterClass -> %u\n", atom); fflush(stdout);
    hwnd = CreateWindowA("Wow64Gui", "wow64 gui", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                         100, 100, 300, 200, NULL, NULL, wc.hInstance, NULL);
    printf("CreateWindow -> %p\n", hwnd); fflush(stdout);
    if (hwnd)
    {
        GetWindowTextA(hwnd, text, sizeof(text));
        printf("GetWindowText -> '%s', IsWindowVisible -> %d\n", text, IsWindowVisible(hwnd)); fflush(stdout);
        UpdateWindow(hwnd);
        Sleep(hold);
        destroyed = DestroyWindow(hwnd);
        printf("DestroyWindow -> %d, IsWindow -> %d\n", destroyed, IsWindow(hwnd)); fflush(stdout);
    }
    printf("wow64gui: done\n");
    return (atom && hwnd && destroyed) ? 0 : 1;
}
