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

static void key(WORD vk, BOOL up)
{
    INPUT in = { 0 };
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vk;
    in.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
    SendInput(1, &in, sizeof(in));
}

static void uni(WCHAR c)
{
    INPUT in[2] = { 0 };
    in[0].type = in[1].type = INPUT_KEYBOARD;
    in[0].ki.wScan = in[1].ki.wScan = c;
    in[0].ki.dwFlags = KEYEVENTF_UNICODE;
    in[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
}

int main(int argc, char **argv)
{
    HWND chrome = NULL, console = GetConsoleWindow();
    char title[256] = "", buf[400];
    const char *url = argc > 1 ? argv[1] : "https://en.wikipedia.org/wiki/ReactOS";
    const char *p;

    if (console)
        ShowWindow(console, SW_MINIMIZE);
    EnumWindows(find_chrome, (LPARAM)&chrome);
    if (!chrome)
    {
        OutputDebugStringA("NAVEGAR sin ventana de Chrome\n");
        return 1;
    }
    ShowWindow(chrome, SW_MAXIMIZE);
    SetForegroundWindow(chrome);
    Sleep(1500);
    key(VK_CONTROL, FALSE);
    key('L', FALSE);
    key('L', TRUE);
    key(VK_CONTROL, TRUE);
    Sleep(800);
    for (p = url; *p; p++)
    {
        uni((WCHAR)*p);
        Sleep(30);
    }
    Sleep(500);
    key(VK_RETURN, FALSE);
    key(VK_RETURN, TRUE);
    GetWindowTextA(chrome, title, sizeof(title));
    snprintf(buf, sizeof(buf), "NAVEGAR %s desde '%s'\n", url, title);
    OutputDebugStringA(buf);
    return 0;
}
