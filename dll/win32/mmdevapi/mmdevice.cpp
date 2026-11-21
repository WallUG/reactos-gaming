/*
 * PROJECT:     ReactOS WAS Audio Stack implementation
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Audio endpoints built on the winmm wave devices
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */
#define COBJMACROS

#include "precomp.h"

WINE_DEFAULT_DEBUG_CHANNEL(mmdevapi);

static const PROPERTYKEY PKEY_MMDevice_DeviceInterface = {
    {0x233164c8, 0x1b2c, 0x4c7d, {0xbc, 0x68, 0xb6, 0x71, 0x68, 0x7a, 0x25, 0x67}}, 1
};

static const PROPERTYKEY *g_PropertyKeys[] = {
    (const PROPERTYKEY *)&DEVPKEY_Device_FriendlyName,
    (const PROPERTYKEY *)&DEVPKEY_Device_DeviceDesc,
    (const PROPERTYKEY *)&DEVPKEY_DeviceInterface_FriendlyName,
    &PKEY_AudioEndpoint_FormFactor,
    &PKEY_AudioEndpoint_GUID,
    &PKEY_MMDevice_DeviceInterface,
    &PKEY_AudioEngine_DeviceFormat,
    &PKEY_AudioEndpoint_PhysicalSpeakers,
};

class CMMDevice : public IMMDevice, public IMMEndpoint
{
public:
    CMMDevice(EDataFlow Flow, UINT WaveId, LPCWSTR Name, WORD Channels, DWORD Formats);
    virtual ~CMMDevice() {}

    STDMETHODIMP QueryInterface(REFIID riid, void **ppvObj) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    STDMETHODIMP Activate(REFIID iid, DWORD dwClsCtx, PROPVARIANT *pActivationParams, void **ppv) override;
    STDMETHODIMP OpenPropertyStore(DWORD stgmAccess, IPropertyStore **ppProperties) override;
    STDMETHODIMP GetId(LPWSTR *ppstrId) override;
    STDMETHODIMP GetState(DWORD *pdwState) override;

    STDMETHODIMP GetDataFlow(EDataFlow *pDataFlow) override;

    HRESULT GetPropertyValue(const PROPERTYKEY &Key, PROPVARIANT *pv);

    EDataFlow m_Flow;
    UINT m_WaveId;
    DWORD m_State;
    GUID m_Guid;
    WCHAR m_Name[MAXPNAMELEN];
    WAVEFORMATEXTENSIBLE m_MixFormat;

private:
    LONG m_cRefs;
};

class CPropertyStore : public IPropertyStore
{
public:
    CPropertyStore(CMMDevice *Device) : m_cRefs(1), m_Device(Device)
    {
        m_Device->AddRef();
    }
    virtual ~CPropertyStore()
    {
        m_Device->Release();
    }

    STDMETHODIMP QueryInterface(REFIID riid, void **ppvObj) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    STDMETHODIMP GetCount(DWORD *cProps) override;
    STDMETHODIMP GetAt(DWORD iProp, PROPERTYKEY *pkey) override;
    STDMETHODIMP GetValue(REFPROPERTYKEY key, PROPVARIANT *pv) override;
    STDMETHODIMP SetValue(REFPROPERTYKEY key, REFPROPVARIANT propvar) override;
    STDMETHODIMP Commit() override;

private:
    LONG m_cRefs;
    CMMDevice *m_Device;
};

class CDeviceCollection : public IMMDeviceCollection
{
public:
    CDeviceCollection(EDataFlow Flow, DWORD StateMask) : m_cRefs(1), m_Flow(Flow), m_StateMask(StateMask) {}
    virtual ~CDeviceCollection() {}

    STDMETHODIMP QueryInterface(REFIID riid, void **ppvObj) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    STDMETHODIMP GetCount(UINT *pcDevices) override;
    STDMETHODIMP Item(UINT nDevice, IMMDevice **ppDevice) override;

private:
    BOOL Matches(CMMDevice *Device);

    LONG m_cRefs;
    EDataFlow m_Flow;
    DWORD m_StateMask;
};

