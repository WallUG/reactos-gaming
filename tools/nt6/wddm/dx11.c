/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Direct3D 11 on every adapter: clear, draw, compute and present
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * x86_64-w64-mingw32-gcc -O1 -Wall -o dx1164.exe dx11.c -lgdi32 -luser32
 *
 * Every result is read back and compared: a device that is created and draws
 * nothing is a failure. With "ver" the window stays for five seconds.
 */

#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <stdio.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d3dcompiler.h>

static unsigned Tests, Failures;
static HRESULT hr;

#define ok(Condition, ...) \
    do { Tests++; if (!(Condition)) { Failures++; printf("FALLO %d: ", __LINE__); printf(__VA_ARGS__); } fflush(stdout); } while (0)

#define SIZE 64

static pD3DCompile Compile;
static PFN_D3D11_CREATE_DEVICE CreateDevice;
static HRESULT (WINAPI *CreateFactory)(REFIID, void **);

static const char VertexSource[] =
    "float4 main(uint id : SV_VertexID) : SV_Position\n"
    "{ float2 uv = float2((id << 1) & 2, id & 2);\n"
    "  return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1); }\n";
static const char PixelSource[] =
    "float4 main(float4 p : SV_Position) : SV_Target\n"
    "{ return p.x < 32 ? float4(1, 0, 0, 1) : float4(0, 0, 1, 1); }\n";
static const char ComputeSource[] =
    "RWBuffer<uint> u;\n"
    "[numthreads(4, 1, 1)]\n"
    "void main(uint3 id : SV_DispatchThreadID) { u[id.x] = id.x * 3 + 1; }\n";

static ID3DBlob *Shader(const char *Source, const char *Target)
{
    ID3DBlob *Code = NULL, *Errors = NULL;

    if (!Compile) return NULL;
    hr = Compile(Source, strlen(Source), NULL, NULL, NULL, "main", Target, 0, 0, &Code, &Errors);
    ok(hr == S_OK, "D3DCompile %s: %#lx %s\n", Target, hr, Errors ? (char *)ID3D10Blob_GetBufferPointer(Errors) : "");
    if (Errors) ID3D10Blob_Release(Errors);
    return Code;
}

static void ReadTexture(ID3D11Device *Device, ID3D11DeviceContext *Context, ID3D11Texture2D *Texture,
                        DWORD *Left, DWORD *Right)
{
    D3D11_TEXTURE2D_DESC Desc;
    D3D11_MAPPED_SUBRESOURCE Map;
    ID3D11Texture2D *Staging = NULL;

    *Left = *Right = 0xDEADBEEF;
    ID3D11Texture2D_GetDesc(Texture, &Desc);
    Desc.Usage = D3D11_USAGE_STAGING;
    Desc.BindFlags = 0;
    Desc.MiscFlags = 0;
    Desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr = ID3D11Device_CreateTexture2D(Device, &Desc, NULL, &Staging);
    ok(hr == S_OK, "CreateTexture2D staging %#lx\n", hr);
    if (hr) return;
    ID3D11DeviceContext_CopyResource(Context, (ID3D11Resource *)Staging, (ID3D11Resource *)Texture);
    hr = ID3D11DeviceContext_Map(Context, (ID3D11Resource *)Staging, 0, D3D11_MAP_READ, 0, &Map);
    ok(hr == S_OK, "Map %#lx\n", hr);
    if (!hr)
    {
        *Left = *(DWORD *)((char *)Map.pData + Map.RowPitch * 10 + 4 * 10);
        *Right = *(DWORD *)((char *)Map.pData + Map.RowPitch * 10 + 4 * 50);
        ID3D11DeviceContext_Unmap(Context, (ID3D11Resource *)Staging, 0);
    }
    ID3D11Texture2D_Release(Staging);
}

