
include_directories(${REACTOS_SOURCE_DIR}/win32ss)

# With the option, the D3DKMT services too: the WoW64 thunks import them from here
wddm_spec2def(win32u.dll win32u.spec win32u_wddm.spec)
# The i386 stubs of WoW64 (nested i386 build of an amd64 WoW64 tree) go to the
# 64-bit side through wow64cpu, as those of ntdll (sdk/include/asm/syscalls.inc).
# As in LiberNT.
if(WOW64_I386_RUNTIME AND ARCH STREQUAL "i386")
    set_source_files_properties(sys-stubs.S PROPERTIES COMPILE_DEFINITIONS WOW64_I386_RUNTIME)
endif()
add_asm_files(win32u_asm sys-stubs.S)

add_library(win32u MODULE
    main.c
    ${win32u_asm}
    ${CMAKE_CURRENT_BINARY_DIR}/win32u.def)

set_module_type(win32u module)
add_dependencies(win32u psdk)
add_cd_file(TARGET win32u DESTINATION reactos/system32 FOR all)

if (STACK_PROTECTOR)
    target_compile_options(win32u PRIVATE -fno-stack-protector)
endif()
