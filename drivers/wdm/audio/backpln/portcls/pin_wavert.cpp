/*
 * COPYRIGHT:       See COPYING in the top level directory
 * PROJECT:         ReactOS Kernel Streaming
 * FILE:            drivers/wdm/audio/backpln/portcls/pin_wavert.cpp
 * PURPOSE:         WaveRT IRP Audio Pin
 * PROGRAMMER:      Johannes Anderwald
 */

#include "private.hpp"

#define NDEBUG
#include <debug.h>

class CPortPinWaveRT : public CUnknownImpl<IPortPinWaveRT>
{
public:
    STDMETHODIMP QueryInterface(REFIID InterfaceId, PVOID* Interface);

    IMP_IPortPinWaveRT;
    CPortPinWaveRT(IUnknown *OuterUnknown) :
        m_Port(NULL),
        m_Filter(NULL),
        m_KsPinDescriptor(NULL),
        m_Miniport(NULL),
        m_Stream(NULL),
        m_PortStream(NULL),
        m_State(KSSTATE_STOP),
        m_Format(NULL),
        m_ConnectDetails(NULL),
        m_MappedBuffer(NULL),
        m_OwnMapping(FALSE),
        m_CommonBuffer(NULL),
        m_CommonBufferSize(0),
        m_CommonBufferOffset(0),
        m_CommonBufferPos(0),
        m_LastHwPos(0),
        m_FrameSize(0),
        m_BlockAlign(4),
        m_IrpQueue(NULL),
        m_Capture(FALSE),
        m_SilenceByte(0),
        m_TotalPackets(0),
        m_CacheType(MmCached),
        m_Mdl(NULL),
        m_Descriptor(NULL),
        m_ResetState(KSRESET_END),
        m_TimerActive(FALSE),
        m_HasPosReg(FALSE)
    {
        RtlZeroMemory(&m_Position, sizeof(m_Position));
        RtlZeroMemory(&m_AllocatorFraming, sizeof(m_AllocatorFraming));
        RtlZeroMemory(&m_PosReg, sizeof(m_PosReg));
    }
    virtual ~CPortPinWaveRT() {}

protected:
    VOID UpdateFormatMetrics(IN PKSDATAFORMAT DataFormat);
    VOID SilenceRingRange(IN ULONG StartOffset, IN ULONG ByteCount);
    VOID PrefillPlaybackBuffer();
    VOID PumpStream();
    NTSTATUS TransitionState(IN KSSTATE NewState);

    friend NTSTATUS NTAPI PinWaveRTState(IN PIRP Irp, IN PKSIDENTIFIER Request, IN OUT PVOID Data);
    friend NTSTATUS NTAPI PinWaveRTDataFormat(IN PIRP Irp, IN PKSIDENTIFIER Request, IN OUT PVOID Data);
    friend NTSTATUS NTAPI PinWaveRTAudioPosition(IN PIRP Irp, IN PKSIDENTIFIER Request, IN OUT PVOID Data);
    friend NTSTATUS NTAPI PinWaveRTAllocatorFraming(IN PIRP Irp, IN PKSIDENTIFIER Request, IN OUT PVOID Data);
    friend NTSTATUS NTAPI PinWaveRTDRMHandler(IN PIRP Irp, IN PKSIDENTIFIER Request, IN OUT PVOID Data);
    friend VOID NTAPI PinWaveRTPumpDpc(IN PKDPC Dpc, IN PVOID DeferredContext, IN PVOID SystemArgument1, IN PVOID SystemArgument2);

    IPortWaveRT *m_Port;
    IPortFilterWaveRT *m_Filter;
    KSPIN_DESCRIPTOR *m_KsPinDescriptor;
    PMINIPORTWAVERT m_Miniport;
    PMINIPORTWAVERTSTREAM m_Stream;
    PPORTWAVERTSTREAM m_PortStream;
    KSSTATE m_State;
    PKSDATAFORMAT m_Format;
    PKSPIN_CONNECT m_ConnectDetails;

    PVOID m_MappedBuffer;
    BOOLEAN m_OwnMapping;
    PVOID m_CommonBuffer;
    ULONG m_CommonBufferSize;
    ULONG m_CommonBufferOffset;
    ULONG m_CommonBufferPos;
    ULONG m_LastHwPos;
    ULONG m_FrameSize;
    ULONG m_BlockAlign;

    IIrpQueue *m_IrpQueue;
    BOOL m_Capture;
    UCHAR m_SilenceByte;
    ULONG m_TotalPackets;

    MEMORY_CACHING_TYPE m_CacheType;
    PMDL m_Mdl;
    KSAUDIO_POSITION m_Position;
    KSALLOCATOR_FRAMING m_AllocatorFraming;
    PSUBDEVICE_DESCRIPTOR m_Descriptor;
    KSPIN_LOCK m_EventListLock;
    LIST_ENTRY m_EventList;
    KSRESET m_ResetState;

    KSPIN_LOCK m_Lock;
    KTIMER m_Timer;
    KDPC m_Dpc;
    BOOLEAN m_TimerActive;
    BOOLEAN m_HasPosReg;
    KSRTAUDIO_HWREGISTER m_PosReg;
};

NTSTATUS NTAPI PinWaveRTState(IN PIRP Irp, IN PKSIDENTIFIER Request, IN OUT PVOID Data);
NTSTATUS NTAPI PinWaveRTDataFormat(IN PIRP Irp, IN PKSIDENTIFIER Request, IN OUT PVOID Data);
NTSTATUS NTAPI PinWaveRTAudioPosition(IN PIRP Irp, IN PKSIDENTIFIER Request, IN OUT PVOID Data);
NTSTATUS NTAPI PinWaveRTAllocatorFraming(IN PIRP Irp, IN PKSIDENTIFIER Request, IN OUT PVOID Data);
NTSTATUS NTAPI PinWaveRTDRMHandler(IN PIRP Irp, IN PKSIDENTIFIER Request, IN OUT PVOID Data);

