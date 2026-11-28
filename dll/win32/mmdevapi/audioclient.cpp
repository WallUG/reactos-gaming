/*
 * PROJECT:     ReactOS WAS Audio Stack implementation
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Shared mode IAudioClient on top of waveOut
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */
#define COBJMACROS

#include "precomp.h"

WINE_DEFAULT_DEBUG_CHANNEL(mmdevapi);

#define PERIOD_100NS        200000
#define MIN_BUFFER_PERIODS  4
#define PREFILL_PERIODS     3
#define WAVE_HEADERS        8

#define VALID_STREAM_FLAGS (AUDCLNT_STREAMFLAGS_CROSSPROCESS | AUDCLNT_STREAMFLAGS_LOOPBACK | \
                            AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_NOPERSIST | \
                            AUDCLNT_STREAMFLAGS_RATEADJUST | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY | \
                            AUDCLNT_SESSIONFLAGS_EXPIREWHENUNOWNED | AUDCLNT_SESSIONFLAGS_DISPLAY_HIDE | \
                            AUDCLNT_SESSIONFLAGS_DISPLAY_HIDEWHENEXPIRED | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM)

enum SAMPLE_TYPE
{
    SampleInvalid,
    SamplePcm,
    SampleFloat
};

struct WAVE_SLOT
{
    WAVEHDR Header;
    BOOL InUse;
    UINT32 Frames;
    DWORD PreparedBytes;
};

class CAudioClient : public IAudioClient, public IAudioRenderClient, public IAudioClock, public ISimpleAudioVolume
{
public:
    CAudioClient(IMMDevice *Device, UINT WaveId, const WAVEFORMATEXTENSIBLE *MixFormat);
    virtual ~CAudioClient();

    STDMETHODIMP QueryInterface(REFIID riid, void **ppvObj) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    STDMETHODIMP Initialize(AUDCLNT_SHAREMODE ShareMode, DWORD StreamFlags, REFERENCE_TIME hnsBufferDuration,
                            REFERENCE_TIME hnsPeriodicity, const WAVEFORMATEX *pFormat, LPCGUID AudioSessionGuid) override;
    STDMETHODIMP GetBufferSize(UINT32 *pNumBufferFrames) override;
    STDMETHODIMP GetStreamLatency(REFERENCE_TIME *phnsLatency) override;
    STDMETHODIMP GetCurrentPadding(UINT32 *pNumPaddingFrames) override;
    STDMETHODIMP IsFormatSupported(AUDCLNT_SHAREMODE ShareMode, const WAVEFORMATEX *pFormat,
                                   WAVEFORMATEX **ppClosestMatch) override;
    STDMETHODIMP GetMixFormat(WAVEFORMATEX **ppDeviceFormat) override;
    STDMETHODIMP GetDevicePeriod(REFERENCE_TIME *phnsDefaultDevicePeriod, REFERENCE_TIME *phnsMinimumDevicePeriod) override;
    STDMETHODIMP Start() override;
    STDMETHODIMP Stop() override;
    STDMETHODIMP Reset() override;
    STDMETHODIMP SetEventHandle(HANDLE eventHandle) override;
    STDMETHODIMP GetService(REFIID riid, void **ppv) override;

    STDMETHODIMP GetBuffer(UINT32 NumFramesRequested, BYTE **ppData) override;
    STDMETHODIMP ReleaseBuffer(UINT32 NumFramesWritten, DWORD dwFlags) override;

    STDMETHODIMP GetFrequency(UINT64 *pu64Frequency) override;
    STDMETHODIMP GetPosition(UINT64 *pu64Position, UINT64 *pu64QPCPosition) override;
    STDMETHODIMP GetCharacteristics(DWORD *pdwCharacteristics) override;

    STDMETHODIMP SetMasterVolume(float fLevel, LPCGUID EventContext) override;
    STDMETHODIMP GetMasterVolume(float *pfLevel) override;
    STDMETHODIMP SetMute(const BOOL bMute, LPCGUID EventContext) override;
    STDMETHODIMP GetMute(BOOL *pbMute) override;

private:
    static DWORD WINAPI WorkerThread(LPVOID Context);
    UINT32 ProcessDoneHeaders(BOOL CountPlayed);
    VOID Pump();
    VOID ConvertFrames(const BYTE *Source, SHORT *Dest, UINT32 Frames);
    HRESULT CheckFormat(const WAVEFORMATEX *Format, SAMPLE_TYPE *Type);

    LONG m_cRefs;
    IMMDevice *m_Device;
    UINT m_WaveId;
    WAVEFORMATEXTENSIBLE m_MixFormat;

    CRITICAL_SECTION m_Lock;
    BOOL m_Initialized;
    BOOL m_Running;
    BOOL m_WavePaused;
    BOOL m_HighResTimer;
    DWORD m_Flags;
    WAVEFORMATEX *m_Format;
    SAMPLE_TYPE m_SampleType;
    UINT m_SampleBytes;
    HWAVEOUT m_WaveOut;
    HANDLE m_WaveEvent;
    HANDLE m_QuitEvent;
    HANDLE m_Thread;
    HANDLE m_ClientEvent;

