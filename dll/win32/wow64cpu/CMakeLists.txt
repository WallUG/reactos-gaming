# The x86 CPU backend of WoW64: switches between 64-bit and 32-bit code with
# far jumps. From LiberNT (dll/win32/wow64cpu), itself from Wine.

spec2def(wow64cpu.dll wow64cpu.spec ADD_IMPORTLIB)

add_library(wow64cpu MODULE
    cpu.c
    ${CMAKE_CURRENT_BINARY_DIR}/wow64cpu.def)

# 32-bit code reaches the transition code of this DLL with a 32-bit far jump,
# so it must stay below 2 GB and must not be relocated above it.
set_module_type(wow64cpu win32dll ENTRYPOINT DllMain 12 IMAGEBASE 0x7a400000)
add_importlibs(wow64cpu wow64 ntdll)
add_dependencies(wow64cpu wow64)
add_cd_file(TARGET wow64cpu DESTINATION reactos/system32 FOR all)
set_wine_module(wow64cpu)
target_link_options(wow64cpu PRIVATE -Wl,--disable-dynamicbase,--disable-high-entropy-va)
