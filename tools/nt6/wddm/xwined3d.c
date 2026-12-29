/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Direct3D 11 on a window of another process, with a strict driver
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * This is what the GPU process of Chrome and Steam does. The driver has to be
 * strictgl.c, next to the program under the name of the Mesa DLL, with Mesa
 * itself as mesareal.dll. WddmDod counts the frames that reach the kernel;
 * the ones drawn with GDI are seen in the color of the window.
 *
 * i686-w64-mingw32-gcc -O1 -Wall -D_WIN32_WINNT=0x600 -DDXGKDDI_INTERFACE_VERSION=0x4002
 *     -DD3D_UMD_INTERFACE_VERSION=0x4002 -D__LIBERNT__ -I <arbol>/sdk/include/wddm
 *     -o xwd32.exe xwined3d.c -lgdi32 -ladvapi32
 */

#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <winternl.h>
#include <d3d11.h>
#include <dxgi.h>

#ifndef _IRQL_requires_max_
#define _IRQL_requires_max_(Irql)
#endif
#ifndef _IRQL_requires_
#define _IRQL_requires_(Irql)
#endif
#ifndef _IRQL_requires_same_
#define _IRQL_requires_same_
#endif

#include <d3dkmthk.h>

#define WM_TEST_PLACE (WM_APP + 1) /* wParam: x | y << 16, lParam: width | height << 16 */
#define WM_TEST_PAINT (WM_APP + 2)

#define GREEN RGB(0, 255, 0)
#define RED   RGB(255, 0, 0)
#define BLUE  RGB(0, 0, 255)

static unsigned Tests, Failures;
static const char *Case;
static HMODULE Gdi;
static D3DKMT_HANDLE Adapter;
static ID3D11Device *Device;
static ID3D11DeviceContext *Context;
static HRESULT hr;

/* Also to the serial port: the output file is not on the disk until the end */
static void Say(const char *Format, ...)
{
    char Text[512];
    va_list Args;

    va_start(Args, Format);
    vsnprintf(Text, sizeof(Text), Format, Args);
    va_end(Args);
    printf("%s", Text);
    fflush(stdout);
    OutputDebugStringA(Text);
}

#define ok(Condition, ...) \
    do { Tests++; if (!(Condition)) { Failures++; Say("FALLO %d (%s): ", __LINE__, Case); Say(__VA_ARGS__); } } while (0)

/* The private data that WddmDod answers to KMTQAITYPE_UMDRIVERPRIVATE */
typedef struct
{
    ULONG Signature, Size, CommitVidPnCount, PresentCount, PresentBytes, PresentFailures;
    ULONG FrameBufferChecksum, FrameBufferWidth, FrameBufferHeight, FrameBufferBpp;
    ULONG SourceOwnerCount, LastSourceId, PresentSurfaceCount;
    ULONG_PTR LastSurface;
    ULONG LastSurfaceWidth, LastSurfaceHeight, LastSurfaceBytesPerPixel;
    LONG LastSurfacePitch;
    RECT LastSourceRect, LastTargetRect;
    UINT LastPresentSourceId;
} DOD_DATA;

static NTSTATUS Kmt(const char *Name, void *Data)
{
    NTSTATUS (WINAPI *Function)(void *) = (void *)GetProcAddress(Gdi, Name);

    return Function ? Function(Data) : (NTSTATUS)0xC0000139;
}

static ULONG Frames(RECT *Where)
{
    D3DKMT_QUERYADAPTERINFO Info = {0};
    DOD_DATA Data = {0};

    Info.hAdapter = Adapter;
    Info.Type = KMTQAITYPE_UMDRIVERPRIVATE;
    Info.pPrivateDriverData = &Data;
    Info.PrivateDriverDataSize = sizeof(Data);
    Kmt("D3DKMTQueryAdapterInfo", &Info);
    if (Where) *Where = Data.LastTargetRect;
    return Data.PresentSurfaceCount;
}