    UINT32 m_PeriodFrames;
    UINT32 m_BufferFrames;
    BYTE *m_Buffer;
    UINT32 m_ReadFrame;
    UINT32 m_HeldFrames;
    UINT32 m_InFlightFrames;
    UINT64 m_PlayedFrames;
    UINT64 m_LastReportedFrames;
    LARGE_INTEGER m_QpcFreq;
    LARGE_INTEGER m_LastPlayQpc;

    BYTE *m_TempBuffer;
    UINT32 m_TempFrames;
    UINT32 m_PendingFrames;
    BOOL m_BufferPending;

    float m_MasterVolume;
    BOOL m_Mute;

    WAVE_SLOT m_Slots[WAVE_HEADERS];
    SHORT *m_SlotData;
};

CAudioClient::CAudioClient(IMMDevice *Device, UINT WaveId, const WAVEFORMATEXTENSIBLE *MixFormat)
    : m_cRefs(1), m_Device(Device), m_WaveId(WaveId), m_MixFormat(*MixFormat),
      m_Initialized(FALSE), m_Running(FALSE), m_WavePaused(FALSE), m_HighResTimer(FALSE), m_Flags(0), m_Format(NULL), m_SampleType(SampleInvalid),
      m_SampleBytes(0), m_WaveOut(NULL), m_WaveEvent(NULL), m_QuitEvent(NULL), m_Thread(NULL),
      m_ClientEvent(NULL), m_PeriodFrames(0), m_BufferFrames(0), m_Buffer(NULL), m_ReadFrame(0),
      m_HeldFrames(0), m_InFlightFrames(0), m_PlayedFrames(0), m_LastReportedFrames(0), m_TempBuffer(NULL), m_TempFrames(0),
      m_PendingFrames(0), m_BufferPending(FALSE), m_MasterVolume(1.0f), m_Mute(FALSE), m_SlotData(NULL)
{
    m_Device->AddRef();
    ZeroMemory(m_Slots, sizeof(m_Slots));
    QueryPerformanceFrequency(&m_QpcFreq);
    m_LastPlayQpc.QuadPart = 0;
    InitializeCriticalSection(&m_Lock);
}

CAudioClient::~CAudioClient()
{
    UINT i;

    if (m_Thread)
    {
        SetEvent(m_QuitEvent);
        WaitForSingleObject(m_Thread, INFINITE);
        CloseHandle(m_Thread);
    }

    if (m_HighResTimer)
    {
        timeEndPeriod(1);
        m_HighResTimer = FALSE;
    }

    if (m_WaveOut)
    {
        waveOutReset(m_WaveOut);
        for (i = 0; i < WAVE_HEADERS; i++)
        {
            if (m_Slots[i].Header.dwFlags & WHDR_PREPARED)
                waveOutUnprepareHeader(m_WaveOut, &m_Slots[i].Header, sizeof(WAVEHDR));
        }
        waveOutClose(m_WaveOut);
    }

    if (m_WaveEvent)
        CloseHandle(m_WaveEvent);
    if (m_QuitEvent)
        CloseHandle(m_QuitEvent);

    HeapFree(GetProcessHeap(), 0, m_SlotData);
    HeapFree(GetProcessHeap(), 0, m_TempBuffer);
    HeapFree(GetProcessHeap(), 0, m_Buffer);
    CoTaskMemFree(m_Format);
    DeleteCriticalSection(&m_Lock);
    m_Device->Release();
}

STDMETHODIMP CAudioClient::QueryInterface(REFIID riid, void **ppvObj)
{
    if (!ppvObj)
        return E_POINTER;

    *ppvObj = NULL;
    if (riid == IID_IUnknown || riid == IID_IAudioClient)
        *ppvObj = static_cast<IAudioClient *>(this);
    else if (riid == IID_IAudioRenderClient)
        *ppvObj = static_cast<IAudioRenderClient *>(this);
    else if (riid == IID_IAudioClock)
        *ppvObj = static_cast<IAudioClock *>(this);
    else if (riid == IID_ISimpleAudioVolume)
        *ppvObj = static_cast<ISimpleAudioVolume *>(this);
    else
        return E_NOINTERFACE;

    AddRef();
    return S_OK;
}

STDMETHODIMP_(ULONG) CAudioClient::AddRef()
{
    return InterlockedIncrement(&m_cRefs);
}

STDMETHODIMP_(ULONG) CAudioClient::Release()
{
    ULONG Ref = InterlockedDecrement(&m_cRefs);
    if (!Ref)
        delete this;
    return Ref;
}

