@echo off
rem El marcador va al puerto de depuracion (y no a la consola) para poder
rem saber desde el log de serie cuando arranca el script.
dbgprint NT6REGTEST-START

rem Las variables de condicion del RTL: la espera y el despertar tienen que
rem emparejarse en el mismo evento con clave, y una espera con plazo tiene que
rem expirar sin colgar el proceso. Este grupo es el que vigila que un proceso
rem que se esta cerrando no se coma un assert al esperar.
if exist "%WINDIR%\bin\kernel32_winetest.exe" (
    dbgprint NT6SUITE kernel32_winetest sync
    dbgprint --process --timeout 300 "%WINDIR%\bin\kernel32_winetest.exe sync"
)

if exist "%WINDIR%\bin\nt6smp_apitest.exe" (
    dbgprint NT6SUITE Nt6SmpParallelism
    dbgprint --process --timeout 180 "%WINDIR%\bin\nt6smp_apitest.exe Nt6SmpParallelism"
    dbgprint NT6SUITE Nt6SmpKdContention
    dbgprint --process --timeout 180 "%WINDIR%\bin\nt6smp_apitest.exe Nt6SmpKdContention"
    dbgprint NT6SUITE Nt6SmpTlbCoherency
    dbgprint --process --timeout 180 "%WINDIR%\bin\nt6smp_apitest.exe Nt6SmpTlbCoherency"
    dbgprint NT6SUITE Nt6DevMgmtUninstall
    dbgprint --process --timeout 180 "%WINDIR%\bin\nt6smp_apitest.exe Nt6DevMgmtUninstall"
    dbgprint NT6SUITE Nt6PnpDeleteAndRetry
    dbgprint --process --timeout 180 "%WINDIR%\bin\nt6smp_apitest.exe Nt6PnpDeleteAndRetry"
    dbgprint NT6SUITE Nt6RealtekNetInf
    dbgprint --process --timeout 180 "%WINDIR%\bin\nt6smp_apitest.exe Nt6RealtekNetInf"
    dbgprint NT6SUITE Nt6RealtekHdaInf
    dbgprint --process --timeout 180 "%WINDIR%\bin\nt6smp_apitest.exe Nt6RealtekHdaInf"
    dbgprint NT6SUITE Nt6Ndis6Pnp
    dbgprint --process --timeout 180 "%WINDIR%\bin\nt6smp_apitest.exe Nt6Ndis6Pnp"
    dbgprint NT6SUITE Nt6SmpIphlpapi
    dbgprint --process --timeout 180 "%WINDIR%\bin\nt6smp_apitest.exe Nt6SmpIphlpapi"
)

rem The suites of the NT6 work are run one by one, so that the result of
rem each of them can be told apart in the log.
dbgprint NT6SUITE SetFileInformationByHandle
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe SetFileInformationByHandle"

dbgprint NT6SUITE VistaResourceAndTimer
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe VistaResourceAndTimer"

dbgprint NT6SUITE ConvertSecurityDescriptor
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe ConvertSecurityDescriptor"

dbgprint NT6SUITE ApiSet
dbgprint --process --timeout 180 "%WINDIR%\bin\apisetredir_apitest.exe ApiSet"

dbgprint NT6SUITE PsGetVersion
dbgprint --process --timeout 180 "%WINDIR%\bin\kmtest.exe PsGetVersion"

rem The whole kernel32 and advapi32 suites, one test at a time (the test
rem framework only runs one test per invocation). They give the baseline of
rem the open stubs of the Etapa 2.

dbgprint NT6SUITE kernel32 ActCtxWithXmlNamespaces
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe ActCtxWithXmlNamespaces"

dbgprint NT6SUITE kernel32 ConsoleCP
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe ConsoleCP"

dbgprint NT6SUITE kernel32 CreateProcess
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe CreateProcess"

dbgprint NT6SUITE kernel32 DefaultActCtx
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe DefaultActCtx"

