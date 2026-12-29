/*
 * PROJECT:     ReactOS Gaming NT6 tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     C99 mathematics of ucrtbase.dll, that every game made with
 *              Visual Studio 2015 or newer gets from there
 *
 * i686-w64-mingw32-gcc   -O1 -Wall -fno-builtin -o ucrtmath32.exe ucrtmath.c
 * x86_64-w64-mingw32-gcc -O1 -Wall -fno-builtin -o ucrtmath64.exe ucrtmath.c
 *
 * A function that is only a stub raises an exception and lrint used to hit a
 * breakpoint, so every call goes through a vectored handler.
 */
#include <windows.h>
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Names and values of the UCRT, not of the runtime of the compiler */
#define DOWN 0x100
#define UP 0x200
#define ZERO 0x300
#define INVALID 0x10
#define DIVBYZERO 0x08
typedef struct { unsigned long Control, Status; } ENVIRONMENT;
typedef struct { double Re, Im; } COMPLEX;
typedef struct { float Re, Im; } COMPLEXF;

static int Tests, Failures;
static HMODULE Ucrt;
static void *Point[5];
static volatile DWORD Code;

#define ok(Condition, ...) \
    do { Tests++; if (!(Condition)) { Failures++; printf("FALLO %d: ", __LINE__); printf(__VA_ARGS__); } } while (0)

static void Land(void)
{
    __builtin_longjmp(Point, 1);
}

