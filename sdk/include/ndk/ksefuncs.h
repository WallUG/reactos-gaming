/*
 * PROJECT:     ReactOS NDK
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Kernel Shim Engine public interface
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#ifndef _NDK_KSEFUNCS_H_
#define _NDK_KSEFUNCS_H_

#include <umtypes.h>

/*
 * Version lie shim.
 *
 * The version lie tells the drivers that are listed as exempt that the system
 * is Windows NT 5.2, whatever the system itself reports. The decision is
 * taken from the module the caller belongs to.
 */

/* Version reported to the drivers covered by the version lie */
#define KSE_VERSION_LIE_MAJOR_VERSION   5
#define KSE_VERSION_LIE_MINOR_VERSION   2
#define KSE_VERSION_LIE_BUILD_NUMBER    3790

/*
 * Adds the calling module to the list of drivers that are told that the
 * system is Windows NT 5.2. The name has to be the base name of the
 * calling module, for example L"nv4_mini.sys": a module cannot register
 * another one. The drivers that are not the caller have to be listed in the
 * registry, under
 *
 *   HKLM\SYSTEM\CurrentControlSet\Control\Kse\VersionLieDrivers
 *
 * This is a ReactOS extension, it does not exist in Windows.
 */
NTSYSAPI
NTSTATUS
NTAPI
KseAddVersionLieDriver(
    _In_ PCUNICODE_STRING DriverName);

#endif /* _NDK_KSEFUNCS_H_ */
