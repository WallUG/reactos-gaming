/*
 * PROJECT:         ReactOS WAS Audio Stack implementation
 * LICENSE:         MIT
 * FILE:            dll/win32/mmdevapi/DeviceEnumerator.cpp
 * PURPOSE:         Implemenation of MMDeviceEnumerator
 * PROGRAMMERS:     Mikhail Tyukin (mishakey20@gmail.com)
 */
#define COBJMACROS

#include "precomp.h"

WINE_DEFAULT_DEBUG_CHANNEL(mmdevapi);

struct NotificationEntry
{
    struct list Entry;
    IMMNotificationClient *Client;
};

class CDeviceEnumerator : public IMMDeviceEnumerator
{
public:
    CDeviceEnumerator();
    virtual ~CDeviceEnumerator();

    // ** IUnknown methods **
    STDMETHODIMP QueryInterface(REFIID riid, void **ppvObj) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // ** IMMDeviceEnumerator methods **
    STDMETHODIMP EnumAudioEndpoints(_In_ EDataFlow dataFlow, _In_ DWORD dwStateMask, _Out_ IMMDeviceCollection** ppDevices);
    STDMETHODIMP GetDefaultAudioEndpoint(_In_ EDataFlow dataFlow, _In_ ERole ole, _Out_ IMMDevice** ppEndpoint);
    STDMETHODIMP GetDevice(_In_ LPCWSTR id, _Out_ IMMDevice **ppDevice);
    STDMETHODIMP RegisterEndpointNotificationCallback(_In_ IMMNotificationClient* client);
    STDMETHODIMP UnregisterEndpointNotificationCallback(_In_ IMMNotificationClient* client);

    // Helpers
    static HRESULT CreateInstance(IUnknown *pUnkOuter, CDeviceEnumerator **ppOut)
    {
        CDeviceEnumerator *Instance;

        EnterCriticalSection(&s_Lock);
        if (!s_Instance)
            s_Instance = new CDeviceEnumerator();
        Instance = s_Instance;
        if (Instance)
            Instance->AddRef();
        LeaveCriticalSection(&s_Lock);

        if (!Instance)
            return E_OUTOFMEMORY;

        *ppOut = Instance;
        return S_OK;
    }

    static CRITICAL_SECTION s_Lock;
    static CDeviceEnumerator *s_Instance;

private:
    LONG m_cRefs;
    struct list m_Clients;
};

CRITICAL_SECTION CDeviceEnumerator::s_Lock;
CDeviceEnumerator *CDeviceEnumerator::s_Instance;

CDeviceEnumerator::CDeviceEnumerator()
{
    m_cRefs = 1;
    list_init(&m_Clients);
}

CDeviceEnumerator::~CDeviceEnumerator()
{
    struct list *Entry;

    while ((Entry = list_head(&m_Clients)))
    {
        list_remove(Entry);
        HeapFree(GetProcessHeap(), 0, LIST_ENTRY(Entry, struct NotificationEntry, Entry));
    }
}

STDMETHODIMP_(ULONG) CDeviceEnumerator::AddRef()
{
    return ::InterlockedIncrement(&m_cRefs);
}

STDMETHODIMP_(ULONG) CDeviceEnumerator::Release()
{
    return InterlockedDecrement(&m_cRefs);
}

STDMETHODIMP CDeviceEnumerator::QueryInterface(REFIID riid, void **ppvObj)
{
    if (!ppvObj)
        return E_POINTER;

    *ppvObj = NULL;
    if (riid == IID_IMMDeviceEnumerator || riid == IID_IUnknown)
    {
        AddRef();
        *ppvObj = static_cast<IMMDeviceEnumerator*>(this);
        return S_OK;
    }

    WARN("Unknown interface %s\n", debugstr_guid(&riid));
    return E_NOINTERFACE;
}

HRESULT CDeviceEnumerator::EnumAudioEndpoints(_In_ EDataFlow dataFlow, _In_ DWORD dwStateMask, _Out_ IMMDeviceCollection** ppDevices)
{
    TRACE("(%p)->(%u, %lx, %p)\n", this, dataFlow, dwStateMask, ppDevices);

    if (!ppDevices)
        return E_POINTER;

    *ppDevices = NULL;
    if ((UINT)dataFlow >= EDataFlow_enum_count)
        return E_INVALIDARG;
    if (dwStateMask & ~DEVICE_STATEMASK_ALL)
        return E_INVALIDARG;

    return MMDeviceCollection_Create(dataFlow, dwStateMask, ppDevices);
}

