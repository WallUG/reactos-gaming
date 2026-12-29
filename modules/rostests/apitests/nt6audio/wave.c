/*
 * PROJECT:     ReactOS api tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Playback through waveOut on the emulated sound card
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <apitest.h>
#include <mmsystem.h>
#include <math.h>

#define RATE 22050

static SHORT Samples[RATE];

START_TEST(Nt6AudioWave)
{
    WAVEFORMATEX Format = { 0 };
    WAVEOUTCAPSW Caps;
    WAVEHDR Header = { 0 };
    HWAVEOUT hWave = NULL;
    HANDLE hEvent;
    MMRESULT Result;
    UINT Count, i;
    DWORD Wait;

    Count = waveOutGetNumDevs();
    trace("waveOutGetNumDevs = %u, mixerGetNumDevs = %u\n", Count, mixerGetNumDevs());
    ok(Count > 0, "no waveOut device\n");
    if (!Count)
        return;

    Result = waveOutGetDevCapsW(0, &Caps, sizeof(Caps));
    ok(Result == MMSYSERR_NOERROR, "waveOutGetDevCapsW: %u\n", Result);
    if (Result == MMSYSERR_NOERROR)
        trace("device 0: %ls formats 0x%lx channels %u\n", Caps.szPname, Caps.dwFormats, Caps.wChannels);

    for (i = 0; i < RATE; i++)
        Samples[i] = (SHORT)(8000.0 * sin(2.0 * 3.14159265358979 * 440.0 * i / RATE));

    Format.wFormatTag = WAVE_FORMAT_PCM;
    Format.nChannels = 1;
    Format.nSamplesPerSec = RATE;
    Format.wBitsPerSample = 16;
    Format.nBlockAlign = 2;
    Format.nAvgBytesPerSec = RATE * 2;

    hEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
    Result = waveOutOpen(&hWave, WAVE_MAPPER, &Format, (DWORD_PTR)hEvent, 0, CALLBACK_EVENT);
    ok(Result == MMSYSERR_NOERROR, "waveOutOpen: %u\n", Result);
    if (Result != MMSYSERR_NOERROR)
    {
        CloseHandle(hEvent);
        return;
    }
    WaitForSingleObject(hEvent, 1000);

    Header.lpData = (LPSTR)Samples;
    Header.dwBufferLength = sizeof(Samples);
    Result = waveOutPrepareHeader(hWave, &Header, sizeof(Header));
    ok(Result == MMSYSERR_NOERROR, "waveOutPrepareHeader: %u\n", Result);
    Result = waveOutWrite(hWave, &Header, sizeof(Header));
    ok(Result == MMSYSERR_NOERROR, "waveOutWrite: %u\n", Result);

    for (Wait = 0; Wait < 100 && !(Header.dwFlags & WHDR_DONE); Wait++)
        WaitForSingleObject(hEvent, 100);
    ok(Header.dwFlags & WHDR_DONE, "buffer not played, flags 0x%lx\n", Header.dwFlags);
    trace("played in about %lu ms\n", Wait * 100);

    waveOutReset(hWave);
    Result = waveOutUnprepareHeader(hWave, &Header, sizeof(Header));
    ok(Result == MMSYSERR_NOERROR, "waveOutUnprepareHeader: %u\n", Result);
    Result = waveOutClose(hWave);
    ok(Result == MMSYSERR_NOERROR, "waveOutClose: %u\n", Result);
    CloseHandle(hEvent);
}