HRESULT CAudioClient::CheckFormat(const WAVEFORMATEX *Format, SAMPLE_TYPE *Type)
{
    const WAVEFORMATEXTENSIBLE *Ext = (const WAVEFORMATEXTENSIBLE *)Format;
    SAMPLE_TYPE SampleType = SampleInvalid;

    if (Format->wFormatTag == WAVE_FORMAT_PCM)
        SampleType = SamplePcm;
    else if (Format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT)
        SampleType = SampleFloat;
    else if (Format->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
             Format->cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX))
    {
        if (Ext->SubFormat == KSDATAFORMAT_SUBTYPE_PCM)
            SampleType = SamplePcm;
        else if (Ext->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT)
            SampleType = SampleFloat;
    }

    if (SampleType == SampleInvalid)
        return AUDCLNT_E_UNSUPPORTED_FORMAT;

    if (!Format->nChannels || !Format->nSamplesPerSec ||
        Format->nBlockAlign != Format->nChannels * Format->wBitsPerSample / 8)
    {
        return AUDCLNT_E_UNSUPPORTED_FORMAT;
    }

    if (SampleType == SamplePcm && Format->wBitsPerSample != 8 && Format->wBitsPerSample != 16 &&
        Format->wBitsPerSample != 24 && Format->wBitsPerSample != 32)
    {
        return AUDCLNT_E_UNSUPPORTED_FORMAT;
    }

    if (SampleType == SampleFloat && Format->wBitsPerSample != 32)
        return AUDCLNT_E_UNSUPPORTED_FORMAT;

    if (Format->nChannels != m_MixFormat.Format.nChannels ||
        Format->nSamplesPerSec != m_MixFormat.Format.nSamplesPerSec)
    {
        return S_FALSE;
    }

    if (Type)
        *Type = SampleType;
    return S_OK;
}

STDMETHODIMP CAudioClient::IsFormatSupported(AUDCLNT_SHAREMODE ShareMode, const WAVEFORMATEX *pFormat,
                                             WAVEFORMATEX **ppClosestMatch)
{
    HRESULT hr;

    TRACE("(%p)->(%x, %p, %p)\n", this, ShareMode, pFormat, ppClosestMatch);

    if (!pFormat || (ShareMode == AUDCLNT_SHAREMODE_SHARED && !ppClosestMatch))
        return E_POINTER;

    if (ppClosestMatch)
        *ppClosestMatch = NULL;

    if (ShareMode != AUDCLNT_SHAREMODE_SHARED && ShareMode != AUDCLNT_SHAREMODE_EXCLUSIVE)
        return E_INVALIDARG;

    if (ShareMode == AUDCLNT_SHAREMODE_EXCLUSIVE)
        return AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED;

    hr = CheckFormat(pFormat, NULL);
    if (hr == S_FALSE)
    {
        WAVEFORMATEXTENSIBLE *Closest = (WAVEFORMATEXTENSIBLE *)CoTaskMemAlloc(sizeof(*Closest));
        if (!Closest)
            return E_OUTOFMEMORY;
        *Closest = m_MixFormat;
        *ppClosestMatch = &Closest->Format;
    }

    return hr;
}

STDMETHODIMP CAudioClient::GetMixFormat(WAVEFORMATEX **ppDeviceFormat)
{
    WAVEFORMATEXTENSIBLE *Format;

    if (!ppDeviceFormat)
        return E_POINTER;

    Format = (WAVEFORMATEXTENSIBLE *)CoTaskMemAlloc(sizeof(*Format));
    *ppDeviceFormat = &Format->Format;
    if (!Format)
        return E_OUTOFMEMORY;

    *Format = m_MixFormat;
    return S_OK;
}

STDMETHODIMP CAudioClient::GetDevicePeriod(REFERENCE_TIME *phnsDefaultDevicePeriod, REFERENCE_TIME *phnsMinimumDevicePeriod)
{
    if (!phnsDefaultDevicePeriod && !phnsMinimumDevicePeriod)
        return E_POINTER;

    if (phnsDefaultDevicePeriod)
        *phnsDefaultDevicePeriod = PERIOD_100NS;
    if (phnsMinimumDevicePeriod)
        *phnsMinimumDevicePeriod = PERIOD_100NS;
    return S_OK;
}

