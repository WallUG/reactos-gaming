@echo off
if exist C:\nt6app\c16-ejecutado.txt goto :eof
echo 1> C:\nt6app\c16-ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
dbgprint --process --timeout 120 "C:\nt6app\mojoprobe.exe"
dbgprint NT6APP-DONE