dbgprint NT6SUITE kernel32 DeviceIoControl
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe DeviceIoControl"

dbgprint NT6SUITE kernel32 EnumSystemCodePages
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe EnumSystemCodePages"

dbgprint NT6SUITE kernel32 FLS
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe FLS"

dbgprint NT6SUITE kernel32 FindActCtxSectionStringW
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe FindActCtxSectionStringW"

dbgprint NT6SUITE kernel32 FindFiles
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe FindFiles"

dbgprint NT6SUITE kernel32 FormatMessage
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe FormatMessage"

dbgprint NT6SUITE kernel32 GetCPInfo
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe GetCPInfo"

dbgprint NT6SUITE kernel32 GetComputerNameEx
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe GetComputerNameEx"

dbgprint NT6SUITE kernel32 GetCurrentDirectory
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe GetCurrentDirectory"

dbgprint NT6SUITE kernel32 GetDriveType
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe GetDriveType"

dbgprint NT6SUITE kernel32 GetEnvironmentVariable
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe GetEnvironmentVariable"

dbgprint NT6SUITE kernel32 GetFinalPathNameByHandle
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe GetFinalPathNameByHandle"

dbgprint NT6SUITE kernel32 GetLocaleInfo
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe GetLocaleInfo"

dbgprint NT6SUITE kernel32 GetQueuedCompletionStatusEx
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe GetQueuedCompletionStatusEx"

dbgprint NT6SUITE kernel32 GetModuleFileName
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe GetModuleFileName"

dbgprint NT6SUITE kernel32 GetVolumeInformation
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe GetVolumeInformation"

dbgprint NT6SUITE kernel32 InitOnce
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe InitOnce"

dbgprint NT6SUITE kernel32 IsDBCSLeadByteEx
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe IsDBCSLeadByteEx"

dbgprint NT6SUITE kernel32 JapaneseCalendar
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe JapaneseCalendar"

dbgprint NT6SUITE kernel32 LCMapString
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe LCMapString"

dbgprint NT6SUITE kernel32 LoadLibraryExW
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe LoadLibraryExW"

dbgprint NT6SUITE kernel32 LocaleNameToLCID
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe LocaleNameToLCID"

dbgprint NT6SUITE kernel32 MailslotRead
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe MailslotRead"

dbgprint NT6SUITE kernel32 MultiByteToWideChar
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe MultiByteToWideChar"

dbgprint NT6SUITE kernel32 Pipes
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe Pipes"

dbgprint NT6SUITE kernel32 PrivMoveFileIdentityW
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe PrivMoveFileIdentityW"

dbgprint NT6SUITE kernel32 QueueUserAPC
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe QueueUserAPC"

dbgprint NT6SUITE kernel32 ReadFile
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe ReadFile"

dbgprint NT6SUITE kernel32 SetComputerNameExW
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe SetComputerNameExW"

dbgprint NT6SUITE kernel32 SetConsoleWindowInfo
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe SetConsoleWindowInfo"

dbgprint NT6SUITE kernel32 SetCurrentDirectory
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe SetCurrentDirectory"

dbgprint NT6SUITE kernel32 SetFileInformationByHandle
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe SetFileInformationByHandle"

dbgprint NT6SUITE kernel32 SetUnhandledExceptionFilter
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe SetUnhandledExceptionFilter"

dbgprint NT6SUITE kernel32 SystemFirmware
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe SystemFirmware"

dbgprint NT6SUITE kernel32 TerminateProcess
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe TerminateProcess"

dbgprint NT6SUITE kernel32 TunnelCache
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe TunnelCache"

dbgprint NT6SUITE kernel32 UEFIFirmware
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe UEFIFirmware"

dbgprint NT6SUITE kernel32 VistaResourceAndTimer
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe VistaResourceAndTimer"

dbgprint NT6SUITE kernel32 WideCharToMultiByte
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe WideCharToMultiByte"