DEFINE_KSPROPERTY_CONNECTIONSET(PinWaveRTConnectionSet, PinWaveRTState, PinWaveRTDataFormat, PinWaveRTAllocatorFraming);
DEFINE_KSPROPERTY_AUDIOSET(PinWaveRTAudioSet, PinWaveRTAudioPosition);
DEFINE_KSPROPERTY_DRMSET(PinWaveRTDRMSet, PinWaveRTDRMHandler);

KSPROPERTY_SET PinWaveRTPropertySet[] =
{
    {
        &KSPROPSETID_Connection,
        sizeof(PinWaveRTConnectionSet) / sizeof(KSPROPERTY_ITEM),
        (const KSPROPERTY_ITEM*)&PinWaveRTConnectionSet,
        0,
        NULL
    },
    {
        &KSPROPSETID_Audio,
        sizeof(PinWaveRTAudioSet) / sizeof(KSPROPERTY_ITEM),
        (const KSPROPERTY_ITEM*)&PinWaveRTAudioSet,
        0,
        NULL
    },
    {
        &KSPROPSETID_DrmAudioStream,
        sizeof(PinWaveRTDRMSet) / sizeof(KSPROPERTY_ITEM),
        (const KSPROPERTY_ITEM*)&PinWaveRTDRMSet,
        0,
        NULL
    }
};

NTSTATUS
NTAPI
CPortPinWaveRT::QueryInterface(
    IN REFIID refiid,
    OUT PVOID* Output)
{
    if (IsEqualGUIDAligned(refiid, IID_IIrpTarget) ||
        IsEqualGUIDAligned(refiid, IID_IUnknown))
    {
        *Output = PVOID(PUNKNOWN((IIrpTarget*)this));
        PUNKNOWN(*Output)->AddRef();
        return STATUS_SUCCESS;
    }
    return STATUS_UNSUCCESSFUL;
}

static
VOID
FlushMappedBufferCache(
    IN PVOID BaseAddress,
    IN ULONG ByteCount)
{
#if defined(__GNUC__) && (defined(_M_IX86) || defined(_M_AMD64) || defined(__i386__) || defined(__x86_64__))
    ULONG Eax = 1, Ebx = 0, Ecx = 0, Edx = 0;
    ULONG LineSize;
    PUCHAR Ptr;
    PUCHAR End;

    if (!BaseAddress || !ByteCount)
    {
        return;
    }

    __asm__ __volatile__("cpuid"
                         : "=a"(Eax), "=b"(Ebx), "=c"(Ecx), "=d"(Edx)
                         : "a"(Eax));
    if (!(Edx & (1U << 19)))
    {
        KeMemoryBarrier();
        return;
    }

    LineSize = ((Ebx >> 8) & 0xFF) * 8;
    if (LineSize < 16 || LineSize > 256)
    {
        LineSize = 64;
    }

    KeMemoryBarrier();
    Ptr = (PUCHAR)((ULONG_PTR)BaseAddress & ~((ULONG_PTR)LineSize - 1));
    End = (PUCHAR)BaseAddress + ByteCount;
    while (Ptr < End)
    {
        __asm__ __volatile__("clflush (%0)" :: "r"(Ptr) : "memory");
        Ptr += LineSize;
    }
    KeMemoryBarrier();
#else
    UNREFERENCED_PARAMETER(BaseAddress);
    UNREFERENCED_PARAMETER(ByteCount);
    KeMemoryBarrier();
#endif
}

VOID
CPortPinWaveRT::UpdateFormatMetrics(
    IN PKSDATAFORMAT DataFormat)
{
    ULONG FrameSize = 1764;
    ULONG BlockAlign = 4;

    m_SilenceByte = 0;

    if (DataFormat && DataFormat->FormatSize >= sizeof(KSDATAFORMAT_WAVEFORMATEX))
    {
        PKSDATAFORMAT_WAVEFORMATEX WaveFormat = (PKSDATAFORMAT_WAVEFORMATEX)DataFormat;
        if (WaveFormat->WaveFormatEx.nBlockAlign > 0)
        {
            BlockAlign = WaveFormat->WaveFormatEx.nBlockAlign;
        }
        if (WaveFormat->WaveFormatEx.nAvgBytesPerSec > 0)
        {
            FrameSize = WaveFormat->WaveFormatEx.nAvgBytesPerSec / 100;
            if (BlockAlign > 0)
            {
                FrameSize = (FrameSize / BlockAlign) * BlockAlign;
            }
            if (FrameSize < BlockAlign)
            {
                FrameSize = BlockAlign;
            }
        }
        if (WaveFormat->WaveFormatEx.wBitsPerSample == 8)
        {
            m_SilenceByte = 0x80;
        }
    }

    m_BlockAlign = BlockAlign;
    m_FrameSize = FrameSize;
    m_AllocatorFraming.FrameSize = FrameSize;
}

VOID
CPortPinWaveRT::SilenceRingRange(
    IN ULONG StartOffset,
    IN ULONG ByteCount)
{
    ULONG Offset;
    ULONG Remaining;
    ULONG Chunk;

    if (!m_CommonBuffer || !m_CommonBufferSize || !ByteCount)
    {
        return;
    }

    if (ByteCount >= m_CommonBufferSize)
    {
        RtlFillMemory(m_CommonBuffer, m_CommonBufferSize, m_SilenceByte);
        return;
    }

    Offset = StartOffset % m_CommonBufferSize;
    Remaining = ByteCount;
    while (Remaining > 0)
    {
        Chunk = min(Remaining, m_CommonBufferSize - Offset);
        RtlFillMemory((PUCHAR)m_CommonBuffer + Offset, Chunk, m_SilenceByte);
        Offset = (Offset + Chunk) % m_CommonBufferSize;
        Remaining -= Chunk;
    }
}