STDMETHODIMP CAudioClient::Initialize(AUDCLNT_SHAREMODE ShareMode, DWORD StreamFlags, REFERENCE_TIME hnsBufferDuration,
                                      REFERENCE_TIME hnsPeriodicity, const WAVEFORMATEX *pFormat, LPCGUID AudioSessionGuid)
{
    WAVEFORMATEX DeviceFormat;
    SAMPLE_TYPE SampleType;
    UINT32 Rate, Frames;
    MMRESULT Result;
    HRESULT hr;
    UINT i;

    TRACE("(%p)->(%x, %lx, %s, %s, %p, %s)\n", this, ShareMode, StreamFlags, wine_dbgstr_longlong(hnsBufferDuration),
          wine_dbgstr_longlong(hnsPeriodicity), pFormat, debugstr_guid(AudioSessionGuid));

    if (ShareMode != AUDCLNT_SHAREMODE_SHARED && ShareMode != AUDCLNT_SHAREMODE_EXCLUSIVE)
        return AUDCLNT_E_NOT_INITIALIZED;

    if (StreamFlags & ~VALID_STREAM_FLAGS)
        return E_INVALIDARG;

    if (!pFormat)
        return E_POINTER;

    if (ShareMode == AUDCLNT_SHAREMODE_EXCLUSIVE)
        return AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED;

    if (hnsBufferDuration < 0 || hnsPeriodicity < 0)
        return E_INVALIDARG;

    if (StreamFlags & AUDCLNT_STREAMFLAGS_LOOPBACK)
    {
        FIXME("Loopback streams are not supported\n");
        return AUDCLNT_E_WRONG_ENDPOINT_TYPE;
    }

    EnterCriticalSection(&m_Lock);

    if (m_Initialized)
    {
        LeaveCriticalSection(&m_Lock);
        return AUDCLNT_E_ALREADY_INITIALIZED;
    }

    if (CheckFormat(pFormat, &SampleType) != S_OK)
    {
        LeaveCriticalSection(&m_Lock);
        return AUDCLNT_E_UNSUPPORTED_FORMAT;
    }

    Rate = pFormat->nSamplesPerSec;
    m_PeriodFrames = (UINT32)((UINT64)Rate * PERIOD_100NS / 10000000);
    Frames = (UINT32)((UINT64)Rate * hnsBufferDuration / 10000000);
    if (Frames < m_PeriodFrames * MIN_BUFFER_PERIODS)
        Frames = m_PeriodFrames * MIN_BUFFER_PERIODS;
    m_BufferFrames = Frames;

    SIZE_T FormatSize = (pFormat->wFormatTag == WAVE_FORMAT_PCM) ? sizeof(WAVEFORMATEX) : sizeof(WAVEFORMATEX) + pFormat->cbSize;
    m_Format = (WAVEFORMATEX *)CoTaskMemAlloc(FormatSize);
    m_Buffer = (BYTE *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (SIZE_T)m_BufferFrames * pFormat->nBlockAlign);
    m_SlotData = (SHORT *)HeapAlloc(GetProcessHeap(), 0,
                                    (SIZE_T)WAVE_HEADERS * m_PeriodFrames * pFormat->nChannels * sizeof(SHORT));
    m_WaveEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
    m_QuitEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!m_Format || !m_Buffer || !m_SlotData || !m_WaveEvent || !m_QuitEvent)
    {
        hr = E_OUTOFMEMORY;
        goto Fail;
    }

    CopyMemory(m_Format, pFormat, FormatSize);
    if (pFormat->wFormatTag == WAVE_FORMAT_PCM)
        m_Format->cbSize = 0;
    m_SampleType = SampleType;
    m_SampleBytes = pFormat->wBitsPerSample / 8;

    DeviceFormat.wFormatTag = WAVE_FORMAT_PCM;
    DeviceFormat.nChannels = pFormat->nChannels;
    DeviceFormat.nSamplesPerSec = Rate;
    DeviceFormat.wBitsPerSample = 16;
    DeviceFormat.nBlockAlign = DeviceFormat.nChannels * 2;
    DeviceFormat.nAvgBytesPerSec = Rate * DeviceFormat.nBlockAlign;
    DeviceFormat.cbSize = 0;

    Result = waveOutOpen(&m_WaveOut, m_WaveId, &DeviceFormat, (DWORD_PTR)m_WaveEvent, 0, CALLBACK_EVENT);
    if (Result != MMSYSERR_NOERROR)
    {
        ERR("waveOutOpen(%u) failed: %u\n", m_WaveId, Result);
        m_WaveOut = NULL;
        hr = (Result == MMSYSERR_ALLOCATED) ? AUDCLNT_E_DEVICE_IN_USE : AUDCLNT_E_ENDPOINT_CREATE_FAILED;
        goto Fail;
    }
    m_WavePaused = FALSE;
    ResetEvent(m_WaveEvent);

    for (i = 0; i < WAVE_HEADERS; i++)
    {
        ZeroMemory(&m_Slots[i], sizeof(m_Slots[i]));
        m_Slots[i].Header.lpData = (LPSTR)(m_SlotData + (SIZE_T)i * m_PeriodFrames * pFormat->nChannels);
    }

    m_Thread = CreateThread(NULL, 0, WorkerThread, this, 0, NULL);
    if (!m_Thread)
    {
        hr = E_OUTOFMEMORY;
        goto Fail;
    }
    SetThreadPriority(m_Thread, THREAD_PRIORITY_TIME_CRITICAL);

    m_Flags = StreamFlags;
    m_Initialized = TRUE;
    LeaveCriticalSection(&m_Lock);
    return S_OK;

Fail:
    if (m_WaveOut)
    {
        waveOutClose(m_WaveOut);
        m_WaveOut = NULL;
    }
    if (m_WaveEvent)
        CloseHandle(m_WaveEvent);
    if (m_QuitEvent)
        CloseHandle(m_QuitEvent);
    m_WaveEvent = m_QuitEvent = NULL;
    HeapFree(GetProcessHeap(), 0, m_SlotData);
    HeapFree(GetProcessHeap(), 0, m_Buffer);
    CoTaskMemFree(m_Format);
    m_SlotData = NULL;
    m_Buffer = NULL;
    m_Format = NULL;
    LeaveCriticalSection(&m_Lock);
    return hr;
}

STDMETHODIMP CAudioClient::GetBufferSize(UINT32 *pNumBufferFrames)
{
    if (!pNumBufferFrames)
        return E_POINTER;
    if (!m_Initialized)
        return AUDCLNT_E_NOT_INITIALIZED;

    *pNumBufferFrames = m_BufferFrames;
    return S_OK;
}

