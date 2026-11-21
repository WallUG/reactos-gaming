@echo off
dbgprint NT6APP-START
ping -n 20 127.0.0.1 > nul
dbgprint --process --timeout 60 "%WINDIR%\system32\ipconfig.exe"
for %%h in (www.howsmyssl.com api.steampowered.com media.steampowered.com steamcdn-a.akamaihd.net cmp1-iad1.steamserver.net) do (
    dbgprint NT6TLS %%h
    dbgprint --process --timeout 120 "C:\nt6app\tlsprobe.exe %%h 443 /a/check"
)
dbgprint NT6TLS forced-tls12 www.howsmyssl.com
dbgprint --process --timeout 120 "C:\nt6app\tlsprobe.exe www.howsmyssl.com 443 /a/check tls12"
dbgprint NT6TLS steam-cmlist
dbgprint --process --timeout 120 "C:\nt6app\tlsprobe.exe api.steampowered.com 443 /ISteamDirectory/GetCMListForConnect/v1/?cellid=0&maxcount=5"
dbgprint NT6APP-DONE
