/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     A surface locked for the CPU must free its page tables
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * The kernel maps a locked surface with MmMapLockedPagesSpecifyCache. Where it
 * crosses into the next page table the first one was forgotten: empty, but
 * never freed. A checked kernel stops then, when the process ends, with
 * "Assertion failed" in MmDeleteProcessAddressSpace, so this program either
 * writes its last line or never comes back.
 *
 * Needs a Direct3D 11 that presents with D3DKMTLock: amd64 with NT6_WDDM_LIBERNT.
 *
 * i686-w64-mingw32-gcc   -O2 -Wall -o locktable32.exe locktable.c -ld3d11 -lgdi32
 * x86_64-w64-mingw32-gcc -O2 -Wall -o locktable64.exe locktable.c -ld3d11 -lgdi32
 */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>

#define MB (1024 * 1024)
#define HOLE 32

static int Zones(char *Hole)
{
    MEMORY_BASIC_INFORMATION Info;
    char *p = Hole;
    int Count = 0;

    while (p < Hole + HOLE * MB && VirtualQuery(p, &Info, sizeof(Info)))
    {
        if (Info.State != MEM_FREE) Count++;
        p = (char *)Info.BaseAddress + Info.RegionSize;
    }
    return Count;
}

/* Direct3D 11 presents by locking its buffers for the CPU: a chain, some frames and out */
static HRESULT Present(HWND Window, UINT Width, UINT Height, char *Hole, int *Mapped)
{
    DXGI_SWAP_CHAIN_DESC Desc = { { Width, Height, { 0, 0 }, DXGI_FORMAT_B8G8R8A8_UNORM }, { 1, 0 } };
    static const FLOAT Color[4] = { 0.2f, 0.4f, 0.6f, 1.0f };
    ID3D11DeviceContext *Context;
    ID3D11RenderTargetView *View;
    ID3D11Texture2D *Back;
    IDXGISwapChain *Chain;
    ID3D11Device *Device;
    HRESULT hr;
    int i;

    Desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    Desc.BufferCount = 2;
    Desc.OutputWindow = Window;
    Desc.Windowed = TRUE;
    Desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    hr = D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION,
                                       &Desc, &Chain, &Device, NULL, &Context);
    if (FAILED(hr)) return hr;
    IDXGISwapChain_GetBuffer(Chain, 0, &IID_ID3D11Texture2D, (void **)&Back);
    ID3D11Device_CreateRenderTargetView(Device, (ID3D11Resource *)Back, NULL, &View);
    for (i = 0; i < 4 && SUCCEEDED(hr); i++)
    {
        ID3D11DeviceContext_OMSetRenderTargets(Context, 1, &View, NULL);
        ID3D11DeviceContext_ClearRenderTargetView(Context, View, Color);
        hr = IDXGISwapChain_Present(Chain, 0, 0);
    }
    if (Hole) *Mapped = Zones(Hole);
    ID3D11RenderTargetView_Release(View);
    ID3D11Texture2D_Release(Back);
    IDXGISwapChain_Release(Chain);
    ID3D11DeviceContext_Release(Context);
    ID3D11Device_Release(Device);
    return hr;
}

static int Child(void)
{
    static char *Block[1024];
    HWND Window = CreateWindowA("STATIC", "tablas", WS_POPUP | WS_VISIBLE, 0, 0, 780, 580, NULL, NULL, NULL, NULL);
    int i, k, Count, Mapped = 0;
    char *Hole = NULL;
    HRESULT hr;

    /* Once in small, so that the DLLs and their threads have their memory */
    hr = Present(Window, 64, 64, NULL, NULL);
    if (FAILED(hr)) { printf("sin Direct3D 11: %08lx\n", hr); return 2; }

    /* Fill the low memory, and leave one hole for the surfaces: anything else
     * there would free the forgotten table with its own last page */
    for (Count = 0; Count < 1024; Count++)
        if (!(Block[Count] = VirtualAlloc(NULL, MB, MEM_RESERVE, PAGE_NOACCESS))) break;
    for (i = 0; i + HOLE < Count && !Hole; i++)
    {
        for (k = 1; k < HOLE && Block[i + k] == Block[i] + k * MB; k++);
        if (k == HOLE) Hole = Block[i];
    }
    if (!Hole)
    {
        printf("sin hueco: %d bloques, el primero en %p\n", Count, Block[0]);
        return 3;
    }
    for (i = 0; i < Count; i++)
        if (Block[i] >= Hole && Block[i] < Hole + HOLE * MB) VirtualFree(Block[i], 0, MEM_RELEASE);

    hr = Present(Window, 780, 580, Hole, &Mapped);
    DestroyWindow(Window);
    printf("hueco de %p: %d zonas, al soltar %d, %08lx\n", Hole, Mapped, Zones(Hole), hr);
    return FAILED(hr) ? 5 : Mapped ? 0 : 4;
}

int main(int argc, char **argv)
{
    int Failures = 0, i;

    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc > 1) return Child();
    for (i = 0; i < 3; i++)
    {
        STARTUPINFOA Startup = { sizeof(Startup) };
        PROCESS_INFORMATION Process;
        char Line[MAX_PATH + 8], Name[MAX_PATH];
        DWORD Code = 1;

        GetModuleFileNameA(NULL, Name, sizeof(Name));
        sprintf(Line, "\"%s\" hijo", Name);
        if (!CreateProcessA(NULL, Line, NULL, NULL, TRUE, 0, NULL, NULL, &Startup, &Process)) return 1;
        WaitForSingleObject(Process.hProcess, INFINITE);
        GetExitCodeProcess(Process.hProcess, &Code);
        if (Code) { Failures++; printf("FALLO: el proceso %d termina con %lu\n", i, Code); }
        CloseHandle(Process.hThread);
        CloseHandle(Process.hProcess);
        /* The address space goes away in a system thread */
        Sleep(500);
    }
    printf("tablas de superficies: 3 pruebas, %d fallos\n", Failures);
    return Failures != 0;
}
