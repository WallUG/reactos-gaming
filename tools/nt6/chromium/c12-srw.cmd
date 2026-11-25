@echo off
if exist C:\nt6app\c12-ejecutado.txt goto :eof
echo 1> C:\nt6app\c12-ejecutado.txt
dbgprint NT6APP-START
cd /d C:\nt6app
dbgprint --process --timeout 120 "C:\nt6app\srwprobe.exe"
dbgprint NT6SYNC
dbgprint --process --timeout 600 "C:\nt6app\kernel32_winetest.exe sync"
dbgprint NT6APP-DONE
