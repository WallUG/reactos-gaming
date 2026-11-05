/*
 * PROJECT:         ReactOS Kernel
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            ntoskrnl/ex/vistafuncs.c
 * PURPOSE:         Force the inclusion of the Vista+ APIs exported by the kernel
 * PROGRAMMERS:     ReactOS team
 */

/* INCLUDES ******************************************************************/

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

/*
 * Las APIs de la biblioteca "ntoskrnl_vista" viven en una biblioteca estatica
 * que solo se arrastra al binario si algo la referencia. Como varias de
 * ellas se exportan (los drivers de Windows las importan de ntoskrnl.exe), hay
 * que referenciarlas aqui para que el enlazador no las descarte: sin esto,
 * exportar "EtwWrite" falla con "symbol not defined".
 *
 * Solo se referencian: no se Calling desde aqui.
 */

/* ETW (Windows Vista+) */
extern NTSTATUS NTAPI EtwWrite(ULONG RegHandle,
                                PCEVENT_DESCRIPTOR EventDescriptor,
                                LPCGUID ActivityId,
                                ULONG UserDataCount,
                                PEVENT_DATA_DESCRIPTOR UserData);
extern NTSTATUS NTAPI EtwRegister(LPCGUID ProviderId,
                                   PETWENABLECALLBACK EnableCallback,
                                   PVOID CallbackContext,
                                   PREGHANDLE RegHandle);
extern NTSTATUS NTAPI EtwUnregister(ULONG RegHandle);

/* Power setting callbacks (Windows Vista+) */
extern NTSTATUS NTAPI PoRegisterPowerSettingCallback(PDEVICE_OBJECT DeviceObject,
                                                     LPCGUID SettingGuid,
                                                     PPOWER_SETTING_CALLBACK Callback,
                                                     PVOID Context,
                                                     PVOID *Handle);
extern NTSTATUS NTAPI PoUnregisterPowerSettingCallback(PVOID Handle);

/* El numero de procesadores activos (Windows Vista+) */
extern ULONG NTAPI KeQueryActiveProcessorCount(ULONG Number);

/* Los work items "Ex" (Windows 7+) */
extern VOID NTAPI IoQueueWorkItemEx(PIO_WORKITEM IoWorkItem,
                                     PDEVICE_OBJECT DeviceObject,
                                     PIO_WORKITEM_ROUTINE_EX WorkerRoutine,
                                     PVOID Context);
extern ULONG NTAPI IoSizeofWorkItem(VOID);
extern VOID NTAPI IoInitializeWorkItem(PVOID IoWorkItem,
                                        PIO_WORKITEM_ROUTINE WorkerRoutine,
                                        PVOID Context);
extern VOID NTAPI IoUninitializeWorkItem(PVOID IoWorkItem);

/* El registro de callbacks extendidos del gestor de configuracion */
extern NTSTATUS NTAPI CmRegisterCallbackEx(PEX_CALLBACK_FUNCTION Function,
                                            PCUNICODE_STRING Altitude,
                                            PVOID Driver,
                                            PVOID Context,
                                            PLARGE_INTEGER Cookie,
                                            PVOID Reserved);

/* La decodificacion de recursos de hardware */
extern ULONGLONG NTAPI RtlCmDecodeMemIoResource(PCM_PARTIAL_RESOURCE_DESCRIPTOR Descriptor,
                                                 PULONGLONG Start);

/*
 * La tabla de referencias: el enlazador no puede descartar nada de lo que
 * aparece aqui.
 */
static const VOID * const CmiVistaFunctionReferences[] =
{
    (const VOID *)EtwWrite,
    (const VOID *)EtwRegister,
    (const VOID *)EtwUnregister,
    (const VOID *)PoRegisterPowerSettingCallback,
    (const VOID *)PoUnregisterPowerSettingCallback,
    (const VOID *)KeQueryActiveProcessorCount,
    (const VOID *)IoQueueWorkItemEx,
    (const VOID *)IoSizeofWorkItem,
    (const VOID *)IoInitializeWorkItem,
    (const VOID *)IoUninitializeWorkItem,
    (const VOID *)CmRegisterCallbackEx,
    (const VOID *)RtlCmDecodeMemIoResource,
};

/*
 * @implemented
 * Devuelve el numero de funciones referenciadas: lo usa la depuracion para
 * comprobar que la tabla sigue viva.
 */
ULONG
NTAPI
RtlpGetVistaFunctionReferenceCount(VOID)
{
    return sizeof(CmiVistaFunctionReferences) / sizeof(CmiVistaFunctionReferences[0]);
}

/* EOF */
