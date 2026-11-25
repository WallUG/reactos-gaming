@echo off
if exist C:\nt6app\c13-ejecutado.txt goto :eof
echo 1> C:\nt6app\c13-ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
dbgprint --process --timeout 60 "C:\nt6app\flsprobe.exe"
dbgprint NT6FIBER
dbgprint --process --timeout 300 "C:\nt6app\kernel32_winetest.exe fiber"
dbgprint NT6APP-DONE
