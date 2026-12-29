/*
 * COPYRIGHT:        See COPYING in the top level directory
 * PROJECT:          ReactOS kernel
 * FILE:             drivers/net/afd/afd/listen.c
 * PURPOSE:          Ancillary functions driver
 * PROGRAMMER:       Art Yerkes (ayerkes@speakeasy.net)
 * UPDATE HISTORY:
 * 20040708 Created
 */

#include "afd.h"

static NTSTATUS SatisfyAccept( PAFD_DEVICE_EXTENSION DeviceExt,
                               PIRP Irp,
                               PFILE_OBJECT NewFileObject,
                               PAFD_TDI_OBJECT_QELT Qelt ) {
    PAFD_FCB FCB = NewFileObject->FsContext;
    NTSTATUS Status;

    UNREFERENCED_PARAMETER(DeviceExt);

    if( !SocketAcquireStateLock( FCB ) )
        return LostSocket( Irp );

    /* Transfer the connection to the new socket, launch the opening read */
    AFD_DbgPrint(MID_TRACE,("Completing a real accept (FCB %p)\n", FCB));

    FCB->Connection = Qelt->Object;

    if (FCB->RemoteAddress)
    {
        ExFreePoolWithTag(FCB->RemoteAddress, TAG_AFD_TRANSPORT_ADDRESS);
    }

    FCB->RemoteAddress =
        TaCopyTransportAddress( Qelt->ConnInfo->RemoteAddress );

    if( !FCB->RemoteAddress )
        Status = STATUS_NO_MEMORY;
    else
        Status = MakeSocketIntoConnection( FCB );

    if (NT_SUCCESS(Status))
        Status = TdiBuildConnectionInfo(&FCB->ConnectCallInfo, FCB->RemoteAddress);

    if (NT_SUCCESS(Status))
        Status = TdiBuildConnectionInfo(&FCB->ConnectReturnInfo, FCB->RemoteAddress);

    return UnlockAndMaybeComplete( FCB, Status, Irp, 0 );
}

static NTSTATUS SatisfyPreAccept( PIRP Irp, PAFD_TDI_OBJECT_QELT Qelt ) {
    PAFD_RECEIVED_ACCEPT_DATA ListenReceive =
        (PAFD_RECEIVED_ACCEPT_DATA)Irp->AssociatedIrp.SystemBuffer;
    PTA_IP_ADDRESS IPAddr;

    ListenReceive->SequenceNumber = Qelt->Seq;

    AFD_DbgPrint(MID_TRACE,("Giving SEQ %u to userland\n", Qelt->Seq));
    AFD_DbgPrint(MID_TRACE,("Socket Address (K) %p (U) %p\n",
                            &ListenReceive->Address,
                            Qelt->ConnInfo->RemoteAddress));

    TaCopyTransportAddressInPlace( &ListenReceive->Address,
                                   Qelt->ConnInfo->RemoteAddress );

    IPAddr = (PTA_IP_ADDRESS)&ListenReceive->Address;

    AFD_DbgPrint(MID_TRACE,("IPAddr->TAAddressCount %d\n",
                            IPAddr->TAAddressCount));
    AFD_DbgPrint(MID_TRACE,("IPAddr->Address[0].AddressType %u\n",
                            IPAddr->Address[0].AddressType));
    AFD_DbgPrint(MID_TRACE,("IPAddr->Address[0].AddressLength %u\n",
                            IPAddr->Address[0].AddressLength));
    AFD_DbgPrint(MID_TRACE,("IPAddr->Address[0].Address[0].sin_port %x\n",
                            IPAddr->Address[0].Address[0].sin_port));
    AFD_DbgPrint(MID_TRACE,("IPAddr->Address[0].Address[0].sin_addr %x\n",
                            IPAddr->Address[0].Address[0].in_addr));

    if( Irp->MdlAddress ) UnlockRequest( Irp, IoGetCurrentIrpStackLocation( Irp ) );

    Irp->IoStatus.Information = ((PCHAR)&IPAddr[1]) - ((PCHAR)ListenReceive);
    Irp->IoStatus.Status = STATUS_SUCCESS;
    (void)IoSetCancelRoutine(Irp, NULL);
    IoCompleteRequest( Irp, IO_NETWORK_INCREMENT );
    return STATUS_SUCCESS;
}

