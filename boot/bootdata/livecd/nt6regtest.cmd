@echo off
rem El marcador va al puerto de depuracion (y no a la consola) para poder
rem saber desde el log de serie cuando arranca el script.
dbgprint NT6REGTEST-START

rem The suites of the NT6 work are run one by one, so that the result of
rem each of them can be told apart in the log.
echo --- SetFileInformationByHandle
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe SetFileInformationByHandle"

echo --- VistaResourceAndTimer
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe VistaResourceAndTimer"

echo --- ConvertSecurityDescriptor
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe ConvertSecurityDescriptor"

echo --- ApiSet
dbgprint --process "%WINDIR%\bin\apisetredir_apitest.exe ApiSet"

echo --- PsGetVersion
dbgprint --process "%WINDIR%\bin\kmtest.exe PsGetVersion"

rem The whole kernel32 and advapi32 suites, one test at a time (the test
rem framework only runs one test per invocation). They give the baseline of
rem the open stubs of the Etapa 2.

echo --- kernel32 ActCtxWithXmlNamespaces
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe ActCtxWithXmlNamespaces"

echo --- kernel32 ConsoleCP
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe ConsoleCP"

echo --- kernel32 CreateProcess
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe CreateProcess"

echo --- kernel32 DefaultActCtx
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe DefaultActCtx"

echo --- kernel32 DeviceIoControl
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe DeviceIoControl"

echo --- kernel32 EnumSystemCodePages
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe EnumSystemCodePages"

echo --- kernel32 FLS
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe FLS"

echo --- kernel32 FindActCtxSectionStringW
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe FindActCtxSectionStringW"

echo --- kernel32 FindFiles
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe FindFiles"

echo --- kernel32 FormatMessage
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe FormatMessage"

echo --- kernel32 GetCPInfo
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe GetCPInfo"

echo --- kernel32 GetComputerNameEx
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe GetComputerNameEx"

echo --- kernel32 GetCurrentDirectory
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe GetCurrentDirectory"

echo --- kernel32 GetDriveType
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe GetDriveType"

echo --- kernel32 GetEnvironmentVariable
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe GetEnvironmentVariable"

echo --- kernel32 GetFinalPathNameByHandle
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe GetFinalPathNameByHandle"

echo --- kernel32 GetLocaleInfo
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe GetLocaleInfo"

echo --- kernel32 GetModuleFileName
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe GetModuleFileName"

echo --- kernel32 GetVolumeInformation
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe GetVolumeInformation"

echo --- kernel32 InitOnce
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe InitOnce"

echo --- kernel32 IsDBCSLeadByteEx
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe IsDBCSLeadByteEx"

echo --- kernel32 JapaneseCalendar
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe JapaneseCalendar"

echo --- kernel32 LCMapString
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe LCMapString"

echo --- kernel32 LoadLibraryExW
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe LoadLibraryExW"

echo --- kernel32 LocaleNameToLCID
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe LocaleNameToLCID"

echo --- kernel32 MailslotRead
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe MailslotRead"

echo --- kernel32 MultiByteToWideChar
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe MultiByteToWideChar"

echo --- kernel32 Pipes
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe Pipes"

echo --- kernel32 PrivMoveFileIdentityW
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe PrivMoveFileIdentityW"

echo --- kernel32 QueueUserAPC
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe QueueUserAPC"

echo --- kernel32 ReadFile
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe ReadFile"

echo --- kernel32 SetComputerNameExW
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe SetComputerNameExW"

echo --- kernel32 SetConsoleWindowInfo
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe SetConsoleWindowInfo"

echo --- kernel32 SetCurrentDirectory
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe SetCurrentDirectory"

echo --- kernel32 SetFileInformationByHandle
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe SetFileInformationByHandle"

echo --- kernel32 SetUnhandledExceptionFilter
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe SetUnhandledExceptionFilter"

echo --- kernel32 SystemFirmware
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe SystemFirmware"

echo --- kernel32 TerminateProcess
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe TerminateProcess"

echo --- kernel32 TunnelCache
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe TunnelCache"

echo --- kernel32 UEFIFirmware
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe UEFIFirmware"

echo --- kernel32 VistaResourceAndTimer
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe VistaResourceAndTimer"

echo --- kernel32 WideCharToMultiByte
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe WideCharToMultiByte"

echo --- kernel32 WriteFile
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe WriteFile"

echo --- kernel32 dosdev
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe dosdev"

echo --- kernel32 interlck
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe interlck"

echo --- kernel32 lstrcpynW
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe lstrcpynW"

echo --- kernel32 lstrlen
dbgprint --process "%WINDIR%\bin\kernel32_apitest.exe lstrlen"

echo --- advapi32 ConvertSecurityDescriptor
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe ConvertSecurityDescriptor"

echo --- advapi32 CreateService
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe CreateService"

echo --- advapi32 DuplicateTokenEx
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe DuplicateTokenEx"

echo --- advapi32 HKEY_CLASSES_ROOT
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe HKEY_CLASSES_ROOT"

echo --- advapi32 Hash
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe Hash"

echo --- advapi32 IsTextUnicode
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe IsTextUnicode"

echo --- advapi32 LockServiceDatabase
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe LockServiceDatabase"

echo --- advapi32 QueryServiceConfig2
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe QueryServiceConfig2"

echo --- advapi32 RegCreateKeyEx
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe RegCreateKeyEx"

echo --- advapi32 RegEnumKey
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe RegEnumKey"

echo --- advapi32 RegEnumValueW
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe RegEnumValueW"

echo --- advapi32 RegOpenKeyExW
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe RegOpenKeyExW"

echo --- advapi32 RegQueryInfoKey
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe RegQueryInfoKey"

echo --- advapi32 RegQueryValueExW
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe RegQueryValueExW"

echo --- advapi32 RtlEncryptMemory
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe RtlEncryptMemory"

echo --- advapi32 SaferIdentifyLevel
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe SaferIdentifyLevel"

echo --- advapi32 ServiceArgs
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe ServiceArgs"

echo --- advapi32 ServiceEnv
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe ServiceEnv"

echo --- advapi32 ServiceNetwork
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe ServiceNetwork"

echo --- advapi32 eventlog_supp
dbgprint --process "%WINDIR%\bin\advapi32_apitest.exe eventlog_supp"

dbgprint NT6REGTEST-DONE
