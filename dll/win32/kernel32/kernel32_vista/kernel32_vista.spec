
@ stdcall InitOnceBeginInitialize(ptr long ptr ptr)
@ stdcall InitOnceComplete(ptr long ptr)
@ stdcall InitOnceExecuteOnce(ptr ptr ptr ptr)
@ stdcall InitOnceInitialize(ptr) NTDLL.RtlRunOnceInitialize

@ stdcall GetFileInformationByHandleEx(long long ptr long)
@ stdcall SetFileInformationByHandle(long long ptr long)
@ stdcall CreateWaitableTimerExA(ptr str long long)
@ stdcall CreateWaitableTimerExW(ptr wstr long long)
@ stdcall EnumResourceLanguagesExA(long str str ptr long long long)
@ stdcall EnumResourceLanguagesExW(long wstr wstr ptr long long long)
@ stdcall EnumResourceNamesExA(long str str ptr long long long)
@ stdcall EnumResourceNamesExW(long wstr wstr ptr long long long)
@ stdcall EnumResourceTypesExA(long ptr long long long)
@ stdcall EnumResourceTypesExW(long ptr long long long)
@ stdcall -ret64 GetTickCount64()

@ stdcall InitializeSRWLock(ptr)
@ stdcall AcquireSRWLockExclusive(ptr)
@ stdcall AcquireSRWLockShared(ptr)
@ stdcall ReleaseSRWLockExclusive(ptr)
@ stdcall ReleaseSRWLockShared(ptr)
@ stdcall TryAcquireSRWLockExclusive(ptr) ntdll_vista.RtlTryAcquireSRWLockExclusive

@ stdcall InitializeConditionVariable(ptr)
@ stdcall SleepConditionVariableCS(ptr ptr long)
@ stdcall SleepConditionVariableSRW(ptr ptr long long)
@ stdcall WakeAllConditionVariable(ptr)
@ stdcall WakeConditionVariable(ptr)

@ stdcall InitializeCriticalSectionEx(ptr long long)

@ stdcall GetFirmwareEnvironmentVariableExA(str str ptr long long)
@ stdcall GetFirmwareEnvironmentVariableExW(wstr wstr ptr long long)
@ stdcall GetFirmwareType(ptr)
@ stdcall SetFirmwareEnvironmentVariableExA(str str ptr long long)
@ stdcall SetFirmwareEnvironmentVariableExW(str str ptr long long)

@ stdcall ApplicationRecoveryFinished(long)
@ stdcall ApplicationRecoveryInProgress(ptr)
@ stdcall CreateSymbolicLinkA(str str long)
@ stdcall CreateSymbolicLinkW(wstr wstr long)
@ stdcall EnumSystemLocalesEx(ptr long long ptr)
@ stdcall GetApplicationRecoveryCallback(ptr ptr ptr ptr ptr)
@ stdcall GetApplicationRestart(ptr wstr ptr ptr)
@ stdcall GetFileBandwidthReservation(ptr ptr ptr ptr ptr ptr)
@ stdcall GetFileMUIInfo(long wstr ptr ptr)
@ stdcall GetFileMUIPath(long wstr wstr ptr wstr ptr ptr)
@ stdcall GetFinalPathNameByHandleA(ptr str long long)
@ stdcall GetFinalPathNameByHandleW(ptr wstr long long)
@ stdcall GetLocaleInfoEx(wstr long ptr long)
@ stdcall GetSystemDefaultLocaleName(ptr long)
@ stdcall GetSystemPreferredUILanguages(long ptr wstr ptr)
@ stdcall GetThreadPreferredUILanguages(long ptr wstr ptr)
@ stdcall GetThreadUILanguage()
@ stdcall GetUILanguageInfo(long wstr wstr ptr ptr)
@ stdcall GetUserDefaultLocaleName(wstr long)
@ stdcall GetUserPreferredUILanguages(long ptr wstr ptr)
@ stdcall IsValidLocaleName(wstr)
@ stdcall LCIDToLocaleName(long wstr long long)
@ stdcall LocaleNameToLCID(wstr long)
@ stdcall OpenFileById(ptr ptr long long ptr long)
@ stdcall QueryFullProcessImageNameA(ptr long ptr ptr)
@ stdcall QueryFullProcessImageNameW(ptr long ptr ptr)
@ stdcall RegisterApplicationRecoveryCallback(ptr ptr long long)
@ stdcall RegisterApplicationRestart(wstr long)
@ stdcall SetFileBandwidthReservation(ptr long long long ptr ptr)
@ stdcall SetThreadPreferredUILanguages(long wstr ptr)
@ stdcall CompareStringOrdinal(ptr long ptr long long)

