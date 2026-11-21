#pragma once

#include <initguid.h>
#include <windef.h>
#include <winbase.h>
#include <oleauto.h>
#include <olectl.h>
#include <cguid.h>
#include <tchar.h>
#include <strsafe.h>
#include <mmsystem.h>
#include <mmreg.h>
#include <propsys.h>
#include <mmdeviceapi.h>
#include <devpkey.h>
#include <audioclient.h>

#include <wine/list.h>
#include <wine/debug.h>

// Imports
EXTERN_C HRESULT __wine_register_resources(HMODULE module);
EXTERN_C HRESULT __wine_unregister_resources(HMODULE module);

// DeviceEnumerator.cpp
EXTERN_C HRESULT MMDeviceEnumerator_Constructor(IUnknown *pUnkOuter, IUnknown **ppOut);
VOID MMDeviceEnumerator_Init(VOID);
VOID MMDeviceEnumerator_Cleanup(VOID);

// mmdevice.cpp
VOID MMDevice_Init(VOID);
VOID MMDevice_Cleanup(VOID);
UINT MMDevice_GetCount(VOID);
IMMDevice *MMDevice_GetAt(UINT Index);
EDataFlow MMDevice_GetFlow(IMMDevice *Device);
DWORD MMDevice_GetStateOf(IMMDevice *Device);
HRESULT MMDeviceCollection_Create(EDataFlow Flow, DWORD StateMask, IMMDeviceCollection **ppDevices);
HRESULT AudioClient_Create(IMMDevice *Device, UINT WaveId, const WAVEFORMATEXTENSIBLE *MixFormat, void **ppv);
