/*
 * PROJECT:     ReactOS Kernel - Vista+ APIs
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Po functions of Vista+
 * COPYRIGHT:   2020 Victor Perevertkin (victor.perevertkin@reactos.org)
 */

#include <ntdef.h>
#include <ntifs.h>

/*
 * Registro de callbacks de ajustes de energia.
 *
 * ReactOS no tiene todavia quien notifique los cambios de un ajuste de
 * energia (origen de la alimentacion, estado del monitor, tapa...), asi que
 * el callback no se llama nunca. Pero el registro en si tiene que salir
 * bien: un driver de Vista+ se registra en su arranque y lo da por fallido
 * si esta funcion devuelve un error (nvlddmkm aborta su DxgkDdiStartDevice
 * con el mismo codigo). El handle es un bloque propio que
 * PoUnregisterPowerSettingCallback reconoce y libera.
 */
#define TAG_PO_SETTING_CALLBACK 'cSoP'

typedef struct _PO_SETTING_CALLBACK_REGISTRATION
{
    ULONG Signature;
    PDEVICE_OBJECT DeviceObject;
    GUID SettingGuid;
    PPOWER_SETTING_CALLBACK Callback;
    PVOID Context;
} PO_SETTING_CALLBACK_REGISTRATION, *PPO_SETTING_CALLBACK_REGISTRATION;

NTKRNLVISTAAPI
NTSTATUS
NTAPI
PoRegisterPowerSettingCallback(
    _In_opt_ PDEVICE_OBJECT DeviceObject,
    _In_ LPCGUID SettingGuid,
    _In_ PPOWER_SETTING_CALLBACK Callback,
    _In_opt_ PVOID Context,
    _Outptr_opt_ PVOID *Handle)
{
    PPO_SETTING_CALLBACK_REGISTRATION Registration;

    if (!SettingGuid || !Callback)
        return STATUS_INVALID_PARAMETER;

    Registration = ExAllocatePoolWithTag(NonPagedPool,
                                         sizeof(*Registration),
                                         TAG_PO_SETTING_CALLBACK);
    if (!Registration)
        return STATUS_INSUFFICIENT_RESOURCES;

    Registration->Signature = TAG_PO_SETTING_CALLBACK;
    Registration->DeviceObject = DeviceObject;
    Registration->SettingGuid = *SettingGuid;
    Registration->Callback = Callback;
    Registration->Context = Context;

    if (Handle)
        *Handle = Registration;

    return STATUS_SUCCESS;
}

_IRQL_requires_max_(APC_LEVEL)
NTKRNLVISTAAPI
NTSTATUS
NTAPI
PoUnregisterPowerSettingCallback(
    _Inout_ PVOID Handle)
{
    PPO_SETTING_CALLBACK_REGISTRATION Registration = Handle;

    if (!Registration || Registration->Signature != TAG_PO_SETTING_CALLBACK)
        return STATUS_INVALID_PARAMETER;

    Registration->Signature = 0;
    ExFreePoolWithTag(Registration, TAG_PO_SETTING_CALLBACK);

    return STATUS_SUCCESS;
}

_IRQL_requires_max_(DISPATCH_LEVEL)
NTKRNLVISTAAPI
BOOLEAN
NTAPI
PoQueryWatchdogTime(
    _In_ PDEVICE_OBJECT Pdo,
    _Out_ PULONG SecondsRemaining)
{
    return FALSE;
}

_IRQL_requires_max_(DISPATCH_LEVEL)
NTKRNLVISTAAPI
VOID
NTAPI
PoSetSystemWake(
    _Inout_ struct _IRP *Irp)
{

}

_IRQL_requires_max_(DISPATCH_LEVEL)
NTKRNLVISTAAPI
BOOLEAN
NTAPI
PoGetSystemWake(
    _In_ struct _IRP *Irp)
{
    return FALSE;
}
