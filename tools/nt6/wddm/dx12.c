/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Direct3D 12 on every adapter: queue, clear, draw and present
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * x86_64-w64-mingw32-gcc -O1 -Wall -I <build>/dll/directx/libernt/include
 *     -o dx1264.exe dx12.c -lgdi32 -luser32
 */

#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <stdio.h>

/* The calls that return a structure only have an inline wrapper */
#define WIDL_C_INLINE_WRAPPERS
#undef FORCEINLINE
#define FORCEINLINE __inline__
#include <d3d12.h>
#include <dxgi1_4.h>
#include <d3dcompiler.h>

static unsigned Tests, Failures;
static HRESULT hr;

#define ok(Condition, ...) \
    do { Tests++; if (!(Condition)) { Failures++; printf("FALLO %d: ", __LINE__); printf(__VA_ARGS__); } fflush(stdout); } while (0)

#define SIZE 64

typedef HRESULT (WINAPI *PFN_CREATE_DEVICE)(IUnknown *, D3D_FEATURE_LEVEL, REFIID, void **);
typedef HRESULT (WINAPI *PFN_SERIALIZE)(const D3D12_ROOT_SIGNATURE_DESC *, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob **, ID3DBlob **);

static PFN_CREATE_DEVICE CreateDevice;
static PFN_SERIALIZE Serialize;
static pD3DCompile Compile;
static HRESULT (WINAPI *CreateFactory)(REFIID, void **);

static ID3D12Device *Device;
static ID3D12CommandQueue *Queue;
static ID3D12CommandAllocator *Allocator;
static ID3D12GraphicsCommandList *List;
static ID3D12Fence *Fence;
static ID3D12DescriptorHeap *RtvHeap;
static HANDLE Event;
static UINT64 Value;

static const char VertexSource[] =
    "float4 main(uint id : SV_VertexID) : SV_Position\n"
    "{ float2 uv = float2((id << 1) & 2, id & 2);\n"
    "  return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1); }\n";
static const char PixelSource[] =
    "float4 main(float4 p : SV_Position) : SV_Target\n"
    "{ return p.x < 32 ? float4(1, 0, 0, 1) : float4(0, 0, 1, 1); }\n";

static BOOL Wait(void)
{
    DWORD Result;

    hr = ID3D12CommandQueue_Signal(Queue, Fence, ++Value);
    ok(hr == S_OK, "Signal %#lx\n", hr);
    hr = ID3D12Fence_SetEventOnCompletion(Fence, Value, Event);
    ok(hr == S_OK, "SetEventOnCompletion %#lx\n", hr);
    Result = WaitForSingleObject(Event, 20000);
    ok(Result == WAIT_OBJECT_0, "la cola no termina: %lu, valor %u de %u\n", Result,
       (UINT)ID3D12Fence_GetCompletedValue(Fence), (UINT)Value);
    return Result == WAIT_OBJECT_0;
}

static BOOL Run(void)
{
    ID3D12CommandList *Lists[1] = { (ID3D12CommandList *)List };

    hr = ID3D12GraphicsCommandList_Close(List);
    ok(hr == S_OK, "Close %#lx\n", hr);
    if (hr) return FALSE;
    ID3D12CommandQueue_ExecuteCommandLists(Queue, 1, Lists);
    if (!Wait()) return FALSE;
    hr = ID3D12CommandAllocator_Reset(Allocator);
    ok(hr == S_OK, "Reset del asignador %#lx\n", hr);
    hr = ID3D12GraphicsCommandList_Reset(List, Allocator, NULL);
    ok(hr == S_OK, "Reset de la lista %#lx\n", hr);
    return !hr;
}

static void Barrier(ID3D12Resource *Resource, D3D12_RESOURCE_STATES Before, D3D12_RESOURCE_STATES After)
{
    D3D12_RESOURCE_BARRIER Desc;

    memset(&Desc, 0, sizeof(Desc));
    Desc.Transition.pResource = Resource;
    Desc.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    Desc.Transition.StateBefore = Before;
    Desc.Transition.StateAfter = After;
    ID3D12GraphicsCommandList_ResourceBarrier(List, 1, &Desc);
}

