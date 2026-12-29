/*
 * PROJECT:     ReactOS api tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     MMDevice API endpoints on top of the winmm wave devices
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#define COBJMACROS
#include <apitest.h>
#include <mmsystem.h>
#include <wingdi.h>
#include <initguid.h>
#include <mmreg.h>
#include <objbase.h>
#include <propsys.h>
#include <mmdeviceapi.h>
#include <devpkey.h>

static void CheckEndpoints(IMMDeviceEnumerator *Enumerator, EDataFlow Flow, UINT WaveCount)
{
    IMMDeviceCollection *Collection = NULL;
    IMMDevice *Device, *Device2, *Default;
    IMMEndpoint *Endpoint;
    IPropertyStore *Store;
    PROPVARIANT pv;
    WAVEOUTCAPSW OutCaps;
    WAVEINCAPSW InCaps;
    LPCWSTR WaveName;
    LPWSTR Id, DefaultId;
    EDataFlow DataFlow;
    DWORD State;
    UINT Count = 0, i;
    HRESULT hr;
    MMRESULT Result;

    hr = IMMDeviceEnumerator_EnumAudioEndpoints(Enumerator, Flow, DEVICE_STATE_ACTIVE, &Collection);
    ok(hr == S_OK, "EnumAudioEndpoints(%u): 0x%08lx\n", Flow, hr);
    if (FAILED(hr))
        return;

    hr = IMMDeviceCollection_GetCount(Collection, &Count);
    ok(hr == S_OK, "GetCount: 0x%08lx\n", hr);
    trace("flow %u: %u endpoints, %u wave devices\n", Flow, Count, WaveCount);
    ok(Count == WaveCount, "flow %u: %u endpoints for %u wave devices\n", Flow, Count, WaveCount);

    for (i = 0; i < Count; i++)
    {
        hr = IMMDeviceCollection_Item(Collection, i, &Device);
        ok(hr == S_OK, "Item(%u): 0x%08lx\n", i, hr);
        if (FAILED(hr))
            continue;

        if (Flow == eRender)
        {
            Result = waveOutGetDevCapsW(i, &OutCaps, sizeof(OutCaps));
            WaveName = OutCaps.szPname;
        }
        else
        {
            Result = waveInGetDevCapsW(i, &InCaps, sizeof(InCaps));
            WaveName = InCaps.szPname;
        }
        ok(Result == MMSYSERR_NOERROR, "GetDevCaps(%u): %u\n", i, Result);

        Id = NULL;
        hr = IMMDevice_GetId(Device, &Id);
        ok(hr == S_OK, "GetId: 0x%08lx\n", hr);
        if (SUCCEEDED(hr))
        {
            trace("endpoint %u: %ls\n", i, Id);
            hr = IMMDeviceEnumerator_GetDevice(Enumerator, Id, &Device2);
            ok(hr == S_OK, "GetDevice: 0x%08lx\n", hr);
            if (SUCCEEDED(hr))
            {
                ok(Device2 == Device, "GetDevice returned another object\n");
                IMMDevice_Release(Device2);
            }
            CoTaskMemFree(Id);
        }

        hr = IMMDevice_GetState(Device, &State);
        ok(hr == S_OK && State == DEVICE_STATE_ACTIVE, "GetState: 0x%08lx state %lu\n", hr, State);

        hr = IMMDevice_QueryInterface(Device, &IID_IMMEndpoint, (void **)&Endpoint);
        ok(hr == S_OK, "QueryInterface(IMMEndpoint): 0x%08lx\n", hr);
        if (SUCCEEDED(hr))
        {
            hr = IMMEndpoint_GetDataFlow(Endpoint, &DataFlow);
            ok(hr == S_OK && DataFlow == Flow, "GetDataFlow: 0x%08lx flow %u\n", hr, DataFlow);
            IMMEndpoint_Release(Endpoint);
        }

        hr = IMMDevice_OpenPropertyStore(Device, STGM_READ, &Store);
        ok(hr == S_OK, "OpenPropertyStore: 0x%08lx\n", hr);
        if (SUCCEEDED(hr))
        {
            PropVariantInit(&pv);
            hr = IPropertyStore_GetValue(Store, (const PROPERTYKEY *)&DEVPKEY_Device_FriendlyName, &pv);
            ok(hr == S_OK && pv.vt == VT_LPWSTR, "FriendlyName: 0x%08lx vt %u\n", hr, pv.vt);
            if (hr == S_OK && pv.vt == VT_LPWSTR)
            {
                trace("endpoint %u name: %ls\n", i, pv.pwszVal);
                if (Result == MMSYSERR_NOERROR)
                    ok(!wcscmp(pv.pwszVal, WaveName), "name %ls, wave device %ls\n", pv.pwszVal, WaveName);
            }
            PropVariantClear(&pv);

            hr = IPropertyStore_GetValue(Store, &PKEY_AudioEngine_DeviceFormat, &pv);
            ok(hr == S_OK && pv.vt == VT_BLOB && pv.blob.cbSize >= sizeof(WAVEFORMATEX),
               "DeviceFormat: 0x%08lx vt %u\n", hr, pv.vt);
            if (hr == S_OK && pv.vt == VT_BLOB && pv.blob.cbSize >= sizeof(WAVEFORMATEX))
            {
                WAVEFORMATEX *Format = (WAVEFORMATEX *)pv.blob.pBlobData;
                trace("endpoint %u format: tag 0x%x %lu Hz %u bits %u channels\n", i,
                      Format->wFormatTag, Format->nSamplesPerSec, Format->wBitsPerSample, Format->nChannels);
            }
            PropVariantClear(&pv);
            IPropertyStore_Release(Store);
        }

        IMMDevice_Release(Device);
    }

    Default = NULL;
    hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(Enumerator, Flow, eConsole, &Default);
    if (!Count)
    {
        ok(hr == E_NOTFOUND, "GetDefaultAudioEndpoint without devices: 0x%08lx\n", hr);
    }
    else
    {
        ok(hr == S_OK, "GetDefaultAudioEndpoint: 0x%08lx\n", hr);
        if (SUCCEEDED(hr) && SUCCEEDED(IMMDeviceCollection_Item(Collection, 0, &Device)))
        {
            Id = DefaultId = NULL;
            IMMDevice_GetId(Device, &Id);
            IMMDevice_GetId(Default, &DefaultId);
            ok(Id && DefaultId && !wcscmp(Id, DefaultId), "default %ls, first %ls\n", DefaultId, Id);
            CoTaskMemFree(Id);
            CoTaskMemFree(DefaultId);
            IMMDevice_Release(Device);
        }
    }
    if (Default)
        IMMDevice_Release(Default);

    IMMDeviceCollection_Release(Collection);
}

START_TEST(Nt6AudioMMDevice)
{
    IMMDeviceEnumerator *Enumerator = NULL;
    HRESULT hr;

    CoInitializeEx(NULL, COINIT_MULTITHREADED);

    hr = CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_INPROC_SERVER,
                          &IID_IMMDeviceEnumerator, (void **)&Enumerator);
    ok(hr == S_OK, "CoCreateInstance(MMDeviceEnumerator): 0x%08lx\n", hr);
    if (FAILED(hr))
    {
        CoUninitialize();
        return;
    }

    ok(waveOutGetNumDevs() > 0, "no waveOut device\n");
    CheckEndpoints(Enumerator, eRender, waveOutGetNumDevs());
    CheckEndpoints(Enumerator, eCapture, waveInGetNumDevs());

    IMMDeviceEnumerator_Release(Enumerator);
    CoUninitialize();
}
