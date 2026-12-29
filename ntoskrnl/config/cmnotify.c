/*
 * PROJECT:     ReactOS Kernel
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Configuration Manager - Telling a caller that a key it watches has changed
 * COPYRIGHT:   Copyright 2026 Ahmed ARIF <arif.ing@outlook.com> (LiberNT, ntos/config/cmwatch.c)
 *              Copyright 2026 ReactOS Gaming contributors
 */

/* INCLUDES ******************************************************************/

#include "ntoskrnl.h"
#define NDEBUG
#include "debug.h"

/* GLOBALS *******************************************************************/

#define TAG_CM_NOTIFY 'NtmC'

/*
 * An answer owed to one caller. It waits on the notify block of its key and, if
 * it watches a second key too, on the block of that one. Whoever unlinks it,
 * under CmpNotifyPostLock, is the one who answers.
 */
typedef struct _CM_NOTIFY_POST
{
    LIST_ENTRY BlockList[2];
    LIST_ENTRY PostList;
    BOOLEAN Queued;
    BOOLEAN Synchronous;
    BOOLEAN Iosb32;
    KPROCESSOR_MODE Mode;
    NTSTATUS Status;
    PETHREAD Thread;
    PKEVENT Event;
    PIO_APC_ROUTINE ApcRoutine;
    PVOID ApcContext;
    PIO_STATUS_BLOCK IoStatusBlock;
    PCM_KEY_BODY SlaveBody;
    KEVENT Finished;
    KAPC Apc;
} CM_NOTIFY_POST, *PCM_NOTIFY_POST;

/*
 * CmpNotifyLock guards the notify blocks, their place in the hive and the
 * pointer the key body has to them. The posts have a lock of their own, taken
 * after it, because a thread that ends takes its posts back without a key.
 */
static EX_PUSH_LOCK CmpNotifyLock;
static FAST_MUTEX CmpNotifyPostLock;
static LIST_ENTRY CmpNotifyPostListHead;

/* PRIVATE FUNCTIONS *********************************************************/

static
VOID
CmpFreeNotifyPost(
    _In_ PCM_NOTIFY_POST Post)
{
    /* The caller can hold the locks that deleting these objects takes */
    if (Post->Event) ObDereferenceObjectDeferDelete(Post->Event);
    if (Post->Thread) ObDereferenceObjectDeferDelete(Post->Thread);
    if (Post->SlaveBody) ObDereferenceObjectDeferDelete(Post->SlaveBody);
    ExFreePoolWithTag(Post, TAG_CM_NOTIFY);
}

static
VOID
CmpUnlinkNotifyPost(
    _Inout_ PCM_NOTIFY_POST Post)
{
    ASSERT(Post->Queued);

    RemoveEntryList(&Post->BlockList[0]);
    if (Post->SlaveBody) RemoveEntryList(&Post->BlockList[1]);
    RemoveEntryList(&Post->PostList);
    Post->Queued = FALSE;
}

static
VOID
NTAPI
CmpNotifyUserApcKernelRoutine(
    _In_ PKAPC Apc,
    _Inout_ PKNORMAL_ROUTINE *NormalRoutine,
    _Inout_ PVOID *NormalContext,
    _Inout_ PVOID *SystemArgument1,
    _Inout_ PVOID *SystemArgument2)
{
    CmpFreeNotifyPost(CONTAINING_RECORD(Apc, CM_NOTIFY_POST, Apc));
}

static
VOID
NTAPI
CmpNotifyUserApcRundownRoutine(
    _In_ PKAPC Apc)
{
    CmpFreeNotifyPost(CONTAINING_RECORD(Apc, CM_NOTIFY_POST, Apc));
}