static ID3D12PipelineState *Pipeline(ID3D12RootSignature **Root)
{
    D3D12_ROOT_SIGNATURE_DESC RootDesc = { 0 };
    D3D12_GRAPHICS_PIPELINE_STATE_DESC Desc;
    ID3DBlob *Blob = NULL, *Vs = NULL, *Ps = NULL;
    ID3D12PipelineState *State = NULL;

    *Root = NULL;
    hr = Serialize(&RootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &Blob, NULL);
    ok(hr == S_OK, "D3D12SerializeRootSignature %#lx\n", hr);
    if (hr) return NULL;
    hr = ID3D12Device_CreateRootSignature(Device, 0, ID3D10Blob_GetBufferPointer(Blob), ID3D10Blob_GetBufferSize(Blob),
                                          &IID_ID3D12RootSignature, (void **)Root);
    ok(hr == S_OK, "CreateRootSignature %#lx\n", hr);
    ID3D10Blob_Release(Blob);
    if (hr) return NULL;

    hr = Compile(VertexSource, strlen(VertexSource), NULL, NULL, NULL, "main", "vs_5_0", 0, 0, &Vs, NULL);
    ok(hr == S_OK, "D3DCompile vs %#lx\n", hr);
    hr = Compile(PixelSource, strlen(PixelSource), NULL, NULL, NULL, "main", "ps_5_0", 0, 0, &Ps, NULL);
    ok(hr == S_OK, "D3DCompile ps %#lx\n", hr);
    if (!Vs || !Ps) return NULL;

    memset(&Desc, 0, sizeof(Desc));
    Desc.pRootSignature = *Root;
    Desc.VS.pShaderBytecode = ID3D10Blob_GetBufferPointer(Vs);
    Desc.VS.BytecodeLength = ID3D10Blob_GetBufferSize(Vs);
    Desc.PS.pShaderBytecode = ID3D10Blob_GetBufferPointer(Ps);
    Desc.PS.BytecodeLength = ID3D10Blob_GetBufferSize(Ps);
    Desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    Desc.SampleMask = ~0u;
    Desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    Desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    Desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    Desc.NumRenderTargets = 1;
    Desc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    Desc.SampleDesc.Count = 1;
    hr = ID3D12Device_CreateGraphicsPipelineState(Device, &Desc, &IID_ID3D12PipelineState, (void **)&State);
    ok(hr == S_OK, "CreateGraphicsPipelineState %#lx\n", hr);
    ID3D10Blob_Release(Vs);
    ID3D10Blob_Release(Ps);
    return State;
}

/* The view of the only descriptor of the heap */
static D3D12_CPU_DESCRIPTOR_HANDLE Target(ID3D12Resource *Resource)
{
    D3D12_CPU_DESCRIPTOR_HANDLE Handle;

    Handle = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(RtvHeap);
    ID3D12Device_CreateRenderTargetView(Device, Resource, NULL, Handle);
    return Handle;
}