dbgprint NT6SUITE kernel32 WriteFile
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe WriteFile"

dbgprint NT6SUITE kernel32 dosdev
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe dosdev"

dbgprint NT6SUITE kernel32 interlck
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe interlck"

dbgprint NT6SUITE kernel32 lstrcpynW
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe lstrcpynW"

dbgprint NT6SUITE kernel32 lstrlen
dbgprint --process --timeout 180 "%WINDIR%\bin\kernel32_apitest.exe lstrlen"

dbgprint NT6SUITE advapi32 ConvertSecurityDescriptor
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe ConvertSecurityDescriptor"

dbgprint NT6SUITE advapi32 CreateService
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe CreateService"

dbgprint NT6SUITE advapi32 DuplicateTokenEx
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe DuplicateTokenEx"

dbgprint NT6SUITE advapi32 HKEY_CLASSES_ROOT
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe HKEY_CLASSES_ROOT"

dbgprint NT6SUITE advapi32 Hash
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe Hash"

dbgprint NT6SUITE advapi32 IsTextUnicode
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe IsTextUnicode"

dbgprint NT6SUITE advapi32 LockServiceDatabase
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe LockServiceDatabase"

dbgprint NT6SUITE advapi32 QueryServiceConfig2
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe QueryServiceConfig2"

dbgprint NT6SUITE advapi32 RegCreateKeyEx
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe RegCreateKeyEx"

dbgprint NT6SUITE advapi32 RegEnumKey
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe RegEnumKey"

dbgprint NT6SUITE advapi32 RegEnumValueW
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe RegEnumValueW"

dbgprint NT6SUITE advapi32 RegOpenKeyExW
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe RegOpenKeyExW"

dbgprint NT6SUITE advapi32 RegQueryInfoKey
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe RegQueryInfoKey"

dbgprint NT6SUITE advapi32 RegQueryValueExW
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe RegQueryValueExW"

dbgprint NT6SUITE advapi32 RtlEncryptMemory
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe RtlEncryptMemory"

dbgprint NT6SUITE advapi32 SaferIdentifyLevel
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe SaferIdentifyLevel"

dbgprint NT6SUITE advapi32 ServiceArgs
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe ServiceArgs"

dbgprint NT6SUITE advapi32 ServiceEnv
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe ServiceEnv"

dbgprint NT6SUITE advapi32 ServiceNetwork
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe ServiceNetwork"

dbgprint NT6SUITE advapi32 eventlog_supp
dbgprint --process --timeout 180 "%WINDIR%\bin\advapi32_apitest.exe eventlog_supp"

rem The WDDM graphics kernel suite needs the DXGKrnl driver, which is only
rem built for the images with the Vista export set. The test binary is in the
rem cabinet, so its presence is what tells the suite apart from the others.
if exist "%WINDIR%\bin\dxgkrnl_apitest.exe" (
    dbgprint NT6SUITE dxgkrnl StartDxgKrnl
    dbgprint --process --timeout 180 "%WINDIR%\bin\dxgkrnl_apitest.exe StartDxgKrnl"
)

rem The handshake test needs the driver as well: it loads it, opens
rem \Device\DxgKrnl and asks for the DpiInitialize pointer with
rem IOCTL_VIDEO_DDI_FUNC_REGISTER. It goes after the suite above so the
rem driver is already loaded and the state of its service stays consistent.
if exist "%WINDIR%\system32\drivers\dxgkrnl.sys" (
    dbgprint NT6SUITE dxgkrnl DxgKrnlHandshake
    dbgprint --process --timeout 180 "%WINDIR%\bin\kmtest.exe DxgKrnlHandshake"
)