VOID
CPortPinWaveRT::PrefillPlaybackBuffer()
{
    ULONG TargetLead;
    ULONG ToCopy;
    PUCHAR Src;
    ULONG SrcSize;
    ULONG Chunk;
    ULONG CopyBytes;
    KIRQL OldIrql;

    if (m_Capture || !m_CommonBuffer || !m_CommonBufferSize || !m_IrpQueue)
    {
        return;
    }

    KeAcquireSpinLock(&m_Lock, &OldIrql);

    TargetLead = m_FrameSize * 6;
    if (TargetLead > m_CommonBufferSize / 2)
    {
        TargetLead = m_CommonBufferSize / 2;
    }

    /* Only copy real queued audio; unwritten ring space is already silence. */
    ToCopy = TargetLead;
    while (ToCopy > 0)
    {
        if (!NT_SUCCESS(m_IrpQueue->GetMapping(&Src, &SrcSize)))
        {
            break;
        }
        Chunk = min(ToCopy, m_CommonBufferSize - m_CommonBufferPos);
        CopyBytes = min(Chunk, SrcSize);
        RtlCopyMemory((PUCHAR)m_CommonBuffer + m_CommonBufferPos, Src, CopyBytes);
        m_IrpQueue->UpdateMapping(CopyBytes);

        m_CommonBufferPos = (m_CommonBufferPos + CopyBytes) % m_CommonBufferSize;
        ToCopy -= CopyBytes;
    }

    KeReleaseSpinLock(&m_Lock, OldIrql);
}

VOID
CPortPinWaveRT::PumpStream()
{
    ULONG HwOffset = 0;
    ULONG OldHwPos;
    ULONG OldQueued;
    ULONG Delta;
    ULONG Queued;
    ULONG TargetLead;
    ULONG SafetyLead;
    ULONG ToCopy;
    ULONG Avail;
    ULONG Chunk;
    ULONG CopyBytes;
    PUCHAR Buffer;
    ULONG BufferSize;
    KSAUDIO_POSITION HwPos;

    KeAcquireSpinLockAtDpcLevel(&m_Lock);

    if (m_State != KSSTATE_RUN || m_ResetState != KSRESET_END ||
        !m_Stream || !m_CommonBuffer || !m_CommonBufferSize || !m_IrpQueue)
    {
        KeReleaseSpinLockFromDpcLevel(&m_Lock);
        return;
    }

    if (m_HasPosReg && m_PosReg.Register)
    {
        HwOffset = (*(volatile ULONG *)m_PosReg.Register) % m_CommonBufferSize;
    }
    else
    {
        RtlZeroMemory(&HwPos, sizeof(HwPos));
        if (!NT_SUCCESS(m_Stream->GetPosition(&HwPos)))
        {
            KeReleaseSpinLockFromDpcLevel(&m_Lock);
            return;
        }
        HwOffset = (ULONG)(HwPos.PlayOffset % m_CommonBufferSize);
    }

    /* Keep ring-buffer cursor frame-aligned so PCM sample bytes never shift */
    if (m_BlockAlign > 1)
    {
        HwOffset -= (HwOffset % m_BlockAlign);
    }

    OldHwPos = m_LastHwPos;
    if (HwOffset >= OldHwPos)
    {
        Delta = HwOffset - OldHwPos;
    }
    else
    {
        Delta = (m_CommonBufferSize - OldHwPos) + HwOffset;
    }
    m_LastHwPos = HwOffset;
    m_Position.PlayOffset += Delta;

    if (m_ConnectDetails->Interface.Id == KSINTERFACE_STANDARD_LOOPED_STREAMING &&
        m_Position.WriteOffset)
    {
        m_Position.PlayOffset %= m_Position.WriteOffset;
    }

    if (!m_Capture)
    {
        TargetLead = m_FrameSize * 6;
        if (TargetLead > m_CommonBufferSize / 2)
        {
            TargetLead = m_CommonBufferSize / 2;
        }
        SafetyLead = m_FrameSize;
        if (SafetyLead < 1024)
        {
            SafetyLead = 1024;
        }
        if (SafetyLead > m_CommonBufferSize / 4)
        {
            SafetyLead = m_CommonBufferSize / 4;
        }
        if (m_BlockAlign > 1)
        {
            TargetLead -= (TargetLead % m_BlockAlign);
            SafetyLead -= (SafetyLead % m_BlockAlign);
            if (SafetyLead < m_BlockAlign)
            {
                SafetyLead = m_BlockAlign;
            }
        }

        if (m_CommonBufferPos >= OldHwPos)
        {
            OldQueued = m_CommonBufferPos - OldHwPos;
        }
        else
        {
            OldQueued = (m_CommonBufferSize - OldHwPos) + m_CommonBufferPos;
        }

        /* Clear already-played bytes so DMA can never replay stale audio. */
        if (Delta > 0)
        {
            SilenceRingRange(OldHwPos, Delta);
        }

        if (OldQueued == 0 || Delta >= OldQueued || (OldQueued - Delta) > m_CommonBufferSize / 2)
        {
            /*
             * Hardware reached or overtook our write cursor (or stream had no
             * queued audio yet). Reposition safely ahead of DMA only when real
             * data is available, otherwise keep cursor idle at HwOffset.
             */
            if (NT_SUCCESS(m_IrpQueue->GetMapping(&Buffer, &BufferSize)))
            {
                SilenceRingRange(HwOffset, SafetyLead);
                m_CommonBufferPos = (HwOffset + SafetyLead) % m_CommonBufferSize;
                Queued = SafetyLead;
            }
            else
            {
                m_CommonBufferPos = HwOffset;
                Queued = 0;
            }
        }
        else
        {
            Queued = OldQueued - Delta;
        }

        ToCopy = (Queued < TargetLead) ? (TargetLead - Queued) : 0;
        while (ToCopy > 0)
        {
            if (!NT_SUCCESS(m_IrpQueue->GetMapping(&Buffer, &BufferSize)))
            {
                /*
                 * Do NOT advance m_CommonBufferPos with artificial silence:
                 * ring space beyond m_CommonBufferPos is already zeroed, so
                 * waiting lets the next IRP append seamlessly without a gap.
                 */
                break;
            }

            Chunk = min(ToCopy, m_CommonBufferSize - m_CommonBufferPos);
            CopyBytes = min(Chunk, BufferSize);
            RtlCopyMemory((PUCHAR)m_CommonBuffer + m_CommonBufferPos, Buffer, CopyBytes);
            m_IrpQueue->UpdateMapping(CopyBytes);

            m_CommonBufferPos = (m_CommonBufferPos + CopyBytes) % m_CommonBufferSize;
            ToCopy -= CopyBytes;
        }
    }
    else
    {
        if (HwOffset >= m_CommonBufferPos)
        {
            Avail = HwOffset - m_CommonBufferPos;
        }
        else
        {
            Avail = (m_CommonBufferSize - m_CommonBufferPos) + HwOffset;
        }

        while (Avail > 0)
        {
            Chunk = min(Avail, m_CommonBufferSize - m_CommonBufferPos);
            if (!NT_SUCCESS(m_IrpQueue->GetMapping(&Buffer, &BufferSize)))
            {
                break;
            }

            CopyBytes = min(Chunk, BufferSize);
            RtlCopyMemory(Buffer, (PUCHAR)m_CommonBuffer + m_CommonBufferPos, CopyBytes);
            m_IrpQueue->UpdateMapping(CopyBytes);
            m_CommonBufferPos = (m_CommonBufferPos + CopyBytes) % m_CommonBufferSize;
            Avail -= CopyBytes;
        }
    }

    KeReleaseSpinLockFromDpcLevel(&m_Lock);
}

