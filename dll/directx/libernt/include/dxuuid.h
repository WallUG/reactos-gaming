/*
 * PROJECT:     ReactOS Gaming
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     __uuidof of the interfaces of widl for GCC
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 *
 * This goes before every header of interfaces: those of widl only declare
 * their identifiers if __CRT_UUID_DECL is there.
 */

#pragma once

#if defined(__cplusplus) && defined(__GNUC__) && !defined(__clang__) && !defined(__CRT_UUID_DECL)

#include <guiddef.h>

extern "C++"
{
    template<typename T> struct __mingw_uuidof_s;
    template<typename T> struct __mingw_uuidof_s<T *> : __mingw_uuidof_s<T> {};
}

#define __CRT_UUID_DECL(type, l, w1, w2, b1, b2, b3, b4, b5, b6, b7, b8) \
    extern "C++" template<> struct __mingw_uuidof_s<type> \
    { \
        static const GUID &Get() \
        { \
            static const GUID Uuid = { l, w1, w2, { b1, b2, b3, b4, b5, b6, b7, b8 } }; \
            return Uuid; \
        } \
    };

#define __uuidof(type) __mingw_uuidof_s<__typeof(type)>::Get()

#endif