@ stdcall CloseThreadpool(ptr) ntdll_vista.TpReleasePool
@ stdcall CloseThreadpoolCleanupGroup(ptr) ntdll_vista.TpReleaseCleanupGroup
@ stdcall CloseThreadpoolCleanupGroupMembers(ptr long ptr) ntdll_vista.TpReleaseCleanupGroupMembers
@ stdcall CloseThreadpoolIo(ptr) ntdll_vista.TpReleaseIoCompletion
@ stdcall CloseThreadpoolTimer(ptr) ntdll_vista.TpReleaseTimer
@ stdcall CloseThreadpoolWait(ptr) ntdll_vista.TpReleaseWait
@ stdcall CloseThreadpoolWork(ptr) ntdll_vista.TpReleaseWork
@ stdcall CreateThreadpool(ptr)
@ stdcall CreateThreadpoolCleanupGroup()
@ stdcall CreateThreadpoolTimer(ptr ptr ptr)
@ stdcall CreateThreadpoolWait(ptr ptr ptr)
@ stdcall CreateThreadpoolWork(ptr ptr ptr)
@ stdcall FreeLibraryWhenCallbackReturns(ptr ptr) ntdll_vista.TpCallbackUnloadDllOnCompletion
@ stdcall GetNamedPipeClientProcessId(ptr ptr)
@ stdcall GetProductInfo(long long long long ptr) ntdll_vista.RtlGetProductInfo
@ stdcall GetSystemTimePreciseAsFileTime(ptr) kernel32.GetSystemTimeAsFileTime
@ stdcall GetThreadDescription(ptr ptr) # Win 10
@ stdcall SetThreadDescription(ptr wstr) # Win 10
@ stdcall SetThreadpoolThreadMaximum(ptr long) ntdll_vista.TpSetPoolMaxThreads
@ stdcall SetThreadpoolThreadMinimum(ptr long) ntdll_vista.TpSetPoolMinThreads
@ stdcall SetThreadpoolTimer(ptr ptr long long) ntdll_vista.TpSetTimer
@ stdcall SetThreadpoolWait(ptr long ptr) ntdll_vista.TpSetWait
@ stdcall SubmitThreadpoolWork(ptr) ntdll_vista.TpPostWork
@ stdcall TrySubmitThreadpoolCallback(ptr ptr ptr)
@ stdcall WaitForThreadpoolIoCallbacks(ptr long) ntdll_vista.TpWaitForIoCompletion
@ stdcall WaitForThreadpoolTimerCallbacks(ptr long) ntdll_vista.TpWaitForTimer
@ stdcall WaitForThreadpoolWaitCallbacks(ptr long) ntdll_vista.TpWaitForWait
@ stdcall WaitForThreadpoolWorkCallbacks(ptr long) ntdll_vista.TpWaitForWork

@ stdcall DiscardVirtualMemory(ptr long)
@ stdcall GetActiveProcessorCount(long)
@ stdcall GetCurrentThreadStackLimits(ptr ptr)
@ stdcall GetMaximumProcessorCount(long)
@ stdcall GetMaximumProcessorGroupCount()
@ stdcall GetPackagePathByFullName(wstr ptr ptr)
@ stdcall GetPackagesByPackageFamily(wstr ptr ptr ptr ptr)
@ stdcall GetProcessInformation(ptr long ptr long)
@ stdcall GetProcessMitigationPolicy(ptr long ptr long)
@ stdcall PowerClearRequest(ptr long)
@ stdcall PowerCreateRequest(ptr)
@ stdcall PowerSetRequest(ptr long)
@ stdcall PrefetchVirtualMemory(ptr long ptr long)
@ stdcall ResolveLocaleName(wstr ptr long)
@ stdcall SetProcessInformation(ptr long ptr long)
@ stdcall SetProcessMitigationPolicy(long ptr long)
@ stdcall SetThreadInformation(ptr long ptr long)
@ stdcall WerRegisterRuntimeExceptionModule(wstr ptr)
@ stdcall WerUnregisterRuntimeExceptionModule(wstr ptr)
@ stdcall DeleteProcThreadAttributeList(ptr)
@ stdcall GetDynamicTimeZoneInformation(ptr)
@ stdcall GetNamedPipeServerProcessId(ptr ptr)
@ stdcall GetThreadGroupAffinity(ptr ptr)
@ stdcall InitializeProcThreadAttributeList(ptr long long ptr)
@ stdcall SetProcessDEPPolicy(long)
@ stdcall UpdateProcThreadAttribute(ptr long long ptr long ptr ptr)
@ stdcall WaitOnAddress(ptr ptr long long)
@ stdcall WakeByAddressAll(ptr) ntdll_vista.RtlWakeAddressAll
@ stdcall WakeByAddressSingle(ptr) ntdll_vista.RtlWakeAddressSingle
@ stdcall CancelIoEx(ptr ptr)
@ stdcall CompareObjectHandles(ptr ptr)
@ stdcall CreateRemoteThreadEx(ptr ptr long ptr ptr long ptr ptr)
@ stdcall QueryIdleProcessorCycleTime(ptr ptr)
@ stdcall QueryInterruptTime(ptr)
@ stdcall QueryInterruptTimePrecise(ptr)
@ stdcall QueryProcessCycleTime(ptr ptr)
@ stdcall QueryThreadCycleTime(ptr ptr)
@ stdcall QueryUnbiasedInterruptTime(ptr)
@ stdcall QueryUnbiasedInterruptTimePrecise(ptr)
@ stdcall GetThreadErrorMode()
@ stdcall SetThreadErrorMode(long ptr)
@ stdcall CallbackMayRunLong(ptr)
@ stdcall CancelSynchronousIo(ptr)
@ stdcall FlushProcessWriteBuffers()
@ stdcall GetProcessDEPPolicy(ptr ptr ptr)
@ stdcall GetSystemDEPPolicy()
@ stdcall VirtualAllocExNuma(ptr ptr long long long long)
@ stdcall MapViewOfFileExNuma(ptr long long long long ptr long)
@ stdcall CreateFileMappingNumaA(ptr ptr long long long str long)
@ stdcall CreateFileMappingNumaW(ptr ptr long long long wstr long)
@ stdcall AllocateUserPhysicalPagesNuma(ptr ptr ptr long)
@ stdcall Wow64GetThreadContext(ptr ptr)
@ stdcall Wow64SetThreadContext(ptr ptr)
@ stdcall Wow64SuspendThread(ptr)
@ stdcall RaiseFailFastException(ptr ptr long)
@ stdcall SetStdHandleEx(long ptr ptr)
@ stdcall UnregisterApplicationRestart()
@ stdcall UnregisterApplicationRecoveryCallback()
@ stdcall GetApplicationRestartSettings(ptr ptr ptr ptr)
@ stdcall GetPhysicallyInstalledSystemMemory(ptr)