/* Answers in the thread that asked, the only place where its status block can be written */
static
VOID
NTAPI
CmpNotifyApcKernelRoutine(
    _In_ PKAPC Apc,
    _Inout_ PKNORMAL_ROUTINE *NormalRoutine,
    _Inout_ PVOID *NormalContext,
    _Inout_ PVOID *SystemArgument1,
    _Inout_ PVOID *SystemArgument2)
{
    PCM_NOTIFY_POST Post = CONTAINING_RECORD(Apc, CM_NOTIFY_POST, Apc);

    _SEH2_TRY
    {
#ifdef BUILD_WOW64_ENABLED
        if (Post->Iosb32)
        {
            ((PIO_STATUS_BLOCK32)Post->IoStatusBlock)->Status = Post->Status;
            ((PIO_STATUS_BLOCK32)Post->IoStatusBlock)->Information = 0;
        }
        else
#endif
        {
            Post->IoStatusBlock->Status = Post->Status;
            Post->IoStatusBlock->Information = 0;
        }
    }
    _SEH2_EXCEPT(EXCEPTION_EXECUTE_HANDLER)
    {
        NOTHING;
    }
    _SEH2_END;

    if (Post->Event) KeSetEvent(Post->Event, EVENT_INCREMENT, FALSE);

    if (Post->ApcRoutine)
    {
        KeInitializeApc(&Post->Apc,
                        KeGetCurrentThread(),
                        CurrentApcEnvironment,
                        CmpNotifyUserApcKernelRoutine,
                        CmpNotifyUserApcRundownRoutine,
                        (PKNORMAL_ROUTINE)Post->ApcRoutine,
                        UserMode,
                        Post->ApcContext);
        if (KeInsertQueueApc(&Post->Apc, Post->IoStatusBlock, NULL, EVENT_INCREMENT)) return;
    }

    CmpFreeNotifyPost(Post);
}

/* Gives a post, already out of its lists, its answer. The post belongs to somebody else afterwards */
static
VOID
CmpAnswerNotifyPost(
    _In_ PCM_NOTIFY_POST Post,
    _In_ NTSTATUS Status)
{
    ASSERT(!Post->Queued);
    Post->Status = Status;

    /* The caller is waiting for it, and frees it */
    if (Post->Synchronous)
    {
        KeSetEvent(&Post->Finished, EVENT_INCREMENT, FALSE);
        return;
    }

    if (Post->Thread)
    {
        KeInitializeApc(&Post->Apc,
                        &Post->Thread->Tcb,
                        OriginalApcEnvironment,
                        CmpNotifyApcKernelRoutine,
                        NULL,
                        NULL,
                        KernelMode,
                        NULL);
        if (KeInsertQueueApc(&Post->Apc, NULL, NULL, EVENT_INCREMENT)) return;
    }

    /* A driver, a caller that asked not to depend on its thread, or a thread that is ending */
    if (Post->Event) KeSetEvent(Post->Event, EVENT_INCREMENT, FALSE);
    if (Post->ApcRoutine && Post->Mode == KernelMode)
    {
        ExQueueWorkItem((PWORK_QUEUE_ITEM)Post->ApcRoutine,
                        (WORK_QUEUE_TYPE)(ULONG_PTR)Post->ApcContext);
    }
    CmpFreeNotifyPost(Post);
}

/* Answers all who wait on a block. With nobody there, the next one to ask can be told at once */
static
VOID
CmpAnswerNotifyBlock(
    _Inout_ PCM_NOTIFY_BLOCK Notify,
    _In_ NTSTATUS Status)
{
    LIST_ENTRY Answers;
    PCM_NOTIFY_POST Post;

    InitializeListHead(&Answers);

    ExAcquireFastMutex(&CmpNotifyPostLock);
    if (IsListEmpty(&Notify->PostList)) Notify->NotifyPending = TRUE;
    while (!IsListEmpty(&Notify->PostList))
    {
        /* The macro does not take an expression */
        PLIST_ENTRY First = Notify->PostList.Flink - Notify->Slave;

        Post = CONTAINING_RECORD(First, CM_NOTIFY_POST, BlockList[0]);
        CmpUnlinkNotifyPost(Post);
        InsertTailList(&Answers, &Post->PostList);
    }
    ExReleaseFastMutex(&CmpNotifyPostLock);

    while (!IsListEmpty(&Answers))
    {
        Post = CONTAINING_RECORD(RemoveHeadList(&Answers), CM_NOTIFY_POST, PostList);
        CmpAnswerNotifyPost(Post, Status);
    }
}