static COLORREF Center(HWND Window)
{
    HDC Dc = GetDC(NULL);
    COLORREF Color;
    RECT Rect;

    GetWindowRect(Window, &Rect);
    Color = GetPixel(Dc, (Rect.left + Rect.right) / 2, (Rect.top + Rect.bottom) / 2);
    ReleaseDC(NULL, Dc);
    return Color;
}

/* How many of the corners and the center of a window have the color */
static unsigned Filled(HWND Window, COLORREF Color)
{
    HDC Dc = GetDC(NULL);
    unsigned Count = 0, X, Y;
    RECT Rect;

    GetWindowRect(Window, &Rect);
    for (Y = 0; Y < 3; Y++)
    {
        for (X = 0; X < 3; X++)
        {
            Count += GetPixel(Dc, Rect.left + X * (Rect.right - Rect.left - 1) / 2,
                              Rect.top + Y * (Rect.bottom - Rect.top - 1) / 2) == Color;
        }
    }
    ReleaseDC(NULL, Dc);
    return Count;
}

static BOOL CALLBACK CountWindow(HWND Window, LPARAM Param)
{
    char Name[64] = "";
    DWORD Process;

    /* Its thread does not read messages: the title cannot be asked for */
    GetWindowThreadProcessId(Window, &Process);
    GetClassNameA(Window, Name, sizeof(Name));
    if (Process == GetCurrentProcessId() && !strcmp(Name, "WineD3D_OpenGL")
            && (GetWindowLongA(Window, GWL_STYLE) & (WS_POPUP | WS_DISABLED)) == (WS_POPUP | WS_DISABLED))
        ++*(unsigned *)Param;
    return TRUE;
}

static unsigned Hidden(void)
{
    unsigned Count = 0;

    EnumWindows(CountWindow, (LPARAM)&Count);
    return Count;
}

/* Draws off the screen and reads it back: everything sent before is done */
static void Sync(void)
{
    D3D11_TEXTURE2D_DESC Desc = { 16, 16, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET };
    static const float Color[4] = { 0, 1, 0, 1 };
    D3D11_MAPPED_SUBRESOURCE Map;
    ID3D11Texture2D *Target = NULL, *Staging = NULL;
    ID3D11RenderTargetView *View = NULL;

    hr = ID3D11Device_CreateTexture2D(Device, &Desc, NULL, &Target);
    ok(hr == S_OK, "textura %#lx\n", hr);
    Desc.Usage = D3D11_USAGE_STAGING;
    Desc.BindFlags = 0;
    Desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr = ID3D11Device_CreateTexture2D(Device, &Desc, NULL, &Staging);
    ok(hr == S_OK, "textura de lectura %#lx\n", hr);
    if (!Target || !Staging) return;
    ID3D11Device_CreateRenderTargetView(Device, (ID3D11Resource *)Target, NULL, &View);
    ID3D11DeviceContext_ClearRenderTargetView(Context, View, Color);
    ID3D11DeviceContext_CopyResource(Context, (ID3D11Resource *)Staging, (ID3D11Resource *)Target);
    hr = ID3D11DeviceContext_Map(Context, (ID3D11Resource *)Staging, 0, D3D11_MAP_READ, 0, &Map);
    ok(hr == S_OK, "Map %#lx\n", hr);
    if (!hr)
    {
        ok(*(DWORD *)Map.pData == 0xFF00FF00, "fuera de pantalla se lee %#lx\n", *(DWORD *)Map.pData);
        ID3D11DeviceContext_Unmap(Context, (ID3D11Resource *)Staging, 0);
    }
    ID3D11RenderTargetView_Release(View);
    ID3D11Texture2D_Release(Staging);
    ID3D11Texture2D_Release(Target);
}

