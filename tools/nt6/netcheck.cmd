@echo off
dbgprint NT6NET-START
ping -n 20 127.0.0.1 > nul
dbgprint NT6NET-IPCONFIG
dbgprint --process --timeout 60 "%WINDIR%\system32\ipconfig.exe /all"
dbgprint NT6NET-PING-GW
dbgprint --process --timeout 60 "%WINDIR%\system32\ping.exe -n 3 10.0.2.2"
dbgprint NT6NET-NSLOOKUP
dbgprint --process --timeout 60 "%WINDIR%\system32\nslookup.exe example.com 10.0.2.3"
for %%t in (getaddrinfo gethostname getnameinfo recv send ioctlsocket WSARecv WSAAsync WSAIoctl bind close) do (
    dbgprint NT6SUITE ws2_32 %%t
    dbgprint --process --timeout 120 "%WINDIR%\bin\ws2_32_apitest.exe %%t"
)
dbgprint NT6NET-DONE