typedef struct _AFD_SUPER_ACCEPT_CONTEXT
{
    PFILE_OBJECT AcceptFileObject;
    PMDL Mdl;
    ULONG ReceiveDataLength;
    ULONG LocalAddressLength;
    ULONG RemoteAddressLength;
} AFD_SUPER_ACCEPT_CONTEXT, *PAFD_SUPER_ACCEPT_CONTEXT;

#define AFD_SUPER_ACCEPT_MAX_LENGTH 0x10000

static BOOLEAN IsSuperAcceptIrp( PIRP Irp ) {
    PIO_STACK_LOCATION IrpSp = IoGetCurrentIrpStackLocation( Irp );

    return IrpSp->MajorFunction == IRP_MJ_DEVICE_CONTROL &&
           IrpSp->Parameters.DeviceIoControl.IoControlCode == IOCTL_AFD_SUPER_ACCEPT;
}

VOID AfdSuperAcceptRelease( PIRP Irp ) {
    PAFD_SUPER_ACCEPT_CONTEXT Context = Irp->Tail.Overlay.DriverContext[2];

    if( !Context ) return;

    Irp->Tail.Overlay.DriverContext[2] = NULL;

    if( Context->Mdl ) {
        MmUnlockPages( Context->Mdl );
        IoFreeMdl( Context->Mdl );
    }

    if( Context->AcceptFileObject )
        ObDereferenceObject( Context->AcceptFileObject );

    ExFreePoolWithTag( Context, TAG_AFD_SUPER_ACCEPT );
}

VOID AfdFreeQueuedConnection( PAFD_TDI_OBJECT_QELT Qelt, BOOLEAN CloseConnection ) {
    if( CloseConnection ) {
        TdiDisassociateAddressFile( Qelt->Object.Object );
        ObDereferenceObject( Qelt->Object.Object );
        ZwClose( Qelt->Object.Handle );
    }
    if( Qelt->ConnInfo )
        ExFreePoolWithTag( Qelt->ConnInfo, TAG_AFD_TDI_CONNECTION_INFORMATION );
    ExFreePoolWithTag( Qelt, TAG_AFD_ACCEPT_QUEUE );
}

static VOID WriteAcceptAddress( PCHAR Destination, ULONG Space,
                                PTRANSPORT_ADDRESS Address ) {
    INT Length = 0;

    if( Space < sizeof(INT) ) return;

    RtlZeroMemory( Destination, Space );

    if( Address && Address->TAAddressCount >= 1 ) {
        Length = sizeof(USHORT) + Address->Address[0].AddressLength;
        if( (ULONG)Length > Space - sizeof(INT) )
            Length = Space - sizeof(INT);
        RtlCopyMemory( Destination + sizeof(INT),
                       &Address->Address[0].AddressType,
                       Length );
    }

    RtlCopyMemory( Destination, &Length, sizeof(INT) );
}

/* The address of the connection: the listening socket may be bound to any
 * address and to a port that the transport chose */
static NTSTATUS WriteLocalAcceptAddress( PCHAR Destination, ULONG Space,
                                         PFILE_OBJECT Connection ) {
    ULONG InfoLength = FIELD_OFFSET( TDI_ADDRESS_INFO, Address.Address[0].Address ) +
                       sizeof(TDI_ADDRESS_IP6);
    PTDI_ADDRESS_INFO AddressInfo;
    NTSTATUS Status;
    PMDL Mdl;

    AddressInfo = ExAllocatePoolWithTag( NonPagedPool, InfoLength,
                                         TAG_AFD_TRANSPORT_ADDRESS );
    if( !AddressInfo ) return STATUS_NO_MEMORY;

    Mdl = IoAllocateMdl( AddressInfo, InfoLength, FALSE, FALSE, NULL );
    if( !Mdl ) {
        ExFreePoolWithTag( AddressInfo, TAG_AFD_TRANSPORT_ADDRESS );
        return STATUS_NO_MEMORY;
    }

    Status = STATUS_SUCCESS;
    _SEH2_TRY {
        MmProbeAndLockPages( Mdl, KernelMode, IoModifyAccess );
    } _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER) {
        Status = _SEH2_GetExceptionCode();
    } _SEH2_END;

    /* The end of the IRP unlocks and frees the MDL */
    if( NT_SUCCESS(Status) )
        Status = TdiQueryInformation( Connection, TDI_QUERY_ADDRESS_INFO, Mdl );
    else
        IoFreeMdl( Mdl );

    if( NT_SUCCESS(Status) )
        WriteAcceptAddress( Destination, Space, &AddressInfo->Address );

    ExFreePoolWithTag( AddressInfo, TAG_AFD_TRANSPORT_ADDRESS );
    return Status;
}