VOID
NTAPI
PinWaveRTPumpDpc(
    IN PKDPC Dpc,
    IN PVOID DeferredContext,
    IN PVOID SystemArgument1,
    IN PVOID SystemArgument2)
{
    CPortPinWaveRT *Pin = (CPortPinWaveRT *)DeferredContext;
    if (Pin)
    {
        Pin->PumpStream();
    }
}

NTSTATUS
CPortPinWaveRT::TransitionState(
    IN KSSTATE NewState)
{
    NTSTATUS Status = STATUS_SUCCESS;
    KSSTATE CurState = m_State;
    LARGE_INTEGER DueTime;

    if (!m_Stream)
    {
        return STATUS_UNSUCCESSFUL;
    }

    if (CurState == NewState)
    {
        return STATUS_SUCCESS;
    }

    if (CurState == KSSTATE_RUN && NewState != KSSTATE_RUN)
    {
        if (m_TimerActive)
        {
            KeCancelTimer(&m_Timer);
            KeFlushQueuedDpcs();
            m_TimerActive = FALSE;
        }
    }

    while (CurState < NewState)
    {
        KSSTATE Next = (KSSTATE)((ULONG)CurState + 1);
        if (Next == KSSTATE_RUN)
        {
            PrefillPlaybackBuffer();
        }
        Status = m_Stream->SetState(Next);
        if (!NT_SUCCESS(Status))
        {
            return Status;
        }
        CurState = Next;
        m_State = CurState;
    }

    while (CurState > NewState)
    {
        KSSTATE Next = (KSSTATE)((ULONG)CurState - 1);
        Status = m_Stream->SetState(Next);
        if (!NT_SUCCESS(Status))
        {
            return Status;
        }
        CurState = Next;
        m_State = CurState;
    }

    if (NewState == KSSTATE_RUN)
    {
        DueTime.QuadPart = -5 * 10000LL;
        m_TimerActive = TRUE;
        KeSetTimerEx(&m_Timer, DueTime, 5, &m_Dpc);
    }
    else if (NewState == KSSTATE_STOP)
    {
        if (m_CommonBuffer && m_CommonBufferSize)
        {
            RtlFillMemory(m_CommonBuffer, m_CommonBufferSize, m_SilenceByte);
        }
        if (m_IrpQueue)
        {
            m_IrpQueue->CancelBuffers();
        }
        m_Position.PlayOffset = 0;
        m_Position.WriteOffset = 0;
        m_CommonBufferPos = 0;
        m_LastHwPos = 0;
    }

    return STATUS_SUCCESS;
}

NTSTATUS
NTAPI
PinWaveRTDRMHandler(
    IN PIRP Irp,
    IN PKSIDENTIFIER Request,
    IN OUT PVOID Data)
{
    return STATUS_SUCCESS;
}

NTSTATUS
NTAPI
PinWaveRTAllocatorFraming(
    IN PIRP Irp,
    IN PKSIDENTIFIER Request,
    IN OUT PVOID Data)
{
    CPortPinWaveRT *Pin;
    PSUBDEVICE_DESCRIPTOR Descriptor;

    Descriptor = (PSUBDEVICE_DESCRIPTOR)KSPROPERTY_ITEM_IRP_STORAGE(Irp);
    PC_ASSERT(Descriptor);
    PC_ASSERT(Descriptor->PortPin);

    Pin = (CPortPinWaveRT*)Descriptor->PortPin;

    if (Request->Flags & KSPROPERTY_TYPE_GET)
    {
        RtlMoveMemory(Data, &Pin->m_AllocatorFraming, sizeof(KSALLOCATOR_FRAMING));
        Irp->IoStatus.Information = sizeof(KSALLOCATOR_FRAMING);
        return STATUS_SUCCESS;
    }

    return STATUS_NOT_SUPPORTED;
}

