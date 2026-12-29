/*
 * PROJECT:     ReactOS Gaming tools
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     The D3DKMT path of the software adapter, without a runtime
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * x86_64-w64-mingw32-gcc -O1 -Wall -D_WIN32_WINNT=0xA00 -DNTDDI_VERSION=0x0A000010
 *     -DDXGKDDI_INTERFACE_VERSION=0x11007 -DD3D_UMD_INTERFACE_VERSION=0x6003 -D__LIBERNT__
 *     -I <arbol>/sdk/include/wddm -o kmt64.exe kmt.c
 */

#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <winternl.h>

/* The annotations of the kernel that the headers of mingw do not have */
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

static unsigned Tests, Failures;
static HMODULE Gdi;

#define ok(Condition, ...) \
    do { Tests++; if (!(Condition)) { Failures++; printf("FALLO %d: ", __LINE__); printf(__VA_ARGS__); fflush(stdout); } } while (0)

typedef NTSTATUS (WINAPI *KMT)(void *);

static NTSTATUS Kmt(const char *Name, void *Data)
{
    KMT Function = (KMT)GetProcAddress(Gdi, Name);

    if (!Function)
    {
        printf("gdi32 no exporta %s\n", Name);
        return (NTSTATUS)0xC0000139;
    }
    return Function(Data);
}

static NTSTATUS QueryAdapter(D3DKMT_HANDLE Adapter, KMTQUERYADAPTERINFOTYPE Type, void *Data, UINT Size)
{
    D3DKMT_QUERYADAPTERINFO Query;

    memset(&Query, 0, sizeof(Query));
    Query.hAdapter = Adapter;
    Query.Type = Type;
    Query.pPrivateDriverData = Data;
    Query.PrivateDriverDataSize = Size;
    return Kmt("D3DKMTQueryAdapterInfo", &Query);
}

static void TestAdapter(const D3DKMT_ADAPTERINFO *Info)
{
    D3DKMT_ADAPTERTYPE Type;
    D3DKMT_ADAPTERREGISTRYINFO Registry;
    D3DKMT_UMDFILENAMEINFO Umd;
    D3DKMT_OPENADAPTERFROMLUID Open;
    D3DKMT_CLOSEADAPTER Close;
    D3DKMT_CREATEDEVICE Device;
    D3DKMT_GETDEVICESTATE State;
    D3DKMT_DESTROYDEVICE Destroy;
    D3DKMT_DRIVERVERSION Version = 0;
    D3DKMT_SEGMENTSIZEINFO Segments;
    NTSTATUS Status;

    printf("adaptador %#x luid %lx:%lx fuentes %lu\n", Info->hAdapter,
           (long)Info->AdapterLuid.HighPart, Info->AdapterLuid.LowPart, Info->NumOfSources);

    Status = QueryAdapter(Info->hAdapter, KMTQAITYPE_ADAPTERTYPE, &Type, sizeof(Type));
    ok(!Status, "ADAPTERTYPE %#lx\n", Status);
    if (!Status)
        printf("  tipo %#x: render %u, pantalla %u, software %u\n", Type.Value,
               Type.RenderSupported, Type.DisplaySupported, Type.SoftwareDevice);

    memset(&Registry, 0, sizeof(Registry));
    Status = QueryAdapter(Info->hAdapter, KMTQAITYPE_ADAPTERREGISTRYINFO, &Registry, sizeof(Registry));
    ok(!Status, "ADAPTERREGISTRYINFO %#lx\n", Status);
    printf("  nombre '%ls'\n", Registry.AdapterString);

    Status = QueryAdapter(Info->hAdapter, KMTQAITYPE_DRIVERVERSION, &Version, sizeof(Version));
    ok(!Status, "DRIVERVERSION %#lx\n", Status);
    printf("  WDDM %d\n", Version);

    memset(&Segments, 0, sizeof(Segments));
    Status = QueryAdapter(Info->hAdapter, KMTQAITYPE_GETSEGMENTSIZE, &Segments, sizeof(Segments));
    ok(!Status, "GETSEGMENTSIZE %#lx\n", Status);
    printf("  memoria: dedicada %lu MB, compartida %lu MB\n",
           (ULONG)(Segments.DedicatedVideoMemorySize >> 20),
           (ULONG)(Segments.SharedSystemMemorySize >> 20));

    memset(&Umd, 0, sizeof(Umd));
    Umd.Version = KMTUMDVERSION_DX11;
    Status = QueryAdapter(Info->hAdapter, KMTQAITYPE_UMDRIVERNAME, &Umd, sizeof(Umd));
    ok(!Status && Umd.UmdFileName[0], "UMDRIVERNAME DX11 %#lx\n", Status);
    printf("  UMD D3D11 '%ls'\n", Umd.UmdFileName);
    memset(&Umd, 0, sizeof(Umd));
    Umd.Version = KMTUMDVERSION_DX12;
    Status = QueryAdapter(Info->hAdapter, KMTQAITYPE_UMDRIVERNAME, &Umd, sizeof(Umd));
    ok(!Status && Umd.UmdFileName[0], "UMDRIVERNAME DX12 %#lx\n", Status);
    printf("  UMD D3D12 '%ls'\n", Umd.UmdFileName);

    memset(&Open, 0, sizeof(Open));
    Open.AdapterLuid = Info->AdapterLuid;
    Status = Kmt("D3DKMTOpenAdapterFromLuid", &Open);
    ok(!Status && Open.hAdapter, "OpenAdapterFromLuid %#lx\n", Status);

    memset(&Device, 0, sizeof(Device));
    Device.hAdapter = Open.hAdapter;
    Status = Kmt("D3DKMTCreateDevice", &Device);
    ok(!Status && Device.hDevice, "CreateDevice %#lx\n", Status);
    if (!Status)
    {
        memset(&State, 0, sizeof(State));
        State.hDevice = Device.hDevice;
        State.StateType = D3DKMT_DEVICESTATE_EXECUTION;
        Status = Kmt("D3DKMTGetDeviceState", &State);
        ok(!Status && State.ExecutionState == D3DKMT_DEVICEEXECUTION_ACTIVE,
           "GetDeviceState %#lx estado %d\n", Status, State.ExecutionState);

        Destroy.hDevice = Device.hDevice;
        Status = Kmt("D3DKMTDestroyDevice", &Destroy);
        ok(!Status, "DestroyDevice %#lx\n", Status);
        Status = Kmt("D3DKMTDestroyDevice", &Destroy);
        ok(Status == (NTSTATUS)0xC000000D, "DestroyDevice dos veces %#lx\n", Status);
    }

    Close.hAdapter = Open.hAdapter;
    Status = Kmt("D3DKMTCloseAdapter", &Close);
    ok(!Status, "CloseAdapter %#lx\n", Status);
}