STDMETHODIMP CAudioClient::GetStreamLatency(REFERENCE_TIME *phnsLatency)
{
    if (!phnsLatency)
        return E_POINTER;
    if (!m_Initialized)
        return AUDCLNT_E_NOT_INITIALIZED;

    *phnsLatency = PERIOD_100NS * 2;
    return S_OK;
}

STDMETHODIMP CAudioClient::GetCurrentPadding(UINT32 *pNumPaddingFrames)
{
    if (!pNumPaddingFrames)
        return E_POINTER;
    if (!m_Initialized)
        return AUDCLNT_E_NOT_INITIALIZED;

    EnterCriticalSection(&m_Lock);
    *pNumPaddingFrames = m_HeldFrames + m_InFlightFrames;
    LeaveCriticalSection(&m_Lock);
    return S_OK;
}

STDMETHODIMP CAudioClient::Start()
{
    if (!m_Initialized)
        return AUDCLNT_E_NOT_INITIALIZED;

    EnterCriticalSection(&m_Lock);
    if (m_Running)
    {
        LeaveCriticalSection(&m_Lock);
        return AUDCLNT_E_NOT_STOPPED;
    }
    if ((m_Flags & AUDCLNT_STREAMFLAGS_EVENTCALLBACK) && !m_ClientEvent)
    {
        LeaveCriticalSection(&m_Lock);
        return AUDCLNT_E_EVENTHANDLE_NOT_SET;
    }

    m_Running = TRUE;
    if (!m_HighResTimer)
    {
        if (timeBeginPeriod(1) == TIMERR_NOERROR)
            m_HighResTimer = TRUE;
    }
    QueryPerformanceCounter(&m_LastPlayQpc);
    if (m_WavePaused)
    {
        waveOutRestart(m_WaveOut);
        m_WavePaused = FALSE;
    }
    Pump();
    if (m_ClientEvent)
    {
        SetEvent(m_ClientEvent);
        SetEvent(m_WaveEvent);
    }
    LeaveCriticalSection(&m_Lock);
    return S_OK;
}

STDMETHODIMP CAudioClient::Stop()
{
    if (!m_Initialized)
        return AUDCLNT_E_NOT_INITIALIZED;

    EnterCriticalSection(&m_Lock);
    if (!m_Running)
    {
        LeaveCriticalSection(&m_Lock);
        return S_FALSE;
    }

    if (m_InFlightFrames)
    {
        waveOutPause(m_WaveOut);
        m_WavePaused = TRUE;
    }
    m_Running = FALSE;
    if (m_HighResTimer)
    {
        timeEndPeriod(1);
        m_HighResTimer = FALSE;
    }
    ProcessDoneHeaders(TRUE);
    LeaveCriticalSection(&m_Lock);
    return S_OK;
}

STDMETHODIMP CAudioClient::Reset()
{
    if (!m_Initialized)
        return AUDCLNT_E_NOT_INITIALIZED;

    EnterCriticalSection(&m_Lock);
    if (m_Running)
    {
        LeaveCriticalSection(&m_Lock);
        return AUDCLNT_E_NOT_STOPPED;
    }
    if (m_BufferPending)
    {
        LeaveCriticalSection(&m_Lock);
        return AUDCLNT_E_BUFFER_OPERATION_PENDING;
    }

    if (m_InFlightFrames || m_WavePaused)
        waveOutReset(m_WaveOut);
    ProcessDoneHeaders(FALSE);
    m_HeldFrames = 0;
    m_ReadFrame = 0;
    m_PlayedFrames = 0;
    m_LastReportedFrames = 0;
    m_LastPlayQpc.QuadPart = 0;
    LeaveCriticalSection(&m_Lock);
    return S_OK;
}

STDMETHODIMP CAudioClient::SetEventHandle(HANDLE eventHandle)
{
    if (!m_Initialized)
        return AUDCLNT_E_NOT_INITIALIZED;
    if (!eventHandle)
        return E_INVALIDARG;
    if (!(m_Flags & AUDCLNT_STREAMFLAGS_EVENTCALLBACK))
        return AUDCLNT_E_EVENTHANDLE_NOT_EXPECTED;

    EnterCriticalSection(&m_Lock);
    if (m_ClientEvent)
    {
        LeaveCriticalSection(&m_Lock);
        return HRESULT_FROM_WIN32(ERROR_INVALID_NAME);
    }
    m_ClientEvent = eventHandle;
    LeaveCriticalSection(&m_Lock);
    return S_OK;
}

STDMETHODIMP CAudioClient::GetService(REFIID riid, void **ppv)
{
    if (!ppv)
        return E_POINTER;

    *ppv = NULL;
    if (!m_Initialized)
        return AUDCLNT_E_NOT_INITIALIZED;

    if (riid == IID_IAudioRenderClient)
        *ppv = static_cast<IAudioRenderClient *>(this);
    else if (riid == IID_IAudioClock)
        *ppv = static_cast<IAudioClock *>(this);
    else if (riid == IID_ISimpleAudioVolume)
        *ppv = static_cast<ISimpleAudioVolume *>(this);
    else
    {
        FIXME("Service %s not supported\n", debugstr_guid(&riid));
        return E_NOINTERFACE;
    }

    AddRef();
    return S_OK;
}

