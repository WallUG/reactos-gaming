
spec2def(lz32.dll lz32.spec ADD_IMPORTLIB)

list(APPEND SOURCE
    version.rc
    ${CMAKE_CURRENT_BINARY_DIR}/lz32.def)

add_library(lz32 MODULE ${SOURCE})
# Sin un fuente C, CMake usa el enlazador RC, que no pone -shared ni el bit
# IMAGE_FILE_DLL en la cabecera PE, y entonces smss mata el arranque con
# STATUS_INVALID_IMPORT_OF_NON_DLL al procesar KnownDlls (lz32 esta en la lista).
set_target_properties(lz32 PROPERTIES LINKER_LANGUAGE C)
set_module_type(lz32 win32dll ENTRYPOINT 0 )
target_link_libraries(lz32 wine)
add_importlibs(lz32 kernel32 ntdll)
add_dependencies(lz32 psdk)
add_cd_file(TARGET lz32 DESTINATION reactos/system32 FOR all)
set_wine_module(lz32)
