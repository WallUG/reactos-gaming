; What kernel32 forwards since Windows 7 and 8, for the binaries of the WDDM stack
@ stdcall OpenProcessToken(long long ptr) advapi32.OpenProcessToken
@ stdcall RegCloseKey(long) advapi32.RegCloseKey
@ stdcall RegGetValueW(long wstr wstr long ptr ptr ptr) advapi32.RegGetValueW
@ stdcall RegOpenKeyExA(long str long long ptr) advapi32.RegOpenKeyExA
