@echo off
if exist C:\nt6app\c31b-ejecutado.txt goto :eof
echo 1> C:\nt6app\c31b-ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
dbgprint --process --timeout 60 "C:\nt6app\pebprobe.exe"
dbgprint NT6APP-DONE