rem The display-only miniport goes last: it registers with dxgkrnl through
rem the same IOCTL, and dxgkrnl then calls its AddDevice and StartDevice.
if exist "%WINDIR%\system32\drivers\wddm_dod.sys" (
    dbgprint NT6SUITE dxgkrnl StartWddmDod
    dbgprint --process --timeout 180 "%WINDIR%\bin\dxgkrnl_apitest.exe StartWddmDod"
)

rem El adaptador real del miniport (E6.27): se abre el adaptador con
rem D3DKMTOpenAdapterFromHdc, se lee su identidad con
rem D3DKMTQueryAdapterInfo (vendor 0x10DE, el device de la GT 710 y sus
rem BAR0/BAR1/BAR2) y se ejercita de punta a punta la cadena de overlays
rem (crear, voltear, destruir), que llega hasta DxgkDdiFlipOverlay en el
rem miniport.
if exist "%WINDIR%\system32\drivers\wddm_dod.sys" (
    dbgprint NT6SUITE dxgkrnl WddmNvAdapter
    dbgprint --process --timeout 180 "%WINDIR%\bin\dxgkrnl_apitest.exe WddmNvAdapter"
)

rem win32k asks dxgkrnl for the win32k<->dxgkrnl interface and opens the
rem adapter of display-only through it.
if exist "%WINDIR%\system32\drivers\wddm_dod.sys" (
    dbgprint NT6SUITE dxgkrnl D3dkmtOpenAdapter
    dbgprint --process --timeout 180 "%WINDIR%\bin\dxgkrnl_apitest.exe D3dkmtOpenAdapter"
)

rem The VidPn path of dxgkrnl: the ownership of the source, the commit of the
rem VidPn and the present of the source to the display-only miniport.
if exist "%WINDIR%\system32\drivers\wddm_dod.sys" (
    dbgprint NT6SUITE dxgkrnl DxgkrnlVidPn
    dbgprint --process --timeout 180 "%WINDIR%\bin\dxgkrnl_apitest.exe DxgkrnlVidPn"
)

rem The synchronization objects of dxgkrnl: the mutex and the semaphore, the
rem wait with a deadline, the signal and the cancellation of a pending wait.
if exist "%WINDIR%\system32\drivers\wddm_dod.sys" (
    dbgprint NT6SUITE dxgkrnl DxgkrnlSync
    dbgprint --process --timeout 180 "%WINDIR%\bin\dxgkrnl_apitest.exe DxgkrnlSync"
)
rem The allocations of dxgkrnl: create and destroy without leaks, and the
rem residency that answers where each allocation is.
if exist "%WINDIR%\system32\drivers\wddm_dod.sys" (
    dbgprint NT6SUITE dxgkrnl DxgkrnlAlloc
    dbgprint --process --timeout 180 "%WINDIR%\bin\dxgkrnl_apitest.exe DxgkrnlAlloc"
)

rem The scheduler of dxgkrnl: two contexts with different priorities compete
rem for the GPU, and the idle wait serves the pending work.
if exist "%WINDIR%\system32\drivers\wddm_dod.sys" (
    dbgprint NT6SUITE dxgkrnl DxgkrnlSched
    dbgprint --process --timeout 180 "%WINDIR%\bin\dxgkrnl_apitest.exe DxgkrnlSched"
)

rem The present path of dxgkrnl with a buffer model: the kernel delivers
rem the surface to the miniport without copying the pixels to the screen,
rem and the miniport has to receive it with the right rectangles.
if exist "%WINDIR%\system32\drivers\wddm_dod.sys" (
    dbgprint NT6SUITE dxgkrnl DxgkrnlPresentSurface
    dbgprint --process --timeout 180 "%WINDIR%\bin\dxgkrnl_apitest.exe DxgkrnlPresentSurface"
)

rem The handover between dxgkrnl and the compositor: the compositor is
rem another process, the kernel hands the frame over to it and waits for
rem the frame composed, and the miniport has to receive the surface with
rem the pixels already composed.
if exist "%WINDIR%\system32\drivers\wddm_dod.sys" (
    dbgprint NT6SUITE dxgkrnl DxgkrnlCompositor
    dbgprint --process --timeout 180 "%WINDIR%\bin\dxgkrnl_apitest.exe DxgkrnlCompositor"
)

