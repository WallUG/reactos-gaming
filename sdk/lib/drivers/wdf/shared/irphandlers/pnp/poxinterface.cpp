/*++
Copyright (c) Microsoft. All rights reserved.

Module Name:

    PoxInterface.cpp

Abstract:

    This module implements the power-framework-related logic in WDF.

--*/

#include "pnppriv.hpp"

extern "C" {
#if defined(EVENT_TRACING)
#include "PoxInterface.tmh"
#endif
}

FxPoxInterface::FxPoxInterface(
    __in FxPkgPnp* PkgPnp
    )
{
    m_PkgPnp = PkgPnp;
    m_PoHandle = NULL;
    m_DevicePowerRequired = TRUE;
    m_DevicePowerRequirementMachine = NULL;
    m_CurrentIdleTimeoutHint = 0;
    m_NextIdleTimeoutHint = 0;
}

FxPoxInterface::~FxPoxInterface(
    VOID
    )
{
    if (NULL != m_DevicePowerRequirementMachine) {
        delete m_DevicePowerRequirementMachine;
    }
}

NTSTATUS
FxPoxInterface::CreateDevicePowerRequirementMachine(
    VOID
    )
{
    NTSTATUS status;
    FxDevicePwrRequirementMachine * fxDprMachine = NULL;

    ASSERT(NULL == m_DevicePowerRequirementMachine);

    fxDprMachine = new (m_PkgPnp->GetDriverGlobals())
                            FxDevicePwrRequirementMachine(this);
    if (NULL == fxDprMachine) {
        status = STATUS_INSUFFICIENT_RESOURCES;
        DoTraceLevelMessage(
            m_PkgPnp->GetDriverGlobals(),
            TRACE_LEVEL_ERROR, TRACINGPNP,
            "WDFDEVICE 0x%p !devobj 0x%p failed to allocate "
            "FxDevicePwrRequirementMachine. %!STATUS!.",
            m_PkgPnp->GetDevice()->GetHandle(),
            m_PkgPnp->GetDevice()->GetDeviceObject(),
            status);
        goto exit;
    }

    status = fxDprMachine->Initialize(m_PkgPnp->GetDriverGlobals());
    if (FALSE == NT_SUCCESS(status)) {
        DoTraceLevelMessage(
            m_PkgPnp->GetDriverGlobals(),
            TRACE_LEVEL_ERROR, TRACINGPNP,
            "WDFDEVICE 0x%p !devobj 0x%p Device Power Requirement State Machine"
            " Initialize() failed, %!STATUS!",
            m_PkgPnp->GetDevice()->GetHandle(),
            m_PkgPnp->GetDevice()->GetDeviceObject(),
            status);
        goto exit;
    }

    status = fxDprMachine->Init(
                            m_PkgPnp,
                            FxDevicePwrRequirementMachine::_ProcessEventInner
                            );
    if (!NT_SUCCESS(status)) {
        DoTraceLevelMessage(
            m_PkgPnp->GetDriverGlobals(),
            TRACE_LEVEL_ERROR, TRACINGPNP,
            "WDFDEVICE 0x%p !devobj 0x%p Device Power Requirement State Machine"
            " Init() failed, %!STATUS!",
            m_PkgPnp->GetDevice()->GetHandle(),
            m_PkgPnp->GetDevice()->GetDeviceObject(),
            status);
        goto exit;
    }

    m_DevicePowerRequirementMachine = fxDprMachine;

    status = STATUS_SUCCESS;

exit:
    if (FALSE == NT_SUCCESS(status)) {
        if (NULL != fxDprMachine) {
            delete fxDprMachine;
        }
    }
    return status;
}