static LONG WINAPI Handler(EXCEPTION_POINTERS *Pointers)
{
    static const DWORD Fatal[] = { 0x80000100, EXCEPTION_BREAKPOINT, EXCEPTION_ACCESS_VIOLATION, EXCEPTION_ILLEGAL_INSTRUCTION };
    unsigned i;

    for (i = 0; i < ARRAYSIZE(Fatal); i++)
    {
        if (Pointers->ExceptionRecord->ExceptionCode == Fatal[i])
        {
            Code = Fatal[i];
#ifdef _WIN64
            Pointers->ContextRecord->Rip = (DWORD64)Land;
            Pointers->ContextRecord->Rsp = (Pointers->ContextRecord->Rsp & ~15) - 40;
#else
            Pointers->ContextRecord->Eip = (DWORD)Land;
#endif
            return EXCEPTION_CONTINUE_EXECUTION;
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

/* Runs what follows only if the function exists and does not blow up */
#define CALL(Name, Type, Args, ...) \
    do { \
        Type (__cdecl *Function) Args = (void *)GetProcAddress(Ucrt, Name); \
        Tests++; \
        if (!Function) { Failures++; printf("FALLO: falta %s\n", Name); } \
        else if (__builtin_setjmp(Point)) { Failures++; printf("FALLO: %s lanza %#lx\n", Name, Code); } \
        else { __VA_ARGS__; } \
    } while (0)

static const struct { const char *Name; double Arg, Result; } Doubles[] =
{
    { "acosh", 0x1.0000000000000p+0, 0x0.0p+0 },
    { "acosh", 0x1.8000000000000p+0, 0x1.ecc2caec5160ap-1 },
    { "acosh", 0x1.4000000000000p+3, 0x1.7f21ed1ce05d4p+1 },
    { "acosh", 0x1.7e43c8800759cp+996, 0x1.59bbfd8b83e44p+9 },
    { "asinh", 0x0.0p+0, 0x0.0p+0 },
    { "asinh", 0x1.0000000000000p-1, 0x1.ecc2caec5160ap-2 },
    { "asinh", -0x1.8000000000000p+1, -0x1.d185b507edc0ep+0 },
    { "asinh", 0x1.b7cdfd9d7bdbbp-34, 0x1.b7cdfd9d7bdbbp-34 },
    { "asinh", 0x1.7e43c8800759cp+996, 0x1.59bbfd8b83e44p+9 },
    { "atanh", 0x1.0000000000000p-1, 0x1.193ea7aad030bp-1 },
    { "atanh", -0x1.0000000000000p-2, -0x1.058aefa811452p-2 },
    { "atanh", 0x1.12e0be826d695p-30, 0x1.12e0be826d695p-30 },
    { "atanh", 0x1.ff7ced916872bp-1, 0x1.e66cfde9c7c2dp+1 },
    { "cbrt", 0x1.b000000000000p+4, 0x1.8000000000001p+1 },
    { "cbrt", -0x1.0000000000000p+3, -0x1.0000000000000p+1 },
    { "cbrt", 0x1.0624dd2f1a9fcp-10, 0x1.999999999999ap-4 },
    { "cbrt", 0x0.012688b70e62bp-1022, 0x1.a9d1b0b5d7428p-344 },
    { "erf", 0x1.999999999999ap-4, 0x1.cca5ea24fb334p-4 },
    { "erf", -0x1.0000000000000p+0, -0x1.af767a741088bp-1 },
    { "erf", 0x1.4000000000000p+1, 0x1.ffcaa8f4c9beap-1 },
    { "erf", 0x1.c000000000000p+2, 0x1.0000000000000p+0 },
    { "erfc", 0x1.999999999999ap-4, 0x1.c66b42bb60999p-1 },
    { "erfc", -0x1.0000000000000p+0, 0x1.d7bb3d3a08445p+0 },
    { "erfc", 0x1.4000000000000p+1, 0x1.aab859b20ac9ep-12 },
    { "erfc", 0x1.4000000000000p+4, 0x1.b54f244df93dfp-583 },
    { "expm1", 0x1.b7cdfd9d7bdbbp-34, 0x1.b7cdfd9dda4e3p-34 },
    { "expm1", 0x1.0000000000000p+0, 0x1.b7e151628aed2p+0 },
    { "expm1", -0x1.4000000000000p+5, -0x1.0000000000000p+0 },
    { "expm1", 0x1.5e00000000000p+9, 0x1.d945df4f8ec8ep+1009 },
    { "log1p", 0x1.b7cdfd9d7bdbbp-34, 0x1.b7cdfd9d1d693p-34 },
    { "log1p", 0x1.0000000000000p+0, 0x1.62e42fefa39efp-1 },
    { "log1p", -0x1.0000000000000p-1, -0x1.62e42fefa39efp-1 },
    { "log1p", 0x1.7e43c8800759cp+996, 0x1.5963447f87fb5p+9 },
    { "log2", 0x1.0000000000000p+3, 0x1.8000000000000p+1 },
    { "log2", 0x1.4000000000000p+3, 0x1.a934f0979a371p+1 },
    { "log2", 0x0.012688b70e62bp-1022, -0x1.01730dabca5f6p+10 },
    { "log2", 0x1.6666666666666p-1, -0x1.0776228967d13p-1 },
    { "lgamma", 0x1.0000000000000p-1, 0x1.250d048e7a1c0p-1 },
    { "lgamma", 0x1.8000000000000p+1, 0x1.62e42fefa39ecp-1 },
    { "lgamma", 0x1.5000000000000p+3, 0x1.be199a0f64394p+3 },
    { "lgamma", -0x1.8000000000000p+0, 0x1.b858151820f88p-1 },
    { "lgamma", 0x1.86a0000000000p+16, 0x1.00a97b57f4c2dp+20 },
    { "tgamma", 0x1.4000000000000p+2, 0x1.8000000000000p+4 },
    { "tgamma", 0x1.0000000000000p-1, 0x1.c5bf891b4ef6ap+0 },
    { "tgamma", -0x1.8000000000000p+0, 0x1.2e7fb0bcdf4f1p+1 },
    { "tgamma", 0x1.5400000000000p+7, 0x1.f2054eb4d96ecp+1011 },
    { "logb", 0x1.0000000000000p+3, 0x1.8000000000000p+1 },
    { "logb", 0x1.3333333333333p-2, -0x1.0000000000000p+1 },
    { "logb", 0x0.012688b70e62bp-1022, -0x1.0180000000000p+10 },
    { "trunc", 0x1.599999999999ap+1, 0x1.0000000000000p+1 },
    { "trunc", -0x1.599999999999ap+1, -0x1.0000000000000p+1 },
    { "trunc", 0x1.3333333333333p-2, 0x0.0p+0 },
    { "trunc", 0x1.6345785d8a000p+56, 0x1.6345785d8a000p+56 },
    { "rint", 0x1.4000000000000p+1, 0x1.0000000000000p+1 },
    { "rint", 0x1.c000000000000p+1, 0x1.0000000000000p+2 },
    { "rint", -0x1.4000000000000p+1, -0x1.0000000000000p+1 },
    { "rint", 0x1.999999999999ap-2, 0x0.0p+0 },
    { "rint", 0x1.6345785d8a000p+56, 0x1.6345785d8a000p+56 },
    { "nearbyint", 0x1.4000000000000p+1, 0x1.0000000000000p+1 },
    { "nearbyint", 0x1.c000000000000p+1, 0x1.0000000000000p+2 },
    { "nearbyint", -0x1.4000000000000p+1, -0x1.0000000000000p+1 },
    { "nearbyint", 0x1.999999999999ap-2, 0x0.0p+0 },
    { "round", 0x1.4000000000000p+1, 0x1.8000000000000p+1 },
    { "round", -0x1.4000000000000p+1, -0x1.8000000000000p+1 },
    { "round", 0x1.fffffffffffffp-2, 0x0.0p+0 },
    { "round", 0x1.d99999999999ap+2, 0x1.c000000000000p+2 },
    { "exp2", 0x1.4000000000000p+3, 0x1.0000000000000p+10 },
    { "exp2", -0x1.8000000000000p+0, 0x1.6a09e667f3bcdp-2 },
    { "sqrt", 0x1.0000000000000p+1, 0x1.6a09e667f3bcdp+0 },
};

static const struct { const char *Name; float Arg, Result; } Floats[] =
{
    { "acoshf", 0x1.0000000000000p+0, 0x0.0p+0 },
    { "acoshf", 0x1.8000000000000p+0, 0x1.ecc2ca0000000p-1 },
    { "acoshf", 0x1.4000000000000p+3, 0x1.7f21ee0000000p+1 },
    { "asinhf", 0x0.0p+0, 0x0.0p+0 },
    { "asinhf", 0x1.0000000000000p-1, 0x1.ecc2ca0000000p-2 },
    { "asinhf", -0x1.8000000000000p+1, -0x1.d185b60000000p+0 },
    { "asinhf", 0x1.b7cdfe0000000p-34, 0x1.b7cdfe0000000p-34 },
    { "atanhf", 0x1.0000000000000p-1, 0x1.193ea80000000p-1 },
    { "atanhf", -0x1.0000000000000p-2, -0x1.058af00000000p-2 },
    { "atanhf", 0x1.12e0be0000000p-30, 0x1.12e0be0000000p-30 },
    { "atanhf", 0x1.ff7cee0000000p-1, 0x1.e66d340000000p+1 },
    { "cbrtf", 0x1.b000000000000p+4, 0x1.8000000000000p+1 },
    { "cbrtf", -0x1.0000000000000p+3, -0x1.0000000000000p+1 },
    { "cbrtf", 0x1.0624de0000000p-10, 0x1.99999a0000000p-4 },
    { "erff", 0x1.99999a0000000p-4, 0x1.cca5ea0000000p-4 },
    { "erff", -0x1.0000000000000p+0, -0x1.af767a0000000p-1 },
    { "erff", 0x1.4000000000000p+1, 0x1.ffcaa80000000p-1 },
    { "erff", 0x1.c000000000000p+2, 0x1.0000000000000p+0 },
    { "erfcf", 0x1.99999a0000000p-4, 0x1.c66b420000000p-1 },
    { "erfcf", -0x1.0000000000000p+0, 0x1.d7bb3e0000000p+0 },
    { "erfcf", 0x1.4000000000000p+1, 0x1.aab85a0000000p-12 },
    { "erfcf", 0x1.2000000000000p+3, 0x1.198d420000000p-121 },
    { "expm1f", 0x1.b7cdfe0000000p-34, 0x1.b7cdfe0000000p-34 },
    { "expm1f", 0x1.0000000000000p+0, 0x1.b7e1520000000p+0 },
    { "expm1f", -0x1.4000000000000p+5, -0x1.0000000000000p+0 },
    { "expm1f", 0x1.4000000000000p+6, 0x1.55779c0000000p+115 },
    { "log1pf", 0x1.b7cdfe0000000p-34, 0x1.b7cdfe0000000p-34 },
    { "log1pf", 0x1.0000000000000p+0, 0x1.62e4300000000p-1 },
    { "log1pf", -0x1.0000000000000p-1, -0x1.62e4300000000p-1 },
    { "log2f", 0x1.0000000000000p+3, 0x1.8000000000000p+1 },
    { "log2f", 0x1.4000000000000p+3, 0x1.a934f00000000p+1 },
    { "log2f", 0x1.6666660000000p-1, -0x1.0776240000000p-1 },
    { "lgammaf", 0x1.0000000000000p-1, 0x1.250d040000000p-1 },
    { "lgammaf", 0x1.8000000000000p+1, 0x1.62e4300000000p-1 },
    { "lgammaf", 0x1.5000000000000p+3, 0x1.be199a0000000p+3 },
    { "lgammaf", -0x1.8000000000000p+0, 0x1.b858160000000p-1 },
    { "lgammaf", 0x1.86a0000000000p+16, 0x1.00a97c0000000p+20 },
    { "tgammaf", 0x1.4000000000000p+2, 0x1.8000000000000p+4 },
    { "tgammaf", 0x1.0000000000000p-1, 0x1.c5bf8a0000000p+0 },
    { "tgammaf", -0x1.8000000000000p+0, 0x1.2e7fb00000000p+1 },
    { "tgammaf", 0x1.e000000000000p+4, 0x1.be65180000000p+102 },
    { "logbf", 0x1.0000000000000p+3, 0x1.8000000000000p+1 },
    { "logbf", 0x1.3333340000000p-2, -0x1.0000000000000p+1 },
    { "truncf", 0x1.59999a0000000p+1, 0x1.0000000000000p+1 },
    { "truncf", -0x1.59999a0000000p+1, -0x1.0000000000000p+1 },
    { "truncf", 0x1.3333340000000p-2, 0x0.0p+0 },
    { "truncf", 0x1.6345780000000p+56, 0x1.6345780000000p+56 },
    { "rintf", 0x1.4000000000000p+1, 0x1.0000000000000p+1 },
    { "rintf", 0x1.c000000000000p+1, 0x1.0000000000000p+2 },
    { "rintf", -0x1.4000000000000p+1, -0x1.0000000000000p+1 },
    { "rintf", 0x1.99999a0000000p-2, 0x0.0p+0 },
    { "rintf", 0x1.6345780000000p+56, 0x1.6345780000000p+56 },
    { "nearbyintf", 0x1.4000000000000p+1, 0x1.0000000000000p+1 },
    { "nearbyintf", 0x1.c000000000000p+1, 0x1.0000000000000p+2 },
    { "nearbyintf", -0x1.4000000000000p+1, -0x1.0000000000000p+1 },
    { "nearbyintf", 0x1.99999a0000000p-2, 0x0.0p+0 },
    { "roundf", 0x1.4000000000000p+1, 0x1.8000000000000p+1 },
    { "roundf", -0x1.4000000000000p+1, -0x1.8000000000000p+1 },
    { "roundf", 0x1.fffffe0000000p-2, 0x0.0p+0 },
    { "roundf", 0x1.d9999a0000000p+2, 0x1.c000000000000p+2 },
    { "exp2f", 0x1.4000000000000p+3, 0x1.0000000000000p+10 },
    { "exp2f", -0x1.8000000000000p+0, 0x1.6a09e60000000p-2 },
    { "sqrtf", 0x1.0000000000000p+1, 0x1.6a09e60000000p+0 },
};

static BOOL Near(double Value, double Expected, double Limit)
{
    if (Value == Expected) return TRUE;
    if (Expected == 0) return FALSE;
    Value = (Value - Expected) / Expected;
    return Value < Limit && Value > -Limit;
}

static void Tables(void)
{
    unsigned i;

    for (i = 0; i < ARRAYSIZE(Doubles); i++)
    {
        /* The logarithm of the smallest numbers and the gammas lose some bits */
        double Limit = strstr(Doubles[i].Name, "gamma") ? 1e-13 : 1e-15;

        CALL(Doubles[i].Name, double, (double),
             double Value = Function(Doubles[i].Arg);
             ok(Near(Value, Doubles[i].Result, Limit), "%s(%.17g) = %.17g, se esperaba %.17g\n",
                Doubles[i].Name, Doubles[i].Arg, Value, Doubles[i].Result));
    }
    for (i = 0; i < ARRAYSIZE(Floats); i++)
    {
        if (sizeof(void *) == 4 && !strcmp(Floats[i].Name, "sqrtf")) continue;
        CALL(Floats[i].Name, float, (float),
             float Value = Function(Floats[i].Arg);
             ok(Near(Value, Floats[i].Result, 5e-7), "%s(%.9g) = %.9g, se esperaba %.9g\n",
                Floats[i].Name, Floats[i].Arg, Value, Floats[i].Result));
    }
}

static BOOL Negative(double Value)
{
    union { double d; uint64_t u; } Bits = { Value };

    return Bits.u >> 63;
}

static void Two(void)
{
    static const struct { const char *Name; double A, B, Result; } Pairs[] =
    {
        { "copysign", 3, -0.0, -3 }, { "copysign", -3, 1, 3 },
        { "fdim", 5, 3, 2 }, { "fdim", 3, 5, 0 },
        { "fmax", 2, 3, 3 }, { "fmax", -2, -3, -2 },
        { "fmin", 2, 3, 2 }, { "fmin", -2, -3, -3 },
        { "remainder", 5, 3, -1 }, { "remainder", -7.5, 2, 0.5 }, { "remainder", 6, 4, -2 },
        { "hypot", 3, 4, 5 }, { "fmod", -5, 3, -2 }, { "fmod", 5, INFINITY, 5 }, { "pow", 2, 10, 1024 }, { "fmod", 7.5, 2, 1.5 }, { "atan2", 0, 1, 0 },
    };
    char Name[16];
    unsigned i;

    for (i = 0; i < ARRAYSIZE(Pairs); i++)
    {
        CALL(Pairs[i].Name, double, (double, double),
             double Value = Function(Pairs[i].A, Pairs[i].B);
             ok(Value == Pairs[i].Result, "%s(%g, %g) = %.17g\n", Pairs[i].Name, Pairs[i].A, Pairs[i].B, Value));
        /* hypotf is an inline function of math.h, and on i386 the older ones too */
        sprintf(Name, "%sf", Pairs[i].Name);
        if (!strcmp(Name, "hypotf")) continue;
        if (sizeof(void *) == 4 && strstr("powf fmodf atan2f", Name)) continue;
        CALL(Name, float, (float, float),
             float Value = Function(Pairs[i].A, Pairs[i].B);
             ok(Value == (float)Pairs[i].Result, "%s(%g, %g) = %.9g\n", Name, Pairs[i].A, Pairs[i].B, Value));
    }
    CALL("nan", double, (const char *), double Nan = Function(""); ok(Nan != Nan, "nan() = %g\n", Nan);
         CALL("fmax", double, (double, double), ok(Function(Nan, 7) == 7 && Function(7, Nan) == 7, "fmax con NaN\n"));
         CALL("fmin", double, (double, double), ok(Function(Nan, 7) == 7 && Function(7, Nan) == 7, "fmin con NaN\n")));
    CALL("nanf", float, (const char *), float Nan = Function(""); ok(Nan != Nan, "nanf() = %g\n", Nan));
    CALL("trunc", double, (double), ok(Negative(Function(-0.25)), "trunc pierde el signo del cero\n"));
    CALL("rint", double, (double), ok(Negative(Function(-0.25)), "rint pierde el signo del cero\n"));
}

static void Integers(void)
{
    static const struct { double Arg; long Nearest, Away; } Rows[] =
    {
        { 2.5, 2, 3 }, { 3.5, 4, 4 }, { -2.5, -2, -3 }, { 0.4, 0, 0 }, { -1234.7, -1235, -1235 }, { 0.49999999999999994, 0, 0 },
    };
    unsigned i;

    for (i = 0; i < ARRAYSIZE(Rows); i++)
    {
        double A = Rows[i].Arg;

        CALL("lrint", long, (double), long V = Function(A); ok(V == Rows[i].Nearest, "lrint(%g) = %ld\n", A, V));
        CALL("lround", long, (double), long V = Function(A); ok(V == Rows[i].Away, "lround(%g) = %ld\n", A, V));
        CALL("llrint", long long, (double), long long V = Function(A); ok(V == Rows[i].Nearest, "llrint(%g) = %I64d\n", A, V));
        CALL("llround", long long, (double), long long V = Function(A); ok(V == Rows[i].Away, "llround(%g) = %I64d\n", A, V));
        if (A > 0 && A < 0.5 && A != 0.4) continue;
        CALL("lrintf", long, (float), long V = Function(A); ok(V == Rows[i].Nearest, "lrintf(%g) = %ld\n", A, V));
        CALL("lroundf", long, (float), long V = Function(A); ok(V == Rows[i].Away, "lroundf(%g) = %ld\n", A, V));
        CALL("llrintf", long long, (float), long long V = Function(A); ok(V == Rows[i].Nearest, "llrintf(%g) = %I64d\n", A, V));
        CALL("llroundf", long long, (float), long long V = Function(A); ok(V == Rows[i].Away, "llroundf(%g) = %I64d\n", A, V));
    }
    CALL("llround", long long, (double), long long V = Function(-9007199254740991.0); ok(V == -9007199254740991LL, "llround grande = %I64d\n", V));
    CALL("llrint", long long, (double), long long V = Function(4503599627370497.5); ok(V == 4503599627370498LL, "llrint grande = %I64d\n", V));
    CALL("ilogb", int, (double), ok(Function(8) == 3 && Function(0.3) == -2 && Function(1e-310) == -1030, "ilogb %d %d %d\n", Function(8), Function(0.3), Function(1e-310)));
    CALL("ilogbf", int, (float), ok(Function(8) == 3 && Function(0.3f) == -2, "ilogbf %d %d\n", Function(8), Function(0.3f)));
    CALL("remquo", double, (double, double, int *), int Q = 99; double V = Function(-29, 3, &Q);
         ok(V == 1 && (Q & 7) == (-10 & 7) && Q < 0, "remquo = %g, cociente %d\n", V, Q));
    CALL("remquof", float, (float, float, int *), int Q = 99; float V = Function(7, 2, &Q);
         ok(V == -1 && (Q & 7) == 4, "remquof = %g, cociente %d\n", V, Q));
}

static void Fused(void)
{
    /* One rounding only: the exact product is needed */
    CALL("fma", double, (double, double, double),
         double E = ldexp(1, -30); double V = Function(1 + E, 1 - E, -1);
         ok(V == -E * E, "fma redondea dos veces: %g\n", V);
         V = Function(1e200, 1e200, -INFINITY); ok(V == -INFINITY, "fma con infinito: %g\n", V);
         ok(Function(2, 3, 4) == 10, "fma(2, 3, 4) = %g\n", Function(2, 3, 4)));
    CALL("fmaf", float, (float, float, float),
         float E = 1.f / 4096; float V = Function(1 + E, 1 - E, -1);
         ok(V == -E * E, "fmaf redondea dos veces: %g\n", V));
}

static void Environment(void)
{
    static const struct { int Mode; double A, Up; } Rows[] = { { 0, 2, -2 }, { UP, 3, -2 }, { DOWN, 2, -3 }, { ZERO, 2, -2 } };
    ENVIRONMENT Saved, Other;
    volatile double Zero = 0, Value;
    unsigned i;

    CALL("fegetenv", int, (ENVIRONMENT *), ok(!Function(&Saved), "fegetenv\n"));
    CALL("fegetround", int, (void), ok(Function() == 0, "redondeo inicial %#x\n", Function()));
    CALL("__fpe_flt_rounds", int, (void), ok(Function() == 1, "FLT_ROUNDS %d\n", Function()));
    for (i = 0; i < ARRAYSIZE(Rows); i++)
    {
        CALL("fesetround", int, (int), ok(!Function(Rows[i].Mode), "fesetround %#x\n", Rows[i].Mode));
        CALL("fegetround", int, (void), ok(Function() == Rows[i].Mode, "fegetround %#x\n", Function()));
        CALL("rint", double, (double), ok(Function(2.25) == Rows[i].A && Function(-2.25) == Rows[i].Up, "rint con redondeo %#x: %g %g\n", Rows[i].Mode, Function(2.25), Function(-2.25)));
        CALL("nearbyintf", float, (float), ok(Function(2.25) == Rows[i].A, "nearbyintf con redondeo %#x: %g\n", Rows[i].Mode, Function(2.25)));
        CALL("lrint", long, (double), ok(Function(2.25) == (long)Rows[i].A, "lrint con redondeo %#x: %ld\n", Rows[i].Mode, Function(2.25)));
    }
    CALL("fesetround", int, (int), ok(Function(0x1234), "acepta un redondeo que no existe\n"); Function(UP));
    CALL("_fpreset", void, (void), Function());
    CALL("fegetround", int, (void), ok(Function() == 0, "_fpreset deja el redondeo en %#x\n", Function()));

    CALL("feclearexcept", int, (int), ok(!Function(0x1f), "feclearexcept\n"));
    CALL("fetestexcept", int, (int), ok(!Function(0x1f), "quedan avisos: %#x\n", Function(0x1f)));
    Value = 1 / Zero;
    CALL("fetestexcept", int, (int), ok(Function(0x1f) == DIVBYZERO, "tras dividir por cero: %#x\n", Function(0x1f)));
    CALL("feholdexcept", int, (ENVIRONMENT *), ok(!Function(&Other), "feholdexcept\n"));
    CALL("fetestexcept", int, (int), ok(!Function(0x1f), "feholdexcept deja %#x\n", Function(0x1f)));
    CALL("fesetenv", int, (const ENVIRONMENT *), ok(!Function(&Other), "fesetenv\n"));
    CALL("fetestexcept", int, (int), ok(Function(0x1f) == DIVBYZERO, "fesetenv no devuelve los avisos: %#x\n", Function(0x1f)));
    CALL("feclearexcept", int, (int), ok(!Function(0x1f), "feclearexcept\n"));
    CALL("remainder", double, (double, double), Value = Function(1, 0); ok(Value != Value, "remainder(1, 0) = %g\n", Value));
    CALL("fetestexcept", int, (int), ok(Function(0x1f) == INVALID, "tras remainder(1, 0): %#x\n", Function(0x1f)));
    CALL("_errno", int *, (void), ok(*Function() == 33, "errno %d tras remainder(1, 0)\n", *Function()));
    CALL("fesetenv", int, (const ENVIRONMENT *), ok(!Function(&Saved), "fesetenv\n"));
    CALL("fetestexcept", int, (int), ok(!Function(DIVBYZERO), "fesetenv deja %#x\n", Function(0x1f)));
    (void)Value;
}

static void Classes(void)
{
    static const struct { DWORD Bits; int Class; } Rows[] =
    {
        { 0x7f800000, 0x200 }, { 0xff800000, 4 }, { 0x7fc00000, 2 }, { 0x3f800000, 0x100 }, { 0xbf800000, 8 },
        { 0x00000001, 0x80 }, { 0x80000001, 0x10 }, { 0, 0x40 }, { 0x80000000, 0x20 },
    };
    unsigned i;

    /* Only 64 bits export these two */
    if (sizeof(void *) == 4) return;
    for (i = 0; i < ARRAYSIZE(Rows); i++)
    {
        CALL("_fpclassf", int, (float), float V; memcpy(&V, &Rows[i].Bits, 4);
             ok(Function(V) == Rows[i].Class, "_fpclassf(%#lx) = %#x\n", Rows[i].Bits, Function(V)));
    }
    CALL("modff", float, (float, float *), float W = 0; float V = Function(-2.5, &W); ok(V == -0.5 && W == -2, "modff = %g %g\n", V, W));
}

static void Complex(void)
{
    COMPLEX Z = { 3, 4 }, Minus = { -4, 0 }, Pi = { 0, 3.14159265358979323846 }, Two = { 2, 0 };
    COMPLEXF F = { 3, 4 };

#define about(V, X, Y) (Near((V).Re + 10, (X) + 10, 1e-14) && Near((V).Im + 10, (Y) + 10, 1e-14))
    CALL("cabs", double, (COMPLEX), ok(Function(Z) == 5, "cabs = %g\n", Function(Z)));
    CALL("carg", double, (COMPLEX), ok(Near(Function(Minus), Pi.Im, 1e-15), "carg = %g\n", Function(Minus)));
    CALL("creal", double, (COMPLEX), ok(Function(Z) == 3, "creal = %g\n", Function(Z)));
    CALL("cimag", double, (COMPLEX), ok(Function(Z) == 4, "cimag = %g\n", Function(Z)));
    CALL("csqrt", COMPLEX, (COMPLEX), COMPLEX V = Function(Minus); ok(about(V, 0, 2), "csqrt = %g %g\n", V.Re, V.Im));
    CALL("cexp", COMPLEX, (COMPLEX), COMPLEX V = Function(Pi); ok(about(V, -1, 0), "cexp = %g %g\n", V.Re, V.Im));
    CALL("cpow", COMPLEX, (COMPLEX, COMPLEX), COMPLEX V = Function(Z, Two); ok(about(V, -7, 24), "cpow = %g %g\n", V.Re, V.Im));
    CALL("conj", COMPLEX, (COMPLEX), COMPLEX V = Function(Z); ok(about(V, 3, -4), "conj = %g %g\n", V.Re, V.Im));
    CALL("clog", COMPLEX, (COMPLEX), COMPLEX V = Function(Minus); ok(about(V, 1.3862943611198906, Pi.Im), "clog = %g %g\n", V.Re, V.Im));
    CALL("cabsf", float, (COMPLEXF), ok(Function(F) == 5, "cabsf = %g\n", Function(F)));
    CALL("cimagf", float, (COMPLEXF), ok(Function(F) == 4, "cimagf = %g\n", Function(F)));
}

/* The runtime of the system: only what every program takes from it */
static void Msvcrt(void)
{
    HMODULE Module = Ucrt;

    Ucrt = LoadLibraryA("msvcrt.dll");
    CALL("fmod", double, (double, double), ok(Function(7.5, 2) == 1.5 && Function(-7.5, 2) == -1.5 && Function(1e300, 7) == 1,
         "msvcrt: fmod = %g %g %g\n", Function(7.5, 2), Function(-7.5, 2), Function(1e300, 7)));
    CALL("fmod", double, (double, double), ok(Function(5, HUGE_VAL) == 5, "msvcrt: fmod(5, inf) = %g\n", Function(5, HUGE_VAL)));
    if (sizeof(void *) == 8)
        CALL("fmodf", float, (float, float), ok(Function(7.5, 2) == 1.5, "msvcrt: fmodf = %g\n", Function(7.5, 2)));
    CALL("pow", double, (double, double), ok(Function(2, 10) == 1024, "msvcrt: pow = %g\n", Function(2, 10)));
    CALL("floor", double, (double), ok(Function(-2.5) == -3, "msvcrt: floor = %g\n", Function(-2.5)));
    CALL("sqrt", double, (double), ok(Function(2.25) == 1.5, "msvcrt: sqrt = %g\n", Function(2.25)));
    CALL("atan2", double, (double, double), ok(Near(Function(1, -1), 2.35619449019234492885, 1e-15), "msvcrt: atan2 = %.17g\n", Function(1, -1)));
    CALL("_hypot", double, (double, double), ok(Function(3, 4) == 5, "msvcrt: _hypot = %g\n", Function(3, 4)));
    CALL("exp", double, (double), ok(Near(Function(1), 2.71828182845904523536, 1e-15), "msvcrt: exp = %.17g\n", Function(1)));
    CALL("log", double, (double), ok(Near(Function(10), 2.30258509299404568402, 1e-15), "msvcrt: log = %.17g\n", Function(10)));
    CALL("_logb", double, (double), ok(Function(8) == 3, "msvcrt: _logb = %g\n", Function(8)));
    Ucrt = Module;
}

int main(void)
{
    AddVectoredExceptionHandler(1, Handler);
    if (!(Ucrt = LoadLibraryA("ucrtbase.dll"))) { printf("sin ucrtbase.dll\n"); return 1; }
    Tables();
    Two();
    Integers();
    Fused();
    Environment();
    Classes();
    Complex();
    Msvcrt();
    printf("matematicas de ucrtbase: %d pruebas, %d fallos\n", Tests, Failures);
    return Failures != 0;
}