/* Ends a watch. The lock is held exclusively */
static
VOID
CmpFreeNotifyBlock(
    _In_ PCM_NOTIFY_BLOCK Notify)
{
    ASSERT(Notify->KeyBody->NotifyBlock == Notify);

    CmpAnswerNotifyBlock(Notify, STATUS_NOTIFY_CLEANUP);
    RemoveEntryList(&Notify->HiveList);
    Notify->KeyBody->NotifyBlock = NULL;
    ExFreePoolWithTag(Notify, TAG_CM_NOTIFY);
}

static
PCM_NOTIFY_BLOCK
CmpAllocateNotifyBlock(
    _In_ PCM_KEY_BODY KeyBody,
    _In_ ULONG Filter,
    _In_ BOOLEAN WatchTree,
    _In_ BOOLEAN Slave)
{
    PCM_NOTIFY_BLOCK Notify;

    Notify = ExAllocatePoolZero(PagedPool, sizeof(*Notify), TAG_CM_NOTIFY);
    if (!Notify) return NULL;

    InitializeListHead(&Notify->PostList);
    Notify->KeyControlBlock = KeyBody->KeyControlBlock;
    Notify->KeyBody = KeyBody;
    Notify->Filter = Filter & REG_LEGAL_CHANGE_FILTER;
    Notify->WatchTree = (WatchTree != FALSE);
    Notify->Slave = Slave;
    return Notify;
}

/* FUNCTIONS *****************************************************************/

CODE_SEG("INIT")
VOID
NTAPI
CmpInitNotify(VOID)
{
    ExInitializePushLock(&CmpNotifyLock);
    ExInitializeFastMutex(&CmpNotifyPostLock);
    InitializeListHead(&CmpNotifyPostListHead);
}

/**
 * @brief
 * Tells the callers that watch a key, or a tree the key is in, that it has
 * changed. The registry and the key control block are locked.
 *
 * @param[in] Filter
 * What has changed: a REG_NOTIFY_CHANGE_* value. REG_NOTIFY_CHANGE_NAME is of
 * the key that has gained or lost a subkey, not of the subkey.
 */
VOID
NTAPI
CmpReportNotify(
    _In_ PCM_KEY_CONTROL_BLOCK Kcb,
    _In_ ULONG Filter)
{
    PCMHIVE CmHive = CONTAINING_RECORD(Kcb->KeyHive, CMHIVE, Hive);
    PCM_KEY_CONTROL_BLOCK Current;
    PCM_NOTIFY_BLOCK Notify;
    PLIST_ENTRY Entry;

    /* Nearly every change is in a hive nobody watches. Who starts to watch now does it after the change */
    if (IsListEmpty(&CmHive->NotifyList)) return;

    ExAcquirePushLockShared(&CmpNotifyLock);
    for (Entry = CmHive->NotifyList.Flink; Entry != &CmHive->NotifyList; Entry = Entry->Flink)
    {
        Notify = CONTAINING_RECORD(Entry, CM_NOTIFY_BLOCK, HiveList);
        if (!(Notify->Filter & Filter)) continue;

        Current = Kcb;
        if (Notify->WatchTree)
        {
            while (Current && Current != Notify->KeyControlBlock) Current = Current->ParentKcb;
        }
        if (Current == Notify->KeyControlBlock) CmpAnswerNotifyBlock(Notify, STATUS_NOTIFY_ENUM_DIR);
    }
    ExReleasePushLockShared(&CmpNotifyLock);
}

/* Ends the watch of a handle that is closed, or of a key object that goes away */
VOID
NTAPI
CmpFlushNotify(
    _In_ PCM_KEY_BODY KeyBody)
{
    if (!KeyBody->NotifyBlock) return;

    KeEnterCriticalRegion();
    ExAcquirePushLockExclusive(&CmpNotifyLock);
    if (KeyBody->NotifyBlock) CmpFreeNotifyBlock(KeyBody->NotifyBlock);
    ExReleasePushLockExclusive(&CmpNotifyLock);
    KeLeaveCriticalRegion();
}

/**
 * @brief
 * Ends the watches of a key that is deleted, or of a hive that is unloaded.
 * The key control block, or the registry, is locked exclusively.
 *
 * @param[in] Kcb
 * The key, or NULL for all the keys of the hive.
 */
