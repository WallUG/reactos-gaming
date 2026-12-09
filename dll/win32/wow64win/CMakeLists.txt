# The win32k half of the WoW64 layer: the table of the 32-bit win32k system
# calls, in the order the i386 user32/gdi32/win32u of this tree make them.

spec2def(wow64win.dll wow64win.spec ADD_IMPORTLIB)

add_library(wow64win MODULE
    syscall.c
    ${CMAKE_CURRENT_BINARY_DIR}/wow64win.def)

set_module_type(wow64win win32dll ENTRYPOINT DllMain 12)
# w32ksvc32.h: the i386 order of the win32k system calls
target_include_directories(wow64win PRIVATE ${REACTOS_SOURCE_DIR}/win32ss)
add_importlibs(wow64win ntdll)
add_dependencies(wow64win psdk)
add_cd_file(TARGET wow64win DESTINATION reactos/system32 FOR all)
set_wine_module(wow64win)
