/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Frames per second that every API puts on a window
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * x86_64-w64-mingw32-gcc -O1 -Wall -o fps64.exe fps.c -lopengl32 -lgdi32 -luser32
 *
 * fps64.exe [width] [height] [times]. A frame is a clear and a present, without vertical
 * sync: what is measured is the way to the screen.
 */

#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <stdio.h>
#include <d3d9.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <GL/gl.h>

static int Width = 800, Height = 600;
static LARGE_INTEGER Frequency;

static double Now(void)
{
    LARGE_INTEGER Count;

    QueryPerformanceCounter(&Count);
    return (double)Count.QuadPart / Frequency.QuadPart;
}

static HWND NewWindow(void)
{
    HWND Window = CreateWindowA("fps", "fps", WS_POPUP | WS_VISIBLE, 0, 0, Width, Height, NULL, NULL, NULL, NULL);
    MSG Message;

    SetWindowPos(Window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    while (PeekMessageA(&Message, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&Message);
    return Window;
}

/* The last colour has to be on the screen, or the frames were not real */
#define RUN(Name, ...) \
    do { \
        double Start = Now(), Time = 0, Last = 0, Longest = 0; \
        int Frames = 0, Slow = 0; \
        COLORREF Seen; \
        HDC Screen = GetDC(NULL); \
        for (;;) { float c = (Frames & 1) ? 1.0f : 0.0f; __VA_ARGS__; Frames++; Time = Now() - Start; \
            if (Time - Last > .008) Slow++; if (Time - Last > Longest) Longest = Time - Last; Last = Time; if (Time > 2 && !(Frames & 1)) break; } \
        Sleep(100); Seen = GetPixel(Screen, Width / 2, Height / 2); ReleaseDC(NULL, Screen); \
        printf("%-28s %8.1f cuadros/s %7.2f ms (%d de mas de 8 ms, el peor %.1f)%s\n", Name, Frames / Time, Time * 1000 / Frames, Slow, Longest * 1000, \
               Seen == RGB(0, 255, 0) ? "" : "  FALLO: no llega a la pantalla"); \
        fflush(stdout); \
    } while (0)

static void Direct3D11(DXGI_SWAP_EFFECT Effect, const char *Name)
{
    HRESULT (WINAPI *Create)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT,
                             const DXGI_SWAP_CHAIN_DESC *, IDXGISwapChain **, ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
    DXGI_SWAP_CHAIN_DESC Desc = { { Width, Height, { 0, 0 }, DXGI_FORMAT_B8G8R8A8_UNORM }, { 1, 0 } };
    ID3D11DeviceContext *Context;
    ID3D11RenderTargetView *View;
    ID3D11Texture2D *Back;
    IDXGISwapChain *Chain;
    ID3D11Device *Device;
    HWND Window = NewWindow();
    HRESULT hr;

    Create = (void *)GetProcAddress(LoadLibraryA("d3d11.dll"), "D3D11CreateDeviceAndSwapChain");
    if (!Create) { printf("%-28s no hay d3d11.dll\n", Name); return; }
    Desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    Desc.BufferCount = Effect >= 3 ? 2 : 1;
    Desc.OutputWindow = Window;
    Desc.Windowed = TRUE;
    Desc.SwapEffect = Effect;
    hr = Create(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &Desc, &Chain, &Device, NULL, &Context);
    if (hr) hr = Create(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &Desc, &Chain, &Device, NULL, &Context);
    if (hr) { printf("%-28s error %#lx\n", Name, hr); DestroyWindow(Window); return; }
    IDXGISwapChain_GetBuffer(Chain, 0, &IID_ID3D11Texture2D, (void **)&Back);
    ID3D11Device_CreateRenderTargetView(Device, (ID3D11Resource *)Back, NULL, &View);
    RUN(Name, {
        float Color[4] = { 0, 1, 1 - c, 1 };
        ID3D11DeviceContext_OMSetRenderTargets(Context, 1, &View, NULL);
        ID3D11DeviceContext_ClearRenderTargetView(Context, View, Color);
        hr = IDXGISwapChain_Present(Chain, 0, 0);
        if (hr) { printf("Present %#lx\n", hr); break; }
    });
    ID3D11RenderTargetView_Release(View);
    ID3D11Texture2D_Release(Back);
    IDXGISwapChain_Release(Chain);
    ID3D11DeviceContext_Release(Context);
    ID3D11Device_Release(Device);
    DestroyWindow(Window);
}

static void Direct3D9(void)
{
    D3DPRESENT_PARAMETERS Parameters = { Width, Height, D3DFMT_X8R8G8B8, 1 };
    IDirect3D9 *(WINAPI *Create)(UINT) = (void *)GetProcAddress(LoadLibraryA("d3d9.dll"), "Direct3DCreate9");
    HWND Window = NewWindow();
    IDirect3DDevice9 *Device;
    IDirect3D9 *Direct3D;
    HRESULT hr;

    if (!Create || !(Direct3D = Create(D3D_SDK_VERSION))) { printf("Direct3D 9 no disponible\n"); return; }
    Parameters.SwapEffect = D3DSWAPEFFECT_DISCARD;
    Parameters.hDeviceWindow = Window;
    Parameters.Windowed = TRUE;
    Parameters.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    hr = IDirect3D9_CreateDevice(Direct3D, 0, D3DDEVTYPE_HAL, Window, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &Parameters, &Device);
    if (hr) { printf("%-28s error %#lx\n", "Direct3D 9", hr); DestroyWindow(Window); return; }
    RUN("Direct3D 9", {
        IDirect3DDevice9_Clear(Device, 0, NULL, D3DCLEAR_TARGET, c ? 0x00FF00 : 0xFFFF, 1, 0);
        IDirect3DDevice9_Present(Device, NULL, NULL, NULL, NULL);
    });
    IDirect3DDevice9_Release(Device);
    IDirect3D9_Release(Direct3D);
    DestroyWindow(Window);
}

static void OpenGL(void)
{
    PIXELFORMATDESCRIPTOR Format = { sizeof(Format), 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 32 };
    BOOL (WINAPI *Interval)(int);
    HWND Window = NewWindow();
    HDC Dc = GetDC(Window);
    HGLRC Context;

    SetPixelFormat(Dc, ChoosePixelFormat(Dc, &Format), &Format);
    Context = wglCreateContext(Dc);
    if (!wglMakeCurrent(Dc, Context)) { printf("OpenGL: error %lu\n", GetLastError()); return; }
    Interval = (void *)wglGetProcAddress("wglSwapIntervalEXT");
    if (Interval) Interval(0);
    RUN("OpenGL", glClearColor(0, 1, 1 - c, 1); glClear(GL_COLOR_BUFFER_BIT); SwapBuffers(Dc));
    wglMakeCurrent(NULL, NULL);
    wglDeleteContext(Context);
    DestroyWindow(Window);
}

static void Gdi(void)
{
    BITMAPINFO Info = { { sizeof(BITMAPINFOHEADER), Width, -Height, 1, 32 } };
    HWND Window = NewWindow();
    HDC Dc = GetDC(Window), Memory = CreateCompatibleDC(Dc);
    DWORD *Bits;
    HGDIOBJ Old = SelectObject(Memory, CreateDIBSection(Dc, &Info, DIB_RGB_COLORS, (void **)&Bits, NULL, 0));
    int i;

    RUN("GDI", {
        DWORD Color = c ? 0x00FF00 : 0x00FFFF;
        GdiFlush();
        for (i = 0; i < Width * Height; i++) Bits[i] = Color;
        BitBlt(Dc, 0, 0, Width, Height, Memory, 0, 0, SRCCOPY);
    });
    DeleteObject(SelectObject(Memory, Old));
    DeleteDC(Memory);
    DestroyWindow(Window);
}

int main(int argc, char **argv)
{
    WNDCLASSA Class = { CS_OWNDC, DefWindowProcA, 0, 0, NULL, NULL, NULL, NULL, NULL, "fps" };
    int Times = argc > 3 ? atoi(argv[3]) : 1;

    if (argc > 2) { Width = atoi(argv[1]); Height = atoi(argv[2]); }
    QueryPerformanceFrequency(&Frequency);
    RegisterClassA(&Class);
    printf("%dx%d\n", Width, Height);
    while (Times--)
    {
        Gdi();
        OpenGL();
        Direct3D11(DXGI_SWAP_EFFECT_DISCARD, "Direct3D 11, copia");
        Direct3D11((DXGI_SWAP_EFFECT)4, "Direct3D 11, intercambio");
        Direct3D9();
    }
    printf("fin\n");
    return 0;
}