static NTSTATUS SatisfySuperAccept( PAFD_FCB FCB, PIRP Irp,
                                    PAFD_TDI_OBJECT_QELT Qelt ) {
    PAFD_SUPER_ACCEPT_CONTEXT Context = Irp->Tail.Overlay.DriverContext[2];
    PAFD_FCB NewFCB = Context->AcceptFileObject->FsContext;
    NTSTATUS Status;
    PCHAR Buffer;

    RemoveEntryList( &Qelt->ListEntry );

    if( !SocketAcquireStateLock( NewFCB ) ) {
        Status = STATUS_FILE_CLOSED;
    } else {
        NewFCB->Connection = Qelt->Object;

        if( NewFCB->RemoteAddress )
            ExFreePoolWithTag( NewFCB->RemoteAddress, TAG_AFD_TRANSPORT_ADDRESS );

        NewFCB->RemoteAddress =
            TaCopyTransportAddress( Qelt->ConnInfo->RemoteAddress );

        if( !NewFCB->RemoteAddress )
            Status = STATUS_NO_MEMORY;
        else
            Status = MakeSocketIntoConnection( NewFCB );

        if( NT_SUCCESS(Status) )
            Status = TdiBuildConnectionInfo( &NewFCB->ConnectCallInfo, NewFCB->RemoteAddress );

        if( NT_SUCCESS(Status) )
            Status = TdiBuildConnectionInfo( &NewFCB->ConnectReturnInfo, NewFCB->RemoteAddress );

        SocketStateUnlock( NewFCB );
    }

    if( NT_SUCCESS(Status) ) {
        Buffer = MmGetSystemAddressForMdlSafe( Context->Mdl, NormalPagePriority );
        if( !Buffer ) {
            Status = STATUS_INSUFFICIENT_RESOURCES;
        } else {
            Buffer += Context->ReceiveDataLength;
            if( !NT_SUCCESS(WriteLocalAcceptAddress( Buffer, Context->LocalAddressLength,
                                                     NewFCB->Connection.Object )) )
                WriteAcceptAddress( Buffer, Context->LocalAddressLength,
                                    FCB->LocalAddress );
            WriteAcceptAddress( Buffer + Context->LocalAddressLength,
                                Context->RemoteAddressLength,
                                Qelt->ConnInfo->RemoteAddress );
        }
    }

    AfdFreeQueuedConnection( Qelt, FALSE );

    AfdSuperAcceptRelease( Irp );

    Irp->IoStatus.Status = Status;
    Irp->IoStatus.Information = 0;
    (void)IoSetCancelRoutine( Irp, NULL );
    IoCompleteRequest( Irp, IO_NETWORK_INCREMENT );

    return Status;
}

static VOID UpdateAcceptPollState( PAFD_FCB FCB ) {
    if( !IsListEmpty( &FCB->PendingConnections ) ) {
        FCB->PollState |= AFD_EVENT_ACCEPT;
        FCB->PollStatus[FD_ACCEPT_BIT] = STATUS_SUCCESS;
        PollReeval( FCB->DeviceExt, FCB->FileObject );
    } else
        FCB->PollState &= ~AFD_EVENT_ACCEPT;
}