STDMETHODIMP CAudioClient::GetBuffer(UINT32 NumFramesRequested, BYTE **ppData)
{
    UINT32 WriteFrame;
    UINT BlockAlign;
    BYTE Silence;

    if (!ppData)
        return E_POINTER;

    *ppData = NULL;
    if (!m_Initialized)
        return AUDCLNT_E_NOT_INITIALIZED;

    EnterCriticalSection(&m_Lock);
    if (m_BufferPending)
    {
        LeaveCriticalSection(&m_Lock);
        return AUDCLNT_E_OUT_OF_ORDER;
    }

    if (!NumFramesRequested)
    {
        LeaveCriticalSection(&m_Lock);
        return S_OK;
    }

    if (NumFramesRequested > m_BufferFrames - m_HeldFrames - m_InFlightFrames)
    {
        LeaveCriticalSection(&m_Lock);
        return AUDCLNT_E_BUFFER_TOO_LARGE;
    }

    BlockAlign = m_Format->nBlockAlign;
    WriteFrame = (m_ReadFrame + m_HeldFrames) % m_BufferFrames;
    if (WriteFrame + NumFramesRequested <= m_BufferFrames)
    {
        *ppData = m_Buffer + (SIZE_T)WriteFrame * BlockAlign;
    }
    else
    {
        if (m_TempFrames < NumFramesRequested)
        {
            BYTE *Temp = (BYTE *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)NumFramesRequested * BlockAlign);
            if (!Temp)
            {
                LeaveCriticalSection(&m_Lock);
                return E_OUTOFMEMORY;
            }
            HeapFree(GetProcessHeap(), 0, m_TempBuffer);
            m_TempBuffer = Temp;
            m_TempFrames = NumFramesRequested;
        }
        *ppData = m_TempBuffer;
    }

    Silence = (m_SampleType == SamplePcm && m_SampleBytes == 1) ? 0x80 : 0;
    FillMemory(*ppData, (SIZE_T)NumFramesRequested * BlockAlign, Silence);

    m_PendingFrames = NumFramesRequested;
    m_BufferPending = TRUE;
    LeaveCriticalSection(&m_Lock);
    return S_OK;
}

STDMETHODIMP CAudioClient::ReleaseBuffer(UINT32 NumFramesWritten, DWORD dwFlags)
{
    UINT32 WriteFrame, First;
    UINT BlockAlign;
    BYTE *Target;

    if (!m_Initialized)
        return AUDCLNT_E_NOT_INITIALIZED;

    if (dwFlags & ~AUDCLNT_BUFFERFLAGS_SILENT)
        return E_INVALIDARG;

    EnterCriticalSection(&m_Lock);

    if (!m_BufferPending)
    {
        LeaveCriticalSection(&m_Lock);
        return NumFramesWritten ? AUDCLNT_E_OUT_OF_ORDER : S_OK;
    }

    if (NumFramesWritten > m_PendingFrames)
    {
        LeaveCriticalSection(&m_Lock);
        return AUDCLNT_E_INVALID_SIZE;
    }

    BlockAlign = m_Format->nBlockAlign;
    WriteFrame = (m_ReadFrame + m_HeldFrames) % m_BufferFrames;
    First = min(NumFramesWritten, m_BufferFrames - WriteFrame);
    Target = m_Buffer + (SIZE_T)WriteFrame * BlockAlign;

    if (dwFlags & AUDCLNT_BUFFERFLAGS_SILENT)
    {
        BYTE Silence = (m_SampleType == SamplePcm && m_SampleBytes == 1) ? 0x80 : 0;
        FillMemory(Target, (SIZE_T)First * BlockAlign, Silence);
        FillMemory(m_Buffer, (SIZE_T)(NumFramesWritten - First) * BlockAlign, Silence);
    }
    else if (WriteFrame + m_PendingFrames > m_BufferFrames)
    {
        CopyMemory(Target, m_TempBuffer, (SIZE_T)First * BlockAlign);
        CopyMemory(m_Buffer, m_TempBuffer + (SIZE_T)First * BlockAlign, (SIZE_T)(NumFramesWritten - First) * BlockAlign);
    }

    m_HeldFrames += NumFramesWritten;
    m_BufferPending = FALSE;
    m_PendingFrames = 0;
    if (m_Running)
        Pump();
    HANDLE WakeClient = NULL;
    if (m_Running && m_ClientEvent &&
        (m_HeldFrames + m_InFlightFrames) < m_PeriodFrames * PREFILL_PERIODS &&
        (m_BufferFrames - m_HeldFrames - m_InFlightFrames) >= m_PeriodFrames)
    {
        WakeClient = m_ClientEvent;
    }
    LeaveCriticalSection(&m_Lock);
    if (WakeClient)
        SetEvent(WakeClient);
    return S_OK;
}

STDMETHODIMP CAudioClient::GetFrequency(UINT64 *pu64Frequency)
{
    if (!pu64Frequency)
        return E_POINTER;
    if (!m_Initialized)
        return AUDCLNT_E_NOT_INITIALIZED;

    *pu64Frequency = (UINT64)m_Format->nSamplesPerSec * m_Format->nBlockAlign;
    return S_OK;
}