static void TestDisplay(void)
{
    D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME Name;
    D3DKMT_OPENADAPTERFROMHDC Dc;
    D3DKMT_CLOSEADAPTER Close;
    NTSTATUS Status;

    /* A display without a WDDM adapter still has an adapter of GDI */
    memset(&Name, 0, sizeof(Name));
    wcscpy(Name.DeviceName, L"\\\\.\\DISPLAY1");
    Status = Kmt("D3DKMTOpenAdapterFromGdiDisplayName", &Name);
    ok(!Status && Name.hAdapter, "OpenAdapterFromGdiDisplayName %#lx\n", Status);
    printf("DISPLAY1: adaptador %#x luid %lx\n", Name.hAdapter, Name.AdapterLuid.LowPart);
    Close.hAdapter = Name.hAdapter;
    if (!Status) ok(!Kmt("D3DKMTCloseAdapter", &Close), "CloseAdapter\n");

    memset(&Dc, 0, sizeof(Dc));
    Dc.hDc = GetDC(NULL);
    Status = Kmt("D3DKMTOpenAdapterFromHdc", &Dc);
    ok(!Status && Dc.hAdapter, "OpenAdapterFromHdc %#lx\n", Status);
    Close.hAdapter = Dc.hAdapter;
    if (!Status) ok(!Kmt("D3DKMTCloseAdapter", &Close), "CloseAdapter\n");
    ReleaseDC(NULL, Dc.hDc);

    memset(&Dc, 0, sizeof(Dc));
    Dc.hDc = (HDC)(ULONG_PTR)0x1234;
    Status = Kmt("D3DKMTOpenAdapterFromHdc", &Dc);
    ok(Status < 0, "OpenAdapterFromHdc con un HDC falso %#lx\n", Status);
}

int main(void)
{
    static D3DKMT_ADAPTERINFO Adapters[16];
    D3DKMT_ENUMADAPTERS2 Enum;
    D3DKMT_CLOSEADAPTER Close;
    NTSTATUS Status;
    UINT i;

    Gdi = GetModuleHandleA("gdi32.dll");
    if (!Gdi) Gdi = LoadLibraryA("gdi32.dll");
    GetDesktopWindow();

    memset(&Enum, 0, sizeof(Enum));
    Status = Kmt("D3DKMTEnumAdapters2", &Enum);
    ok(!Status && Enum.NumAdapters >= 1, "EnumAdapters2 sin lista %#lx, %u\n", Status, (UINT)Enum.NumAdapters);

    Enum.NumAdapters = 16;
    Enum.pAdapters = Adapters;
    Status = Kmt("D3DKMTEnumAdapters2", &Enum);
    ok(!Status && Enum.NumAdapters >= 1, "EnumAdapters2 %#lx, %u\n", Status, (UINT)Enum.NumAdapters);
    if (Status) Enum.NumAdapters = 0;

    for (i = 0; i < Enum.NumAdapters; i++)
    {
        TestAdapter(&Adapters[i]);
        Close.hAdapter = Adapters[i].hAdapter;
        Status = Kmt("D3DKMTCloseAdapter", &Close);
        ok(!Status, "CloseAdapter del enumerado %#lx\n", Status);
    }

    TestDisplay();

    printf("kmt: %u pruebas, %u fallos\n", Tests, Failures);
    return Failures;
}
