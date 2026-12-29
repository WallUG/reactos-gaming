/*
 * PROJECT:     ReactOS api tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     The LGPL build of FFmpeg loads and decodes a known vector
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <apitest.h>
#include <string.h>

#include "ffwrap.h"

static const struct
{
    LPCWSTR Dll;
    LPCSTR Function;
} Libraries[] =
{
    { L"avutil-60.dll", "avutil_license" },
    { L"avcodec-62.dll", "avcodec_license" },
    { L"avformat-62.dll", "avformat_license" },
    { L"swscale-9.dll", "swscale_license" },
    { L"swresample-6.dll", "swresample_license" },
};

static int AlawToLinear(unsigned char Value)
{
    int t, seg;

    Value ^= 0x55;
    t = Value & 0x0f;
    seg = (Value & 0x70) >> 4;
    if (seg)
        t = (t + t + 1 + 32) << (seg + 2);
    else
        t = (t + t + 1) << 3;
    return (Value & 0x80) ? t : -t;
}

START_TEST(Nt6AudioFfmpeg)
{
    unsigned char Input[256];
    short Output[256];
    NT6_FF_DECODE Info;
    const char *License;
    DWORD Error;
    BOOL Ok;
    int i, Mismatch = 0;
    UINT j;

    for (j = 0; j < ARRAYSIZE(Libraries); j++)
    {
        License = Nt6FfLicense(Libraries[j].Dll, Libraries[j].Function, &Error);
        ok(License != NULL, "%ls!%s: error %lu\n", Libraries[j].Dll, Libraries[j].Function, Error);
        if (License)
            ok(strcmp(License, "LGPL version 2.1 or later") == 0, "%ls: license '%s'\n", Libraries[j].Dll, License);
    }

    for (i = 0; i < 256; i++)
        Input[i] = (unsigned char)i;
    memset(Output, 0, sizeof(Output));
    Ok = Nt6FfDecodeAlaw(Input, sizeof(Input), Output, ARRAYSIZE(Output), &Info);
    ok(Ok, "decode failed at stage %d, result %d\n", Info.Stage, Info.Result);
    if (!Ok)
        return;
    ok(Info.IsS16, "sample format %d\n", Info.Format);
    ok(Info.Samples == 256, "nb_samples %d\n", Info.Samples);
    for (i = 0; i < 256; i++)
    {
        if (Output[i] != AlawToLinear((unsigned char)i))
            Mismatch++;
    }
    ok(Mismatch == 0, "%d samples differ from G.711\n", Mismatch);
    trace("alaw 0x00 -> %d, 0x55 -> %d, 0xd5 -> %d\n", Output[0], Output[0x55], Output[0xd5]);
}
