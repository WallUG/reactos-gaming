
spec2def(ucrtbase.dll ucrtbase.spec NO_DBG ADD_IMPORTLIB)

# Hack to replace the old CRT include directory with the UCRT include directory
get_property(INCLUDE_DIRS DIRECTORY . PROPERTY INCLUDE_DIRECTORIES)
list(REMOVE_ITEM INCLUDE_DIRS "${REACTOS_SOURCE_DIR}/sdk/include/crt")
set_property(DIRECTORY . PROPERTY INCLUDE_DIRECTORIES ${INCLUDE_DIRS})
include_directories(${REACTOS_SOURCE_DIR}/sdk/include/ucrt)

add_compile_definitions(
    _UCRT
    _CORECRT_BUILD
    CRTDLL
)

# The C99 functions live here and not in crtmath: that library is also part of
# msvcrt.dll and of the kernel, whose behavior must not change.
list(APPEND UCRT_MATH_SOURCE
    math/_dnorm.c
    math/_dpcomp.c
    math/acosh.c
    math/acoshf.c
    math/asinh.c
    math/asinhf.c
    math/atanh.c
    math/atanhf.c
    math/cbrt.c
    math/cbrtf.c
    math/copysign.c
    math/copysignf.c
    math/erf.c
    math/erff.c
    math/expm1.c
    math/expm1f.c
    math/fdim.c
    math/fenv.c
    math/fma.c
    math/fmaf.c
    math/fmax.c
    math/fmin.c
    math/gamma.c
    math/handle_error.c
    math/log1p.c
    math/log1pf.c
    math/log2.c
    math/logb.c
    math/remainder.c
    math/remainderf.c
    math/remquo.c)

if(ARCH STREQUAL "amd64")
    list(APPEND UCRT_MATH_SOURCE
        math/amd64/fmod.c
        math/amd64/nearbyint.c
        math/amd64/nearbyintf.c
        math/amd64/rint.c
        math/amd64/rintf.c
        math/amd64/round.c
        math/amd64/roundf.c
        math/amd64/trunc.c
        math/amd64/truncf.c
        math/fpclassf.c)
else()
    list(APPEND UCRT_MATH_SOURCE
        math/fmod.c
        math/nearbyint.c
        math/nearbyintf.c
        math/rint.c
        math/rintf.c
        math/round.c
        math/roundf.c
        math/trunc.c
        math/truncf.c)
endif()

add_library(ucrtbase SHARED
    complex.c
    printf.c
    scalbf.c
    stubs.c
    ${UCRT_MATH_SOURCE}
    ucrtbase_stubs.c
    ucrtbase.def
)

# The i386 UCRT returns a positive quiet NaN for remainder and remainderf domain errors.
if(ARCH STREQUAL "i386")
    set(remainder_domain_nan QNANBITPATT_DP64)
    set(remainderf_domain_nan QNANBITPATT_SP32)
    set(expm1f_narrow_only_limit 709.782712893384)
    set(fp_strict_options "-ffp-contract=off;-msse2;-mfpmath=sse")
else()
    set(remainder_domain_nan INDEFBITPATT_DP64)
    set(remainderf_domain_nan INDEFBITPATT_SP32)
    set(expm1f_narrow_only_limit 0.0)
    set(fp_strict_options "-ffp-contract=off")
    set_source_files_properties(math/expm1.c
        PROPERTIES COMPILE_DEFINITIONS "EXPM1_EXP_REPORT_LIMIT=-7.44034606813273060652e+02") # log(1.5 * 2^-1074)
endif()
set_source_files_properties(math/remainder.c
    PROPERTIES COMPILE_DEFINITIONS "REMAINDER_DOMAIN_NAN=${remainder_domain_nan}")
set_source_files_properties(math/remainderf.c
    PROPERTIES COMPILE_DEFINITIONS "REMAINDERF_DOMAIN_NAN=${remainderf_domain_nan}")
set_source_files_properties(math/expm1f.c
    PROPERTIES COMPILE_DEFINITIONS "EXPM1F_NARROW_ONLY_LIMIT=${expm1f_narrow_only_limit}")

if(NOT MSVC)
    # The compiler must not replace a function by a call to itself, nor keep
    # more precision than the algorithms expect
    set_source_files_properties(complex.c PROPERTIES COMPILE_OPTIONS "-fno-builtin")
    foreach(fp_strict erf.c erff.c expm1.c expm1f.c asinh.c fma.c fmaf.c log2.c gamma.c)
        set_source_files_properties(math/${fp_strict} PROPERTIES COMPILE_OPTIONS "${fp_strict_options}")
    endforeach()
endif()

if(NOT MSVC)
    target_compile_options(ucrtbase PRIVATE -Wno-builtin-declaration-mismatch)
endif()

if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
    # Silence warnings in ucrtbase_stubs.c
    target_compile_options(ucrtbase PRIVATE -Wno-incompatible-library-redeclaration)
endif()

set_entrypoint(ucrtbase __acrt_DllMain 12)

target_link_libraries(ucrtbase
    ucrt
    msvcrt_shared
    crtmath
    vcruntime
    vcstartup
    chkstk
    wine
)

# Implicitly link to vcstartup
target_link_libraries(libucrtbase INTERFACE vcstartup)

if(MSVC)
    target_link_libraries(ucrtbase runtmchk)
else()
    # For __cxa_guard_acquire / __cxa_guard_release
    target_link_libraries(ucrtbase libsupc++)
endif()

add_importlibs(ucrtbase kernel32 ntdll)

add_cd_file(TARGET ucrtbase DESTINATION reactos/system32 FOR all)
