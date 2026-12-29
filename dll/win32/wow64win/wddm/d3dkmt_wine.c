/*
 * WoW64 D3DKMT functions: those that Wine has too
 *
 * Copyright 2021 Alexandre Julliard
 *
 * This is the D3DKMT part of dll/win32/wow64win/gdi.c of LiberNT, which comes
 * from dlls/wow64win/gdi.c of Wine. d3dkmt.c has the rest of the calls.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */

#include "wow64wddm.h"

W32KAPI NTSTATUS WINAPI NtGdiDdDDIAcquireKeyedMutex( D3DKMT_ACQUIREKEYEDMUTEX *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIAcquireKeyedMutex2( D3DKMT_ACQUIREKEYEDMUTEX2 *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDICheckOcclusion( const D3DKMT_CHECKOCCLUSION *desc );
W32KAPI NTSTATUS WINAPI NtGdiDdDDICheckVidPnExclusiveOwnership( const D3DKMT_CHECKVIDPNEXCLUSIVEOWNERSHIP *desc );
W32KAPI NTSTATUS WINAPI NtGdiDdDDICloseAdapter( const D3DKMT_CLOSEADAPTER *desc );
W32KAPI NTSTATUS WINAPI NtGdiDdDDICreateAllocation( D3DKMT_CREATEALLOCATION *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDICreateDCFromMemory( D3DKMT_CREATEDCFROMMEMORY *desc );
W32KAPI NTSTATUS WINAPI NtGdiDdDDICreateDevice( D3DKMT_CREATEDEVICE *desc );
W32KAPI NTSTATUS WINAPI NtGdiDdDDICreateKeyedMutex( D3DKMT_CREATEKEYEDMUTEX *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDICreateKeyedMutex2( D3DKMT_CREATEKEYEDMUTEX2 *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDICreateSynchronizationObject( D3DKMT_CREATESYNCHRONIZATIONOBJECT *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIDestroyAllocation( const D3DKMT_DESTROYALLOCATION *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIDestroyAllocation2( const D3DKMT_DESTROYALLOCATION2 *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIDestroyDCFromMemory( const D3DKMT_DESTROYDCFROMMEMORY *desc );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIDestroyDevice( const D3DKMT_DESTROYDEVICE *desc );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIDestroyKeyedMutex( const D3DKMT_DESTROYKEYEDMUTEX *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIDestroySynchronizationObject( const D3DKMT_DESTROYSYNCHRONIZATIONOBJECT *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIEnumAdapters( D3DKMT_ENUMADAPTERS *desc );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIEnumAdapters2( D3DKMT_ENUMADAPTERS2 *desc );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIEscape( const D3DKMT_ESCAPE *desc );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIOpenAdapterFromDeviceName( D3DKMT_OPENADAPTERFROMDEVICENAME *desc );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIOpenAdapterFromGdiDisplayName( D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME *desc );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIOpenAdapterFromHdc( D3DKMT_OPENADAPTERFROMHDC *desc );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIOpenAdapterFromLuid( D3DKMT_OPENADAPTERFROMLUID *desc );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIOpenKeyedMutex( D3DKMT_OPENKEYEDMUTEX *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIOpenKeyedMutex2( D3DKMT_OPENKEYEDMUTEX2 *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIOpenKeyedMutexFromNtHandle( D3DKMT_OPENKEYEDMUTEXFROMNTHANDLE *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIOpenNtHandleFromName( D3DKMT_OPENNTHANDLEFROMNAME *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIOpenSyncObjectFromNtHandle( D3DKMT_OPENSYNCOBJECTFROMNTHANDLE *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIOpenSyncObjectFromNtHandle2( D3DKMT_OPENSYNCOBJECTFROMNTHANDLE2 *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIOpenSyncObjectNtHandleFromName( D3DKMT_OPENSYNCOBJECTNTHANDLEFROMNAME *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIOpenSynchronizationObject( D3DKMT_OPENSYNCHRONIZATIONOBJECT *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIQueryAdapterInfo( D3DKMT_QUERYADAPTERINFO *desc );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIQueryResourceInfo( D3DKMT_QUERYRESOURCEINFO *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIQueryResourceInfoFromNtHandle( D3DKMT_QUERYRESOURCEINFOFROMNTHANDLE *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIQueryVideoMemoryInfo( D3DKMT_QUERYVIDEOMEMORYINFO *desc );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIReleaseKeyedMutex( D3DKMT_RELEASEKEYEDMUTEX *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIReleaseKeyedMutex2( D3DKMT_RELEASEKEYEDMUTEX2 *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDISetQueuedLimit( D3DKMT_SETQUEUEDLIMIT *desc );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIShareObjects( UINT count, const D3DKMT_HANDLE *handles, OBJECT_ATTRIBUTES *attr, UINT access, HANDLE *handle );
W32KAPI NTSTATUS WINAPI NtGdiDdDDISignalSynchronizationObjectFromCpu( const D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU *params );
W32KAPI NTSTATUS WINAPI NtGdiDdDDIWaitForSynchronizationObjectFromCpu( const D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU *params );

NTSTATUS WINAPI wow64_NtGdiDdDDIAcquireKeyedMutex( UINT *args )
{
    struct
    {
        D3DKMT_HANDLE hKeyedMutex;
        UINT64 Key;
        ULONG pTimeout;
        UINT64 FenceValue;
    } *desc32 = get_desc( &args );
    D3DKMT_ACQUIREKEYEDMUTEX desc;
    NTSTATUS status;

    if (!desc32) return NtGdiDdDDIAcquireKeyedMutex( NULL );
    desc.hKeyedMutex = desc32->hKeyedMutex;
    desc.Key = desc32->Key;
    desc.pTimeout = UlongToHandle( desc32->pTimeout );
    desc.FenceValue = desc32->FenceValue;
    status = NtGdiDdDDIAcquireKeyedMutex( &desc );
    desc32->FenceValue = desc.FenceValue;

    return status;
}

NTSTATUS WINAPI wow64_NtGdiDdDDIAcquireKeyedMutex2( UINT *args )
{
    struct
    {
        D3DKMT_HANDLE hKeyedMutex;
        UINT64 Key;
        ULONG pTimeout;
        UINT64 FenceValue;
        ULONG pPrivateRuntimeData;
        UINT PrivateRuntimeDataSize;
    } *desc32 = get_desc( &args );
    D3DKMT_ACQUIREKEYEDMUTEX2 desc;
    NTSTATUS status;

    if (!desc32) return NtGdiDdDDIAcquireKeyedMutex2( NULL );
    desc.hKeyedMutex = desc32->hKeyedMutex;
    desc.Key = desc32->Key;
    desc.pTimeout = UlongToHandle( desc32->pTimeout );
    desc.FenceValue = desc32->FenceValue;
    desc.pPrivateRuntimeData = UlongToHandle( desc32->pPrivateRuntimeData );
    desc.PrivateRuntimeDataSize = desc32->PrivateRuntimeDataSize;
    status = NtGdiDdDDIAcquireKeyedMutex2( &desc );
    desc32->FenceValue = desc.FenceValue;

    return status;
}

NTSTATUS WINAPI wow64_NtGdiDdDDICheckOcclusion( UINT *args )
{
    struct
    {
        ULONG hWindow;
    } *desc32 = get_desc( &args );
#ifdef __LIBERNT__
    D3DKMT_CHECKOCCLUSION desc;

    if (!desc32) return NtGdiDdDDICheckOcclusion( NULL );
    desc.hWindow = LongToHandle( desc32->hWindow );
#else
    D3DKMT_CHECKOCCLUSION desc = {.hWindow = UlongToHandle( desc32->hWindow )};
#endif
    return NtGdiDdDDICheckOcclusion( &desc );
}

NTSTATUS WINAPI wow64_NtGdiDdDDICheckVidPnExclusiveOwnership( UINT *args )
{
    const D3DKMT_CHECKVIDPNEXCLUSIVEOWNERSHIP *desc = get_desc( &args );

    return NtGdiDdDDICheckVidPnExclusiveOwnership( desc );
}

NTSTATUS WINAPI wow64_NtGdiDdDDICloseAdapter( UINT *args )
{
    const D3DKMT_CLOSEADAPTER *desc = get_desc( &args );

    return NtGdiDdDDICloseAdapter( desc );
}

NTSTATUS WINAPI wow64_NtGdiDdDDICreateDCFromMemory( UINT *args )
{
    struct _D3DKMT_CREATEDCFROMMEMORY
    {
        ULONG pMemory;
        D3DDDIFORMAT Format;
        UINT Width;
        UINT Height;
        UINT Pitch;
        ULONG hDeviceDc;
        ULONG pColorTable;
        ULONG hDc;
        ULONG hBitmap;
    } *desc32 = get_desc( &args );

    D3DKMT_CREATEDCFROMMEMORY desc;
    NTSTATUS status;

    if (!desc32) return NtGdiDdDDICreateDCFromMemory( NULL );
    desc.pMemory = UlongToPtr( desc32->pMemory );
    desc.Format = desc32->Format;
    desc.Width = desc32->Width;
    desc.Height = desc32->Height;
    desc.Pitch = desc32->Pitch;
#ifdef __LIBERNT__
    desc.hDeviceDc = LongToHandle( desc32->hDeviceDc );
#else
    desc.hDeviceDc = UlongToHandle( desc32->hDeviceDc );
#endif
    desc.pColorTable = UlongToPtr( desc32->pColorTable );
#ifdef __LIBERNT__
    desc.hDc = LongToHandle( desc32->hDc );
    desc.hBitmap = LongToHandle( desc32->hBitmap );
#else
    desc.hDc = UlongToHandle( desc32->hDc );
    desc.hBitmap = UlongToHandle( desc32->hBitmap );
#endif

    if (!(status = NtGdiDdDDICreateDCFromMemory( &desc )))
    {
        desc32->hDc = HandleToUlong( desc.hDc );
        desc32->hBitmap = HandleToUlong( desc.hBitmap );
    }
    return status;
}

NTSTATUS WINAPI wow64_NtGdiDdDDICreateDevice( UINT *args )
{
    struct
    {
        D3DKMT_HANDLE hAdapter;
        D3DKMT_CREATEDEVICEFLAGS Flags;
        D3DKMT_HANDLE hDevice;
        ULONG pCommandBuffer;
        UINT CommandBufferSize;
        ULONG pAllocationList;
        UINT AllocationListSize;
        ULONG pPatchLocationList;
        UINT PatchLocationListSize;
    } *desc32 = get_desc( &args );

    D3DKMT_CREATEDEVICE desc;
    NTSTATUS status;

    if (!desc32) return NtGdiDdDDICreateDevice( NULL );
    desc.hAdapter = desc32->hAdapter;
    desc.hDevice = desc32->hDevice;
    desc.Flags = desc32->Flags;
    desc.pCommandBuffer = UlongToPtr( desc32->pCommandBuffer );
    desc.CommandBufferSize = desc32->CommandBufferSize;
    desc.pAllocationList = UlongToPtr( desc32->pAllocationList );
    desc.AllocationListSize = desc32->AllocationListSize;
    desc.pPatchLocationList = UlongToPtr( desc32->pPatchLocationList );
    desc.PatchLocationListSize = desc32->PatchLocationListSize;
    if (!(status = NtGdiDdDDICreateDevice( &desc )))
        desc32->hDevice = desc.hDevice;
    return status;
}

NTSTATUS WINAPI wow64_NtGdiDdDDICreateKeyedMutex( UINT *args )
{
    D3DKMT_CREATEKEYEDMUTEX *desc = get_desc( &args );
    return NtGdiDdDDICreateKeyedMutex( desc );
}

NTSTATUS WINAPI wow64_NtGdiDdDDICreateKeyedMutex2( UINT *args )
{
    struct
    {
        UINT64 InitialValue;
        D3DKMT_HANDLE hSharedHandle;
        D3DKMT_HANDLE hKeyedMutex;
        ULONG pPrivateRuntimeData;
        UINT PrivateRuntimeDataSize;
        D3DKMT_CREATEKEYEDMUTEX2_FLAGS Flags;
    } *desc32 = get_desc( &args );
    D3DKMT_CREATEKEYEDMUTEX2 desc;
    NTSTATUS status;

    if (!desc32) return NtGdiDdDDICreateKeyedMutex2( NULL );

    desc.InitialValue = desc32->InitialValue;
    desc.hSharedHandle = desc32->hSharedHandle;
    desc.hKeyedMutex = desc32->hKeyedMutex;
    desc.pPrivateRuntimeData = ULongToPtr( desc32->pPrivateRuntimeData );
    desc.PrivateRuntimeDataSize = desc32->PrivateRuntimeDataSize;
    desc.Flags = desc32->Flags;
    status = NtGdiDdDDICreateKeyedMutex2( &desc );
    desc32->hKeyedMutex = desc.hKeyedMutex;
    desc32->hSharedHandle = desc.hSharedHandle;
    return status;
}

NTSTATUS WINAPI wow64_NtGdiDdDDICreateSynchronizationObject( UINT *args )
{
#ifdef __LIBERNT__
    D3DKMT_CREATESYNCHRONIZATIONOBJECT2 *desc = get_desc( &args );

    if (!desc) return NtGdiDdDDICreateSynchronizationObject( NULL );
    if (desc->Info.Type == D3DDDI_CPU_NOTIFICATION)
    {
        ULONG event = HandleToUlong( desc->Info.CPUNotification.Event );
        desc->Info.CPUNotification.Event = LongToHandle( (LONG)event );
    }
    return NtGdiDdDDICreateSynchronizationObject( (D3DKMT_CREATESYNCHRONIZATIONOBJECT *)desc );
#else
    D3DKMT_CREATESYNCHRONIZATIONOBJECT *desc = get_desc( &args );
    return NtGdiDdDDICreateSynchronizationObject( desc );
#endif
}

NTSTATUS WINAPI wow64_NtGdiDdDDIDestroyAllocation( UINT *args )
{
    struct
    {
        D3DKMT_HANDLE hDevice;
        D3DKMT_HANDLE hResource;
        ULONG phAllocationList;
        UINT AllocationCount;
    } *desc32 = get_desc( &args );
    D3DKMT_DESTROYALLOCATION desc;

    if (!desc32) return NtGdiDdDDIDestroyAllocation( NULL );
    desc.hDevice = desc32->hDevice;
    desc.hResource = desc32->hResource;
    desc.phAllocationList = ULongToPtr( desc32->phAllocationList );
    desc.AllocationCount = desc32->AllocationCount;
    return NtGdiDdDDIDestroyAllocation( &desc );
}

NTSTATUS WINAPI wow64_NtGdiDdDDIDestroyAllocation2( UINT *args )
{
    struct
    {
        D3DKMT_HANDLE hDevice;
        D3DKMT_HANDLE hResource;
        ULONG phAllocationList;
        UINT AllocationCount;
        D3DDDICB_DESTROYALLOCATION2FLAGS Flags;
    } *desc32 = get_desc( &args );
    D3DKMT_DESTROYALLOCATION2 desc;

    if (!desc32) return NtGdiDdDDIDestroyAllocation2( NULL );
    desc.hDevice = desc32->hDevice;
    desc.hResource = desc32->hResource;
    desc.phAllocationList = ULongToPtr( desc32->phAllocationList );
    desc.AllocationCount = desc32->AllocationCount;
    desc.Flags = desc32->Flags;
    return NtGdiDdDDIDestroyAllocation2( &desc );
}

NTSTATUS WINAPI wow64_NtGdiDdDDIDestroyDCFromMemory( UINT *args )
{
    const struct
    {
        ULONG hDc;
        ULONG hBitmap;
    } *desc32 = get_desc( &args );
    D3DKMT_DESTROYDCFROMMEMORY desc;

    if (!desc32) return NtGdiDdDDIDestroyDCFromMemory( NULL );
#ifdef __LIBERNT__
    desc.hDc = LongToHandle( desc32->hDc );
    desc.hBitmap = LongToHandle( desc32->hBitmap );
#else
    desc.hDc = UlongToHandle( desc32->hDc );
    desc.hBitmap = UlongToHandle( desc32->hBitmap );
#endif

    return NtGdiDdDDIDestroyDCFromMemory( &desc );
}

NTSTATUS WINAPI wow64_NtGdiDdDDIDestroyDevice( UINT *args )
{
    const D3DKMT_DESTROYDEVICE *desc = get_desc( &args );

    return NtGdiDdDDIDestroyDevice( desc );
}

NTSTATUS WINAPI wow64_NtGdiDdDDIDestroyKeyedMutex( UINT *args )
{
    D3DKMT_DESTROYKEYEDMUTEX *desc = get_desc( &args );
    return NtGdiDdDDIDestroyKeyedMutex( desc );
}

NTSTATUS WINAPI wow64_NtGdiDdDDIDestroySynchronizationObject( UINT *args )
{
    D3DKMT_DESTROYSYNCHRONIZATIONOBJECT *desc = get_desc( &args );
    return NtGdiDdDDIDestroySynchronizationObject( desc );
}

NTSTATUS WINAPI wow64_NtGdiDdDDIEnumAdapters( UINT *args )
{
    D3DKMT_ENUMADAPTERS *desc = get_desc( &args );

    return NtGdiDdDDIEnumAdapters( desc );
}

NTSTATUS WINAPI wow64_NtGdiDdDDIEnumAdapters2( UINT *args )
{
    struct
    {
        ULONG NumAdapters;
        ULONG pAdapters;
    } *desc32 = get_desc( &args );
    D3DKMT_ENUMADAPTERS2 desc;
    NTSTATUS status;

    if (!desc32) return NtGdiDdDDIEnumAdapters2( NULL );

    desc.NumAdapters = desc32->NumAdapters;
    desc.pAdapters = UlongToPtr( desc32->pAdapters );

    status = NtGdiDdDDIEnumAdapters2( &desc );

    desc32->NumAdapters = desc.NumAdapters;

    return status;
}

NTSTATUS WINAPI wow64_NtGdiDdDDIEscape( UINT *args )
{
    const struct
    {
        D3DKMT_HANDLE      hAdapter;
        D3DKMT_HANDLE      hDevice;
        D3DKMT_ESCAPETYPE  Type;
        D3DDDI_ESCAPEFLAGS Flags;
        ULONG              pPrivateDriverData;
        UINT               PrivateDriverDataSize;
        D3DKMT_HANDLE      hContext;
    } *desc32 = get_desc( &args );
    D3DKMT_ESCAPE desc;

    if (!desc32) return NtGdiDdDDIEscape( NULL );
    desc.hAdapter = desc32->hAdapter;
    desc.hDevice = desc32->hDevice;
    desc.Type = desc32->Type;
    desc.Flags = desc32->Flags;
    desc.pPrivateDriverData = UlongToPtr( desc32->pPrivateDriverData );
    desc.PrivateDriverDataSize = desc32->PrivateDriverDataSize;
    desc.hContext = desc32->hContext;

    return NtGdiDdDDIEscape( &desc );
}

NTSTATUS WINAPI wow64_NtGdiDdDDIOpenAdapterFromDeviceName( UINT *args )
{
    struct _D3DKMT_OPENADAPTERFROMDEVICENAME
    {
        ULONG pDeviceName;
        D3DKMT_HANDLE hAdapter;
        LUID AdapterLuid;
    } *desc32 = get_desc( &args );
    D3DKMT_OPENADAPTERFROMDEVICENAME desc;
    NTSTATUS status;

    if (!desc32) return NtGdiDdDDIOpenAdapterFromDeviceName( NULL );
    desc.pDeviceName = UlongToPtr( desc32->pDeviceName );
    desc.hAdapter = desc32->hAdapter;
    desc.AdapterLuid = desc32->AdapterLuid;

    if (!(status = NtGdiDdDDIOpenAdapterFromDeviceName( &desc )))
    {
        desc32->hAdapter = desc.hAdapter;
        desc32->AdapterLuid = desc.AdapterLuid;
    }
    return status;
}

NTSTATUS WINAPI wow64_NtGdiDdDDIOpenAdapterFromGdiDisplayName( UINT *args )
{
    D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME *desc = get_desc( &args );

    return NtGdiDdDDIOpenAdapterFromGdiDisplayName( desc );
}

NTSTATUS WINAPI wow64_NtGdiDdDDIOpenAdapterFromHdc( UINT *args )
{
    struct
    {
        ULONG hDc;
        D3DKMT_HANDLE hAdapter;
        LUID AdapterLuid;
        D3DDDI_VIDEO_PRESENT_SOURCE_ID VidPnSourceId;
    } *desc32 = get_desc( &args );

    D3DKMT_OPENADAPTERFROMHDC desc;
    NTSTATUS status;

    if (!desc32) return NtGdiDdDDIOpenAdapterFromHdc( NULL );
#ifdef __LIBERNT__
    desc.hDc = LongToHandle( desc32->hDc );
#else
    desc.hDc = UlongToHandle( desc32->hDc );
#endif
    desc.hAdapter = desc32->hAdapter;
    desc.AdapterLuid = desc32->AdapterLuid;
    desc.VidPnSourceId = desc32->VidPnSourceId;

    if (!(status = NtGdiDdDDIOpenAdapterFromHdc( &desc )))
    {
        desc32->hAdapter = desc.hAdapter;
        desc32->AdapterLuid = desc.AdapterLuid;
        desc32->VidPnSourceId = desc.VidPnSourceId;
    }
    return status;
}

NTSTATUS WINAPI wow64_NtGdiDdDDIOpenAdapterFromLuid( UINT *args )
{
    D3DKMT_OPENADAPTERFROMLUID *desc = get_desc( &args );

    return NtGdiDdDDIOpenAdapterFromLuid( desc );
}

NTSTATUS WINAPI wow64_NtGdiDdDDIOpenKeyedMutex( UINT *args )
{
    D3DKMT_OPENKEYEDMUTEX *desc = get_desc( &args );
    return NtGdiDdDDIOpenKeyedMutex( desc );
}

NTSTATUS WINAPI wow64_NtGdiDdDDIOpenKeyedMutex2( UINT *args )
{
    struct
    {
        D3DKMT_HANDLE hSharedHandle;
        D3DKMT_HANDLE hKeyedMutex;
        ULONG pPrivateRuntimeData;
        UINT PrivateRuntimeDataSize;
    } *desc32 = get_desc( &args );
    D3DKMT_OPENKEYEDMUTEX2 desc;
    NTSTATUS status;

    if (!desc32) return NtGdiDdDDIOpenKeyedMutex2( NULL );
    desc.hSharedHandle = desc32->hSharedHandle;
    desc.hKeyedMutex = desc32->hKeyedMutex;
    desc.pPrivateRuntimeData = UlongToPtr( desc32->pPrivateRuntimeData );
    desc.PrivateRuntimeDataSize = desc32->PrivateRuntimeDataSize;
    status = NtGdiDdDDIOpenKeyedMutex2( &desc );
    desc32->hKeyedMutex = desc.hKeyedMutex;
    return status;
}

NTSTATUS WINAPI wow64_NtGdiDdDDIOpenKeyedMutexFromNtHandle( UINT *args )
{
    struct
    {
        ULONG hNtHandle;
        D3DKMT_HANDLE hKeyedMutex;
        ULONG pPrivateRuntimeData;
        UINT PrivateRuntimeDataSize;
    } *desc32 = get_desc( &args );
    D3DKMT_OPENKEYEDMUTEXFROMNTHANDLE desc;
    NTSTATUS status;

    if (!desc32) return NtGdiDdDDIOpenKeyedMutexFromNtHandle( NULL );
#ifdef __LIBERNT__
    desc.hNtHandle = LongToHandle( desc32->hNtHandle );
#else
    desc.hNtHandle = UlongToHandle( desc32->hNtHandle );
#endif
    desc.hKeyedMutex = desc32->hKeyedMutex;
    desc.pPrivateRuntimeData = UlongToPtr( desc32->pPrivateRuntimeData );
    desc.PrivateRuntimeDataSize = desc32->PrivateRuntimeDataSize;
    status = NtGdiDdDDIOpenKeyedMutexFromNtHandle( &desc );
    desc32->hKeyedMutex = desc.hKeyedMutex;
    return status;
}

NTSTATUS WINAPI wow64_NtGdiDdDDIOpenNtHandleFromName( UINT *args )
{
    struct
    {
        DWORD dwDesiredAccess;
        ULONG pObjAttrib;
        ULONG hNtHandle;
    } *desc32 = get_desc( &args );
    D3DKMT_OPENNTHANDLEFROMNAME desc;
    struct object_attr64 attr;
    NTSTATUS status;

    if (!desc32) return NtGdiDdDDIOpenNtHandleFromName( NULL );
    desc.dwDesiredAccess = desc32->dwDesiredAccess;
    desc.pObjAttrib = objattr_32to64( &attr, UlongToPtr( desc32->pObjAttrib ) );
#ifdef __LIBERNT__
    desc.hNtHandle = LongToHandle( desc32->hNtHandle );
#else
    desc.hNtHandle = UlongToHandle( desc32->hNtHandle );
#endif
    status = NtGdiDdDDIOpenNtHandleFromName( &desc );
    desc32->hNtHandle = HandleToUlong( desc.hNtHandle );
    return status;
}

NTSTATUS WINAPI wow64_NtGdiDdDDIOpenSyncObjectFromNtHandle( UINT *args )
{
    struct
    {
        ULONG hNtHandle;
        D3DKMT_HANDLE hSyncObject;
    } *desc32 = get_desc( &args );
    D3DKMT_OPENSYNCOBJECTFROMNTHANDLE desc;
    NTSTATUS status;

    if (!desc32) return NtGdiDdDDIOpenSyncObjectFromNtHandle( NULL );
#ifdef __LIBERNT__
    desc.hNtHandle = LongToHandle( desc32->hNtHandle );
#else
    desc.hNtHandle = UlongToHandle( desc32->hNtHandle );
#endif
    desc.hSyncObject = desc32->hSyncObject;
    status = NtGdiDdDDIOpenSyncObjectFromNtHandle( &desc );
    desc32->hSyncObject = desc.hSyncObject;
    return status;
}

NTSTATUS WINAPI wow64_NtGdiDdDDIOpenSyncObjectFromNtHandle2( UINT *args )
{
    struct
    {
        ULONG hNtHandle;
        D3DKMT_HANDLE hDevice;
        D3DDDI_SYNCHRONIZATIONOBJECT_FLAGS Flags;
        D3DKMT_HANDLE hSyncObject;
        union
        {
            struct
            {
                ULONG FenceValueCPUVirtualAddress;
                D3DGPU_VIRTUAL_ADDRESS FenceValueGPUVirtualAddress;
                UINT EngineAffinity;
            } MonitoredFence;
            UINT64 Reserved[8];
        };
    } *desc32 = get_desc( &args );
    D3DKMT_OPENSYNCOBJECTFROMNTHANDLE2 desc;
    NTSTATUS status;

    if (!desc32) return NtGdiDdDDIOpenSyncObjectFromNtHandle2( NULL );
#ifdef __LIBERNT__
    desc.hNtHandle = LongToHandle( desc32->hNtHandle );
#else
    desc.hNtHandle = ULongToHandle( desc32->hNtHandle );
#endif
    desc.hDevice = desc32->hDevice;
    desc.Flags = desc32->Flags;
    desc.hSyncObject = desc32->hSyncObject;
    desc.MonitoredFence.EngineAffinity = desc32->MonitoredFence.EngineAffinity;
    desc.MonitoredFence.FenceValueCPUVirtualAddress = UlongToPtr( desc32->MonitoredFence.FenceValueCPUVirtualAddress );
    desc.MonitoredFence.FenceValueGPUVirtualAddress = desc32->MonitoredFence.FenceValueGPUVirtualAddress;

    status = NtGdiDdDDIOpenSyncObjectFromNtHandle2( &desc );
    desc32->MonitoredFence.FenceValueCPUVirtualAddress = PtrToUlong( desc.MonitoredFence.FenceValueCPUVirtualAddress );
    desc32->MonitoredFence.FenceValueGPUVirtualAddress = desc.MonitoredFence.FenceValueGPUVirtualAddress;
    desc32->hSyncObject = desc.hSyncObject;
    return status;
}

NTSTATUS WINAPI wow64_NtGdiDdDDIOpenSyncObjectNtHandleFromName( UINT *args )
{
    struct
    {
        DWORD dwDesiredAccess;
        ULONG pObjAttrib;
        ULONG hNtHandle;
    } *desc32 = get_desc( &args );
    D3DKMT_OPENSYNCOBJECTNTHANDLEFROMNAME desc;
    struct object_attr64 attr;
    NTSTATUS status;

    if (!desc32) return NtGdiDdDDIOpenSyncObjectNtHandleFromName( NULL );
    desc.dwDesiredAccess = desc32->dwDesiredAccess;
    desc.pObjAttrib = objattr_32to64( &attr, UlongToPtr( desc32->pObjAttrib ) );
#ifdef __LIBERNT__
    desc.hNtHandle = LongToHandle( desc32->hNtHandle );
#else
    desc.hNtHandle = UlongToHandle( desc32->hNtHandle );
#endif
    status = NtGdiDdDDIOpenSyncObjectNtHandleFromName( &desc );
    desc32->hNtHandle = HandleToUlong( desc.hNtHandle );
    return status;
}

NTSTATUS WINAPI wow64_NtGdiDdDDIOpenSynchronizationObject( UINT *args )
{
    D3DKMT_OPENSYNCHRONIZATIONOBJECT *desc = get_desc( &args );
    return NtGdiDdDDIOpenSynchronizationObject( desc );
}

NTSTATUS WINAPI wow64_NtGdiDdDDIQueryAdapterInfo( UINT *args )
{
    struct _D3DKMT_QUERYADAPTERINFO
    {
        D3DKMT_HANDLE           hAdapter;
        KMTQUERYADAPTERINFOTYPE Type;
        ULONG                   pPrivateDriverData;
        UINT                    PrivateDriverDataSize;
    } *desc32 = get_desc( &args );
    D3DKMT_QUERYADAPTERINFO desc;

    if (!desc32) return NtGdiDdDDIQueryAdapterInfo( NULL );

    desc.hAdapter = desc32->hAdapter;
    desc.Type = desc32->Type;
    desc.pPrivateDriverData = UlongToPtr( desc32->pPrivateDriverData );
    desc.PrivateDriverDataSize = desc32->PrivateDriverDataSize;

    return NtGdiDdDDIQueryAdapterInfo( &desc );
}

NTSTATUS WINAPI wow64_NtGdiDdDDIQueryResourceInfo( UINT *args )
{
    struct
    {
        D3DKMT_HANDLE hDevice;
        D3DKMT_HANDLE hGlobalShare;
        ULONG pPrivateRuntimeData;
        UINT PrivateRuntimeDataSize;
        UINT TotalPrivateDriverDataSize;
        UINT ResourcePrivateDriverDataSize;
        UINT NumAllocations;
    } *desc32 = get_desc( &args );
    D3DKMT_QUERYRESOURCEINFO desc;
    NTSTATUS status;

    if (!desc32) return NtGdiDdDDIQueryResourceInfo( NULL );
    desc.hDevice = desc32->hDevice;
    desc.hGlobalShare = desc32->hGlobalShare;
    desc.pPrivateRuntimeData = UlongToPtr( desc32->pPrivateRuntimeData );
    desc.PrivateRuntimeDataSize = desc32->PrivateRuntimeDataSize;
    desc.TotalPrivateDriverDataSize = desc32->TotalPrivateDriverDataSize;
    desc.ResourcePrivateDriverDataSize = desc32->ResourcePrivateDriverDataSize;
    desc.NumAllocations = desc32->NumAllocations;
    status = NtGdiDdDDIQueryResourceInfo( &desc );
    desc32->PrivateRuntimeDataSize = desc.PrivateRuntimeDataSize;
    desc32->TotalPrivateDriverDataSize = desc.TotalPrivateDriverDataSize;
    desc32->ResourcePrivateDriverDataSize = desc.ResourcePrivateDriverDataSize;
    desc32->NumAllocations = desc.NumAllocations;
    return status;
}

NTSTATUS WINAPI wow64_NtGdiDdDDIQueryResourceInfoFromNtHandle( UINT *args )
{
    struct
    {
        D3DKMT_HANDLE hDevice;
        ULONG hNtHandle;
        ULONG pPrivateRuntimeData;
        UINT PrivateRuntimeDataSize;
        UINT TotalPrivateDriverDataSize;
        UINT ResourcePrivateDriverDataSize;
        UINT NumAllocations;
    } *desc32 = get_desc( &args );
    D3DKMT_QUERYRESOURCEINFOFROMNTHANDLE desc;
    NTSTATUS status;

    if (!desc32) return NtGdiDdDDIQueryResourceInfoFromNtHandle( NULL );
    desc.hDevice = desc32->hDevice;
#ifdef __LIBERNT__
    desc.hNtHandle = LongToHandle( desc32->hNtHandle );
#else
    desc.hNtHandle = UlongToHandle( desc32->hNtHandle );
#endif
    desc.pPrivateRuntimeData = UlongToPtr( desc32->pPrivateRuntimeData );
    desc.PrivateRuntimeDataSize = desc32->PrivateRuntimeDataSize;
    desc.TotalPrivateDriverDataSize = desc32->TotalPrivateDriverDataSize;
    desc.ResourcePrivateDriverDataSize = desc32->ResourcePrivateDriverDataSize;
    desc.NumAllocations = desc32->NumAllocations;
    status = NtGdiDdDDIQueryResourceInfoFromNtHandle( &desc );
    desc32->PrivateRuntimeDataSize = desc.PrivateRuntimeDataSize;
    desc32->TotalPrivateDriverDataSize = desc.TotalPrivateDriverDataSize;
    desc32->ResourcePrivateDriverDataSize = desc.ResourcePrivateDriverDataSize;
    desc32->NumAllocations = desc.NumAllocations;
    return status;
}

NTSTATUS WINAPI wow64_NtGdiDdDDIQueryVideoMemoryInfo( UINT *args )
{
    struct _D3DKMT_QUERYVIDEOMEMORYINFO
    {
        ULONG                       hProcess;
        D3DKMT_HANDLE               hAdapter;
        D3DKMT_MEMORY_SEGMENT_GROUP MemorySegmentGroup;
        UINT64                      Budget;
        UINT64                      CurrentUsage;
        UINT64                      CurrentReservation;
        UINT64                      AvailableForReservation;
        UINT                        PhysicalAdapterIndex;
    } *desc32 = get_desc( &args );
    D3DKMT_QUERYVIDEOMEMORYINFO desc;
    NTSTATUS status;

    if (!desc32) return NtGdiDdDDIQueryVideoMemoryInfo( NULL );
    desc.hProcess = LongToHandle( desc32->hProcess );
    desc.hAdapter = desc32->hAdapter;
    desc.MemorySegmentGroup = desc32->MemorySegmentGroup;
    desc.PhysicalAdapterIndex = desc32->PhysicalAdapterIndex;
    desc.Budget = desc32->Budget;
    desc.CurrentUsage = desc32->CurrentUsage;
    desc.CurrentReservation = desc32->CurrentReservation;
    desc.AvailableForReservation = desc32->AvailableForReservation;

    if (!(status = NtGdiDdDDIQueryVideoMemoryInfo( &desc )))
    {
        desc32->Budget = desc.Budget;
        desc32->CurrentUsage = desc.CurrentUsage;
        desc32->CurrentReservation = desc.CurrentReservation;
        desc32->AvailableForReservation = desc.AvailableForReservation;
    }
    return status;
}

NTSTATUS WINAPI wow64_NtGdiDdDDIReleaseKeyedMutex( UINT *args )
{
    D3DKMT_RELEASEKEYEDMUTEX *desc = get_desc( &args );
    return NtGdiDdDDIReleaseKeyedMutex( desc );
}

NTSTATUS WINAPI wow64_NtGdiDdDDIReleaseKeyedMutex2( UINT *args )
{
    struct
    {
        D3DKMT_HANDLE hKeyedMutex;
        UINT64 Key;
        UINT64 FenceValue;
        ULONG pPrivateRuntimeData;
        UINT PrivateRuntimeDataSize;
    } *desc32 = get_desc( &args );
    D3DKMT_RELEASEKEYEDMUTEX2 desc;
    NTSTATUS status;

    if (!desc32) return NtGdiDdDDIReleaseKeyedMutex2( NULL );
    desc.hKeyedMutex = desc32->hKeyedMutex;
    desc.Key = desc32->Key;
    desc.FenceValue = desc32->FenceValue;
    desc.pPrivateRuntimeData = UlongToHandle( desc32->pPrivateRuntimeData );
    desc.PrivateRuntimeDataSize = desc32->PrivateRuntimeDataSize;
    status = NtGdiDdDDIReleaseKeyedMutex2( &desc );

    return status;
}

NTSTATUS WINAPI wow64_NtGdiDdDDISetQueuedLimit( UINT *args )
{
    D3DKMT_SETQUEUEDLIMIT *desc = get_desc( &args );

    return NtGdiDdDDISetQueuedLimit( desc );
}

NTSTATUS WINAPI wow64_NtGdiDdDDIShareObjects( UINT *args )
{
    UINT count = get_ulong( &args );
    D3DKMT_HANDLE *handles = get_ptr( &args );
    OBJECT_ATTRIBUTES32 *attr32 = get_ptr( &args );
    UINT access = get_ulong( &args );
    ULONG *handle_ptr = get_ptr( &args );

    struct object_attr64 attr;
#ifdef __LIBERNT__
    HANDLE handle = LongToHandle( *handle_ptr );
#else
    HANDLE handle = UlongToHandle( *handle_ptr );
#endif
    NTSTATUS status;

    status = NtGdiDdDDIShareObjects( count, handles, objattr_32to64( &attr, attr32 ), access, &handle );
    *handle_ptr = HandleToULong( handle );
    return status;
}

NTSTATUS WINAPI wow64_NtGdiDdDDISignalSynchronizationObjectFromCpu( UINT *args )
{
    const struct
    {
        D3DKMT_HANDLE hDevice;
        UINT ObjectCount;
        ULONG ObjectHandleArray;
        ULONG FenceValueArray;
        D3DDDICB_SIGNALFLAGS Flags;
    } *desc32 = get_desc( &args );
    D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU desc;

    if (!desc32) return NtGdiDdDDISignalSynchronizationObjectFromCpu( NULL );
    desc.hDevice = desc32->hDevice;
    desc.ObjectCount = desc32->ObjectCount;
    desc.ObjectHandleArray = UlongToPtr( desc32->ObjectHandleArray );
    desc.FenceValueArray = UlongToPtr( desc32->FenceValueArray );
    desc.Flags = desc32->Flags;

    return NtGdiDdDDISignalSynchronizationObjectFromCpu( &desc );
}

NTSTATUS WINAPI wow64_NtGdiDdDDIWaitForSynchronizationObjectFromCpu( UINT *args )
{
    const struct
    {
        D3DKMT_HANDLE hDevice;
        UINT ObjectCount;
        ULONG ObjectHandleArray;
        ULONG FenceValueArray;
        ULONG hAsyncEvent;
        D3DDDI_WAITFORSYNCHRONIZATIONOBJECTFROMCPU_FLAGS Flags;
    } *desc32 = get_desc( &args );
    D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU desc;

    if (!desc32) return NtGdiDdDDIWaitForSynchronizationObjectFromCpu( NULL );
    desc.hDevice = desc32->hDevice;
    desc.ObjectCount = desc32->ObjectCount;
    desc.ObjectHandleArray = UlongToPtr( desc32->ObjectHandleArray );
    desc.FenceValueArray = UlongToPtr( desc32->FenceValueArray );
#ifdef __LIBERNT__
    desc.hAsyncEvent = LongToHandle( desc32->hAsyncEvent );
#else
    desc.hAsyncEvent = UlongToHandle( desc32->hAsyncEvent );
#endif
    desc.Flags = desc32->Flags;

    return NtGdiDdDDIWaitForSynchronizationObjectFromCpu( &desc );
}
