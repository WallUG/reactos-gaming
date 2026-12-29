@echo off
dbgprint NT6APP-START
rem Estres de escritura: 4 escritores paralelos generan ficheros grandes para agotar las vistas del cache (VACB)
mkdir C:\stress
set SRC=%WINDIR%\system32\ntoskrnl.exe
echo @echo off> C:\stress\w.cmd
echo for /l %%%%i in (1,1,60) do (copy /b %SRC%+%SRC%+%SRC%+%SRC%+%SRC%+%SRC%+%SRC%+%SRC% C:\stress\w%%1_%%%%i.bin ^> nul ^& echo ok%%1_%%%%i ^>^> C:\stress\log%%1.txt)>> C:\stress\w.cmd
dbgprint --process --timeout 20 "%WINDIR%\system32\cmd.exe /c type C:\stress\w.cmd"
start /b cmd /c C:\stress\w.cmd 1
start /b cmd /c C:\stress\w.cmd 2
start /b cmd /c C:\stress\w.cmd 3
start /b cmd /c C:\stress\w.cmd 4
dbgprint NT6STRESS-WAIT
ping -n 200 127.0.0.1 > nul
dbgprint NT6STRESS-COUNT
dbgprint --process --timeout 60 "%WINDIR%\system32\cmd.exe /c dir /-c C:\stress"
dbgprint NT6APP-DONE
