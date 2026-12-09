# PROJECT:     ReactOS Gaming (NT6)
# LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
# PURPOSE:     The i386 targets that make up SysWOW64
#
# Adapted from LiberNT (sdk/cmake/wow64_targets.cmake). wow64.cmake builds
# every target listed here in a nested i386 tree and checks that the list
# covers the DLLs they import, so a missing dependency fails the configure
# instead of failing at run time.

# DLLs. The static import closure of the programs below, plus the DLLs the
# console and the shell load at run time.
set(WOW64_I386_MODULES
    advapi32
    advapi32_vista
    dhcpcsvc
    gdi32
    iphlpapi
    kernel32
    kernel32_vista
    msvcrt
    netapi32
    ntdll
    ntdll_vista
    psapi
    rpcrt4
    secur32
    user32
    ws2_32
    ws2help
)

# Static libraries and other targets the nested build needs but that are not
# installed in SysWOW64.
set(WOW64_I386_AUXILIARY_MODULES)

# Programs
set(WOW64_I386_EXECUTABLES
    cmd
)
