@echo off
if exist C:\nt6app\c21-ejecutado.txt goto :eof
echo 1> C:\nt6app\c21-ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
dbgprint --process --timeout 90 "C:\nt6app\dupclose.exe"
dbgprint NT6APP-DONE
