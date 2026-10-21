@echo off
echo NT6REGTEST-START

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

dbgprint NT6REGTEST-DONE