NTSTATUS
NTAPI
PinWaveRTAudioPosition(
    IN PIRP Irp,
    IN PKSIDENTIFIER Request,
    IN OUT PVOID Data)
{
    CPortPinWaveRT *Pin;
    PSUBDEVICE_DESCRIPTOR Descriptor;
    PKSAUDIO_POSITION Position;

    Descriptor = (PSUBDEVICE_DESCRIPTOR)KSPROPERTY_ITEM_IRP_STORAGE(Irp);
    PC_ASSERT(Descriptor);
    PC_ASSERT(Descriptor->PortPin);

    Pin = (CPortPinWaveRT*)Descriptor->PortPin;

    if (Request->Flags & KSPROPERTY_TYPE_GET)
    {
        Position = (PKSAUDIO_POSITION)Data;
        if (Pin->m_ConnectDetails->Interface.Id == KSINTERFACE_STANDARD_LOOPED_STREAMING)
        {
            Position->PlayOffset = Pin->m_Position.PlayOffset;
            Position->WriteOffset = (ULONGLONG)Pin->m_IrpQueue->GetCurrentIrpOffset();
        }
        else
        {
            RtlMoveMemory(Data, &Pin->m_Position, sizeof(KSAUDIO_POSITION));
        }

        Irp->IoStatus.Information = sizeof(KSAUDIO_POSITION);
        return STATUS_SUCCESS;
    }

    return STATUS_NOT_SUPPORTED;
}

NTSTATUS
NTAPI
PinWaveRTState(
    IN PIRP Irp,
    IN PKSIDENTIFIER Request,
    IN OUT PVOID Data)
{
    NTSTATUS Status;
    CPortPinWaveRT *Pin;
    PSUBDEVICE_DESCRIPTOR Descriptor;
    PKSSTATE State = (PKSSTATE)Data;

    Descriptor = (PSUBDEVICE_DESCRIPTOR)KSPROPERTY_ITEM_IRP_STORAGE(Irp);
    PC_ASSERT(Descriptor);
    PC_ASSERT(Descriptor->PortPin);

    Pin = (CPortPinWaveRT*)Descriptor->PortPin;

    if (Request->Flags & KSPROPERTY_TYPE_SET)
    {
        Status = Pin->TransitionState(*State);
        if (NT_SUCCESS(Status))
        {
            Irp->IoStatus.Information = sizeof(KSSTATE);
        }
        return Status;
    }
    else if (Request->Flags & KSPROPERTY_TYPE_GET)
    {
        *State = Pin->m_State;
        Irp->IoStatus.Information = sizeof(KSSTATE);
        return STATUS_SUCCESS;
    }

    return STATUS_NOT_SUPPORTED;
}

NTSTATUS
NTAPI
PinWaveRTDataFormat(
    IN PIRP Irp,
    IN PKSIDENTIFIER Request,
    IN OUT PVOID Data)
{
    NTSTATUS Status = STATUS_UNSUCCESSFUL;
    CPortPinWaveRT *Pin;
    PSUBDEVICE_DESCRIPTOR Descriptor;
    PIO_STACK_LOCATION IoStack;

    IoStack = IoGetCurrentIrpStackLocation(Irp);
    Descriptor = (PSUBDEVICE_DESCRIPTOR)KSPROPERTY_ITEM_IRP_STORAGE(Irp);
    PC_ASSERT(Descriptor);
    PC_ASSERT(Descriptor->PortPin);

    Pin = (CPortPinWaveRT*)Descriptor->PortPin;

    if (Request->Flags & KSPROPERTY_TYPE_SET)
    {
        PKSDATAFORMAT NewDataFormat;
        PKSDATAFORMAT DataFormat = (PKSDATAFORMAT)Irp->UserBuffer;
        ULONG Size = min(Pin->m_Format->FormatSize, DataFormat->FormatSize);

        if (DataFormat->FormatSize == Pin->m_Format->FormatSize &&
            RtlCompareMemory(DataFormat, Pin->m_Format, Size) == Size)
        {
            Irp->IoStatus.Information = DataFormat->FormatSize;
            return STATUS_SUCCESS;
        }

        NewDataFormat = (PKSDATAFORMAT)AllocateItem(NonPagedPool, DataFormat->FormatSize, TAG_PORTCLASS);
        if (!NewDataFormat)
        {
            return STATUS_NO_MEMORY;
        }

        RtlMoveMemory(NewDataFormat, DataFormat, DataFormat->FormatSize);

        Status = Pin->m_Stream->SetFormat(NewDataFormat);
        if (NT_SUCCESS(Status))
        {
            FreeItem(Pin->m_Format, TAG_PORTCLASS);
            Pin->m_Format = NewDataFormat;
            Pin->UpdateFormatMetrics(NewDataFormat);
            Irp->IoStatus.Information = NewDataFormat->FormatSize;
        }
        else
        {
            FreeItem(NewDataFormat, TAG_PORTCLASS);
        }

        return Status;
    }
    else if (Request->Flags & KSPROPERTY_TYPE_GET)
    {
        if (!Pin->m_Format)
        {
            return STATUS_UNSUCCESSFUL;
        }

        if (Pin->m_Format->FormatSize > IoStack->Parameters.DeviceIoControl.OutputBufferLength)
        {
            Irp->IoStatus.Information = Pin->m_Format->FormatSize;
            return STATUS_MORE_ENTRIES;
        }

        RtlMoveMemory(Data, Pin->m_Format, Pin->m_Format->FormatSize);
        Irp->IoStatus.Information = Pin->m_Format->FormatSize;
        return STATUS_SUCCESS;
    }

    return STATUS_NOT_SUPPORTED;
}

