/*
 * PROJECT:     ReactOS Gaming UCRT
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Class of a float, as _fpclass does for a double
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 */

#include <float.h>
#include <math.h>
#include <string.h>

int __cdecl _fpclassf(float value)
{
    unsigned int bits, exponent, mantissa;
    int negative;

    memcpy(&bits, &value, sizeof(bits));
    negative = bits >> 31;
    exponent = (bits >> 23) & 0xff;
    mantissa = bits & 0x7fffff;

    if (exponent == 0xff)
    {
        if (mantissa) return (mantissa & 0x400000) ? _FPCLASS_QNAN : _FPCLASS_SNAN;
        return negative ? _FPCLASS_NINF : _FPCLASS_PINF;
    }
    if (exponent) return negative ? _FPCLASS_NN : _FPCLASS_PN;
    if (mantissa) return negative ? _FPCLASS_ND : _FPCLASS_PD;
    return negative ? _FPCLASS_NZ : _FPCLASS_PZ;
}
