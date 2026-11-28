@ stdcall LdrRegisterDllNotification(long ptr ptr ptr) ntdll.LdrRegisterDllNotification
@ stdcall LdrUnregisterDllNotification(ptr) ntdll.LdrUnregisterDllNotification

@ stdcall NtGetCurrentProcessorNumberEx(ptr)

@ stdcall RtlGetProductInfo(long long long long ptr)
@ stdcall RtlInitializeConditionVariable(ptr) ntdll.RtlInitializeConditionVariable
@ stdcall RtlWakeConditionVariable(ptr) ntdll.RtlWakeConditionVariable
@ stdcall RtlWakeAllConditionVariable(ptr) ntdll.RtlWakeAllConditionVariable
@ stdcall RtlSleepConditionVariableCS(ptr ptr ptr) ntdll.RtlSleepConditionVariableCS
@ stdcall RtlSleepConditionVariableSRW(ptr ptr ptr long) ntdll.RtlSleepConditionVariableSRW
@ stdcall RtlInitializeSRWLock(ptr) ntdll.RtlInitializeSRWLock
@ stdcall RtlAcquireSRWLockShared(ptr) ntdll.RtlAcquireSRWLockShared
@ stdcall RtlReleaseSRWLockShared(ptr) ntdll.RtlReleaseSRWLockShared
@ stdcall RtlAcquireSRWLockExclusive(ptr) ntdll.RtlAcquireSRWLockExclusive
@ stdcall RtlReleaseSRWLockExclusive(ptr) ntdll.RtlReleaseSRWLockExclusive
@ stdcall RtlTryAcquireSRWLockExclusive(ptr) ntdll.RtlTryAcquireSRWLockExclusive
@ stdcall RtlTryAcquireSRWLockShared(ptr) ntdll.RtlTryAcquireSRWLockShared
@ stdcall RtlWaitOnAddress(ptr ptr long ptr) ntdll.RtlWaitOnAddress
@ stdcall RtlWakeAddressAll(ptr) ntdll.RtlWakeAddressAll
@ stdcall RtlWakeAddressSingle(ptr) ntdll.RtlWakeAddressSingle
@ stdcall RtlRunOnceInitialize(ptr) ntdll.RtlRunOnceInitialize
@ stdcall RtlRunOnceBeginInitialize(ptr long ptr) ntdll.RtlRunOnceBeginInitialize
@ stdcall RtlRunOnceComplete(ptr long ptr) ntdll.RtlRunOnceComplete
@ stdcall RtlRunOnceExecuteOnce(ptr ptr ptr ptr) ntdll.RtlRunOnceExecuteOnce
@ stdcall RtlWow64GetProcessMachines(ptr ptr ptr)

@ stdcall RtlConnectToSm(ptr ptr long ptr) SmConnectToSm
@ stdcall RtlSendMsgToSm(ptr ptr) SmSendMsgToSm
@ stdcall RtlLcidToLocaleName(long ptr long long)
@ stdcall RtlLocaleNameToLcid(wstr ptr long)
@ stdcall RtlCompareUnicodeStrings(wstr long wstr long long)
@ stdcall RtlGetCurrentProcessorNumberEx(ptr)
@ stdcall -arch=i386 RtlInterlockedPushListSListEx(ptr ptr ptr long)
@ stdcall -arch=!i386 RtlInterlockedPushListSListEx(ptr ptr ptr long) ntdll.RtlInterlockedPushListSList
@ stdcall RtlIsProcessorFeaturePresent(long)

@ stdcall RtlUnicodeToUTF8N(ptr long ptr wstr long)
@ stdcall RtlUTF8ToUnicodeN(ptr long ptr str long)

@ stdcall RtlIsNameInExpression(ptr ptr long ptr)

@ stdcall TpAllocCleanupGroup(ptr) ntdll.TpAllocCleanupGroup
@ stdcall TpAllocIoCompletion(ptr ptr ptr ptr ptr) ntdll.TpAllocIoCompletion
@ stdcall TpAllocPool(ptr ptr) ntdll.TpAllocPool
@ stdcall TpAllocTimer(ptr ptr ptr ptr) ntdll.TpAllocTimer
@ stdcall TpAllocWait(ptr ptr ptr ptr) ntdll.TpAllocWait
@ stdcall TpAllocWork(ptr ptr ptr ptr) ntdll.TpAllocWork
@ stdcall TpCallbackLeaveCriticalSectionOnCompletion(ptr ptr) ntdll.TpCallbackLeaveCriticalSectionOnCompletion
@ stdcall TpCallbackMayRunLong(ptr) ntdll.TpCallbackMayRunLong
@ stdcall TpCallbackReleaseMutexOnCompletion(ptr ptr) ntdll.TpCallbackReleaseMutexOnCompletion
@ stdcall TpCallbackReleaseSemaphoreOnCompletion(ptr ptr long) ntdll.TpCallbackReleaseSemaphoreOnCompletion
@ stdcall TpCallbackSetEventOnCompletion(ptr ptr) ntdll.TpCallbackSetEventOnCompletion
@ stdcall TpCallbackUnloadDllOnCompletion(ptr ptr) ntdll.TpCallbackUnloadDllOnCompletion
@ stdcall TpCancelAsyncIoOperation(ptr) ntdll.TpCancelAsyncIoOperation
@ stdcall TpDisassociateCallback(ptr) ntdll.TpDisassociateCallback
@ stdcall TpIsTimerSet(ptr) ntdll.TpIsTimerSet
@ stdcall TpPostWork(ptr) ntdll.TpPostWork
@ stdcall TpQueryPoolStackInformation(ptr ptr) ntdll.TpQueryPoolStackInformation
@ stdcall TpReleaseCleanupGroup(ptr) ntdll.TpReleaseCleanupGroup
@ stdcall TpReleaseCleanupGroupMembers(ptr long ptr) ntdll.TpReleaseCleanupGroupMembers
@ stdcall TpReleaseIoCompletion(ptr) ntdll.TpReleaseIoCompletion
@ stdcall TpReleasePool(ptr) ntdll.TpReleasePool
@ stdcall TpReleaseTimer(ptr) ntdll.TpReleaseTimer
@ stdcall TpReleaseWait(ptr) ntdll.TpReleaseWait
@ stdcall TpReleaseWork(ptr) ntdll.TpReleaseWork
@ stdcall TpSetPoolMaxThreads(ptr long) ntdll.TpSetPoolMaxThreads
@ stdcall TpSetPoolMinThreads(ptr long) ntdll.TpSetPoolMinThreads
@ stdcall TpSetPoolStackInformation(ptr ptr) ntdll.TpSetPoolStackInformation
@ stdcall TpSetTimer(ptr ptr long long) ntdll.TpSetTimer
@ stdcall TpSetWait(ptr long ptr) ntdll.TpSetWait
@ stdcall TpSimpleTryPost(ptr ptr ptr) ntdll.TpSimpleTryPost
@ stdcall TpStartAsyncIoOperation(ptr) ntdll.TpStartAsyncIoOperation
@ stdcall TpWaitForIoCompletion(ptr long) ntdll.TpWaitForIoCompletion
@ stdcall TpWaitForTimer(ptr long) ntdll.TpWaitForTimer
@ stdcall TpWaitForWait(ptr long) ntdll.TpWaitForWait
@ stdcall TpWaitForWork(ptr long) ntdll.TpWaitForWork