NTSTATUS
NTAPI
CPortPinWaveRT::NewIrpTarget(
    OUT struct IIrpTarget **OutTarget,
    IN PCWSTR Name,
    IN PUNKNOWN Unknown,
    IN POOL_TYPE PoolType,
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp,
    IN KSOBJECT_CREATE *CreateObject)
{
    UNIMPLEMENTED;
    return STATUS_UNSUCCESSFUL;
}

NTSTATUS
NTAPI
CPortPinWaveRT::DeviceIoControl(
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp)
{
    PIO_STACK_LOCATION IoStack;
    NTSTATUS Status = STATUS_NOT_SUPPORTED;
    ULONG Data = 0;
    KSRESET ResetValue;

    IoStack = IoGetCurrentIrpStackLocation(Irp);

    if (IoStack->Parameters.DeviceIoControl.IoControlCode == IOCTL_KS_PROPERTY)
    {
        Status = PcHandlePropertyWithTable(Irp,
                                           m_Descriptor->FilterPropertySetCount,
                                           m_Descriptor->FilterPropertySet,
                                           m_Descriptor);
    }
    else if (IoStack->Parameters.DeviceIoControl.IoControlCode == IOCTL_KS_ENABLE_EVENT)
    {
        Status = PcHandleEnableEventWithTable(Irp, m_Descriptor);
    }
    else if (IoStack->Parameters.DeviceIoControl.IoControlCode == IOCTL_KS_DISABLE_EVENT)
    {
        Status = PcHandleDisableEventWithTable(Irp, m_Descriptor);
    }
    else if (IoStack->Parameters.DeviceIoControl.IoControlCode == IOCTL_KS_RESET_STATE)
    {
        Status = KsAcquireResetValue(Irp, &ResetValue);
        if (NT_SUCCESS(Status))
        {
            if (ResetValue == KSRESET_BEGIN)
            {
                m_ResetState = KSRESET_BEGIN;
                m_IrpQueue->CancelBuffers();
            }
            else if (ResetValue == KSRESET_END)
            {
                m_ResetState = KSRESET_END;
            }
        }
    }
    else if (IoStack->Parameters.DeviceIoControl.IoControlCode == IOCTL_KS_WRITE_STREAM ||
             IoStack->Parameters.DeviceIoControl.IoControlCode == IOCTL_KS_READ_STREAM)
    {
        InterlockedIncrement((PLONG)&m_TotalPackets);

        if (m_ResetState == KSRESET_END)
        {
            Status = m_IrpQueue->AddMapping(Irp, &Data);
            if (NT_SUCCESS(Status))
            {
                m_Position.WriteOffset += Data;
                if (m_State == KSSTATE_RUN && !m_Capture)
                {
                    KeInsertQueueDpc(&m_Dpc, NULL, NULL);
                }
                Status = STATUS_PENDING;
            }
        }
        else
        {
            Status = STATUS_DEVICE_NOT_READY;
        }
    }
    else
    {
        return KsDefaultDeviceIoCompletion(DeviceObject, Irp);
    }

    if (Status != STATUS_PENDING)
    {
        Irp->IoStatus.Status = Status;
        IoCompleteRequest(Irp, IO_NO_INCREMENT);
    }

    return Status;
}

NTSTATUS
NTAPI
CPortPinWaveRT::Read(
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp)
{
    return KsDispatchInvalidDeviceRequest(DeviceObject, Irp);
}

NTSTATUS
NTAPI
CPortPinWaveRT::Write(
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp)
{
    return KsDispatchInvalidDeviceRequest(DeviceObject, Irp);
}

NTSTATUS
NTAPI
CPortPinWaveRT::Flush(
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp)
{
    return KsDispatchInvalidDeviceRequest(DeviceObject, Irp);
}

NTSTATUS
NTAPI
CPortPinWaveRT::Close(
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp)
{
    PC_ASSERT_IRQL(PASSIVE_LEVEL);

    if (m_TimerActive)
    {
        KeCancelTimer(&m_Timer);
        KeFlushQueuedDpcs();
        m_TimerActive = FALSE;
    }

    if (m_Stream)
    {
        if (m_State != KSSTATE_STOP)
        {
            TransitionState(KSSTATE_STOP);
        }
    }

    if (m_IrpQueue)
    {
        m_IrpQueue->CancelBuffers();
        m_IrpQueue->Release();
        m_IrpQueue = NULL;
    }

    if (m_Stream)
    {
        if (m_Mdl)
        {
            if (m_OwnMapping && m_MappedBuffer)
            {
                MmUnmapLockedPages(m_MappedBuffer, m_Mdl);
                m_OwnMapping = FALSE;
                m_MappedBuffer = NULL;
            }
            m_Stream->FreeAudioBuffer(m_Mdl, m_CommonBufferSize);
            m_Mdl = NULL;
            m_CommonBuffer = NULL;
            m_CommonBufferSize = 0;
        }

        m_Stream->Release();
        m_Stream = NULL;
    }

    if (m_PortStream)
    {
        m_PortStream->Release();
        m_PortStream = NULL;
    }

    if (m_Format)
    {
        FreeItem(m_Format, TAG_PORTCLASS);
        m_Format = NULL;
    }

    if (m_Filter)
    {
        m_Filter->FreePin((PPORTPINWAVERT)this);
        m_Filter->Release();
        m_Filter = NULL;
    }

    if (m_Port)
    {
        m_Port->Release();
        m_Port = NULL;
    }

    Irp->IoStatus.Information = 0;
    Irp->IoStatus.Status = STATUS_SUCCESS;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);

    delete this;

    return STATUS_SUCCESS;
}

NTSTATUS
NTAPI
CPortPinWaveRT::QuerySecurity(
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp)
{
    return KsDispatchInvalidDeviceRequest(DeviceObject, Irp);
}

