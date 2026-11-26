#include <windows.h>
#include <stdio.h>

static BOOL CALLBACK find_chrome(HWND hwnd, LPARAM param)
{
    char cls[64];
    GetClassNameA(hwnd, cls, sizeof(cls));
    if (!strcmp(cls, "Chrome_WidgetWin_1") && IsWindowVisible(hwnd))
    {
        *(HWND *)param = hwnd;
        return FALSE;
    }
    return TRUE;
}

int main(void)
{
    HWND chrome = NULL, console = GetConsoleWindow();
    char title[256] = "";

    if (console)
        ShowWindow(console, SW_MINIMIZE);
    EnumWindows(find_chrome, (LPARAM)&chrome);
    if (!chrome)
    {
        printf("FRENTE sin ventana de Chrome\n");
        OutputDebugStringA("FRENTE sin ventana de Chrome\n");
        return 1;
    }
    ShowWindow(chrome, SW_MAXIMIZE);
    SetForegroundWindow(chrome);
    BringWindowToTop(chrome);
    RedrawWindow(chrome, NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    GetWindowTextA(chrome, title, sizeof(title));
    printf("FRENTE ventana %p titulo='%s'\n", chrome, title);
    {
        char buf[300];
        snprintf(buf, sizeof(buf), "FRENTE ventana %p titulo='%s'\n", chrome, title);
        OutputDebugStringA(buf);
    }
    return 0;
}