NTSTATUS
FxPoxInterface::InitializeComponents(
    VOID
    )
{
    NTSTATUS status;
    PPOX_SETTINGS poxSettings = NULL;
    WDFDEVICE fxDevice = NULL;

    if (FALSE == m_PkgPnp->m_PowerPolicyMachine.m_Owner->m_IdleSettings.
                                m_TimeoutMgmt.UsingSystemManagedIdleTimeout()) {
        return STATUS_SUCCESS;
    }

    if (NULL == m_DevicePowerRequirementMachine) {
        status = CreateDevicePowerRequirementMachine();
        if (FALSE == NT_SUCCESS(status)) {
            goto exit;
        }
    }

    ASSERT(NULL != m_DevicePowerRequirementMachine);

    status = PoxRegisterDevice();

    if (FALSE == NT_SUCCESS(status)) {
        DoTraceLevelMessage(
            m_PkgPnp->GetDriverGlobals(),
            TRACE_LEVEL_ERROR, TRACINGPNP,
            "WDFDEVICE 0x%p !devobj 0x%p FxPox::PoxRegisterDevice failed. "
            "%!STATUS!.",
            m_PkgPnp->GetDevice()->GetHandle(),
            m_PkgPnp->GetDevice()->GetDeviceObject(),
            status);
        goto exit;
    }

    PoxActivateComponent();
    PoxStartDevicePowerManagement();

    poxSettings = GetPowerFrameworkSettings();

    if ((NULL != poxSettings) &&
        (NULL != poxSettings->EvtDeviceWdmPostPoFxRegisterDevice)) {

        fxDevice = m_PkgPnp->GetDevice()->GetHandle();

        status = poxSettings->EvtDeviceWdmPostPoFxRegisterDevice(
                                  fxDevice,
                                  m_PoHandle
                                  );
        if (FALSE == NT_SUCCESS(status)) {

            DoTraceLevelMessage(
                m_PkgPnp->GetDriverGlobals(),
                TRACE_LEVEL_ERROR, TRACINGPNP,
                "WDFDEVICE 0x%p !devobj 0x%p. The client driver has failed the "
                "EvtDeviceWdmPostPoFxRegisterDevice callback with %!STATUS!.",
                m_PkgPnp->GetDevice()->GetHandle(),
                m_PkgPnp->GetDevice()->GetDeviceObject(),
                status);

            if (NULL != poxSettings->EvtDeviceWdmPrePoFxUnregisterDevice) {
                poxSettings->EvtDeviceWdmPrePoFxUnregisterDevice(
                                fxDevice,
                                m_PoHandle
                                );
            }

            PoxUnregisterDevice();
            goto exit;
        }
    }

    m_DevicePowerRequirementMachine->ProcessEvent(DprEventRegisteredWithPox);

exit:
    return status;
}

VOID
FxPoxInterface::UninitializeComponents(
    VOID
    )
{
    PPOX_SETTINGS poxSettings = NULL;

    if (FALSE == m_PkgPnp->m_PowerPolicyMachine.m_Owner->m_IdleSettings.
                                m_TimeoutMgmt.UsingSystemManagedIdleTimeout()) {
        return;
    }

    ASSERT(NULL != m_DevicePowerRequirementMachine);

    poxSettings = GetPowerFrameworkSettings();

    if ((NULL != poxSettings) &&
        (NULL != poxSettings->EvtDeviceWdmPrePoFxUnregisterDevice)) {

        poxSettings->EvtDeviceWdmPrePoFxUnregisterDevice(
                       m_PkgPnp->GetDevice()->GetHandle(),
                       m_PoHandle
                       );
    }

    PoxUnregisterDevice();

    m_DevicePowerRequirementMachine->ProcessEvent(
                                        DprEventUnregisteredWithPox
                                        );
    return;
}

VOID
FxPoxInterface::RequestComponentActive(
    VOID
    )
{
    if (FALSE == m_PkgPnp->m_PowerPolicyMachine.m_Owner->m_IdleSettings.
                                m_TimeoutMgmt.UsingSystemManagedIdleTimeout()) {
        return;
    }

    PoxActivateComponent();
    return;
}

BOOLEAN
FxPoxInterface::DeclareComponentIdle(
    VOID
    )
{
    BOOLEAN canPowerDown;

    if (FALSE == m_PkgPnp->m_PowerPolicyMachine.m_Owner->m_IdleSettings.
                                m_TimeoutMgmt.UsingSystemManagedIdleTimeout()) {
        canPowerDown = TRUE;
    } else {
        PoxIdleComponent();
        canPowerDown = FALSE;
    }

    return canPowerDown;
}

VOID
FxPoxInterface::UpdateIdleTimeoutHint(
    VOID
    )
{
    ULONGLONG idleTimeoutHint;

    if (FALSE == m_PkgPnp->m_PowerPolicyMachine.m_Owner->m_IdleSettings.
                                m_TimeoutMgmt.UsingSystemManagedIdleTimeout()) {
        return;
    }

    if (m_NextIdleTimeoutHint != m_CurrentIdleTimeoutHint) {
        m_CurrentIdleTimeoutHint = m_NextIdleTimeoutHint;

        idleTimeoutHint = ((ULONGLONG) m_CurrentIdleTimeoutHint) * 10 * 1000;
        PoxSetDeviceIdleTimeout(idleTimeoutHint);
    }

    return;
}