static CRITICAL_SECTION g_DeviceLock;
static BOOL g_DevicesLoaded;
static CMMDevice **g_Devices;
static UINT g_DeviceCount;

static VOID HashName(EDataFlow Flow, UINT Index, LPCWSTR Name, GUID *Guid)
{
    ULONG Hash1 = 0x811c9dc5, Hash2 = 0x01000193;
    LPCWSTR p;
    UINT i;

    Hash1 = (Hash1 ^ (ULONG)Flow) * 0x01000193;
    Hash1 = (Hash1 ^ Index) * 0x01000193;
    for (p = Name; *p; p++)
    {
        Hash1 = (Hash1 ^ *p) * 0x01000193;
        Hash2 = (Hash2 ^ *p) * 0x811c9dc5 + Index;
    }

    Guid->Data1 = Hash1;
    Guid->Data2 = (USHORT)(Hash2 & 0xffff);
    Guid->Data3 = (USHORT)(0x4000 | ((Hash2 >> 16) & 0x0fff));
    for (i = 0; i < 8; i++)
    {
        Hash1 = (Hash1 ^ (Hash2 >> (i * 4))) * 0x01000193;
        Guid->Data4[i] = (BYTE)(Hash1 >> 24);
    }
    Guid->Data4[0] = (Guid->Data4[0] & 0x3f) | 0x80;
}

static VOID BuildMixFormat(WORD Channels, DWORD Formats, WAVEFORMATEXTENSIBLE *Format)
{
    static const struct { DWORD Flag; DWORD Rate; } Rates[] = {
        { WAVE_FORMAT_48S16, 48000 }, { WAVE_FORMAT_48M16, 48000 },
        { WAVE_FORMAT_4S16, 44100 }, { WAVE_FORMAT_4M16, 44100 },
        { WAVE_FORMAT_96S16, 96000 }, { WAVE_FORMAT_96M16, 96000 },
        { WAVE_FORMAT_2S16, 22050 }, { WAVE_FORMAT_2M16, 22050 },
        { WAVE_FORMAT_1S16, 11025 }, { WAVE_FORMAT_1M16, 11025 },
    };
    DWORD Rate = 44100;
    UINT i;

    for (i = 0; i < _countof(Rates); i++)
    {
        if (Formats & Rates[i].Flag)
        {
            Rate = Rates[i].Rate;
            break;
        }
    }

    if (Channels != 1)
        Channels = 2;

    ZeroMemory(Format, sizeof(*Format));
    Format->Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    Format->Format.nChannels = Channels;
    Format->Format.nSamplesPerSec = Rate;
    Format->Format.wBitsPerSample = 16;
    Format->Format.nBlockAlign = Channels * 2;
    Format->Format.nAvgBytesPerSec = Rate * Format->Format.nBlockAlign;
    Format->Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    Format->Samples.wValidBitsPerSample = 16;
    Format->dwChannelMask = (Channels == 1) ? SPEAKER_FRONT_CENTER : (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT);
    Format->SubFormat = KSDATAFORMAT_SUBTYPE_PCM;
}

CMMDevice::CMMDevice(EDataFlow Flow, UINT WaveId, LPCWSTR Name, WORD Channels, DWORD Formats)
    : m_Flow(Flow), m_WaveId(WaveId), m_State(DEVICE_STATE_ACTIVE), m_cRefs(1)
{
    StringCchCopyW(m_Name, _countof(m_Name), Name);
    HashName(Flow, WaveId, m_Name, &m_Guid);
    BuildMixFormat(Channels, Formats, &m_MixFormat);
}

STDMETHODIMP CMMDevice::QueryInterface(REFIID riid, void **ppvObj)
{
    if (!ppvObj)
        return E_POINTER;

    *ppvObj = NULL;
    if (riid == IID_IUnknown || riid == IID_IMMDevice)
        *ppvObj = static_cast<IMMDevice *>(this);
    else if (riid == IID_IMMEndpoint)
        *ppvObj = static_cast<IMMEndpoint *>(this);
    else
    {
        WARN("Unknown interface %s\n", debugstr_guid(&riid));
        return E_NOINTERFACE;
    }

    AddRef();
    return S_OK;
}

