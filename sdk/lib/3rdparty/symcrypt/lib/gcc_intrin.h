/*
 * PROJECT:     ReactOS Gaming SymCrypt
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     The intrinsics of GCC next to the ones of the SDK
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * Included before everything else. The SDK declares these five too, in intrin.h.
 */

#pragma once

#define _mm_lfence _gcc_mm_lfence
#define _mm_mfence _gcc_mm_mfence
#define _mm_pause  _gcc_mm_pause
#define __lzcnt16  _gcc_lzcnt16
#define __lzcnt64  _gcc_lzcnt64
#define __lzcnt    _gcc_lzcnt

#include <immintrin.h>
#include <wmmintrin.h>
#include <xsaveintrin.h>
#define _X86INTRIN_H_INCLUDED /* rdseedintrin.h asks for it */
#include <rdseedintrin.h>

#undef _mm_lfence
#undef _mm_mfence
#undef _mm_pause
#undef __lzcnt16
#undef __lzcnt64
#undef __lzcnt