NTSTATUS
NTAPI
CPortPinWaveRT::SetSecurity(
    IN PDEVICE_OBJECT DeviceObject,
    IN PIRP Irp)
{
    return KsDispatchInvalidDeviceRequest(DeviceObject, Irp);
}

BOOLEAN
NTAPI
CPortPinWaveRT::FastDeviceIoControl(
    IN PFILE_OBJECT FileObject,
    IN BOOLEAN Wait,
    IN PVOID InputBuffer,
    IN ULONG InputBufferLength,
    OUT PVOID OutputBuffer,
    IN ULONG OutputBufferLength,
    IN ULONG IoControlCode,
    OUT PIO_STATUS_BLOCK StatusBlock,
    IN PDEVICE_OBJECT DeviceObject)
{
    return KsDispatchFastIoDeviceControlFailure(FileObject, Wait, InputBuffer, InputBufferLength, OutputBuffer, OutputBufferLength, IoControlCode, StatusBlock, DeviceObject);
}

BOOLEAN
NTAPI
CPortPinWaveRT::FastRead(
    IN PFILE_OBJECT FileObject,
    IN PLARGE_INTEGER FileOffset,
    IN ULONG Length,
    IN BOOLEAN Wait,
    IN ULONG LockKey,
    IN PVOID Buffer,
    OUT PIO_STATUS_BLOCK StatusBlock,
    IN PDEVICE_OBJECT DeviceObject)
{
    return KsDispatchFastReadFailure(FileObject, FileOffset, Length, Wait, LockKey, Buffer, StatusBlock, DeviceObject);
}

BOOLEAN
NTAPI
CPortPinWaveRT::FastWrite(
    IN PFILE_OBJECT FileObject,
    IN PLARGE_INTEGER FileOffset,
    IN ULONG Length,
    IN BOOLEAN Wait,
    IN ULONG LockKey,
    IN PVOID Buffer,
    OUT PIO_STATUS_BLOCK StatusBlock,
    IN PDEVICE_OBJECT DeviceObject)
{
    return KsDispatchFastReadFailure(FileObject, FileOffset, Length, Wait, LockKey, Buffer, StatusBlock, DeviceObject);
}