STDMETHODIMP_(ULONG) CMMDevice::AddRef()
{
    return InterlockedIncrement(&m_cRefs);
}

STDMETHODIMP_(ULONG) CMMDevice::Release()
{
    return InterlockedDecrement(&m_cRefs);
}

STDMETHODIMP CMMDevice::Activate(REFIID iid, DWORD dwClsCtx, PROPVARIANT *pActivationParams, void **ppv)
{
    TRACE("(%p)->(%s, %lx, %p, %p)\n", this, debugstr_guid(&iid), dwClsCtx, pActivationParams, ppv);

    if (!ppv)
        return E_POINTER;

    *ppv = NULL;
    if (iid == IID_IAudioClient)
    {
        if (m_Flow != eRender)
        {
            FIXME("Capture audio client not supported\n");
            return E_NOINTERFACE;
        }
        if (pActivationParams)
            return E_INVALIDARG;
        return AudioClient_Create(static_cast<IMMDevice *>(this), m_WaveId, &m_MixFormat, ppv);
    }

    FIXME("Interface %s not supported\n", debugstr_guid(&iid));
    return E_NOINTERFACE;
}

STDMETHODIMP CMMDevice::OpenPropertyStore(DWORD stgmAccess, IPropertyStore **ppProperties)
{
    if (!ppProperties)
        return E_POINTER;

    if (stgmAccess != STGM_READ && stgmAccess != STGM_WRITE && stgmAccess != STGM_READWRITE)
        return E_INVALIDARG;

    if (stgmAccess != STGM_READ)
        return E_ACCESSDENIED;

    CPropertyStore *Store = new CPropertyStore(this);
    if (!Store)
        return E_OUTOFMEMORY;

    *ppProperties = Store;
    return S_OK;
}

STDMETHODIMP CMMDevice::GetId(LPWSTR *ppstrId)
{
    LPWSTR Id;

    if (!ppstrId)
        return E_POINTER;

    Id = (LPWSTR)CoTaskMemAlloc(56 * sizeof(WCHAR));
    *ppstrId = Id;
    if (!Id)
        return E_OUTOFMEMORY;

    StringCchPrintfW(Id, 56, L"{0.0.%u.00000000}.{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
                     (UINT)m_Flow, m_Guid.Data1, m_Guid.Data2, m_Guid.Data3,
                     m_Guid.Data4[0], m_Guid.Data4[1], m_Guid.Data4[2], m_Guid.Data4[3],
                     m_Guid.Data4[4], m_Guid.Data4[5], m_Guid.Data4[6], m_Guid.Data4[7]);
    return S_OK;
}

STDMETHODIMP CMMDevice::GetState(DWORD *pdwState)
{
    if (!pdwState)
        return E_POINTER;

    *pdwState = m_State;
    return S_OK;
}

STDMETHODIMP CMMDevice::GetDataFlow(EDataFlow *pDataFlow)
{
    if (!pDataFlow)
        return E_POINTER;

    *pDataFlow = m_Flow;
    return S_OK;
}

static HRESULT SetStringValue(PROPVARIANT *pv, LPCWSTR String)
{
    SIZE_T Size = (wcslen(String) + 1) * sizeof(WCHAR);

    pv->pwszVal = (LPWSTR)CoTaskMemAlloc(Size);
    if (!pv->pwszVal)
        return E_OUTOFMEMORY;

    CopyMemory(pv->pwszVal, String, Size);
    pv->vt = VT_LPWSTR;
    return S_OK;
}

