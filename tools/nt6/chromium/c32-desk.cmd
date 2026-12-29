@echo off
if exist C:\nt6app\c32-ejecutado.txt goto :eof
echo 1> C:\nt6app\c32-ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
reg add "HKLM\SYSTEM\CurrentControlSet\Control\Windows" /v ErrorMode /t REG_DWORD /d 2 /f
dbgprint --process --timeout 120 "C:\nt6app\deskprobe.exe"
dbgprint NT6APP-DONE