static IO_COMPLETION_ROUTINE ListenComplete;
static NTSTATUS NTAPI ListenComplete( PDEVICE_OBJECT DeviceObject,
                                      PIRP Irp,
                                      PVOID Context ) {
    NTSTATUS Status = STATUS_SUCCESS;
    PAFD_FCB FCB = (PAFD_FCB)Context;
    PAFD_TDI_OBJECT_QELT Qelt;
    PLIST_ENTRY NextIrpEntry;
    PIRP NextIrp;

    UNREFERENCED_PARAMETER(DeviceObject);

    if( !SocketAcquireStateLock( FCB ) )
        return STATUS_FILE_CLOSED;

    ASSERT(FCB->ListenIrp.InFlightRequest == Irp);
    FCB->ListenIrp.InFlightRequest = NULL;

    if( FCB->SharedData.State == SOCKET_STATE_CLOSED ) {
        /* Cleanup our IRP queue because the FCB is being destroyed */
        while( !IsListEmpty( &FCB->PendingIrpList[FUNCTION_PREACCEPT] ) ) {
           NextIrpEntry = RemoveHeadList(&FCB->PendingIrpList[FUNCTION_PREACCEPT]);
           NextIrp = CONTAINING_RECORD(NextIrpEntry, IRP, Tail.Overlay.ListEntry);
           if( IsSuperAcceptIrp( NextIrp ) ) AfdSuperAcceptRelease( NextIrp );
           NextIrp->IoStatus.Status = STATUS_FILE_CLOSED;
           NextIrp->IoStatus.Information = 0;
           if( NextIrp->MdlAddress ) UnlockRequest( NextIrp, IoGetCurrentIrpStackLocation( NextIrp ) );
           (void)IoSetCancelRoutine(NextIrp, NULL);
           IoCompleteRequest( NextIrp, IO_NETWORK_INCREMENT );
        }

        /* Free ConnectionReturnInfo and ConnectionCallInfo */
        if (FCB->ListenIrp.ConnectionReturnInfo)
        {
            ExFreePoolWithTag(FCB->ListenIrp.ConnectionReturnInfo,
                              TAG_AFD_TDI_CONNECTION_INFORMATION);

            FCB->ListenIrp.ConnectionReturnInfo = NULL;
        }

        if (FCB->ListenIrp.ConnectionCallInfo)
        {
            ExFreePoolWithTag(FCB->ListenIrp.ConnectionCallInfo,
                              TAG_AFD_TDI_CONNECTION_INFORMATION);

            FCB->ListenIrp.ConnectionCallInfo = NULL;
        }

        SocketStateUnlock( FCB );
        return STATUS_FILE_CLOSED;
    }

    AFD_DbgPrint(MID_TRACE,("Completing listen request.\n"));
    AFD_DbgPrint(MID_TRACE,("IoStatus was %x\n", Irp->IoStatus.Status));

    if (Irp->IoStatus.Status != STATUS_SUCCESS)
    {
        SocketStateUnlock(FCB);
        return Irp->IoStatus.Status;
    }

    Qelt = ExAllocatePoolWithTag(NonPagedPool,
                                 sizeof(*Qelt),
                                 TAG_AFD_ACCEPT_QUEUE);

    if( !Qelt ) {
        Status = STATUS_NO_MEMORY;
    } else {
        UINT AddressType =
            FCB->LocalAddress->Address[0].AddressType;

        Qelt->Object = FCB->Connection;
        Qelt->Seq = FCB->ConnSeq++;
        AFD_DbgPrint(MID_TRACE,("Address Type: %u (RA %p)\n",
                                AddressType,
                                FCB->ListenIrp.
                                ConnectionReturnInfo->RemoteAddress));

        Status = TdiBuildNullConnectionInfo( &Qelt->ConnInfo, AddressType );
        if( NT_SUCCESS(Status) ) {
            TaCopyTransportAddressInPlace
               ( Qelt->ConnInfo->RemoteAddress,
                 FCB->ListenIrp.ConnectionReturnInfo->RemoteAddress );
            InsertTailList( &FCB->PendingConnections, &Qelt->ListEntry );
        } else {
            Qelt->ConnInfo = NULL;
            AfdFreeQueuedConnection( Qelt, TRUE );
        }
    }

    /* Satisfy a pre-accept request if one is available */
    if( !IsListEmpty( &FCB->PendingIrpList[FUNCTION_PREACCEPT] ) &&
        !IsListEmpty( &FCB->PendingConnections ) ) {
        PLIST_ENTRY PendingIrp  =
            RemoveHeadList( &FCB->PendingIrpList[FUNCTION_PREACCEPT] );
        PLIST_ENTRY PendingConn = FCB->PendingConnections.Flink;
        PIRP WaitingIrp = CONTAINING_RECORD( PendingIrp, IRP,
                                             Tail.Overlay.ListEntry );
        PAFD_TDI_OBJECT_QELT WaitingConn =
            CONTAINING_RECORD( PendingConn, AFD_TDI_OBJECT_QELT, ListEntry );

        if( IsSuperAcceptIrp( WaitingIrp ) )
            SatisfySuperAccept( FCB, WaitingIrp, WaitingConn );
        else
            SatisfyPreAccept( WaitingIrp, WaitingConn );
    }

    /* Launch new accept socket */
    Status = WarmSocketForConnection( FCB );

    if (NT_SUCCESS(Status))
    {
        Status = TdiBuildNullConnectionInfoInPlace(FCB->ListenIrp.ConnectionCallInfo,
                                                   FCB->LocalAddress->Address[0].AddressType);
        ASSERT(Status == STATUS_SUCCESS);

        Status = TdiBuildNullConnectionInfoInPlace(FCB->ListenIrp.ConnectionReturnInfo,
                                                   FCB->LocalAddress->Address[0].AddressType);
        ASSERT(Status == STATUS_SUCCESS);

        Status = TdiListen( &FCB->ListenIrp.InFlightRequest,
                            FCB->Connection.Object,
                            &FCB->ListenIrp.ConnectionCallInfo,
                            &FCB->ListenIrp.ConnectionReturnInfo,
                            ListenComplete,
                            FCB );

        if (Status == STATUS_PENDING)
            Status = STATUS_SUCCESS;
    }

    /* Trigger a select return if appropriate */
    if( !IsListEmpty( &FCB->PendingConnections ) ) {
        FCB->PollState |= AFD_EVENT_ACCEPT;
        FCB->PollStatus[FD_ACCEPT_BIT] = STATUS_SUCCESS;
        PollReeval( FCB->DeviceExt, FCB->FileObject );
    } else
        FCB->PollState &= ~AFD_EVENT_ACCEPT;

    SocketStateUnlock( FCB );

    return Status;
}