rem The exclusive ownership of the VidPn source and the handover of the
rem screen with the compositor: the client takes the source in exclusive,
rem releases it (the screen goes back to the compositor) and takes it
rem again (the compositor hands the screen over).
if exist "%WINDIR%\system32\drivers\wddm_dod.sys" (
    dbgprint NT6SUITE dxgkrnl DxgkrnlOwnership
    dbgprint --process --timeout 180 "%WINDIR%\bin\dxgkrnl_apitest.exe DxgkrnlOwnership"
)

rem The contract of the D3DKMT exports of gdi32: the display-only subset
rem has to work from end to end and the calls that need a real GPU have
rem to say that this system cannot do them.
dbgprint NT6SUITE gdi32 D3dkmtContract
dbgprint --process --timeout 180 "%WINDIR%\bin\gdi32_apitest.exe D3dkmtContract"

rem The device properties by DEVPKEY: the kernel has to give the same
rem values that the registry of the instance has, and writing a property
rem has to work from end to end.
if exist "%WINDIR%\bin\pnp_apitest.exe" (
    dbgprint NT6SUITE PnpDevProps
    dbgprint --process --timeout 180 "%WINDIR%\bin\pnp_apitest.exe PnpDevProps"
)

rem The processor numbering contract of the kernel: the index of every
rem active processor has to lead to its processor number and back.
if exist "%WINDIR%\bin\KeProcessorNumber_drv.sys" (
    dbgprint NT6SUITE KeProcessorNumber
    dbgprint --process --timeout 180 "%WINDIR%\bin\kmtest.exe KeProcessorNumber"
)

rem The processor group enumeration contract of the kernel: the number
rem of groups, the processors of each group and the current one.
if exist "%WINDIR%\bin\KeProcessorGroup_drv.sys" (
    dbgprint NT6SUITE KeProcessorGroup
    dbgprint --process --timeout 180 "%WINDIR%\bin\kmtest.exe KeProcessorGroup"
)

rem The processor node contract of the kernel: the highest node, the
rem current one, the affinity of the active processors and the maximum
rem number of processors of a node.
if exist "%WINDIR%\bin\KeProcessorNode_drv.sys" (
    dbgprint NT6SUITE KeProcessorNode
    dbgprint --process --timeout 180 "%WINDIR%\bin\kmtest.exe KeProcessorNode"
)

rem The thread affinity contract of the kernel: the system affinity
rem of the thread, its revert and the group variant of both.
if exist "%WINDIR%\bin\KeThreadAffinity_drv.sys" (
    dbgprint NT6SUITE KeThreadAffinity
    dbgprint --process --timeout 180 "%WINDIR%\bin\kmtest.exe KeThreadAffinity"
)

rem The processor relationship contract of the kernel: the core, the
rem group, the node and the package of a processor, and the size of
rem the buffer that the kernel needs to answer the query.
if exist "%WINDIR%\bin\KeLogicalProcessorRelationship_drv.sys" (
    dbgprint NT6SUITE KeLogicalProcessorRelationship
    dbgprint --process --timeout 180 "%WINDIR%\bin\kmtest.exe KeLogicalProcessorRelationship"
)

rem The processor change callback contract of the kernel: the
rem registration of a callback, the notification of the
rem processors that already exist and the removal of it.
if exist "%WINDIR%\bin\KeProcessorChangeCallback_drv.sys" (
    dbgprint NT6SUITE KeProcessorChangeCallback
    dbgprint --process --timeout 180 "%WINDIR%\bin\kmtest.exe KeProcessorChangeCallback"
)

