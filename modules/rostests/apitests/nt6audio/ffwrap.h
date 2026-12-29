#pragma once

typedef struct _NT6_FF_DECODE
{
    int Stage;
    int Result;
    int Format;
    int Samples;
    int IsS16;
} NT6_FF_DECODE;

const char *Nt6FfLicense(const WCHAR *Dll, const char *Function, DWORD *Error);
BOOL Nt6FfDecodeAlaw(const unsigned char *Input, int InputSize, short *Output, int OutputCount, NT6_FF_DECODE *Info);