static void Draw(ID3D11Device *Device, ID3D11DeviceContext *Context, ID3D11RenderTargetView *View)
{
    ID3DBlob *Code;
    ID3D11VertexShader *Vs = NULL;
    ID3D11PixelShader *Ps = NULL;
    D3D11_VIEWPORT Viewport = { 0, 0, SIZE, SIZE, 0, 1 };

    if ((Code = Shader(VertexSource, "vs_4_0")))
    {
        hr = ID3D11Device_CreateVertexShader(Device, ID3D10Blob_GetBufferPointer(Code), ID3D10Blob_GetBufferSize(Code), NULL, &Vs);
        ok(hr == S_OK, "CreateVertexShader %#lx\n", hr);
        ID3D10Blob_Release(Code);
    }
    if ((Code = Shader(PixelSource, "ps_4_0")))
    {
        hr = ID3D11Device_CreatePixelShader(Device, ID3D10Blob_GetBufferPointer(Code), ID3D10Blob_GetBufferSize(Code), NULL, &Ps);
        ok(hr == S_OK, "CreatePixelShader %#lx\n", hr);
        ID3D10Blob_Release(Code);
    }
    if (Vs && Ps)
    {
        ID3D11DeviceContext_OMSetRenderTargets(Context, 1, &View, NULL);
        ID3D11DeviceContext_RSSetViewports(Context, 1, &Viewport);
        ID3D11DeviceContext_IASetPrimitiveTopology(Context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D11DeviceContext_VSSetShader(Context, Vs, NULL, 0);
        ID3D11DeviceContext_PSSetShader(Context, Ps, NULL, 0);
        ID3D11DeviceContext_Draw(Context, 3, 0);
    }
    if (Vs) ID3D11VertexShader_Release(Vs);
    if (Ps) ID3D11PixelShader_Release(Ps);
}

static void TestTexture(ID3D11Device *Device, ID3D11DeviceContext *Context)
{
    static const float Green[] = { 0, 1, 0, 1 };
    D3D11_TEXTURE2D_DESC Desc = { SIZE, SIZE, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1, 0 } };
    ID3D11Texture2D *Texture = NULL;
    ID3D11RenderTargetView *View = NULL;
    DWORD Left, Right;

    Desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    hr = ID3D11Device_CreateTexture2D(Device, &Desc, NULL, &Texture);
    ok(hr == S_OK, "CreateTexture2D %#lx\n", hr);
    if (hr) return;
    hr = ID3D11Device_CreateRenderTargetView(Device, (ID3D11Resource *)Texture, NULL, &View);
    ok(hr == S_OK, "CreateRenderTargetView %#lx\n", hr);
    if (!hr)
    {
        ID3D11DeviceContext_ClearRenderTargetView(Context, View, Green);
        ReadTexture(Device, Context, Texture, &Left, &Right);
        ok(Left == 0xFF00FF00 && Right == 0xFF00FF00, "borrado: %#lx %#lx\n", Left, Right);

        Draw(Device, Context, View);
        ReadTexture(Device, Context, Texture, &Left, &Right);
        ok(Left == 0xFF0000FF && Right == 0xFFFF0000, "dibujo: %#lx %#lx\n", Left, Right);
        ID3D11RenderTargetView_Release(View);
    }
    ID3D11Texture2D_Release(Texture);
}

static void TestCompute(ID3D11Device *Device, ID3D11DeviceContext *Context)
{
    D3D11_BUFFER_DESC Desc = { 64, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS };
    D3D11_UNORDERED_ACCESS_VIEW_DESC ViewDesc = { DXGI_FORMAT_R32_UINT, D3D11_UAV_DIMENSION_BUFFER };
    ID3D11Buffer *Buffer = NULL, *Staging = NULL;
    ID3D11UnorderedAccessView *View = NULL;
    ID3D11ComputeShader *Cs = NULL;
    D3D11_MAPPED_SUBRESOURCE Map;
    ID3DBlob *Code;
    UINT i, Wrong = 0;

    if (ID3D11Device_GetFeatureLevel(Device) < D3D_FEATURE_LEVEL_11_0 || !(Code = Shader(ComputeSource, "cs_5_0")))
        return;
    ViewDesc.Buffer.NumElements = 16;
    hr = ID3D11Device_CreateComputeShader(Device, ID3D10Blob_GetBufferPointer(Code), ID3D10Blob_GetBufferSize(Code), NULL, &Cs);
    ok(hr == S_OK, "CreateComputeShader %#lx\n", hr);
    hr = ID3D11Device_CreateBuffer(Device, &Desc, NULL, &Buffer);
    ok(hr == S_OK, "CreateBuffer %#lx\n", hr);
    if (Buffer) hr = ID3D11Device_CreateUnorderedAccessView(Device, (ID3D11Resource *)Buffer, &ViewDesc, &View);
    ok(hr == S_OK, "CreateUnorderedAccessView %#lx\n", hr);
    Desc.Usage = D3D11_USAGE_STAGING;
    Desc.BindFlags = 0;
    Desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr = ID3D11Device_CreateBuffer(Device, &Desc, NULL, &Staging);
    if (Cs && View && Staging)
    {
        ID3D11DeviceContext_CSSetShader(Context, Cs, NULL, 0);
        ID3D11DeviceContext_CSSetUnorderedAccessViews(Context, 0, 1, &View, NULL);
        ID3D11DeviceContext_Dispatch(Context, 4, 1, 1);
        ID3D11DeviceContext_CopyResource(Context, (ID3D11Resource *)Staging, (ID3D11Resource *)Buffer);
        hr = ID3D11DeviceContext_Map(Context, (ID3D11Resource *)Staging, 0, D3D11_MAP_READ, 0, &Map);
        ok(hr == S_OK, "Map %#lx\n", hr);
        if (!hr)
        {
            for (i = 0; i < 16; i++) Wrong += ((UINT *)Map.pData)[i] != i * 3 + 1;
            ID3D11DeviceContext_Unmap(Context, (ID3D11Resource *)Staging, 0);
            ok(!Wrong, "computo: %u de 16 mal\n", Wrong);
        }
    }
    if (View) ID3D11UnorderedAccessView_Release(View);
    if (Buffer) ID3D11Buffer_Release(Buffer);
    if (Staging) ID3D11Buffer_Release(Staging);
    if (Cs) ID3D11ComputeShader_Release(Cs);
    ID3D10Blob_Release(Code);
}

