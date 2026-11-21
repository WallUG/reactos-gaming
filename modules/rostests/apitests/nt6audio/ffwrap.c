/*
 * PROJECT:     ReactOS api tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Calls into the LGPL build of FFmpeg loaded from system32
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <windows.h>
#include <string.h>

#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/frame.h>
#include <libavcodec/avcodec.h>

#include "ffwrap.h"

typedef const char *(*PLICENSE)(void);
typedef const AVCodec *(*PFIND_DECODER)(enum AVCodecID);
typedef AVCodecContext *(*PALLOC_CONTEXT3)(const AVCodec *);
typedef void (*PFREE_CONTEXT)(AVCodecContext **);
typedef int (*POPEN2)(AVCodecContext *, const AVCodec *, AVDictionary **);
typedef int (*PSEND_PACKET)(AVCodecContext *, const AVPacket *);
typedef int (*PRECEIVE_FRAME)(AVCodecContext *, AVFrame *);
typedef AVPacket *(*PPACKET_ALLOC)(void);
typedef void (*PPACKET_FREE)(AVPacket **);
typedef AVFrame *(*PFRAME_ALLOC)(void);
typedef void (*PFRAME_FREE)(AVFrame **);
typedef void (*PLAYOUT_DEFAULT)(AVChannelLayout *, int);

const char *Nt6FfLicense(const WCHAR *Dll, const char *Function, DWORD *Error)
{
    HMODULE hModule;
    PLICENSE pLicense;

    *Error = 0;
    hModule = LoadLibraryW(Dll);
    if (!hModule)
    {
        *Error = GetLastError();
        return NULL;
    }
    pLicense = (PLICENSE)GetProcAddress(hModule, Function);
    if (!pLicense)
    {
        *Error = GetLastError();
        return NULL;
    }
    return pLicense();
}

BOOL Nt6FfDecodeAlaw(const unsigned char *Input, int InputSize, short *Output, int OutputCount, NT6_FF_DECODE *Info)
{
    HMODULE hUtil, hCodec;
    PFIND_DECODER pFindDecoder;
    PALLOC_CONTEXT3 pAllocContext3;
    PFREE_CONTEXT pFreeContext;
    POPEN2 pOpen2;
    PSEND_PACKET pSendPacket;
    PRECEIVE_FRAME pReceiveFrame;
    PPACKET_ALLOC pPacketAlloc;
    PPACKET_FREE pPacketFree;
    PFRAME_ALLOC pFrameAlloc;
    PFRAME_FREE pFrameFree;
    PLAYOUT_DEFAULT pLayoutDefault;
    const AVCodec *Codec;
    AVCodecContext *Context = NULL;
    AVPacket *Packet = NULL;
    AVFrame *Frame = NULL;
    BOOL Ok = FALSE;

    memset(Info, 0, sizeof(*Info));
    Info->Stage = 1;
    hUtil = LoadLibraryW(L"avutil-60.dll");
    hCodec = LoadLibraryW(L"avcodec-62.dll");
    if (!hUtil || !hCodec)
        return FALSE;

    Info->Stage = 2;
    pFindDecoder = (PFIND_DECODER)GetProcAddress(hCodec, "avcodec_find_decoder");
    pAllocContext3 = (PALLOC_CONTEXT3)GetProcAddress(hCodec, "avcodec_alloc_context3");
    pFreeContext = (PFREE_CONTEXT)GetProcAddress(hCodec, "avcodec_free_context");
    pOpen2 = (POPEN2)GetProcAddress(hCodec, "avcodec_open2");
    pSendPacket = (PSEND_PACKET)GetProcAddress(hCodec, "avcodec_send_packet");
    pReceiveFrame = (PRECEIVE_FRAME)GetProcAddress(hCodec, "avcodec_receive_frame");
    pPacketAlloc = (PPACKET_ALLOC)GetProcAddress(hCodec, "av_packet_alloc");
    pPacketFree = (PPACKET_FREE)GetProcAddress(hCodec, "av_packet_free");
    pFrameAlloc = (PFRAME_ALLOC)GetProcAddress(hUtil, "av_frame_alloc");
    pFrameFree = (PFRAME_FREE)GetProcAddress(hUtil, "av_frame_free");
    pLayoutDefault = (PLAYOUT_DEFAULT)GetProcAddress(hUtil, "av_channel_layout_default");
    if (!pFindDecoder || !pAllocContext3 || !pFreeContext || !pOpen2 || !pSendPacket || !pReceiveFrame ||
        !pPacketAlloc || !pPacketFree || !pFrameAlloc || !pFrameFree || !pLayoutDefault)
        return FALSE;

    Info->Stage = 3;
    Codec = pFindDecoder(AV_CODEC_ID_PCM_ALAW);
    if (!Codec)
        return FALSE;

    Info->Stage = 4;
    Context = pAllocContext3(Codec);
    Packet = pPacketAlloc();
    Frame = pFrameAlloc();
    if (!Context || !Packet || !Frame)
        goto done;
    Context->sample_rate = 8000;
    pLayoutDefault(&Context->ch_layout, 1);

    Info->Stage = 5;
    Info->Result = pOpen2(Context, Codec, NULL);
    if (Info->Result < 0)
        goto done;

    Info->Stage = 6;
    Packet->data = (uint8_t *)Input;
    Packet->size = InputSize;
    Info->Result = pSendPacket(Context, Packet);
    if (Info->Result < 0)
        goto done;

    Info->Stage = 7;
    Info->Result = pReceiveFrame(Context, Frame);
    if (Info->Result < 0)
        goto done;

    Info->Stage = 8;
    Info->Format = Frame->format;
    Info->IsS16 = Frame->format == AV_SAMPLE_FMT_S16;
    Info->Samples = Frame->nb_samples;
    if (Info->IsS16)
        memcpy(Output, Frame->data[0], sizeof(short) * min(OutputCount, Frame->nb_samples));
    Ok = TRUE;

done:
    if (Packet)
    {
        Packet->data = NULL;
        Packet->size = 0;
    }
    pFrameFree(&Frame);
    pPacketFree(&Packet);
    pFreeContext(&Context);
    return Ok;
}