STDMETHODIMP CAudioClient::GetPosition(UINT64 *pu64Position, UINT64 *pu64QPCPosition)
{
    LARGE_INTEGER Counter;
    UINT64 Frames;

    if (!pu64Position)
        return E_POINTER;
    if (!m_Initialized)
        return AUDCLNT_E_NOT_INITIALIZED;

    QueryPerformanceCounter(&Counter);

    EnterCriticalSection(&m_Lock);
    Frames = m_PlayedFrames;
    if (m_Running && m_InFlightFrames > 0 && m_QpcFreq.QuadPart > 0 &&
        Counter.QuadPart > m_LastPlayQpc.QuadPart)
    {
        ULONGLONG DeltaQpc = (ULONGLONG)(Counter.QuadPart - m_LastPlayQpc.QuadPart);
        ULONGLONG Freq = (ULONGLONG)m_QpcFreq.QuadPart;
        ULONGLONG Rate = (ULONGLONG)m_Format->nSamplesPerSec;
        UINT64 InterpFrames = (DeltaQpc / Freq) * Rate + ((DeltaQpc % Freq) * Rate) / Freq;
        if (InterpFrames > m_InFlightFrames)
            InterpFrames = m_InFlightFrames;
        Frames += InterpFrames;
    }
    if (Frames < m_LastReportedFrames)
        Frames = m_LastReportedFrames;
    else
        m_LastReportedFrames = Frames;
    *pu64Position = Frames * m_Format->nBlockAlign;
    LeaveCriticalSection(&m_Lock);

    if (pu64QPCPosition)
    {
        if (m_QpcFreq.QuadPart > 0)
        {
            ULONGLONG Freq = (ULONGLONG)m_QpcFreq.QuadPart;
            ULONGLONG Sec = (ULONGLONG)Counter.QuadPart / Freq;
            ULONGLONG Rem = (ULONGLONG)Counter.QuadPart % Freq;
            *pu64QPCPosition = Sec * 10000000ULL + (Rem * 10000000ULL) / Freq;
        }
        else
        {
            *pu64QPCPosition = 0;
        }
    }
    return S_OK;
}

STDMETHODIMP CAudioClient::GetCharacteristics(DWORD *pdwCharacteristics)
{
    if (!pdwCharacteristics)
        return E_POINTER;

    *pdwCharacteristics = AUDIOCLOCK_CHARACTERISTIC_FIXED_FREQ;
    return S_OK;
}

STDMETHODIMP CAudioClient::SetMasterVolume(float fLevel, LPCGUID EventContext)
{
    if (fLevel < 0.0f || fLevel > 1.0f)
        return E_INVALIDARG;

    EnterCriticalSection(&m_Lock);
    m_MasterVolume = fLevel;
    LeaveCriticalSection(&m_Lock);
    return S_OK;
}

STDMETHODIMP CAudioClient::GetMasterVolume(float *pfLevel)
{
    if (!pfLevel)
        return HRESULT_FROM_WIN32(RPC_X_NULL_REF_POINTER);

    EnterCriticalSection(&m_Lock);
    *pfLevel = m_MasterVolume;
    LeaveCriticalSection(&m_Lock);
    return S_OK;
}

STDMETHODIMP CAudioClient::SetMute(const BOOL bMute, LPCGUID EventContext)
{
    EnterCriticalSection(&m_Lock);
    m_Mute = bMute ? TRUE : FALSE;
    LeaveCriticalSection(&m_Lock);
    return S_OK;
}

STDMETHODIMP CAudioClient::GetMute(BOOL *pbMute)
{
    if (!pbMute)
        return HRESULT_FROM_WIN32(RPC_X_NULL_REF_POINTER);

    EnterCriticalSection(&m_Lock);
    *pbMute = m_Mute;
    LeaveCriticalSection(&m_Lock);
    return S_OK;
}

VOID CAudioClient::ConvertFrames(const BYTE *Source, SHORT *Dest, UINT32 Frames)
{
    UINT32 i, Count = Frames * m_Format->nChannels;
    float Value;

    if (m_Mute)
    {
        ZeroMemory(Dest, Count * sizeof(SHORT));
        return;
    }

    switch (m_SampleType == SampleFloat ? 0 : m_SampleBytes)
    {
        case 0:
            for (i = 0; i < Count; i++)
            {
                Value = ((const float *)Source)[i];
                if (Value >= 1.0f)
                    Dest[i] = 32767;
                else if (Value <= -1.0f)
                    Dest[i] = -32768;
                else
                    Dest[i] = (SHORT)(Value * 32767.0f);
            }
            break;
        case 1:
            for (i = 0; i < Count; i++)
                Dest[i] = (SHORT)((Source[i] - 128) << 8);
            break;
        case 2:
            CopyMemory(Dest, Source, Count * sizeof(SHORT));
            break;
        case 3:
            for (i = 0; i < Count; i++)
                Dest[i] = (SHORT)(Source[i * 3 + 1] | (Source[i * 3 + 2] << 8));
            break;
        case 4:
            for (i = 0; i < Count; i++)
                Dest[i] = (SHORT)(((const LONG *)Source)[i] >> 16);
            break;
    }

    if (m_MasterVolume < 1.0f)
    {
        for (i = 0; i < Count; i++)
            Dest[i] = (SHORT)(Dest[i] * m_MasterVolume);
    }
}