NTSTATUS AfdListenSocket( PDEVICE_OBJECT DeviceObject, PIRP Irp,
                          PIO_STACK_LOCATION IrpSp ) {
    NTSTATUS Status = STATUS_SUCCESS;
    PFILE_OBJECT FileObject = IrpSp->FileObject;
    PAFD_FCB FCB = FileObject->FsContext;
    PAFD_LISTEN_DATA ListenReq;

    UNREFERENCED_PARAMETER(DeviceObject);

    AFD_DbgPrint(MID_TRACE,("Called on %p\n", FCB));

    if( !SocketAcquireStateLock( FCB ) ) return LostSocket( Irp );

    if( !(ListenReq = LockRequest( Irp, IrpSp, FALSE, NULL )) )
        return UnlockAndMaybeComplete( FCB, STATUS_NO_MEMORY, Irp,
                                       0 );

    if( FCB->SharedData.State != SOCKET_STATE_BOUND ) {
        Status = STATUS_INVALID_PARAMETER;
        AFD_DbgPrint(MIN_TRACE,("Could not listen an unbound socket\n"));
        return UnlockAndMaybeComplete( FCB, Status, Irp, 0 );
    }

    FCB->DelayedAccept = ListenReq->UseDelayedAcceptance;

    AFD_DbgPrint(MID_TRACE,("ADDRESSFILE: %p\n", FCB->AddressFile.Handle));

    Status = WarmSocketForConnection( FCB );

    AFD_DbgPrint(MID_TRACE,("Status from warmsocket %x\n", Status));

    if( !NT_SUCCESS(Status) ) return UnlockAndMaybeComplete( FCB, Status, Irp, 0 );

    Status = TdiBuildNullConnectionInfo
        ( &FCB->ListenIrp.ConnectionCallInfo,
          FCB->LocalAddress->Address[0].AddressType );

    if (!NT_SUCCESS(Status)) return UnlockAndMaybeComplete(FCB, Status, Irp, 0);

    Status = TdiBuildNullConnectionInfo
        ( &FCB->ListenIrp.ConnectionReturnInfo,
          FCB->LocalAddress->Address[0].AddressType );

    if (!NT_SUCCESS(Status))
    {
        ExFreePoolWithTag(FCB->ListenIrp.ConnectionCallInfo,
                          TAG_AFD_TDI_CONNECTION_INFORMATION);

        FCB->ListenIrp.ConnectionCallInfo = NULL;
        return UnlockAndMaybeComplete(FCB, Status, Irp, 0);
    }

    FCB->SharedData.State = SOCKET_STATE_LISTENING;

    Status = TdiListen( &FCB->ListenIrp.InFlightRequest,
                        FCB->Connection.Object,
                        &FCB->ListenIrp.ConnectionCallInfo,
                        &FCB->ListenIrp.ConnectionReturnInfo,
                        ListenComplete,
                        FCB );

    if( Status == STATUS_PENDING )
        Status = STATUS_SUCCESS;

    AFD_DbgPrint(MID_TRACE,("Returning %x\n", Status));
    return UnlockAndMaybeComplete( FCB, Status, Irp, 0 );
}