rem The target processor DPC contract of the kernel: the processor
rem that a DPC is directed to, and the rejection of the requests
rem that cannot be satisfied.
if exist "%WINDIR%\bin\KeTargetProcessorDpc_drv.sys" (
    dbgprint NT6SUITE KeTargetProcessorDpc
    dbgprint --process --timeout 180 "%WINDIR%\bin\kmtest.exe KeTargetProcessorDpc"
)

rem The extended processor state contract of the kernel: the state of
rem the floating point and SIMD registers, the round trip of that
rem state and the rejection of the requests that cannot be
rem satisfied.
if exist "%WINDIR%\bin\KeExtendedProcessorState_drv.sys" (
    dbgprint NT6SUITE KeExtendedProcessorState
    dbgprint --process --timeout 180 "%WINDIR%\bin\kmtest.exe KeExtendedProcessorState"
)

rem The NT 6.0 layout contract of the executive thread and process
rem objects: the sizes and the offsets of the members that the
rem contract pins down.
if exist "%WINDIR%\bin\PsProcessLayout_drv.sys" (
    dbgprint NT6SUITE PsProcessLayout
    dbgprint --process --timeout 180 "%WINDIR%\bin\kmtest.exe PsProcessLayout"
)

rem The kernel mode CNG (BCrypt* in ksecdd.sys): the driver de audio HDA de
rem Realtek depende de estas doce funciones.
if exist "%WINDIR%\bin\KsecBCrypt_drv.sys" (
    dbgprint NT6SUITE KsecBCrypt
    dbgprint --process --timeout 180 "%WINDIR%\bin\kmtest.exe KsecBCrypt"
)

rem The NT 6.0 implicit activation context has to redirect the window
rem classes to their versioned name, and an API set with an in-tree
rem equivalent has to load and its function has to work.
if exist "%WINDIR%\bin\nt6actctx_apitest.exe" (
    dbgprint NT6SUITE Nt6ActCtx
    dbgprint --process --timeout 180 "%WINDIR%\bin\nt6actctx_apitest.exe Nt6ActCtx"
)

if exist "%WINDIR%\bin\nt6appv6_apitest.exe" (
    dbgprint NT6SUITE Nt6AppV6
    dbgprint --process --timeout 180 "%WINDIR%\bin\nt6appv6_apitest.exe Nt6AppV6"
)

rem The translation of the commands of WDDM to the commands of Vulkan (R7).
if exist "%WINDIR%\bin\wddmvulkan_apitest.exe" (
    dbgprint NT6SUITE WddmVulkan
    dbgprint --process --timeout 180 "%WINDIR%\bin\wddmvulkan_apitest.exe WddmVulkan"
)

rem The ICD of Vulkan over WDDM: the interface with the loader (the three
rem functions of the version 5) and the commands translated that the
rem extension of debug exposes.
if exist "%WINDIR%\bin\wddmicd_apitest.exe" (
    dbgprint NT6SUITE WddmIcd
    dbgprint --process --timeout 180 "%WINDIR%\bin\wddmicd_apitest.exe WddmIcd"
)

if exist "%WINDIR%\bin\nt6audio_apitest.exe" (
    dbgprint NT6SUITE Nt6AudioFfmpeg
    dbgprint --process --timeout 180 "%WINDIR%\bin\nt6audio_apitest.exe Nt6AudioFfmpeg"
    dbgprint NT6SUITE Nt6AudioWave
    dbgprint --process --timeout 180 "%WINDIR%\bin\nt6audio_apitest.exe Nt6AudioWave"
    dbgprint NT6SUITE Nt6AudioMMDevice
    dbgprint --process --timeout 180 "%WINDIR%\bin\nt6audio_apitest.exe Nt6AudioMMDevice"
    dbgprint NT6SUITE Nt6AudioClient
    dbgprint --process --timeout 180 "%WINDIR%\bin\nt6audio_apitest.exe Nt6AudioClient"
)

dbgprint NT6REGTEST-DONE
