
spec2def(rsabase.dll rsabase.spec)

list(APPEND SOURCE
    version.rc
    ${CMAKE_CURRENT_BINARY_DIR}/rsabase.def)

add_library(rsabase MODULE ${SOURCE})
# Sin un fuente C, CMake usa el enlazador RC y no marca IMAGE_FILE_DLL.
set_target_properties(rsabase PROPERTIES LINKER_LANGUAGE C)
set_module_type(rsabase win32dll ENTRYPOINT 0 )
target_link_libraries(rsabase wine)
add_importlibs(rsabase rsaenh ntdll)
add_cd_file(TARGET rsabase DESTINATION reactos/system32 FOR all)
set_wine_module(rsabase)