NTSTATUS AfdWaitForListen( PDEVICE_OBJECT DeviceObject, PIRP Irp,
                           PIO_STACK_LOCATION IrpSp ) {
    PFILE_OBJECT FileObject = IrpSp->FileObject;
    PAFD_FCB FCB = FileObject->FsContext;
    NTSTATUS Status;

    UNREFERENCED_PARAMETER(DeviceObject);

    AFD_DbgPrint(MID_TRACE,("Called\n"));

    if( !SocketAcquireStateLock( FCB ) ) return LostSocket( Irp );

    if( !IsListEmpty( &FCB->PendingConnections ) ) {
        PLIST_ENTRY PendingConn = FCB->PendingConnections.Flink;

        /* We have a pending connection ... complete this irp right away */
        Status = SatisfyPreAccept
            ( Irp,
              CONTAINING_RECORD
              ( PendingConn, AFD_TDI_OBJECT_QELT, ListEntry ) );

        AFD_DbgPrint(MID_TRACE,("Completed a wait for accept\n"));

        if ( !IsListEmpty( &FCB->PendingConnections ) )
        {
             FCB->PollState |= AFD_EVENT_ACCEPT;
             FCB->PollStatus[FD_ACCEPT_BIT] = STATUS_SUCCESS;
             PollReeval( FCB->DeviceExt, FCB->FileObject );
        } else
             FCB->PollState &= ~AFD_EVENT_ACCEPT;

        SocketStateUnlock( FCB );
        return Status;
    } else if (FCB->NonBlocking) {
        AFD_DbgPrint(MIN_TRACE,("No connection ready on a non-blocking socket\n"));

        return UnlockAndMaybeComplete(FCB, STATUS_CANT_WAIT, Irp, 0);
    } else {
        AFD_DbgPrint(MID_TRACE,("Holding\n"));

        return LeaveIrpUntilLater( FCB, Irp, FUNCTION_PREACCEPT );
    }
}

