/*
 * PROJECT:     ReactOS api tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     WASAPI IAudioClient playback over winmm waveOut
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
#include <audioclient.h>
#include <math.h>

static void FillTone(const WAVEFORMATEX *Format, BYTE *Data, UINT32 Frames, UINT64 PhaseStart)
{
    const WAVEFORMATEXTENSIBLE *Ext = (const WAVEFORMATEXTENSIBLE *)Format;
    BOOL IsFloat = FALSE;
    UINT32 Frame;
    WORD Channel;
    double Sample;

    if (Format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT)
        IsFloat = TRUE;
    else if (Format->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
             Format->cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX) &&
             IsEqualGUID(&Ext->SubFormat, &KSDATAFORMAT_SUBTYPE_IEEE_FLOAT))
        IsFloat = TRUE;

    for (Frame = 0; Frame < Frames; Frame++)
    {
        Sample = 0.25 * sin(2.0 * 3.14159265358979 * 440.0 * (double)(PhaseStart + Frame) / Format->nSamplesPerSec);
        for (Channel = 0; Channel < Format->nChannels; Channel++)
        {
            SIZE_T Index = (SIZE_T)Frame * Format->nChannels + Channel;
            if (IsFloat && Format->wBitsPerSample == 32)
                ((float *)Data)[Index] = (float)Sample;
            else if (Format->wBitsPerSample == 16)
                ((SHORT *)Data)[Index] = (SHORT)(Sample * 32767.0);
            else if (Format->wBitsPerSample == 8)
                Data[Index] = (BYTE)(128 + (int)(Sample * 127.0));
            else if (Format->wBitsPerSample == 32)
                ((LONG *)Data)[Index] = (LONG)(Sample * 2147483647.0);
        }
    }
}

START_TEST(Nt6AudioClient)
{
    IMMDeviceEnumerator *Enumerator = NULL;
    IMMDevice *Device = NULL;
    IAudioClient *Client = NULL;
    IAudioRenderClient *RenderClient = NULL;
    IAudioClock *Clock = NULL;
    ISimpleAudioVolume *Volume = NULL;
    WAVEFORMATEX *MixFormat = NULL;
    WAVEFORMATEX *Closest = NULL;
    WAVEFORMATEX BadFormat;
    REFERENCE_TIME DefaultPeriod = 0, MinPeriod = 0, Latency = 0;
    UINT32 BufferFrames = 0, Padding = 0, ChunkFrames, PrefillFrames;
    UINT64 Frequency = 0, Position = 0, Qpc = 0, Submitted = 0;
    float MasterVol = 0.0f;
    BOOL Muted = TRUE;
    HANDLE Event = NULL;
    BYTE *Data = NULL;
    DWORD Wait;
    UINT i;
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

    hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(Enumerator, eRender, eConsole, &Device);
    ok(hr == S_OK && Device != NULL, "GetDefaultAudioEndpoint(eRender): 0x%08lx dev %p\n", hr, Device);
    if (FAILED(hr) || !Device)
        goto Cleanup;

    hr = IMMDevice_Activate(Device, &IID_IAudioClient, CLSCTX_INPROC_SERVER, NULL, (void **)&Client);
    ok(hr == S_OK && Client != NULL, "IMMDevice::Activate(IAudioClient): 0x%08lx client %p\n", hr, Client);
    if (FAILED(hr) || !Client)
        goto Cleanup;

    hr = IAudioClient_GetBufferSize(Client, &BufferFrames);
    ok(hr == AUDCLNT_E_NOT_INITIALIZED, "uninitialized GetBufferSize: 0x%08lx\n", hr);
    hr = IAudioClient_GetStreamLatency(Client, &Latency);
    ok(hr == AUDCLNT_E_NOT_INITIALIZED, "uninitialized GetStreamLatency: 0x%08lx\n", hr);
    hr = IAudioClient_GetCurrentPadding(Client, &Padding);
    ok(hr == AUDCLNT_E_NOT_INITIALIZED, "uninitialized GetCurrentPadding: 0x%08lx\n", hr);
    hr = IAudioClient_Start(Client);
    ok(hr == AUDCLNT_E_NOT_INITIALIZED, "uninitialized Start: 0x%08lx\n", hr);
    hr = IAudioClient_Stop(Client);
    ok(hr == AUDCLNT_E_NOT_INITIALIZED, "uninitialized Stop: 0x%08lx\n", hr);
    hr = IAudioClient_Reset(Client);
    ok(hr == AUDCLNT_E_NOT_INITIALIZED, "uninitialized Reset: 0x%08lx\n", hr);

    hr = IAudioClient_GetMixFormat(Client, &MixFormat);
    ok(hr == S_OK && MixFormat != NULL, "GetMixFormat: 0x%08lx fmt %p\n", hr, MixFormat);
    if (FAILED(hr) || !MixFormat)
        goto Cleanup;

    trace("mix format: tag 0x%x %lu Hz %u bits %u ch align %u\n",
          MixFormat->wFormatTag, MixFormat->nSamplesPerSec, MixFormat->wBitsPerSample,
          MixFormat->nChannels, MixFormat->nBlockAlign);
    ok(MixFormat->nSamplesPerSec > 0 && MixFormat->nChannels > 0 && MixFormat->nBlockAlign > 0,
       "invalid mix format\n");

    hr = IAudioClient_GetDevicePeriod(Client, &DefaultPeriod, &MinPeriod);
    ok(hr == S_OK && DefaultPeriod > 0 && MinPeriod > 0,
       "GetDevicePeriod: 0x%08lx def %I64d min %I64d\n", hr, DefaultPeriod, MinPeriod);

    Closest = (WAVEFORMATEX *)0x1;
    hr = IAudioClient_IsFormatSupported(Client, AUDCLNT_SHAREMODE_SHARED, MixFormat, &Closest);
    ok(hr == S_OK && Closest == NULL, "IsFormatSupported(mix): 0x%08lx closest %p\n", hr, Closest);

    ZeroMemory(&BadFormat, sizeof(BadFormat));
    BadFormat.wFormatTag = WAVE_FORMAT_PCM;
    BadFormat.nChannels = MixFormat->nChannels;
    BadFormat.nSamplesPerSec = (MixFormat->nSamplesPerSec == 48000) ? 22050 : 48000;
    BadFormat.wBitsPerSample = 16;
    BadFormat.nBlockAlign = BadFormat.nChannels * 2;
    BadFormat.nAvgBytesPerSec = BadFormat.nSamplesPerSec * BadFormat.nBlockAlign;
    hr = IAudioClient_IsFormatSupported(Client, AUDCLNT_SHAREMODE_SHARED, &BadFormat, &Closest);
    ok(hr == S_FALSE && Closest != NULL, "IsFormatSupported(other rate): 0x%08lx closest %p\n", hr, Closest);
    if (Closest)
    {
        ok(Closest->nSamplesPerSec == MixFormat->nSamplesPerSec,
           "closest rate %lu, expected %lu\n", Closest->nSamplesPerSec, MixFormat->nSamplesPerSec);
        CoTaskMemFree(Closest);
        Closest = NULL;
    }

    hr = IAudioClient_Initialize(Client, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                 2000000, 0, MixFormat, NULL);
    ok(hr == S_OK, "Initialize: 0x%08lx\n", hr);
    if (FAILED(hr))
        goto Cleanup;

    hr = IAudioClient_Initialize(Client, AUDCLNT_SHAREMODE_SHARED, 0, 2000000, 0, MixFormat, NULL);
    ok(hr == AUDCLNT_E_ALREADY_INITIALIZED, "second Initialize: 0x%08lx\n", hr);

    hr = IAudioClient_GetBufferSize(Client, &BufferFrames);
    ok(hr == S_OK && BufferFrames > 0, "GetBufferSize: 0x%08lx frames %u\n", hr, BufferFrames);
    trace("buffer frames: %u\n", BufferFrames);

    hr = IAudioClient_GetStreamLatency(Client, &Latency);
    ok(hr == S_OK && Latency > 0, "GetStreamLatency: 0x%08lx latency %I64d\n", hr, Latency);

    hr = IAudioClient_GetCurrentPadding(Client, &Padding);
    ok(hr == S_OK && Padding == 0, "initial GetCurrentPadding: 0x%08lx padding %u\n", hr, Padding);

    hr = IAudioClient_Start(Client);
    ok(hr == AUDCLNT_E_EVENTHANDLE_NOT_SET, "Start without event handle: 0x%08lx\n", hr);

    Event = CreateEventW(NULL, FALSE, FALSE, NULL);
    ok(Event != NULL, "CreateEventW failed\n");
    if (!Event)
        goto Cleanup;

    hr = IAudioClient_SetEventHandle(Client, Event);
    ok(hr == S_OK, "SetEventHandle: 0x%08lx\n", hr);

    hr = IAudioClient_GetService(Client, &IID_IAudioRenderClient, (void **)&RenderClient);
    ok(hr == S_OK && RenderClient != NULL, "GetService(IAudioRenderClient): 0x%08lx\n", hr);
    hr = IAudioClient_GetService(Client, &IID_IAudioClock, (void **)&Clock);
    ok(hr == S_OK && Clock != NULL, "GetService(IAudioClock): 0x%08lx\n", hr);
    hr = IAudioClient_GetService(Client, &IID_ISimpleAudioVolume, (void **)&Volume);
    ok(hr == S_OK && Volume != NULL, "GetService(ISimpleAudioVolume): 0x%08lx\n", hr);
    if (!RenderClient || !Clock || !Volume)
        goto Cleanup;

    hr = ISimpleAudioVolume_GetMasterVolume(Volume, &MasterVol);
    ok(hr == S_OK && MasterVol == 1.0f, "GetMasterVolume: 0x%08lx vol %f\n", hr, MasterVol);
    hr = ISimpleAudioVolume_SetMasterVolume(Volume, 0.5f, NULL);
    ok(hr == S_OK, "SetMasterVolume(0.5): 0x%08lx\n", hr);
    hr = ISimpleAudioVolume_GetMasterVolume(Volume, &MasterVol);
    ok(hr == S_OK && fabs(MasterVol - 0.5f) < 0.01f, "GetMasterVolume(0.5): 0x%08lx vol %f\n", hr, MasterVol);
    hr = ISimpleAudioVolume_SetMasterVolume(Volume, 1.0f, NULL);
    ok(hr == S_OK, "SetMasterVolume(1.0): 0x%08lx\n", hr);

    hr = ISimpleAudioVolume_GetMute(Volume, &Muted);
    ok(hr == S_OK && Muted == FALSE, "GetMute: 0x%08lx mute %d\n", hr, Muted);
    hr = ISimpleAudioVolume_SetMute(Volume, TRUE, NULL);
    ok(hr == S_OK, "SetMute(TRUE): 0x%08lx\n", hr);
    hr = ISimpleAudioVolume_GetMute(Volume, &Muted);
    ok(hr == S_OK && Muted == TRUE, "GetMute(TRUE): 0x%08lx mute %d\n", hr, Muted);
    hr = ISimpleAudioVolume_SetMute(Volume, FALSE, NULL);
    ok(hr == S_OK, "SetMute(FALSE): 0x%08lx\n", hr);

    hr = IAudioClock_GetFrequency(Clock, &Frequency);
    ok(hr == S_OK && Frequency == (UINT64)MixFormat->nSamplesPerSec * MixFormat->nBlockAlign,
       "GetFrequency: 0x%08lx freq %I64u\n", hr, Frequency);

    hr = IAudioClock_GetPosition(Clock, &Position, &Qpc);
    ok(hr == S_OK && Position == 0 && Qpc > 0, "initial GetPosition: 0x%08lx pos %I64u qpc %I64u\n", hr, Position, Qpc);

    PrefillFrames = BufferFrames;
    hr = IAudioRenderClient_GetBuffer(RenderClient, PrefillFrames, &Data);
    ok(hr == S_OK && Data != NULL, "GetBuffer(%u): 0x%08lx data %p\n", PrefillFrames, hr, Data);
    if (SUCCEEDED(hr) && Data)
    {
        FillTone(MixFormat, Data, PrefillFrames, Submitted);
        hr = IAudioRenderClient_ReleaseBuffer(RenderClient, PrefillFrames, 0);
        ok(hr == S_OK, "ReleaseBuffer(%u): 0x%08lx\n", PrefillFrames, hr);
        if (SUCCEEDED(hr))
            Submitted += PrefillFrames;
    }

    hr = IAudioClient_GetCurrentPadding(Client, &Padding);
    ok(hr == S_OK && Padding == PrefillFrames,
       "prefill GetCurrentPadding: 0x%08lx padding %u expected %u\n", hr, Padding, PrefillFrames);

    hr = IAudioClient_Start(Client);
    ok(hr == S_OK, "Start: 0x%08lx\n", hr);

    Wait = WaitForSingleObject(Event, 1000);
    ok(Wait == WAIT_OBJECT_0, "first WaitForSingleObject: 0x%lx\n", Wait);

    for (i = 0; i < 15; i++)
    {
        Wait = WaitForSingleObject(Event, 1000);
        if (Wait != WAIT_OBJECT_0)
            break;

        hr = IAudioClient_GetCurrentPadding(Client, &Padding);
        if (FAILED(hr))
            break;

        ChunkFrames = BufferFrames - Padding;
        if (ChunkFrames > 0)
        {
            Data = NULL;
            hr = IAudioRenderClient_GetBuffer(RenderClient, ChunkFrames, &Data);
            if (SUCCEEDED(hr) && Data)
            {
                FillTone(MixFormat, Data, ChunkFrames, Submitted);
                hr = IAudioRenderClient_ReleaseBuffer(RenderClient, ChunkFrames, 0);
                if (SUCCEEDED(hr))
                    Submitted += ChunkFrames;
            }
        }
    }

    for (i = 0; i < 60; i++)
    {
        hr = IAudioClient_GetCurrentPadding(Client, &Padding);
        if (SUCCEEDED(hr) && Padding == 0)
            break;
        Sleep(25);
    }

    hr = IAudioClient_GetCurrentPadding(Client, &Padding);
    ok(hr == S_OK && Padding < PrefillFrames, "drained GetCurrentPadding: 0x%08lx padding %u\n", hr, Padding);

    hr = IAudioClock_GetPosition(Clock, &Position, &Qpc);
    ok(hr == S_OK && Position > 0, "played GetPosition: 0x%08lx pos %I64u\n", hr, Position);
    trace("submitted %I64u frames, padding %u, position %I64u bytes\n", Submitted, Padding, Position);

    hr = IAudioClient_Stop(Client);
    ok(hr == S_OK, "Stop: 0x%08lx\n", hr);
    hr = IAudioClient_Stop(Client);
    ok(hr == S_FALSE, "second Stop: 0x%08lx\n", hr);

    hr = IAudioClient_Reset(Client);
    ok(hr == S_OK, "Reset: 0x%08lx\n", hr);

    hr = IAudioClient_GetCurrentPadding(Client, &Padding);
    ok(hr == S_OK && Padding == 0, "reset GetCurrentPadding: 0x%08lx padding %u\n", hr, Padding);

    hr = IAudioClock_GetPosition(Clock, &Position, NULL);
    ok(hr == S_OK && Position == 0, "reset GetPosition: 0x%08lx pos %I64u\n", hr, Position);

Cleanup:
    if (Event)
        CloseHandle(Event);
    if (Volume)
        ISimpleAudioVolume_Release(Volume);
    if (Clock)
        IAudioClock_Release(Clock);
    if (RenderClient)
        IAudioRenderClient_Release(RenderClient);
    if (MixFormat)
        CoTaskMemFree(MixFormat);
    if (Client)
        IAudioClient_Release(Client);
    if (Device)
        IMMDevice_Release(Device);
    if (Enumerator)
        IMMDeviceEnumerator_Release(Enumerator);
    CoUninitialize();
}
