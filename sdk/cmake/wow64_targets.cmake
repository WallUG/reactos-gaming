# PROJECT:     ReactOS Gaming (NT6)
# LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
# PURPOSE:     The i386 targets that make up SysWOW64
#
# Adapted from LiberNT (sdk/cmake/wow64_targets.cmake). wow64.cmake builds
# every target listed here in a nested i386 tree and checks that the list
# covers the DLLs they import, so a missing dependency fails the configure
# instead of failing at run time.

# DLLs. The import closure (static and delay-loaded) of the programs below,
# plus the DLLs the console, the shell and a GUI program load at run time.
set(WOW64_I386_MODULES
    advapi32
    advapi32_vista
    advpack
    bcrypt
    browseui
    combase
    comctl32
    comdlg32
    coml2
    crypt32
    cryptnet
    cryptui
    dbghelp
    devmgr
    dhcpcsvc
    fmifs
    gdi32
    gdiplus
    ieframe
    imagehlp
    imm32
    iphlpapi
    kernel32
    kernel32_vista
    kernelbase_ros
    libjpeg
    libpng
    libtiff
    lpk
    mbedtls
    mlang
    mpr
    msimg32
    msvcrt
    netapi32
    newdev
    normaliz
    ntdll
    ntdll_vista
    ole32
    oleaut32
    powrprof
    propsys
    psapi
    rpcrt4
    samlib
    secur32
    setupapi
    shcore
    shdocvw
    shell32
    shlwapi
    urlmon
    user32
    userenv
    usp10
    uxtheme
    version
    windowscodecs
    wininet
    winmm
    winspool
    wintrust
    win32u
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