static IDXGISwapChain *Chain(HWND Window)
{
    DXGI_SWAP_CHAIN_DESC Desc = {{0}};
    IDXGISwapChain *Result = NULL;
    IDXGIFactory *Factory;
    IDXGIAdapter *Card;
    IDXGIDevice *Dxgi;

    ID3D11Device_QueryInterface(Device, &IID_IDXGIDevice, (void **)&Dxgi);
    IDXGIDevice_GetAdapter(Dxgi, &Card);
    IDXGIAdapter_GetParent(Card, &IID_IDXGIFactory, (void **)&Factory);
    Desc.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    Desc.SampleDesc.Count = 1;
    Desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    Desc.BufferCount = 1;
    Desc.OutputWindow = Window;
    Desc.Windowed = TRUE;
    hr = IDXGIFactory_CreateSwapChain(Factory, (IUnknown *)Device, &Desc, &Result);
    ok(hr == S_OK, "CreateSwapChain %#lx\n", hr);
    IDXGIFactory_Release(Factory);
    IDXGIAdapter_Release(Card);
    IDXGIDevice_Release(Dxgi);
    return Result;
}

/* Presents some frames of a color; returns how many reached the kernel */
static ULONG Show(IDXGISwapChain *Swap, COLORREF Color, unsigned Count, RECT *Where)
{
    float Clear[4] = { GetRValue(Color) / 255.f, GetGValue(Color) / 255.f, GetBValue(Color) / 255.f, 1 };
    ID3D11RenderTargetView *View;
    ID3D11Texture2D *Back;
    ULONG Before = Frames(NULL);

    while (Count--)
    {
        hr = IDXGISwapChain_GetBuffer(Swap, 0, &IID_ID3D11Texture2D, (void **)&Back);
        ok(hr == S_OK, "GetBuffer %#lx\n", hr);
        if (hr) return 0;
        ID3D11Device_CreateRenderTargetView(Device, (ID3D11Resource *)Back, NULL, &View);
        ID3D11DeviceContext_ClearRenderTargetView(Context, View, Clear);
        ID3D11RenderTargetView_Release(View);
        ID3D11Texture2D_Release(Back);
        hr = IDXGISwapChain_Present(Swap, 0, 0);
        ok(hr == S_OK, "Present %#lx\n", hr);
    }
    Sync();
    return Frames(Where) - Before;
}

#define where(R, L, T, W, H, What) \
    ok((R).left == (L) && (R).top == (T) && (R).right == (L) + (W) && (R).bottom == (T) + (H), \
       What ": (%ld,%ld)-(%ld,%ld), se esperaba (%d,%d)-(%d,%d)\n", \
       (R).left, (R).top, (R).right, (R).bottom, (int)(L), (int)(T), (int)((L) + (W)), (int)((T) + (H)))

static void Place(HWND Window, int X, int Y, int Width, int Height)
{
    SendMessageA(Window, WM_TEST_PLACE, MAKELONG(X, Y), MAKELONG(Width, Height));
}

