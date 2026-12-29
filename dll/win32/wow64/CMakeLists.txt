# The 64-bit WoW64 layer: runs 32-bit code, thunks its system calls to the
# native ones. From LiberNT (dll/win32/wow64), itself from Wine.

spec2def(wow64.dll wow64.spec ADD_IMPORTLIB)

add_library(wow64 MODULE
    alpc.c
    file.c
    process.c
    registry.c
    rossyscall.c
    security.c
    sync.c
    syscall.c
    system.c
    unavailable.c
    virtual.c
    ${CMAKE_CURRENT_BINARY_DIR}/wow64_stubs.c
    ${CMAKE_CURRENT_BINARY_DIR}/wow64.def)

set_module_type(wow64 win32dll ENTRYPOINT DllMain 12)
target_compile_definitions(wow64 PRIVATE __WINESRC__)
# sysfuncs.h: the order of the system calls the i386 ntdll makes
target_include_directories(wow64 PRIVATE
    ${REACTOS_SOURCE_DIR}/ntoskrnl/include
    ${REACTOS_SOURCE_DIR}/sdk/include/reactos/subsys)
add_importlibs(wow64 ntdll)
add_dependencies(wow64 xdk psdk)
add_cd_file(TARGET wow64 DESTINATION reactos/system32 FOR all)
set_wine_module(wow64)