static void Pump(DWORD Milliseconds)
{
    DWORD Start = GetTickCount();
    MSG Msg;

    do
    {
        while (PeekMessageA(&Msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&Msg);
        Sleep(10);
    } while (GetTickCount() - Start < Milliseconds);
}

static void TestPresent(IDXGIFactory1 *Factory, ID3D11Device *Device, ID3D11DeviceContext *Context,
                        DXGI_SWAP_EFFECT Effect, BOOL Look)
{
    static const float Yellow[] = { 1, 1, 0, 1 };
    DXGI_SWAP_CHAIN_DESC Desc;
    IDXGISwapChain *Chain = NULL;
    ID3D11Texture2D *Back = NULL;
    ID3D11RenderTargetView *View = NULL;
    COLORREF Color;
    HWND Window;
    UINT i;
    HDC Dc;

    Window = CreateWindowA("STATIC", "dx11", WS_POPUP | WS_VISIBLE, 40, 40, 256, 256, NULL, NULL, NULL, NULL);
    SetWindowPos(Window, HWND_TOPMOST, 40, 40, 256, 256, SWP_SHOWWINDOW);
    Pump(200);

    memset(&Desc, 0, sizeof(Desc));
    Desc.BufferDesc.Width = 256;
    Desc.BufferDesc.Height = 256;
    Desc.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    Desc.SampleDesc.Count = 1;
    Desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    Desc.BufferCount = Effect >= 3 ? 2 : 1;
    Desc.OutputWindow = Window;
    Desc.Windowed = TRUE;
    Desc.SwapEffect = Effect;
    hr = IDXGIFactory1_CreateSwapChain(Factory, (IUnknown *)Device, &Desc, &Chain);
    ok(hr == S_OK, "CreateSwapChain (efecto %d) %#lx\n", Effect, hr);
    if (!hr)
    {
        for (i = 0; i < 3; i++)
        {
            hr = IDXGISwapChain_GetBuffer(Chain, 0, &IID_ID3D11Texture2D, (void **)&Back);
            ok(hr == S_OK, "GetBuffer %#lx\n", hr);
            if (hr) break;
            hr = ID3D11Device_CreateRenderTargetView(Device, (ID3D11Resource *)Back, NULL, &View);
            ok(hr == S_OK, "CreateRenderTargetView del buffer %#lx\n", hr);
            if (!hr)
            {
                ID3D11DeviceContext_ClearRenderTargetView(Context, View, Yellow);
                Draw(Device, Context, View);
                ID3D11DeviceContext_OMSetRenderTargets(Context, 0, NULL, NULL);
                ID3D11RenderTargetView_Release(View);
            }
            ID3D11Texture2D_Release(Back);
            hr = IDXGISwapChain_Present(Chain, 0, 0);
            ok(hr == S_OK, "Present (efecto %d) %#lx\n", Effect, hr);
        }
        Pump(Look ? 5000 : 300);
        Dc = GetDC(NULL);
        Color = GetPixel(Dc, 40 + 200, 40 + 200);
        ok(Color == RGB(255, 255, 0), "en pantalla (efecto %d): %#lx\n", Effect, Color);
        Color = GetPixel(Dc, 40 + 10, 40 + 10);
        ok(Color == RGB(255, 0, 0), "en pantalla, dibujo (efecto %d): %#lx\n", Effect, Color);
        ReleaseDC(NULL, Dc);
        IDXGISwapChain_Release(Chain);
    }
    DestroyWindow(Window);
    Pump(100);
}

static void TestDevice(IDXGIFactory1 *Factory, IDXGIAdapter *Adapter, D3D_DRIVER_TYPE Type, const char *Name, BOOL Look)
{
    static const D3D_FEATURE_LEVEL Levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    ID3D11Device *Device = NULL;
    ID3D11DeviceContext *Context = NULL;
    D3D_FEATURE_LEVEL Level = 0;
    ULONG Count;

    printf("-- %s\n", Name);
    hr = CreateDevice(Adapter, Type, NULL, 0, Levels, 4, D3D11_SDK_VERSION, &Device, &Level, &Context);
    ok(hr == S_OK, "D3D11CreateDevice (%s) %#lx\n", Name, hr);
    if (hr) return;
    printf("   nivel %x\n", Level);
    TestTexture(Device, Context);
    TestCompute(Device, Context);
    if (Factory)
    {
        TestPresent(Factory, Device, Context, DXGI_SWAP_EFFECT_DISCARD, Look);
        TestPresent(Factory, Device, Context, (DXGI_SWAP_EFFECT)4, Look);
    }
    hr = ID3D11Device_GetDeviceRemovedReason(Device);
    ok(hr == S_OK, "GetDeviceRemovedReason %#lx\n", hr);
    ID3D11DeviceContext_Release(Context);
    Count = ID3D11Device_Release(Device);
    ok(!Count, "quedan %lu referencias\n", Count);
}

int main(int argc, char **argv)
{
    BOOL Look = argc > 1 && !strcmp(argv[1], "ver");
    IDXGIFactory1 *Factory = NULL;
    IDXGIAdapter1 *Adapter;
    IDXGIOutput *Output;
    DXGI_ADAPTER_DESC1 Desc;
    HMODULE Module;
    char Name[64];
    UINT i;

    if ((Module = LoadLibraryA("dxgi.dll")))
        CreateFactory = (void *)GetProcAddress(Module, "CreateDXGIFactory1");
    if ((Module = LoadLibraryA("d3d11.dll")))
        CreateDevice = (void *)GetProcAddress(Module, "D3D11CreateDevice");
    if ((Module = LoadLibraryA("d3dcompiler_47.dll")))
        Compile = (void *)GetProcAddress(Module, "D3DCompile");
    ok(CreateFactory && CreateDevice && Compile, "faltan DLL: dxgi %p d3d11 %p d3dcompiler %p (%lu)\n",
       CreateFactory, CreateDevice, Compile, GetLastError());
    if (!CreateFactory || !CreateDevice) goto Out;

    hr = CreateFactory(&IID_IDXGIFactory1, (void **)&Factory);
    ok(hr == S_OK, "CreateDXGIFactory1 %#lx\n", hr);
    if (hr) goto Out;
    for (i = 0; IDXGIFactory1_EnumAdapters1(Factory, i, &Adapter) == S_OK; i++)
    {
        hr = IDXGIAdapter1_GetDesc1(Adapter, &Desc);
        ok(hr == S_OK, "GetDesc1 %#lx\n", hr);
        printf("adaptador %u: '%ls' %04x:%04x indicadores %u, %lu MB dedicados, %lu MB compartidos\n", i,
               Desc.Description, Desc.VendorId, Desc.DeviceId, Desc.Flags,
               (ULONG)(Desc.DedicatedVideoMemory >> 20), (ULONG)(Desc.SharedSystemMemory >> 20));
        if (IDXGIAdapter1_EnumOutputs(Adapter, 0, &Output) == S_OK)
        {
            printf("   con salida\n");
            IDXGIOutput_Release(Output);
        }
        sprintf(Name, "adaptador %u", i);
        TestDevice(Factory, (IDXGIAdapter *)Adapter, D3D_DRIVER_TYPE_UNKNOWN, Name, Look);
        IDXGIAdapter1_Release(Adapter);
    }
    ok(i > 0, "ningun adaptador\n");
    TestDevice(NULL, NULL, D3D_DRIVER_TYPE_WARP, "WARP", FALSE);
    TestDevice(NULL, NULL, D3D_DRIVER_TYPE_HARDWARE, "HARDWARE", FALSE);
    IDXGIFactory1_Release(Factory);
Out:
    printf("dx11: %u pruebas, %u fallos\n", Tests, Failures);
    return Failures;
}