static int Child(HWND A, HWND B)
{
    PFN_D3D11_CREATE_DEVICE Create = (void *)GetProcAddress(LoadLibraryA("d3d11.dll"), "D3D11CreateDevice");
    D3DKMT_OPENADAPTERFROMHDC Open = {0};
    IDXGISwapChain *First, *Second, *Third;
    HWND Own;
    ULONG Count;
    RECT R;

    Open.hDc = GetDC(NULL);
    ok(!Kmt("D3DKMTOpenAdapterFromHdc", &Open), "sin adaptador\n");
    ReleaseDC(NULL, Open.hDc);
    Adapter = Open.hAdapter;

    hr = Create ? Create(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &Device, NULL, &Context) : E_FAIL;
    ok(hr == S_OK, "D3D11CreateDevice %#lx\n", hr);
    if (hr) return 1;
    ok(GetModuleHandleA("mesareal.dll") != NULL, "el controlador no es strictgl\n");

    if (!strcmp(Case, "draw"))
    {
        static const struct { int Width, Height; } Sizes[] = { { 400, 300 }, { 240, 160 }, { 500, 20 }, { 420, 320 } };
        unsigned i;

        /* A browser makes its window tiny and gives it the size later: the
           driver has to know the size of the hidden window every time */
        Place(A, 200, 120, 120, 2);
        if (!(First = Chain(A))) return 1;
        Show(First, BLUE, 3, NULL);
        ok(Filled(A, BLUE) == 9, "ventana de 120x2: %u puntos de 9\n", Filled(A, BLUE));
        for (i = 0; i < ARRAYSIZE(Sizes); i++)
        {
            Place(A, 200, 120, Sizes[i].Width, Sizes[i].Height);
            hr = IDXGISwapChain_ResizeBuffers(First, 0, 0, 0, DXGI_FORMAT_UNKNOWN, 0);
            ok(hr == S_OK, "ResizeBuffers %#lx\n", hr);
            SendMessageA(A, WM_TEST_PAINT, 0, 0);
            Show(First, RED, 1, NULL);
            ok(Filled(A, RED) == 9, "a %dx%d, primer fotograma: %u puntos de 9\n", Sizes[i].Width, Sizes[i].Height, Filled(A, RED));
            Show(First, BLUE, 1, NULL);
            ok(Filled(A, BLUE) == 9, "a %dx%d, segundo fotograma: %u puntos de 9\n", Sizes[i].Width, Sizes[i].Height, Filled(A, BLUE));
        }
        ok(Hidden() == 1, "%u ventanas ocultas\n", Hidden());
        IDXGISwapChain_Release(First);
        Sync();
        ok(!Hidden(), "quedan %u ventanas ocultas\n", Hidden());
        return Failures != 0;
    }

    if (!(First = Chain(A))) return 1;

    if (!strcmp(Case, "gdi") || !strcmp(Case, "never") || !strcmp(Case, "soft"))
    {
        /* Every frame has to be seen, before and after giving up */
        Count = Show(First, RED, 1, NULL);
        ok(!Count, "%lu fotogramas en el nucleo\n", Count);
        ok(Center(A) == RED, "primer fotograma: color %#lx\n", Center(A));
        ok(Hidden() == (Case[0] != 'g'), "%u ventanas ocultas\n", Hidden());
        Count = Show(First, BLUE, 30, NULL);
        ok(!Count, "%lu fotogramas en el nucleo\n", Count);
        ok(Center(A) == BLUE, "tras 30 fotogramas: color %#lx\n", Center(A));
        Show(First, RED, 1, NULL);
        ok(Center(A) == RED, "ultimo fotograma: color %#lx\n", Center(A));
        IDXGISwapChain_Release(First);
        Sync();
        ok(!Hidden(), "quedan %u ventanas ocultas\n", Hidden());
        return Failures != 0;
    }

    if (!strcmp(Case, "visible"))
    {
        /* The driver skips hidden windows: GDI draws until the second chance */
        Show(First, RED, 1, NULL);
        ok(Center(A) == RED, "primer fotograma: color %#lx\n", Center(A));
        Count = Show(First, RED, 20, &R);
        ok(Count > 0, "el segundo intento no llega al nucleo\n");
        where(R, 100, 60, 320, 200, "segundo intento");
    }
    else
    {
        Count = Show(First, RED, 1, &R);
        ok(Count == 1, "%lu fotogramas en el nucleo\n", Count);
        where(R, 100, 60, 320, 200, "ventana ajena");
        ok(Center(A) == GREEN, "el fotograma se pinta tambien con GDI, color %#lx\n", Center(A));
    }
    ok(Hidden() == 1, "%u ventanas ocultas\n", Hidden());

    /* From here on the GPU is enough */
    SendMessageA(A, WM_TEST_PAINT, 0, 0);
    Count = Show(First, BLUE, 10, &R);
    ok(Count == 10, "llegan %lu fotogramas de 10\n", Count);
    ok(Center(A) == GREEN, "la ventana se sigue pintando con GDI, color %#lx\n", Center(A));

    /* The window moves and changes its size */
    Place(A, 200, 120, 320, 200);
    Count = Show(First, RED, 1, &R);
    ok(Count == 1, "movida: %lu fotogramas\n", Count);
    where(R, 200, 120, 320, 200, "ventana movida");
    Place(A, 200, 120, 240, 160);
    hr = IDXGISwapChain_ResizeBuffers(First, 0, 0, 0, DXGI_FORMAT_UNKNOWN, 0);
    ok(hr == S_OK, "ResizeBuffers %#lx\n", hr);
    Count = Show(First, RED, 1, &R);
    ok(Count == 1, "encogida: %lu fotogramas\n", Count);
    where(R, 200, 120, 240, 160, "ventana encogida");

    /* Two chains of the same device take turns */
    if ((Second = Chain(B)))
    {
        unsigned Turn;

        if (!strcmp(Case, "visible")) Show(Second, RED, 20, NULL);
        for (Turn = 0; Turn < 3; Turn++)
        {
            Count = Show(Second, RED, 1, &R);
            ok(Count == 1, "segunda cadena: %lu fotogramas\n", Count);
            where(R, 400, 300, 100, 50, "segunda cadena");
            Count = Show(First, BLUE, 1, &R);
            ok(Count == 1, "primera cadena: %lu fotogramas\n", Count);
            where(R, 200, 120, 240, 160, "primera cadena");
        }
        ok(Hidden() == 2, "%u ventanas ocultas con dos cadenas\n", Hidden());
        Show(Second, RED, 1, NULL);
        IDXGISwapChain_Release(Second);
    }
    /* The context was on the chain that is gone */
    Sync();
    ok(Hidden() == 1, "%u ventanas ocultas tras soltar una\n", Hidden());
    Count = Show(First, RED, 1, &R);
    ok(Count == 1, "tras soltar la segunda: %lu fotogramas\n", Count);
    where(R, 200, 120, 240, 160, "tras soltar la segunda");
    IDXGISwapChain_Release(First);
    Sync();
    ok(!Hidden(), "quedan %u ventanas ocultas\n", Hidden());

    /* Again on the same window */
    if ((First = Chain(A)))
    {
        if (!strcmp(Case, "visible")) Show(First, RED, 20, NULL);
        Count = Show(First, RED, 2, &R);
        ok(Count == 2, "cadena nueva: %lu fotogramas de 2\n", Count);
        where(R, 200, 120, 240, 160, "cadena nueva");
    }

    /* The windows of the process need none of this */
    Own = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, "STATIC", "", WS_POPUP | WS_VISIBLE, 10, 320, 80, 60, NULL, NULL, NULL, NULL);
    if ((Third = Chain(Own)))
    {
        Count = Show(Third, RED, 2, &R);
        ok(Count == 2, "ventana propia: %lu fotogramas de 2\n", Count);
        where(R, 10, 320, 80, 60, "ventana propia");
        ok(Hidden() == 1, "%u ventanas ocultas con una propia\n", Hidden());
        IDXGISwapChain_Release(Third);
    }
    if (First) IDXGISwapChain_Release(First);
    DestroyWindow(Own);
    Sync();
    ok(!Hidden(), "al final quedan %u ventanas ocultas\n", Hidden());
    ID3D11DeviceContext_Release(Context);
    ID3D11Device_Release(Device);
    return Failures != 0;
}