VOID
NTAPI
CmpFlushNotifiesOnHive(
    _In_ PCMHIVE CmHive,
    _In_opt_ PCM_KEY_CONTROL_BLOCK Kcb)
{
    PCM_NOTIFY_BLOCK Notify;
    PLIST_ENTRY Entry;

    if (IsListEmpty(&CmHive->NotifyList)) return;

    ExAcquirePushLockExclusive(&CmpNotifyLock);
    for (Entry = CmHive->NotifyList.Flink; Entry != &CmHive->NotifyList;)
    {
        Notify = CONTAINING_RECORD(Entry, CM_NOTIFY_BLOCK, HiveList);
        Entry = Entry->Flink;
        if (!Kcb || Notify->KeyControlBlock == Kcb) CmpFreeNotifyBlock(Notify);
    }
    ExReleasePushLockExclusive(&CmpNotifyLock);
}

/* Takes back what a thread that ends was waiting for. Its events are set, as Windows documents */
VOID
NTAPI
CmNotifyRunDown(
    _In_ PETHREAD Thread)
{
    LIST_ENTRY Answers;
    PCM_NOTIFY_POST Post;
    PLIST_ENTRY Entry;

    PAGED_CODE();

    InitializeListHead(&Answers);

    ExAcquireFastMutex(&CmpNotifyPostLock);
    for (Entry = CmpNotifyPostListHead.Flink; Entry != &CmpNotifyPostListHead;)
    {
        Post = CONTAINING_RECORD(Entry, CM_NOTIFY_POST, PostList);
        Entry = Entry->Flink;
        if (Post->Thread != Thread) continue;

        ASSERT(!Post->Synchronous);
        CmpUnlinkNotifyPost(Post);
        InsertTailList(&Answers, &Post->PostList);
    }
    ExReleaseFastMutex(&CmpNotifyPostLock);

    while (!IsListEmpty(&Answers))
    {
        /* The status block and the APC were for this thread */
        Post = CONTAINING_RECORD(RemoveHeadList(&Answers), CM_NOTIFY_POST, PostList);
        if (Post->Event) KeSetEvent(Post->Event, EVENT_INCREMENT, FALSE);
        CmpFreeNotifyPost(Post);
    }
}

/**
 * @brief
 * Watches a key, and optionally a second one. The first call on a key object
 * decides what it watches; later ones only wait for the next change, or find
 * that there has been one since the last.
 *
 * @param[in] SlaveBody
 * The second key, opened for this call and with no handles.
 *
 * @param[in] Iosb32
 * IoStatusBlock is the IO_STATUS_BLOCK32 of a WoW64 caller.
 */