VOID CAudioClient::Pump()
{
    UINT32 Frames, First, BlockAlign = m_Format->nBlockAlign;
    SHORT *Data;
    UINT i;

    if (!m_Running)
        return;

    for (i = 0; i < WAVE_HEADERS && m_HeldFrames; i++)
    {
        WAVE_SLOT *Slot = &m_Slots[i];

        if (Slot->InUse)
            continue;

        Frames = min(m_HeldFrames, m_PeriodFrames);
        First = min(Frames, m_BufferFrames - m_ReadFrame);
        Data = (SHORT *)Slot->Header.lpData;

        ConvertFrames(m_Buffer + (SIZE_T)m_ReadFrame * BlockAlign, Data, First);
        if (First < Frames)
            ConvertFrames(m_Buffer, Data + (SIZE_T)First * m_Format->nChannels, Frames - First);

        DWORD BufferBytes = Frames * m_Format->nChannels * sizeof(SHORT);
        if ((Slot->Header.dwFlags & WHDR_PREPARED) && Slot->PreparedBytes != BufferBytes)
        {
            waveOutUnprepareHeader(m_WaveOut, &Slot->Header, sizeof(WAVEHDR));
            Slot->PreparedBytes = 0;
        }
        if (!(Slot->Header.dwFlags & WHDR_PREPARED))
        {
            Slot->Header.dwBufferLength = BufferBytes;
            Slot->Header.dwFlags = 0;
            if (waveOutPrepareHeader(m_WaveOut, &Slot->Header, sizeof(WAVEHDR)) != MMSYSERR_NOERROR)
                break;
            Slot->PreparedBytes = BufferBytes;
        }
        else
        {
            Slot->Header.dwBufferLength = BufferBytes;
            Slot->Header.dwFlags &= ~WHDR_DONE;
        }
        if (waveOutWrite(m_WaveOut, &Slot->Header, sizeof(WAVEHDR)) != MMSYSERR_NOERROR)
            break;

        Slot->InUse = TRUE;
        Slot->Frames = Frames;
        m_ReadFrame = (m_ReadFrame + Frames) % m_BufferFrames;
        m_HeldFrames -= Frames;
        m_InFlightFrames += Frames;
    }
}

UINT32 CAudioClient::ProcessDoneHeaders(BOOL CountPlayed)
{
    UINT32 Done = 0;
    UINT i;

    for (i = 0; i < WAVE_HEADERS; i++)
    {
        WAVE_SLOT *Slot = &m_Slots[i];

        if (!Slot->InUse || !(Slot->Header.dwFlags & WHDR_DONE))
            continue;

        Slot->InUse = FALSE;
        m_InFlightFrames -= Slot->Frames;
        Done += Slot->Frames;
        if (CountPlayed)
            m_PlayedFrames += Slot->Frames;
        Slot->Frames = 0;
    }

    if (CountPlayed && Done > 0)
        QueryPerformanceCounter(&m_LastPlayQpc);

    return Done;
}

DWORD WINAPI CAudioClient::WorkerThread(LPVOID Context)
{
    CAudioClient *This = (CAudioClient *)Context;
    HANDLE Handles[2] = { This->m_QuitEvent, This->m_WaveEvent };
    HANDLE ClientEvent;
    DWORD Timeout, WaitResult;
    UINT32 Done;

    for (;;)
    {
        EnterCriticalSection(&This->m_Lock);
        Timeout = (This->m_Running && This->m_ClientEvent) ? (PERIOD_100NS / 10000) : INFINITE;
        LeaveCriticalSection(&This->m_Lock);

        WaitResult = WaitForMultipleObjects(2, Handles, FALSE, Timeout);
        if (WaitResult == WAIT_OBJECT_0)
            break;

        EnterCriticalSection(&This->m_Lock);
        Done = This->ProcessDoneHeaders(TRUE);
        if (This->m_Running)
            This->Pump();
        ClientEvent = NULL;
        if (This->m_Running && This->m_ClientEvent &&
            (This->m_BufferFrames - This->m_HeldFrames - This->m_InFlightFrames) >= This->m_PeriodFrames &&
            (Done > 0 || (This->m_HeldFrames + This->m_InFlightFrames) < This->m_PeriodFrames * PREFILL_PERIODS))
        {
            ClientEvent = This->m_ClientEvent;
        }
        LeaveCriticalSection(&This->m_Lock);

        if (ClientEvent)
            SetEvent(ClientEvent);
    }

    return 0;
}

HRESULT AudioClient_Create(IMMDevice *Device, UINT WaveId, const WAVEFORMATEXTENSIBLE *MixFormat, void **ppv)
{
    CAudioClient *Client = new CAudioClient(Device, WaveId, MixFormat);
    if (!Client)
        return E_OUTOFMEMORY;

    *ppv = static_cast<IAudioClient *>(Client);
    return S_OK;
}