HRESULT CMMDevice::GetPropertyValue(const PROPERTYKEY &Key, PROPVARIANT *pv)
{
    WCHAR GuidString[39];

    PropVariantInit(pv);

    if (Key == *(const PROPERTYKEY *)&DEVPKEY_Device_FriendlyName ||
        Key == *(const PROPERTYKEY *)&DEVPKEY_Device_DeviceDesc ||
        Key == *(const PROPERTYKEY *)&DEVPKEY_DeviceInterface_FriendlyName)
    {
        return SetStringValue(pv, m_Name);
    }

    if (Key == PKEY_AudioEndpoint_GUID || Key == PKEY_MMDevice_DeviceInterface)
    {
        StringFromGUID2(m_Guid, GuidString, _countof(GuidString));
        return SetStringValue(pv, GuidString);
    }

    if (Key == PKEY_AudioEndpoint_FormFactor)
    {
        pv->vt = VT_UI4;
        pv->ulVal = (m_Flow == eCapture) ? Microphone : Speakers;
        return S_OK;
    }

    if (Key == PKEY_AudioEndpoint_PhysicalSpeakers)
    {
        if (m_Flow != eRender)
            return S_OK;
        pv->vt = VT_UI4;
        pv->ulVal = m_MixFormat.dwChannelMask;
        return S_OK;
    }

    if (Key == PKEY_AudioEngine_DeviceFormat)
    {
        pv->blob.pBlobData = (BYTE *)CoTaskMemAlloc(sizeof(m_MixFormat));
        if (!pv->blob.pBlobData)
            return E_OUTOFMEMORY;
        CopyMemory(pv->blob.pBlobData, &m_MixFormat, sizeof(m_MixFormat));
        pv->blob.cbSize = sizeof(m_MixFormat);
        pv->vt = VT_BLOB;
        return S_OK;
    }

    return S_OK;
}

STDMETHODIMP CPropertyStore::QueryInterface(REFIID riid, void **ppvObj)
{
    if (!ppvObj)
        return E_POINTER;

    *ppvObj = NULL;
    if (riid != IID_IUnknown && riid != IID_IPropertyStore)
        return E_NOINTERFACE;

    *ppvObj = static_cast<IPropertyStore *>(this);
    AddRef();
    return S_OK;
}

STDMETHODIMP_(ULONG) CPropertyStore::AddRef()
{
    return InterlockedIncrement(&m_cRefs);
}

STDMETHODIMP_(ULONG) CPropertyStore::Release()
{
    ULONG Ref = InterlockedDecrement(&m_cRefs);
    if (!Ref)
        delete this;
    return Ref;
}

STDMETHODIMP CPropertyStore::GetCount(DWORD *cProps)
{
    if (!cProps)
        return E_POINTER;

    *cProps = _countof(g_PropertyKeys);
    return S_OK;
}

STDMETHODIMP CPropertyStore::GetAt(DWORD iProp, PROPERTYKEY *pkey)
{
    if (!pkey)
        return E_POINTER;

    if (iProp >= _countof(g_PropertyKeys))
        return E_INVALIDARG;

    *pkey = *g_PropertyKeys[iProp];
    return S_OK;
}

STDMETHODIMP CPropertyStore::GetValue(REFPROPERTYKEY key, PROPVARIANT *pv)
{
    if (!pv)
        return E_POINTER;

    return m_Device->GetPropertyValue(key, pv);
}

STDMETHODIMP CPropertyStore::SetValue(REFPROPERTYKEY key, REFPROPVARIANT propvar)
{
    return STG_E_ACCESSDENIED;
}

STDMETHODIMP CPropertyStore::Commit()
{
    return STG_E_ACCESSDENIED;
}

STDMETHODIMP CDeviceCollection::QueryInterface(REFIID riid, void **ppvObj)
{
    if (!ppvObj)
        return E_POINTER;

    *ppvObj = NULL;
    if (riid != IID_IUnknown && riid != IID_IMMDeviceCollection)
        return E_NOINTERFACE;

    *ppvObj = static_cast<IMMDeviceCollection *>(this);
    AddRef();
    return S_OK;
}

STDMETHODIMP_(ULONG) CDeviceCollection::AddRef()
{
    return InterlockedIncrement(&m_cRefs);
}

STDMETHODIMP_(ULONG) CDeviceCollection::Release()
{
    ULONG Ref = InterlockedDecrement(&m_cRefs);
    if (!Ref)
        delete this;
    return Ref;
}

BOOL CDeviceCollection::Matches(CMMDevice *Device)
{
    return (m_Flow == eAll || Device->m_Flow == m_Flow) && (Device->m_State & m_StateMask);
}

