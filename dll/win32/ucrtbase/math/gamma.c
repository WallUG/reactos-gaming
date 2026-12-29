/*
 * PROJECT:     ReactOS Gaming UCRT
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     tgamma and lgamma
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 */

#include <errno.h>
#include <math.h>

#define PI 3.14159265358979323846
#define HALF_LOG_2PI 0.91893853320467274178
/* 1 - Euler's constant */
#define ONE_MINUS_EULER 0.42278433509846713939

/* (zeta(k) - 1) / k, from k = 2 */
static const double Zeta[] =
{
    3.22467033424113203e-01, 6.73523010531981020e-02, 2.05808084277845464e-02,
    7.38555102867398568e-03, 2.89051033074152336e-03, 1.19275391170326102e-03,
    5.09669524743042450e-04, 2.23154758453579386e-04, 9.94575127818085310e-05,
    4.49262367381331420e-05, 2.05072127756706911e-05, 9.43948827526839672e-06,
    4.37486678990748817e-06, 2.03921575380136619e-06, 9.55141213040741935e-07,
    4.49246919876456619e-07, 2.12071848055546646e-07, 1.00432248239680991e-07,
    4.76981016936398040e-08, 2.27110946089431635e-08, 1.08386592148969546e-08,
    5.18347504197004664e-09, 2.48367454380247848e-09, 1.19214014058609115e-09,
    5.73136724167886225e-10, 2.75952288512423336e-10, 1.33047643742444888e-10,
    6.42296456383809960e-11
};

/* Rational approximation of Lanczos with 13 terms and g = 6.024680040776729583740234375 */
#define G_MINUS_HALF 5.524680040776729583740234375

static const double Numerator[] =
{
    23531376880.410759688572007674451636754734846804940, 42919803642.649098768957899047001988850926355848959,
    35711959237.355668049440185451547166705960488635843, 17921034426.037209699919755754458931112671403265390,
    6039542586.3520280050642916443072979210699388420708, 1439720407.3117216736632230727949123939715485786372,
    248874557.86205415651146038641322942321632125127801, 31426415.585400194380614231628318205362874684987640,
    2876370.6289353724412254090516208496135991145378768, 186056.26539522349504029498971604569928220784236328,
    8071.6720023658162106380029022722506138218516325024, 210.82427775157934587250973392071336271166969580291,
    2.5066282746310002701649081771338373386264310793408,
};

static const double Denominator[] =
{
    0, 39916800, 120543840, 150917976, 105258076, 45995730, 13339535, 2637558, 357423, 32670, 1925, 66, 1,
};

static const double Factorial[] =
{
    1, 1, 2, 6, 24, 120, 720, 5040, 40320, 362880, 3628800, 39916800, 479001600, 6227020800.0, 87178291200.0,
    1307674368000.0, 20922789888000.0, 355687428096000.0, 6402373705728000.0, 121645100408832000.0,
    2432902008176640000.0, 51090942171709440000.0, 1124000727777607680000.0,
};

/* sin(pi * x) for x >= 0, exact where it is zero */
static double SinPi(double x)
{
    int Quarter;

    x = 2 * (x * 0.5 - floor(x * 0.5));
    Quarter = (int)(x * 4);
    Quarter = (Quarter + 1) / 2;
    x = (x - Quarter * 0.5) * PI;
    switch (Quarter)
    {
        case 1: return cos(x);
        case 2: return -sin(x);
        case 3: return -cos(x);
        default: return sin(x);
    }
}

static double Lanczos(double x)
{
    double Top = 0, Bottom = 0;
    int i;

    if (x < 8)
    {
        for (i = 12; i >= 0; i--)
        {
            Top = Top * x + Numerator[i];
            Bottom = Bottom * x + Denominator[i];
        }
    }
    else
    {
        for (i = 0; i <= 12; i++)
        {
            Top = Top / x + Numerator[i];
            Bottom = Bottom / x + Denominator[i];
        }
    }
    return Top / Bottom;
}

double __cdecl tgamma(double x)
{
    double Positive, Base, Error, Result, Power;

    if (x != x) return x;
    if (x == 0)
    {
        errno = ERANGE;
        return 1 / x;
    }
    if (x == floor(x))
    {
        if (x < 0)
        {
            errno = EDOM;
            return (x - x) / 0.0;
        }
        if (x <= 23) return Factorial[(int)x - 1];
    }
    if (x >= 172)
    {
        if (x - x == 0) errno = ERANGE;
        return x * 0x1p1023;
    }
    if (x <= -184)
    {
        errno = ERANGE;
        return floor(x) * 0.5 == floor(floor(x) * 0.5) ? 0.0 : -0.0;
    }

    /* The bits that x + g - 1/2 loses are given back to the power */
    Positive = fabs(x);
    if (Positive < 0x1p-54) return 1 / x;
    Base = Positive + G_MINUS_HALF;
    if (Positive > G_MINUS_HALF)
    {
        Error = Base - Positive;
        Error -= G_MINUS_HALF;
    }
    else
    {
        Error = Base - G_MINUS_HALF;
        Error -= Positive;
    }

    Result = Lanczos(Positive) * exp(-Base);
    Power = -0.5 + Positive;
    if (x < 0)
    {
        /* gamma(x) gamma(-x) = -pi / (x sin(pi x)) */
        Result = -PI / (SinPi(Positive) * Positive * Result);
        Error = -Error;
        Power = -Power;
    }
    Result += Error * (G_MINUS_HALF + 0.5) * Result / Base;
    /* In two halves: the whole power overflows before the result does */
    Power = pow(Base, 0.5 * Power);
    Result = Result * Power * Power;
    if (Result - Result != 0) errno = ERANGE;
    return Result;
}

/* log(gamma(2 + w)) for |w| <= 1/2 */
static double AroundTwo(double w)
{
    double Sum = 0;
    int i;

    for (i = sizeof(Zeta) / sizeof(Zeta[0]) - 1; i >= 0; i--) Sum = Sum * -w + Zeta[i];
    return w * (ONE_MINUS_EULER + w * Sum);
}

double __cdecl lgamma(double x)
{
    double Product = 1, Inverse, Square;

    if (x != x) return x;
    if (x - x != 0) return x * x;
    if (x <= 0 && x == floor(x))
    {
        errno = ERANGE;
        return 1 / (x - x);
    }
    if (x < 0)
    {
        if (x > -0x1p-54) return -log(-x);
        return log(PI / fabs(x * SinPi(-x))) - lgamma(-x);
    }
    if (x < 0x1p-54) return -log(x);
    if (x < 0.5) return AroundTwo(x) - log(x * (1 + x)) ;
    if (x < 1.5) return AroundTwo(x - 1) - log1p(x - 1);
    if (x < 12)
    {
        while (x > 2.5)
        {
            x -= 1;
            Product *= x;
        }
        return AroundTwo(x - 2) + log(Product);
    }

    /* Stirling */
    if (x >= 0x1p58) return x * (log(x) - 1);
    Inverse = 1 / x;
    Square = Inverse * Inverse;
    return (x - 0.5) * (log(x) - 1) - 0.5 + HALF_LOG_2PI + Inverse * (1 / 12. + Square * (-1 / 360. + Square * (1 / 1260.
            + Square * (-1 / 1680. + Square * (1 / 1188. + Square * (-691 / 360360. + Square / 156))))));
}

float __cdecl tgammaf(float x)
{
    double Result = tgamma(x);

    if (x - x == 0 && fabs(Result) > 3.4028235677973366e38) errno = ERANGE;
    return (float)Result;
}

float __cdecl lgammaf(float x)
{
    return (float)lgamma(x);
}
