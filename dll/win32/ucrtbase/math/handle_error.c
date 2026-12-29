/*
 * PROJECT:     ReactOS Gaming UCRT
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     _handle_error and _handle_errorf for the functions of libm
 * COPYRIGHT:   Copyright 2022 Timo Kreuzer <timo.kreuzer@reactos.org>
 *              Copyright 2026 ReactOS Gaming contributors
 *
 * The version of crtmath neither sets errno nor raises the exception, and
 * i386 has none.
 */

#include <fenv.h>
#include <math.h>
#include <string.h>

#include "../../../../sdk/lib/crt/math/libm_sse2/libm.h"
#include "../../../../sdk/lib/crt/math/libm_sse2/libm_util.h"

double __cdecl __acrt_report_math_error(int type, char const* name, double arg1, double arg2, double retval, int error);

static void raise(int flags)
{
    int except = 0;

    if (flags & AMD_F_INVALID) except |= FE_INVALID;
    if (flags & AMD_F_DIVBYZERO) except |= FE_DIVBYZERO;
    if (flags & AMD_F_OVERFLOW) except |= FE_OVERFLOW;
    if (flags & AMD_F_UNDERFLOW) except |= FE_UNDERFLOW;
    if (flags & AMD_F_INEXACT) except |= FE_INEXACT;
    (void)feraiseexcept(except);
}

double __cdecl _handle_error(
    char *fname,
    int opcode,
    unsigned long long value,
    int type,
    int flags,
    int error,
    double arg1,
    double arg2,
    int nargs)
{
    double retval;

    (void)opcode;
    (void)nargs;
    memcpy(&retval, &value, sizeof(retval));
    raise(flags);
    return __acrt_report_math_error(type, fname, arg1, arg2, retval, error);
}

float __cdecl _handle_errorf(
    char *fname,
    int opcode,
    unsigned long long value,
    int type,
    int flags,
    int error,
    float arg1,
    float arg2,
    int nargs)
{
    unsigned int bits = (unsigned int)value;
    float retval;

    (void)opcode;
    (void)nargs;
    memcpy(&retval, &bits, sizeof(retval));
    raise(flags);
    return (float)__acrt_report_math_error(type, fname, arg1, arg2, retval, error);
}