STDMETHODIMP CDeviceCollection::GetCount(UINT *pcDevices)
{
    UINT i, Count = 0, Total;

    if (!pcDevices)
        return E_POINTER;

    Total = MMDevice_GetCount();
    for (i = 0; i < Total; i++)
    {
        if (Matches(g_Devices[i]))
            Count++;
    }

    *pcDevices = Count;
    return S_OK;
}

STDMETHODIMP CDeviceCollection::Item(UINT nDevice, IMMDevice **ppDevice)
{
    UINT i, n = 0, Total;

    if (!ppDevice)
        return E_POINTER;

    Total = MMDevice_GetCount();
    for (i = 0; i < Total; i++)
    {
        if (Matches(g_Devices[i]) && n++ == nDevice)
        {
            *ppDevice = static_cast<IMMDevice *>(g_Devices[i]);
            (*ppDevice)->AddRef();
            return S_OK;
        }
    }

    *ppDevice = NULL;
    return E_INVALIDARG;
}

static VOID AddDevice(CMMDevice *Device)
{
    CMMDevice **NewList;

    if (!Device)
        return;

    NewList = (CMMDevice **)HeapReAlloc(GetProcessHeap(), 0, g_Devices, (g_DeviceCount + 1) * sizeof(*g_Devices));
    if (!NewList)
    {
        delete Device;
        return;
    }

    g_Devices = NewList;
    g_Devices[g_DeviceCount++] = Device;
}

static VOID LoadDevices(VOID)
{
    WAVEOUTCAPSW OutCaps;
    WAVEINCAPSW InCaps;
    UINT i, Count;

    Count = waveOutGetNumDevs();
    for (i = 0; i < Count; i++)
    {
        if (waveOutGetDevCapsW(i, &OutCaps, sizeof(OutCaps)) == MMSYSERR_NOERROR)
            AddDevice(new CMMDevice(eRender, i, OutCaps.szPname, OutCaps.wChannels, OutCaps.dwFormats));
    }

    Count = waveInGetNumDevs();
    for (i = 0; i < Count; i++)
    {
        if (waveInGetDevCapsW(i, &InCaps, sizeof(InCaps)) == MMSYSERR_NOERROR)
            AddDevice(new CMMDevice(eCapture, i, InCaps.szPname, InCaps.wChannels, InCaps.dwFormats));
    }

    TRACE("%u endpoints\n", g_DeviceCount);
}

VOID MMDevice_Init(VOID)
{
    InitializeCriticalSection(&g_DeviceLock);
    g_Devices = (CMMDevice **)HeapAlloc(GetProcessHeap(), 0, sizeof(*g_Devices));
}

VOID MMDevice_Cleanup(VOID)
{
    UINT i;

    for (i = 0; i < g_DeviceCount; i++)
        delete g_Devices[i];
    HeapFree(GetProcessHeap(), 0, g_Devices);
    g_Devices = NULL;
    g_DeviceCount = 0;
    DeleteCriticalSection(&g_DeviceLock);
}

UINT MMDevice_GetCount(VOID)
{
    EnterCriticalSection(&g_DeviceLock);
    if (!g_DevicesLoaded)
    {
        g_DevicesLoaded = TRUE;
        LoadDevices();
    }
    LeaveCriticalSection(&g_DeviceLock);
    return g_DeviceCount;
}

IMMDevice *MMDevice_GetAt(UINT Index)
{
    if (Index >= MMDevice_GetCount())
        return NULL;
    return static_cast<IMMDevice *>(g_Devices[Index]);
}

EDataFlow MMDevice_GetFlow(IMMDevice *Device)
{
    return static_cast<CMMDevice *>(Device)->m_Flow;
}

DWORD MMDevice_GetStateOf(IMMDevice *Device)
{
    return static_cast<CMMDevice *>(Device)->m_State;
}

HRESULT MMDeviceCollection_Create(EDataFlow Flow, DWORD StateMask, IMMDeviceCollection **ppDevices)
{
    CDeviceCollection *Collection = new CDeviceCollection(Flow, StateMask);
    if (!Collection)
        return E_OUTOFMEMORY;

    *ppDevices = Collection;
    return S_OK;
}