NTSTATUS
NTAPI
CPortPinWaveRT::Init(
    IN PPORTWAVERT Port,
    IN PPORTFILTERWAVERT Filter,
    IN KSPIN_CONNECT * ConnectDetails,
    IN KSPIN_DESCRIPTOR * KsPinDescriptor,
    IN PDEVICE_OBJECT DeviceObject)
{
    NTSTATUS Status;
    PKSDATAFORMAT DataFormat;
    BOOLEAN Capture;
    KSRTAUDIO_HWLATENCY Latency;
    ISubdevice *Subdevice = NULL;
    PSUBDEVICE_DESCRIPTOR SubDeviceDescriptor = NULL;
    ULONG RequestedSize;
    PVOID MappedBuffer;

    m_KsPinDescriptor = KsPinDescriptor;
    m_ConnectDetails = ConnectDetails;
    m_Miniport = GetWaveRTMiniport(Port);

    DataFormat = (PKSDATAFORMAT)(ConnectDetails + 1);

    if (KsPinDescriptor->Communication == KSPIN_COMMUNICATION_SINK &&
        KsPinDescriptor->DataFlow == KSPIN_DATAFLOW_IN)
    {
        Capture = FALSE;
    }
    else if (KsPinDescriptor->Communication == KSPIN_COMMUNICATION_SINK &&
             KsPinDescriptor->DataFlow == KSPIN_DATAFLOW_OUT)
    {
        Capture = TRUE;
    }
    else
    {
        return STATUS_INVALID_PARAMETER;
    }

    m_Capture = Capture;

    m_Format = (PKSDATAFORMAT)AllocateItem(NonPagedPool, DataFormat->FormatSize, TAG_PORTCLASS);
    if (!m_Format)
    {
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlMoveMemory(m_Format, DataFormat, DataFormat->FormatSize);

    UpdateFormatMetrics(m_Format);

    Status = NewIrpQueue(&m_IrpQueue);
    if (!NT_SUCCESS(Status))
    {
        goto cleanup;
    }

    Status = m_IrpQueue->Init(ConnectDetails, KsPinDescriptor, m_FrameSize, 0, FALSE);
    if (!NT_SUCCESS(Status))
    {
        goto cleanup;
    }

    Status = NewPortWaveRTStream(&m_PortStream);
    if (!NT_SUCCESS(Status))
    {
        goto cleanup;
    }

    Status = m_Miniport->NewStream(&m_Stream, m_PortStream, ConnectDetails->PinId, Capture, m_Format);
    if (!NT_SUCCESS(Status))
    {
        goto cleanup;
    }

    Status = Port->QueryInterface(IID_ISubdevice, (PVOID*)&Subdevice);
    if (!NT_SUCCESS(Status))
    {
        goto cleanup;
    }

    Status = Subdevice->GetDescriptor(&SubDeviceDescriptor);
    if (!NT_SUCCESS(Status))
    {
        Subdevice->Release();
        goto cleanup;
    }

    InitializeListHead(&m_EventList);
    KeInitializeSpinLock(&m_EventListLock);

    Status = PcCreateSubdeviceDescriptor(&m_Descriptor,
                                         SubDeviceDescriptor->InterfaceCount,
                                         SubDeviceDescriptor->Interfaces,
                                         0,
                                         NULL,
                                         sizeof(PinWaveRTPropertySet) / sizeof(KSPROPERTY_SET),
                                         PinWaveRTPropertySet,
                                         0,
                                         0,
                                         0,
                                         NULL,
                                         0,
                                         NULL,
                                         SubDeviceDescriptor->DeviceDescriptor);
    Subdevice->Release();
    if (!NT_SUCCESS(Status))
    {
        goto cleanup;
    }

    m_Descriptor->UnknownStream = (PUNKNOWN)m_Stream;
    m_Descriptor->UnknownMiniport = SubDeviceDescriptor->UnknownMiniport;
    m_Descriptor->PortPin = (PVOID)this;
    m_Descriptor->EventList = &m_EventList;
    m_Descriptor->EventListLock = &m_EventListLock;

    m_Stream->GetHWLatency(&Latency);

    RequestedSize = m_FrameSize * 32;
    if (RequestedSize < 65536)
    {
        RequestedSize = 65536;
    }
    else if (RequestedSize > 131072)
    {
        RequestedSize = 131072;
    }
    RequestedSize = (RequestedSize + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);

    Status = m_Stream->AllocateAudioBuffer(RequestedSize, &m_Mdl, &m_CommonBufferSize, &m_CommonBufferOffset, &m_CacheType);
    if (!NT_SUCCESS(Status) || !m_Mdl || !m_CommonBufferSize)
    {
        if (NT_SUCCESS(Status))
        {
            Status = STATUS_INSUFFICIENT_RESOURCES;
        }
        goto cleanup;
    }

    if (m_Mdl->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL))
    {
        MappedBuffer = m_Mdl->MappedSystemVa;
        m_OwnMapping = FALSE;
    }
    else
    {
        MappedBuffer = MmMapLockedPagesSpecifyCache(m_Mdl, KernelMode, m_CacheType, NULL, FALSE, NormalPagePriority);
        m_OwnMapping = (MappedBuffer != NULL);
    }

    if (!MappedBuffer)
    {
        m_Stream->FreeAudioBuffer(m_Mdl, m_CommonBufferSize);
        m_Mdl = NULL;
        Status = STATUS_INSUFFICIENT_RESOURCES;
        goto cleanup;
    }

    m_MappedBuffer = MappedBuffer;
    m_CommonBuffer = (PUCHAR)MappedBuffer + m_CommonBufferOffset;
    if (m_OwnMapping && m_CacheType != MmCached)
    {
        /* Evict any stale WB cache lines from all cores before UC/WC writes */
        FlushMappedBufferCache(m_CommonBuffer, m_CommonBufferSize);
    }
    RtlFillMemory(m_CommonBuffer, m_CommonBufferSize, m_SilenceByte);

    if (NT_SUCCESS(m_Stream->GetPositionRegister(&m_PosReg)) &&
        m_PosReg.Register != NULL &&
        m_PosReg.Width == 32)
    {
        m_HasPosReg = TRUE;
    }

    if (m_Format && m_Format->FormatSize >= sizeof(KSDATAFORMAT_WAVEFORMATEX))
    {
        PKSDATAFORMAT_WAVEFORMATEX Wf = (PKSDATAFORMAT_WAVEFORMATEX)m_Format;
        DPRINT1("WaveRT Pin Init: %luHz %ubit %uch align=%lu buf=%lu off=%lu cache=%d posreg=%p(%u)\n",
                Wf->WaveFormatEx.nSamplesPerSec,
                Wf->WaveFormatEx.wBitsPerSample,
                Wf->WaveFormatEx.nChannels,
                m_BlockAlign,
                m_CommonBufferSize,
                m_CommonBufferOffset,
                (int)m_CacheType,
                m_HasPosReg ? m_PosReg.Register : NULL,
                m_HasPosReg ? m_PosReg.Width : 0);
    }

    m_AllocatorFraming.RequirementsFlags = KSALLOCATOR_REQUIREMENTF_SYSTEM_MEMORY | KSALLOCATOR_REQUIREMENTF_PREFERENCES_ONLY;
    m_AllocatorFraming.PoolType = NonPagedPool;
    m_AllocatorFraming.Frames = 8;
    m_AllocatorFraming.FileAlignment = FILE_64_BYTE_ALIGNMENT;
    m_AllocatorFraming.Reserved = 0;
    m_AllocatorFraming.FrameSize = m_FrameSize;

    KeInitializeSpinLock(&m_Lock);
    KeInitializeTimer(&m_Timer);
    KeInitializeDpc(&m_Dpc, PinWaveRTPumpDpc, this);

    m_ResetState = KSRESET_END;
    m_State = KSSTATE_STOP;
    m_CommonBufferPos = 0;
    m_LastHwPos = 0;

    Port->AddRef();
    Filter->AddRef();
    m_Port = Port;
    m_Filter = Filter;

    return STATUS_SUCCESS;

cleanup:
    if (m_Stream)
    {
        if (m_Mdl)
        {
            if (m_OwnMapping && m_MappedBuffer)
            {
                MmUnmapLockedPages(m_MappedBuffer, m_Mdl);
                m_OwnMapping = FALSE;
                m_MappedBuffer = NULL;
            }
            m_Stream->FreeAudioBuffer(m_Mdl, m_CommonBufferSize);
            m_Mdl = NULL;
        }
        m_Stream->Release();
        m_Stream = NULL;
    }

    if (m_PortStream)
    {
        m_PortStream->Release();
        m_PortStream = NULL;
    }

    if (m_IrpQueue)
    {
        m_IrpQueue->Release();
        m_IrpQueue = NULL;
    }

    if (m_Format)
    {
        FreeItem(m_Format, TAG_PORTCLASS);
        m_Format = NULL;
    }

    return Status;
}

NTSTATUS
NewPortPinWaveRT(
    OUT IPortPinWaveRT ** OutPin)
{
    CPortPinWaveRT * This;

    This = new(NonPagedPool, TAG_PORTCLASS) CPortPinWaveRT(NULL);
    if (!This)
        return STATUS_INSUFFICIENT_RESOURCES;

    This->AddRef();

    *OutPin = (PPORTPINWAVERT)This;

    return STATUS_SUCCESS;
}
