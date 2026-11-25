@echo off
if exist C:\nt6app\c19-ejecutado.txt goto :eof
echo 1> C:\nt6app\c19-ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
dbgprint --process --timeout 60 "C:\nt6app\lockclose.exe"
dbgprint NT6APP-DONE