NTSTATUS AfdAccept( PDEVICE_OBJECT DeviceObject, PIRP Irp,
                    PIO_STACK_LOCATION IrpSp ) {
    NTSTATUS Status = STATUS_SUCCESS;
    PFILE_OBJECT FileObject = IrpSp->FileObject;
    PAFD_DEVICE_EXTENSION DeviceExt =
        (PAFD_DEVICE_EXTENSION)DeviceObject->DeviceExtension;
    PAFD_FCB FCB = FileObject->FsContext;
    PAFD_ACCEPT_DATA AcceptData = Irp->AssociatedIrp.SystemBuffer;
    PAFD_ACCEPT_DATA32 AcceptData32 = Irp->AssociatedIrp.SystemBuffer;
    BOOLEAN Is32Bit = AfdIs32bitIoctl( Irp );
    PLIST_ENTRY PendingConn;

    AFD_DbgPrint(MID_TRACE,("Called\n"));

    if( !SocketAcquireStateLock( FCB ) ) return LostSocket( Irp );

    if( IrpSp->Parameters.DeviceIoControl.InputBufferLength <
        (Is32Bit ? sizeof(*AcceptData32) : sizeof(*AcceptData)) )
        return UnlockAndMaybeComplete( FCB, STATUS_INVALID_PARAMETER, Irp, 0 );

    FCB->EventSelectDisabled &= ~AFD_EVENT_ACCEPT;

    for( PendingConn = FCB->PendingConnections.Flink;
         PendingConn != &FCB->PendingConnections;
         PendingConn = PendingConn->Flink ) {
        PAFD_TDI_OBJECT_QELT PendingConnObj =
            CONTAINING_RECORD( PendingConn, AFD_TDI_OBJECT_QELT, ListEntry );

        AFD_DbgPrint(MID_TRACE,("Comparing Seq %u to Q %u\n",
                                AcceptData->SequenceNumber,
                                PendingConnObj->Seq));

        if( PendingConnObj->Seq == AcceptData->SequenceNumber ) {
            PFILE_OBJECT NewFileObject = NULL;

            RemoveEntryList( PendingConn );

            Status = ObReferenceObjectByHandle
                ( Is32Bit ? UlongToHandle( AcceptData32->ListenHandle ) : AcceptData->ListenHandle,
                  FILE_ALL_ACCESS,
                  NULL,
                  KernelMode,
                  (PVOID *)&NewFileObject,
                  NULL );

            if( !NT_SUCCESS(Status) ) return UnlockAndMaybeComplete( FCB, Status, Irp, 0 );

            ASSERT(NewFileObject != FileObject);
            ASSERT(NewFileObject->FsContext != FCB);

            /* We have a pending connection ... complete this irp right away */
            Status = SatisfyAccept( DeviceExt, Irp, NewFileObject, PendingConnObj );

            ObDereferenceObject( NewFileObject );

            AFD_DbgPrint(MID_TRACE,("Completed a wait for accept\n"));

            AfdFreeQueuedConnection( PendingConnObj, FALSE );

            if( !IsListEmpty( &FCB->PendingConnections ) )
            {
                FCB->PollState |= AFD_EVENT_ACCEPT;
                FCB->PollStatus[FD_ACCEPT_BIT] = STATUS_SUCCESS;
                PollReeval( FCB->DeviceExt, FCB->FileObject );
            } else
                FCB->PollState &= ~AFD_EVENT_ACCEPT;

            SocketStateUnlock( FCB );
            return Status;
        }
    }

    AFD_DbgPrint(MIN_TRACE,("No connection waiting\n"));

    return UnlockAndMaybeComplete( FCB, STATUS_UNSUCCESSFUL, Irp, 0 );
}