static void Record(ID3D12Resource *Texture, D3D12_RESOURCE_STATES State, ID3D12PipelineState *Pso, ID3D12RootSignature *Root,
                   const float *Clear)
{
    D3D12_CPU_DESCRIPTOR_HANDLE Handle = Target(Texture);
    D3D12_VIEWPORT Viewport = { 0, 0, SIZE, SIZE, 0, 1 };
    D3D12_RECT Scissor = { 0, 0, SIZE, SIZE };

    if (State != D3D12_RESOURCE_STATE_RENDER_TARGET) Barrier(Texture, State, D3D12_RESOURCE_STATE_RENDER_TARGET);
    ID3D12GraphicsCommandList_ClearRenderTargetView(List, Handle, Clear, 0, NULL);
    if (Pso)
    {
        ID3D12GraphicsCommandList_SetGraphicsRootSignature(List, Root);
        ID3D12GraphicsCommandList_SetPipelineState(List, Pso);
        ID3D12GraphicsCommandList_OMSetRenderTargets(List, 1, &Handle, FALSE, NULL);
        ID3D12GraphicsCommandList_RSSetViewports(List, 1, &Viewport);
        ID3D12GraphicsCommandList_RSSetScissorRects(List, 1, &Scissor);
        ID3D12GraphicsCommandList_IASetPrimitiveTopology(List, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D12GraphicsCommandList_DrawInstanced(List, 3, 1, 0, 0);
    }
    if (State != D3D12_RESOURCE_STATE_RENDER_TARGET) Barrier(Texture, D3D12_RESOURCE_STATE_RENDER_TARGET, State);
}

static void TestTexture(ID3D12PipelineState *Pso, ID3D12RootSignature *Root, DWORD WantLeft, DWORD WantRight, const char *Name)
{
    static const float Green[] = { 0, 1, 0, 1 };
    D3D12_HEAP_PROPERTIES Default = { D3D12_HEAP_TYPE_DEFAULT }, Read = { D3D12_HEAP_TYPE_READBACK };
    D3D12_RESOURCE_DESC Desc;
    D3D12_CLEAR_VALUE Clear = { DXGI_FORMAT_R8G8B8A8_UNORM, { { 0, 1, 0, 1 } } };
    D3D12_TEXTURE_COPY_LOCATION From, To;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT Footprint;
    ID3D12Resource *Texture = NULL, *Buffer = NULL;
    UINT64 Total;
    DWORD Left, Right;
    void *Data;

    memset(&Desc, 0, sizeof(Desc));
    Desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    Desc.Width = SIZE;
    Desc.Height = SIZE;
    Desc.DepthOrArraySize = 1;
    Desc.MipLevels = 1;
    Desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    Desc.SampleDesc.Count = 1;
    Desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    hr = ID3D12Device_CreateCommittedResource(Device, &Default, D3D12_HEAP_FLAG_NONE, &Desc,
                                              D3D12_RESOURCE_STATE_RENDER_TARGET, &Clear, &IID_ID3D12Resource, (void **)&Texture);
    ok(hr == S_OK, "CreateCommittedResource %#lx\n", hr);
    if (hr) return;
    ID3D12Device_GetCopyableFootprints(Device, &Desc, 0, 1, 0, &Footprint, NULL, NULL, &Total);

    memset(&Desc, 0, sizeof(Desc));
    Desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    Desc.Width = Total;
    Desc.Height = 1;
    Desc.DepthOrArraySize = 1;
    Desc.MipLevels = 1;
    Desc.SampleDesc.Count = 1;
    Desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    hr = ID3D12Device_CreateCommittedResource(Device, &Read, D3D12_HEAP_FLAG_NONE, &Desc,
                                              D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource, (void **)&Buffer);
    ok(hr == S_OK, "CreateCommittedResource de lectura %#lx\n", hr);
    if (hr) { ID3D12Resource_Release(Texture); return; }

    Record(Texture, D3D12_RESOURCE_STATE_RENDER_TARGET, Pso, Root, Green);
    Barrier(Texture, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
    From.pResource = Texture;
    From.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    From.SubresourceIndex = 0;
    To.pResource = Buffer;
    To.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    To.PlacedFootprint = Footprint;
    ID3D12GraphicsCommandList_CopyTextureRegion(List, &To, 0, 0, 0, &From, NULL);
    if (Run())
    {
        hr = ID3D12Resource_Map(Buffer, 0, NULL, &Data);
        ok(hr == S_OK, "Map %#lx\n", hr);
        if (!hr)
        {
            Left = *(DWORD *)((char *)Data + Footprint.Offset + Footprint.Footprint.RowPitch * 10 + 40);
            Right = *(DWORD *)((char *)Data + Footprint.Offset + Footprint.Footprint.RowPitch * 10 + 200);
            ok(Left == WantLeft && Right == WantRight, "%s: %#lx %#lx\n", Name, Left, Right);
            ID3D12Resource_Unmap(Buffer, 0, NULL);
        }
    }
    ID3D12Resource_Release(Buffer);
    ID3D12Resource_Release(Texture);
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

static void TestPresent(IDXGIFactory4 *Factory, ID3D12PipelineState *Pso, ID3D12RootSignature *Root, BOOL Look)
{
    static const float Yellow[] = { 1, 1, 0, 1 };
    DXGI_SWAP_CHAIN_DESC1 Desc;
    IDXGISwapChain1 *Chain = NULL;
    IDXGISwapChain3 *Chain3 = NULL;
    ID3D12Resource *Back;
    COLORREF Color;
    HWND Window;
    UINT i;
    HDC Dc;

    Window = CreateWindowA("STATIC", "dx12", WS_POPUP | WS_VISIBLE, 40, 40, 256, 256, NULL, NULL, NULL, NULL);
    SetWindowPos(Window, HWND_TOPMOST, 40, 40, 256, 256, SWP_SHOWWINDOW);
    Pump(200);
    memset(&Desc, 0, sizeof(Desc));
    Desc.Width = 256;
    Desc.Height = 256;
    Desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    Desc.SampleDesc.Count = 1;
    Desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    Desc.BufferCount = 2;
    Desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    hr = IDXGIFactory4_CreateSwapChainForHwnd(Factory, (IUnknown *)Queue, Window, &Desc, NULL, NULL, &Chain);
    ok(hr == S_OK, "CreateSwapChainForHwnd %#lx\n", hr);
    if (!hr)
    {
        hr = IDXGISwapChain1_QueryInterface(Chain, &IID_IDXGISwapChain3, (void **)&Chain3);
        ok(hr == S_OK, "IDXGISwapChain3 %#lx\n", hr);
        for (i = 0; Chain3 && i < 4; i++)
        {
            hr = IDXGISwapChain3_GetBuffer(Chain3, IDXGISwapChain3_GetCurrentBackBufferIndex(Chain3), &IID_ID3D12Resource, (void **)&Back);
            ok(hr == S_OK, "GetBuffer %#lx\n", hr);
            if (hr) break;
            Record(Back, D3D12_RESOURCE_STATE_PRESENT, Pso, Root, Yellow);
            Run();
            ID3D12Resource_Release(Back);
            hr = IDXGISwapChain3_Present(Chain3, 0, 0);
            ok(hr == S_OK, "Present %#lx\n", hr);
            Wait();
        }
        Pump(Look ? 5000 : 300);
        Dc = GetDC(NULL);
        Color = GetPixel(Dc, 40 + 200, 40 + 200);
        ok(Color == RGB(255, 255, 0), "en pantalla: %#lx\n", Color);
        Color = GetPixel(Dc, 40 + 10, 40 + 10);
        ok(!Pso || Color == RGB(255, 0, 0), "en pantalla, dibujo: %#lx\n", Color);
        ReleaseDC(NULL, Dc);
        if (Chain3) IDXGISwapChain3_Release(Chain3);
        IDXGISwapChain1_Release(Chain);
    }
    DestroyWindow(Window);
    Pump(100);
}

static void TestDevice(IDXGIFactory4 *Factory, IDXGIAdapter1 *Adapter, BOOL Look)
{
    static const D3D_FEATURE_LEVEL Levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_12_1 };
    D3D12_COMMAND_QUEUE_DESC QueueDesc = { D3D12_COMMAND_LIST_TYPE_DIRECT };
    D3D12_DESCRIPTOR_HEAP_DESC HeapDesc = { D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1 };
    D3D12_FEATURE_DATA_FEATURE_LEVELS Feature = { 4, Levels };
    D3D12_FEATURE_DATA_SHADER_MODEL Model = { (D3D_SHADER_MODEL)0x67 };
    ID3D12RootSignature *Root = NULL;
    ID3D12PipelineState *Pso = NULL;
    ULONG Count;

    hr = CreateDevice((IUnknown *)Adapter, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&Device);
    ok(hr == S_OK, "D3D12CreateDevice %#lx\n", hr);
    if (hr) return;
    hr = ID3D12Device_CheckFeatureSupport(Device, D3D12_FEATURE_FEATURE_LEVELS, &Feature, sizeof(Feature));
    ok(hr == S_OK, "FEATURE_LEVELS %#lx\n", hr);
    hr = ID3D12Device_CheckFeatureSupport(Device, D3D12_FEATURE_SHADER_MODEL, &Model, sizeof(Model));
    ok(hr == S_OK, "SHADER_MODEL %#lx\n", hr);
    printf("   nivel %x, modelo de shader %x\n", Feature.MaxSupportedFeatureLevel, Model.HighestShaderModel);

    hr = ID3D12Device_CreateCommandQueue(Device, &QueueDesc, &IID_ID3D12CommandQueue, (void **)&Queue);
    ok(hr == S_OK, "CreateCommandQueue %#lx\n", hr);
    if (hr) return;
    hr = ID3D12Device_CreateCommandAllocator(Device, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&Allocator);
    ok(hr == S_OK, "CreateCommandAllocator %#lx\n", hr);
    if (hr) return;
    hr = ID3D12Device_CreateCommandList(Device, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, Allocator, NULL, &IID_ID3D12GraphicsCommandList, (void **)&List);
    ok(hr == S_OK, "CreateCommandList %#lx\n", hr);
    if (hr) return;
    hr = ID3D12Device_CreateFence(Device, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&Fence);
    ok(hr == S_OK, "CreateFence %#lx\n", hr);
    if (hr) return;
    hr = ID3D12Device_CreateDescriptorHeap(Device, &HeapDesc, &IID_ID3D12DescriptorHeap, (void **)&RtvHeap);
    ok(hr == S_OK, "CreateDescriptorHeap %#lx\n", hr);
    if (hr) return;
    Event = CreateEventA(NULL, FALSE, FALSE, NULL);
    Value = 0;

    TestTexture(NULL, NULL, 0xFF00FF00, 0xFF00FF00, "borrado");
    Pso = Pipeline(&Root);
    if (Pso) TestTexture(Pso, Root, 0xFF0000FF, 0xFFFF0000, "dibujo");
    TestPresent(Factory, Pso, Root, Look);

    hr = ID3D12Device_GetDeviceRemovedReason(Device);
    ok(hr == S_OK, "GetDeviceRemovedReason %#lx\n", hr);
    if (Pso) ID3D12PipelineState_Release(Pso);
    if (Root) ID3D12RootSignature_Release(Root);
    ID3D12DescriptorHeap_Release(RtvHeap);
    ID3D12Fence_Release(Fence);
    ID3D12GraphicsCommandList_Release(List);
    ID3D12CommandAllocator_Release(Allocator);
    ID3D12CommandQueue_Release(Queue);
    CloseHandle(Event);
    Count = ID3D12Device_Release(Device);
    ok(!Count, "quedan %lu referencias\n", Count);
}

int main(int argc, char **argv)
{
    BOOL Look = argc > 1 && !strcmp(argv[1], "ver");
    IDXGIFactory4 *Factory = NULL;
    IDXGIAdapter1 *Adapter;
    DXGI_ADAPTER_DESC1 Desc;
    HMODULE Module;
    UINT i;

    if ((Module = LoadLibraryA("dxgi.dll")))
        CreateFactory = (void *)GetProcAddress(Module, "CreateDXGIFactory1");
    if ((Module = LoadLibraryA("d3d12.dll")))
    {
        CreateDevice = (void *)GetProcAddress(Module, "D3D12CreateDevice");
        Serialize = (void *)GetProcAddress(Module, "D3D12SerializeRootSignature");
    }
    if ((Module = LoadLibraryA("d3dcompiler_47.dll")))
        Compile = (void *)GetProcAddress(Module, "D3DCompile");
    ok(CreateFactory && CreateDevice && Serialize && Compile, "faltan DLL: dxgi %p d3d12 %p %p d3dcompiler %p (%lu)\n",
       CreateFactory, CreateDevice, Serialize, Compile, GetLastError());
    if (!CreateFactory || !CreateDevice || !Serialize || !Compile) goto Out;

    hr = CreateFactory(&IID_IDXGIFactory4, (void **)&Factory);
    ok(hr == S_OK, "CreateDXGIFactory1 %#lx\n", hr);
    if (hr) goto Out;
    for (i = 0; IDXGIFactory4_EnumAdapters1(Factory, i, &Adapter) == S_OK; i++)
    {
        hr = IDXGIAdapter1_GetDesc1(Adapter, &Desc);
        ok(hr == S_OK, "GetDesc1 %#lx\n", hr);
        printf("adaptador %u: '%ls'\n", i, Desc.Description);
        TestDevice(Factory, Adapter, Look);
        IDXGIAdapter1_Release(Adapter);
    }
    ok(i > 0, "ningun adaptador\n");
    IDXGIFactory4_Release(Factory);
Out:
    printf("dx12: %u pruebas, %u fallos\n", Tests, Failures);
    return Failures;
}