HRESULT CDeviceEnumerator::GetDefaultAudioEndpoint(_In_ EDataFlow dataFlow, _In_ ERole role, _Out_ IMMDevice** ppEndpoint)
{
    UINT i, Count;
    IMMDevice *Device;

    TRACE("(%p)->(%u, %u, %p)\n", this, dataFlow, role, ppEndpoint);

    if (!ppEndpoint)
        return E_POINTER;

    if ((dataFlow != eRender && dataFlow != eCapture) ||
        (role != eConsole && role != eMultimedia && role != eCommunications))
    {
        return E_INVALIDARG;
    }

    *ppEndpoint = NULL;

    Count = MMDevice_GetCount();
    for (i = 0; i < Count; i++)
    {
        Device = MMDevice_GetAt(i);
        if (MMDevice_GetFlow(Device) == dataFlow && MMDevice_GetStateOf(Device) == DEVICE_STATE_ACTIVE)
        {
            Device->AddRef();
            *ppEndpoint = Device;
            return S_OK;
        }
    }

    return E_NOTFOUND;
}

HRESULT CDeviceEnumerator::GetDevice(_In_ LPCWSTR id, _Out_ IMMDevice **ppDevice)
{
    UINT i, Count;
    IMMDevice *Device;
    LPWSTR DeviceId;
    BOOL Found;

    TRACE("(%p)->(%s, %p)\n", this, debugstr_w(id), ppDevice);

    if (!id || !ppDevice)
        return E_POINTER;

    Count = MMDevice_GetCount();
    for (i = 0; i < Count; i++)
    {
        Device = MMDevice_GetAt(i);
        if (FAILED(Device->GetId(&DeviceId)))
            continue;
        Found = !_wcsicmp(DeviceId, id);
        CoTaskMemFree(DeviceId);
        if (Found)
        {
            Device->AddRef();
            *ppDevice = Device;
            return S_OK;
        }
    }

    return E_INVALIDARG;
}

HRESULT CDeviceEnumerator::RegisterEndpointNotificationCallback(_In_ IMMNotificationClient* client)
{
    struct NotificationEntry *Entry;

    TRACE("(%p)->(%p)\n", this, client);

    if (!client)
        return E_POINTER;

    Entry = (struct NotificationEntry *)HeapAlloc(GetProcessHeap(), 0, sizeof(*Entry));
    if (!Entry)
        return E_OUTOFMEMORY;

    Entry->Client = client;
    EnterCriticalSection(&s_Lock);
    list_add_tail(&m_Clients, &Entry->Entry);
    LeaveCriticalSection(&s_Lock);
    return S_OK;
}

HRESULT CDeviceEnumerator::UnregisterEndpointNotificationCallback(_In_ IMMNotificationClient* client)
{
    struct NotificationEntry *Entry;

    TRACE("(%p)->(%p)\n", this, client);

    if (!client)
        return E_POINTER;

    EnterCriticalSection(&s_Lock);
    LIST_FOR_EACH_ENTRY(Entry, &m_Clients, struct NotificationEntry, Entry)
    {
        if (Entry->Client == client)
        {
            list_remove(&Entry->Entry);
            LeaveCriticalSection(&s_Lock);
            HeapFree(GetProcessHeap(), 0, Entry);
            return S_OK;
        }
    }
    LeaveCriticalSection(&s_Lock);

    return E_NOTFOUND;
}

EXTERN_C HRESULT MMDeviceEnumerator_Constructor(IUnknown *pUnkOuter, IUnknown **ppOut)
{
    return CDeviceEnumerator::CreateInstance(pUnkOuter, (CDeviceEnumerator**)ppOut);
}

VOID MMDeviceEnumerator_Init(VOID)
{
    InitializeCriticalSection(&CDeviceEnumerator::s_Lock);
}

VOID MMDeviceEnumerator_Cleanup(VOID)
{
    delete CDeviceEnumerator::s_Instance;
    CDeviceEnumerator::s_Instance = NULL;
    DeleteCriticalSection(&CDeviceEnumerator::s_Lock);
}
