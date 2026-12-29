/*
 * PROJECT:     ReactOS Gaming Kernel
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     What the NT 10 level sources need from the rest of the kernel
 * COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
 */

#pragma once

#ifndef _NTOSKRNL_
/* The kernel exports these with the name of the DDK, and defines them with this */
#define ExAcquireRundownProtection ExfAcquireRundownProtection
#define ExInitializeRundownProtection ExfInitializeRundownProtection
#define ExReleaseRundownProtection ExfReleaseRundownProtection
#define ExWaitForRundownProtectionRelease ExfWaitForRundownProtectionRelease

NTKERNELAPI BOOLEAN FASTCALL ExfAcquireRundownProtection(_Inout_ PEX_RUNDOWN_REF RunRef);
NTKERNELAPI VOID FASTCALL ExfInitializeRundownProtection(_Out_ PEX_RUNDOWN_REF RunRef);
NTKERNELAPI VOID FASTCALL ExfReleaseRundownProtection(_Inout_ PEX_RUNDOWN_REF RunRef);
NTKERNELAPI VOID FASTCALL ExfWaitForRundownProtectionRelease(_Inout_ PEX_RUNDOWN_REF RunRef);
#endif

/* FALSE if this is not a PDO */
BOOLEAN
NTAPI
PopFxQueryPdo(
    _In_ PDEVICE_OBJECT Pdo,
    _Out_ PBOOLEAN Started);

VOID
NTAPI
PopFxNotifyDeviceStarted(
    _In_ PDEVICE_OBJECT Pdo);