NTSTATUS
NTAPI
CmNotifyChangeKey(
    _In_ PCM_KEY_BODY KeyBody,
    _In_opt_ PCM_KEY_BODY SlaveBody,
    _In_opt_ PKEVENT Event,
    _In_opt_ PIO_APC_ROUTINE ApcRoutine,
    _In_opt_ PVOID ApcContext,
    _In_ PIO_STATUS_BLOCK IoStatusBlock,
    _In_ BOOLEAN Iosb32,
    _In_ ULONG Filter,
    _In_ BOOLEAN WatchTree,
    _In_ BOOLEAN Asynchronous,
    _In_ KPROCESSOR_MODE PreviousMode)
{
    PCM_KEY_BODY Bodies[2] = { KeyBody, SlaveBody };
    PCM_NOTIFY_BLOCK New[2] = { NULL, NULL };
    ULONG i, Count = SlaveBody ? 2 : 1;
    NTSTATUS Status = STATUS_SUCCESS;
    PCM_NOTIFY_POST Post;
    BOOLEAN Pending;

    PAGED_CODE();

    Post = ExAllocatePoolZero(NonPagedPool, sizeof(*Post), TAG_CM_NOTIFY);
    if (!Post) return STATUS_INSUFFICIENT_RESOURCES;

    Post->Synchronous = !Asynchronous;
    Post->Iosb32 = Iosb32;
    Post->Mode = PreviousMode;
    Post->ApcRoutine = ApcRoutine;
    Post->ApcContext = ApcContext;
    Post->IoStatusBlock = IoStatusBlock;
    KeInitializeEvent(&Post->Finished, NotificationEvent, FALSE);
    if (Event)
    {
        ObReferenceObject(Event);
        Post->Event = Event;
    }
    if (SlaveBody)
    {
        ObReferenceObject(SlaveBody);
        Post->SlaveBody = SlaveBody;
    }
    if (Asynchronous && PreviousMode != KernelMode && !(Filter & REG_NOTIFY_THREAD_AGNOSTIC))
    {
        Post->Thread = PsGetCurrentThread();
        ObReferenceObject(Post->Thread);
    }

    for (i = 0; i < Count; i++)
    {
        New[i] = CmpAllocateNotifyBlock(Bodies[i], Filter, WatchTree, (BOOLEAN)i);
        if (!New[i]) Status = STATUS_INSUFFICIENT_RESOURCES;
    }

    CmpLockRegistry();
    if (NT_SUCCESS(Status) && SlaveBody && SlaveBody->KeyControlBlock->KeyHive == KeyBody->KeyControlBlock->KeyHive)
    {
        /* One watch tells about the whole hive */
        Status = STATUS_INVALID_PARAMETER;
    }

    /* Deleting a key ends the watches it has with the lock held, so none can start afterwards */
    for (i = 0; i < Count && NT_SUCCESS(Status); i++)
    {
        PCM_KEY_CONTROL_BLOCK Kcb = Bodies[i]->KeyControlBlock;

        CmpAcquireKcbLockShared(Kcb);
        if (Kcb->Delete)
        {
            Status = STATUS_KEY_DELETED;
        }
        else
        {
            ExAcquirePushLockExclusive(&CmpNotifyLock);
            if (!Bodies[i]->NotifyBlock)
            {
                InsertTailList(&CONTAINING_RECORD(Kcb->KeyHive, CMHIVE, Hive)->NotifyList, &New[i]->HiveList);
                Bodies[i]->NotifyBlock = New[i];
                New[i] = NULL;
            }
            ExReleasePushLockExclusive(&CmpNotifyLock);
        }
        CmpReleaseKcbLock(Kcb);
    }

    if (NT_SUCCESS(Status))
    {
        ExAcquirePushLockShared(&CmpNotifyLock);
        ExAcquireFastMutex(&CmpNotifyPostLock);

        /* A watch can have ended meanwhile, with its key or with its handle */
        Pending = FALSE;
        for (i = 0; i < Count; i++)
        {
            if (!Bodies[i]->NotifyBlock) Status = STATUS_KEY_DELETED;
            else if (Bodies[i]->NotifyBlock->NotifyPending) Pending = TRUE;
        }
        for (i = 0; i < Count && NT_SUCCESS(Status); i++)
        {
            Bodies[i]->NotifyBlock->NotifyPending = FALSE;
            if (!Pending) InsertTailList(&Bodies[i]->NotifyBlock->PostList, &Post->BlockList[i]);
        }
        if (NT_SUCCESS(Status) && !Pending)
        {
            InsertTailList(&CmpNotifyPostListHead, &Post->PostList);
            Post->Queued = TRUE;
        }

        ExReleaseFastMutex(&CmpNotifyPostLock);
        ExReleasePushLockShared(&CmpNotifyLock);
    }
    CmpUnlockRegistry();

    for (i = 0; i < Count; i++)
    {
        if (New[i]) ExFreePoolWithTag(New[i], TAG_CM_NOTIFY);
    }

    if (!NT_SUCCESS(Status))
    {
        CmpFreeNotifyPost(Post);
        return Status;
    }

    if (Pending) CmpAnswerNotifyPost(Post, STATUS_NOTIFY_ENUM_DIR);
    if (Asynchronous) return STATUS_PENDING;

    Status = KeWaitForSingleObject(&Post->Finished, UserRequest, PreviousMode, FALSE, NULL);
    if (Status != STATUS_SUCCESS)
    {
        ExAcquireFastMutex(&CmpNotifyPostLock);
        Pending = Post->Queued;
        if (Pending) CmpUnlinkNotifyPost(Post);
        ExReleaseFastMutex(&CmpNotifyPostLock);

        /* The thread is ending. If somebody is answering, let them finish */
        if (!Pending) KeWaitForSingleObject(&Post->Finished, Executive, KernelMode, FALSE, NULL);
    }
    if (Status == STATUS_SUCCESS) Status = Post->Status;
    CmpFreeNotifyPost(Post);
    return Status;
}

/* EOF */