NTSTATUS
FxPoxInterface::NotifyDevicePowerDown(
    VOID
    )
{
    KIRQL irql;
    BOOLEAN canPowerOff;

    if (FALSE == m_PkgPnp->m_PowerPolicyMachine.m_Owner->m_IdleSettings.
                                m_TimeoutMgmt.UsingSystemManagedIdleTimeout()) {
        return STATUS_SUCCESS;
    }

    m_DevicePowerRequiredLock.Acquire(&irql);
    if (FALSE == m_DevicePowerRequired) {
        m_DevicePowerRequirementMachine->ProcessEvent(DprEventDeviceGoingToDx);
        canPowerOff = TRUE;
    } else {
        canPowerOff = FALSE;
    }
    m_DevicePowerRequiredLock.Release(irql);

    return canPowerOff ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
}

VOID
FxPoxInterface::DeviceIsPoweredOn(
    VOID
    )
{
    if (FALSE == m_PkgPnp->m_PowerPolicyMachine.m_Owner->m_IdleSettings.
                                m_TimeoutMgmt.UsingSystemManagedIdleTimeout()) {
        return;
    }

    m_DevicePowerRequirementMachine->ProcessEvent(
                                        DprEventDeviceReturnedToD0
                                        );
    return;
}

PPOX_SETTINGS
FxPoxInterface::GetPowerFrameworkSettings(
    VOID
    )
{
    PPOX_SETTINGS poxSettings = NULL;

    if (m_PkgPnp->m_PowerPolicyMachine.m_Owner->
         m_IdleSettings.m_TimeoutMgmt.DriverSpecifiedPowerFrameworkSettings()) {

        poxSettings = m_PkgPnp->m_PowerPolicyMachine.m_Owner->
                       m_IdleSettings.m_TimeoutMgmt.GetPowerFrameworkSettings();

        ASSERT(NULL != poxSettings);
    }

    return poxSettings;
}

VOID
FxPoxInterface::DprProcessEventFromPoxCallback(
    __in FxDevicePwrRequirementEvents Event
    )
{
    KIRQL irql;

    ASSERT(FX_IS_KERNEL_MODE);

    Mx::MxRaiseIrql(DISPATCH_LEVEL, &irql);
    m_DevicePowerRequirementMachine->ProcessEvent(Event);
    Mx::MxLowerIrql(irql);
}

VOID
FxPoxInterface::SimulateDevicePowerRequired(
    VOID
    )
{
    if (FALSE == m_PkgPnp->m_PowerPolicyMachine.m_Owner->m_IdleSettings.
                                m_TimeoutMgmt.UsingSystemManagedIdleTimeout()) {
        return;
    }

    PowerRequiredCallbackWorker(FALSE /* InvokedFromPoxCallback */);
    return;
}

VOID
FxPoxInterface::SimulateDevicePowerNotRequired(
    VOID
    )
{
    if (FALSE == m_PkgPnp->m_PowerPolicyMachine.m_Owner->m_IdleSettings.
                                m_TimeoutMgmt.UsingSystemManagedIdleTimeout()) {
        return;
    }

    PowerNotRequiredCallbackWorker(FALSE /* InvokedFromPoxCallback */);
    return;
}

VOID
FxPoxInterface::PowerRequiredCallbackWorker(
    __in BOOLEAN InvokedFromPoxCallback
    )
{
    KIRQL irql;

    m_DevicePowerRequiredLock.Acquire(&irql);
    m_DevicePowerRequired = TRUE;
    m_DevicePowerRequiredLock.Release(irql);

    if (InvokedFromPoxCallback) {
        DprProcessEventFromPoxCallback(DprEventPoxRequiresPower);
    } else {
        m_DevicePowerRequirementMachine->ProcessEvent(DprEventPoxRequiresPower);
    }
    return;
}

VOID
FxPoxInterface::PowerNotRequiredCallbackWorker(
    __in BOOLEAN InvokedFromPoxCallback
    )
{
    KIRQL irql;

    m_DevicePowerRequiredLock.Acquire(&irql);
    m_DevicePowerRequired = FALSE;
    m_DevicePowerRequiredLock.Release(irql);

    if (InvokedFromPoxCallback) {
        DprProcessEventFromPoxCallback(DprEventPoxDoesNotRequirePower);
    } else {
        m_DevicePowerRequirementMachine->ProcessEvent(
                                            DprEventPoxDoesNotRequirePower
                                            );
    }
    return;
}