static LRESULT CALLBACK Proc(HWND Window, UINT Message, WPARAM WParam, LPARAM LParam)
{
    switch (Message)
    {
        case WM_TEST_PLACE:
            return SetWindowPos(Window, NULL, LOWORD(WParam), HIWORD(WParam), LOWORD(LParam), HIWORD(LParam), SWP_NOZORDER | SWP_NOACTIVATE);
        case WM_TEST_PAINT:
            return RedrawWindow(Window, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);
    }
    return DefWindowProcA(Window, Message, WParam, LParam);
}

static BOOL StartDod(void)
{
    SC_HANDLE Manager = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    SC_HANDLE Service = Manager ? OpenServiceW(Manager, L"WddmDod", SERVICE_START | SERVICE_QUERY_STATUS) : NULL;
    BOOL Result = Service && (StartServiceW(Service, 0, NULL) || GetLastError() == ERROR_SERVICE_ALREADY_RUNNING);

    if (!Result) printf("WddmDod: error %lu\n", GetLastError());
    if (Service) CloseServiceHandle(Service);
    if (Manager) CloseServiceHandle(Manager);
    return Result;
}

int main(int argc, char **argv)
{
    static const struct { const char *Name, *Driver, *Config; } Cases[] =
    {
        /* The driver is a software one, but has to be taken for a card */
        { "gpu", "", "SoftwareGdiPresent=0" },
        { "visible", "visible", "SoftwareGdiPresent=0" },
        { "never", "never", "SoftwareGdiPresent=0" },
        { "gdi", "", "PresentProxy=0,SoftwareGdiPresent=0" },
        { "draw", "draw", "SoftwareGdiPresent=0" },
        { "soft", "", "" },
    };
    PROCESS_INFORMATION Process;
    STARTUPINFOA Startup = {sizeof(Startup)};
    char Path[MAX_PATH], Line[MAX_PATH + 64];
    WNDCLASSA Class = {0};
    int Result = 0;
    unsigned i;
    HWND A, B;
    DWORD Code;
    MSG Message;

    Gdi = LoadLibraryA("gdi32.dll");
    if (argc == 4)
    {
        Case = argv[1];
        Result = Child((HWND)(LONG_PTR)strtol(argv[2], NULL, 0), (HWND)(LONG_PTR)strtol(argv[3], NULL, 0));
        Say("d3d11 en ventana ajena (%s): %u pruebas, %u fallos\n", Case, Tests, Failures);
        return Result;
    }

    if (!StartDod()) return 0;
    Class.lpfnWndProc = Proc;
    Class.hInstance = GetModuleHandleA(NULL);
    Class.lpszClassName = "xwined3d";
    Class.hbrBackground = CreateSolidBrush(GREEN);
    RegisterClassA(&Class);
    GetModuleFileNameA(NULL, Path, sizeof(Path));

    for (i = 0; i < ARRAYSIZE(Cases); i++)
    {
        DWORD Start = GetTickCount();

        if (argc == 2 && strcmp(argv[1], Cases[i].Name)) continue;
        A = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, "xwined3d", "", WS_POPUP | WS_VISIBLE, 100, 60, 320, 200, NULL, NULL, NULL, NULL);
        B = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, "xwined3d", "", WS_POPUP | WS_VISIBLE, 400, 300, 100, 50, NULL, NULL, NULL, NULL);
        UpdateWindow(A);
        UpdateWindow(B);
        SetEnvironmentVariableA("STRICTGL", Cases[i].Driver[0] ? Cases[i].Driver : NULL);
        SetEnvironmentVariableA("WINE_D3D_CONFIG", Cases[i].Config[0] ? Cases[i].Config : NULL);
        sprintf(Line, "\"%s\" %s 0x%lx 0x%lx", Path, Cases[i].Name, (ULONG)(ULONG_PTR)A, (ULONG)(ULONG_PTR)B);
        if (!CreateProcessA(NULL, Line, NULL, NULL, TRUE, 0, NULL, NULL, &Startup, &Process))
        {
            printf("CreateProcess: error %lu\n", GetLastError());
            return 1;
        }
        while (MsgWaitForMultipleObjects(1, &Process.hProcess, FALSE, 1000, QS_ALLINPUT) != WAIT_OBJECT_0)
        {
            while (PeekMessageA(&Message, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&Message);
            if (GetTickCount() - Start > 180000)
            {
                Say("FALLO (%s): no termina\n", Cases[i].Name);
                TerminateProcess(Process.hProcess, 99);
                WaitForSingleObject(Process.hProcess, 5000);
                break;
            }
        }
        GetExitCodeProcess(Process.hProcess, &Code);
        if (Code)
        {
            Say("%s: salida %#lx\n", Cases[i].Name, Code);
            Result = 1;
        }
        CloseHandle(Process.hThread);
        CloseHandle(Process.hProcess);
        DestroyWindow(A);
        DestroyWindow(B);
        fflush(stdout);
    }
    return Result;
}