NTSTATUS AfdSuperAccept( PDEVICE_OBJECT DeviceObject, PIRP Irp,
                         PIO_STACK_LOCATION IrpSp ) {
    PFILE_OBJECT FileObject = IrpSp->FileObject;
    PAFD_FCB FCB = FileObject->FsContext;
    PAFD_SUPER_ACCEPT_CONTEXT Context;
    AFD_SUPER_ACCEPT_INFO Info;
    AFD_SUPER_ACCEPT_INFO32 Info32;
    BOOLEAN Is32Bit = AfdIs32bitIoctl( Irp );
    PFILE_OBJECT AcceptFileObject;
    ULONG Length;
    NTSTATUS Status = STATUS_SUCCESS;

    UNREFERENCED_PARAMETER(DeviceObject);

    Irp->Tail.Overlay.DriverContext[2] = NULL;

    if( IrpSp->Parameters.DeviceIoControl.InputBufferLength <
        (Is32Bit ? sizeof(Info32) : sizeof(Info)) ) {
        Status = STATUS_INVALID_PARAMETER;
        goto Fail;
    }

    _SEH2_TRY {
        if( Irp->RequestorMode != KernelMode )
            ProbeForRead( IrpSp->Parameters.DeviceIoControl.Type3InputBuffer,
                          Is32Bit ? sizeof(Info32) : sizeof(Info), sizeof(ULONG) );
        if( Is32Bit ) {
            RtlCopyMemory( &Info32,
                           IrpSp->Parameters.DeviceIoControl.Type3InputBuffer,
                           sizeof(Info32) );
            Info.AcceptHandle = UlongToHandle( Info32.AcceptHandle );
            Info.OutputBuffer = ULongToPtr( Info32.OutputBuffer );
            Info.ReceiveDataLength = Info32.ReceiveDataLength;
            Info.LocalAddressLength = Info32.LocalAddressLength;
            Info.RemoteAddressLength = Info32.RemoteAddressLength;
        } else {
            RtlCopyMemory( &Info,
                           IrpSp->Parameters.DeviceIoControl.Type3InputBuffer,
                           sizeof(Info) );
        }
    } _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER) {
        Status = _SEH2_GetExceptionCode();
    } _SEH2_END;

    if( !NT_SUCCESS(Status) ) goto Fail;

    if( !Info.OutputBuffer ||
        Info.ReceiveDataLength > AFD_SUPER_ACCEPT_MAX_LENGTH ||
        Info.LocalAddressLength < sizeof(INT) ||
        Info.LocalAddressLength > AFD_SUPER_ACCEPT_MAX_LENGTH ||
        Info.RemoteAddressLength < sizeof(INT) ||
        Info.RemoteAddressLength > AFD_SUPER_ACCEPT_MAX_LENGTH ) {
        Status = STATUS_INVALID_PARAMETER;
        goto Fail;
    }

    Length = Info.ReceiveDataLength + Info.LocalAddressLength +
             Info.RemoteAddressLength;

    /*
     * The accept socket is an AFD endpoint handle owned by this process and
     * created by msafd with GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE, so it
     * cannot be referenced with FILE_ALL_ACCESS from user mode: the access
     * check fails with STATUS_ACCESS_DENIED. Reading and writing the endpoint
     * is all that is needed to use it as the accepted socket.
     */
    Status = ObReferenceObjectByHandle( Info.AcceptHandle,
                                        FILE_READ_DATA | FILE_WRITE_DATA,
                                        *IoFileObjectType,
                                        Irp->RequestorMode,
                                        (PVOID *)&AcceptFileObject,
                                        NULL );
    if( !NT_SUCCESS(Status) ) goto Fail;

    if( AcceptFileObject->DeviceObject != FileObject->DeviceObject ||
        AcceptFileObject->FsContext == NULL ||
        AcceptFileObject->FsContext == FCB ) {
        ObDereferenceObject( AcceptFileObject );
        Status = STATUS_INVALID_HANDLE;
        goto Fail;
    }

    Context = ExAllocatePoolWithTag( NonPagedPool, sizeof(*Context),
                                     TAG_AFD_SUPER_ACCEPT );
    if( !Context ) {
        ObDereferenceObject( AcceptFileObject );
        Status = STATUS_INSUFFICIENT_RESOURCES;
        goto Fail;
    }

    Context->AcceptFileObject = AcceptFileObject;
    Context->ReceiveDataLength = Info.ReceiveDataLength;
    Context->LocalAddressLength = Info.LocalAddressLength;
    Context->RemoteAddressLength = Info.RemoteAddressLength;
    Context->Mdl = IoAllocateMdl( Info.OutputBuffer, Length, FALSE, FALSE, NULL );
    Irp->Tail.Overlay.DriverContext[2] = Context;

    if( !Context->Mdl ) {
        Status = STATUS_INSUFFICIENT_RESOURCES;
        goto Fail;
    }

    _SEH2_TRY {
        MmProbeAndLockPages( Context->Mdl, Irp->RequestorMode, IoWriteAccess );
    } _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER) {
        Status = _SEH2_GetExceptionCode();
    } _SEH2_END;

    if( !NT_SUCCESS(Status) ) {
        IoFreeMdl( Context->Mdl );
        Context->Mdl = NULL;
        goto Fail;
    }

    if( !SocketAcquireStateLock( FCB ) ) {
        AfdSuperAcceptRelease( Irp );
        return LostSocket( Irp );
    }

    if( FCB->SharedData.State != SOCKET_STATE_LISTENING ) {
        AfdSuperAcceptRelease( Irp );
        return UnlockAndMaybeComplete( FCB, STATUS_INVALID_PARAMETER, Irp, 0 );
    }

    FCB->EventSelectDisabled &= ~AFD_EVENT_ACCEPT;

    if( !IsListEmpty( &FCB->PendingConnections ) ) {
        Status = SatisfySuperAccept
            ( FCB, Irp,
              CONTAINING_RECORD( FCB->PendingConnections.Flink,
                                 AFD_TDI_OBJECT_QELT, ListEntry ) );
        UpdateAcceptPollState( FCB );
        SocketStateUnlock( FCB );
        return Status;
    }

    return LeaveIrpUntilLater( FCB, Irp, FUNCTION_PREACCEPT );

Fail:
    AfdSuperAcceptRelease( Irp );
    Irp->IoStatus.Status = Status;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest( Irp, IO_NO_INCREMENT );
    return Status;
}
