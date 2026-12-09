/* i386 GUI check for WoW64: register a class and create a window. */
#include <windows.h>
#include <stdio.h>

int main(void)
{
    WNDCLASSA wc = {0};
    HWND hwnd;
    ATOM atom;

    printf("wow64gui: start\n"); fflush(stdout);
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "Wow64Gui";
    atom = RegisterClassA(&wc);
    printf("RegisterClass -> %u (error %lu)\n", atom, GetLastError()); fflush(stdout);
    hwnd = CreateWindowA("Wow64Gui", "wow64 gui", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                         100, 100, 300, 200, NULL, NULL, wc.hInstance, NULL);
    printf("CreateWindow -> %p (error %lu)\n", hwnd, GetLastError()); fflush(stdout);
    if (hwnd) { Sleep(3000); DestroyWindow(hwnd); }
    printf("wow64gui: done\n");
    return hwnd ? 0 : 1;
}
