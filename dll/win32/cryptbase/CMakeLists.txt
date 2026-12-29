
spec2def(cryptbase.dll cryptbase.spec)

add_library(cryptbase MODULE ${CMAKE_CURRENT_BINARY_DIR}/cryptbase.def)
set_target_properties(cryptbase PROPERTIES LINKER_LANGUAGE C)
set_module_type(cryptbase win32dll ENTRYPOINT 0)
add_importlibs(cryptbase advapi32 kernel32 ntdll)
add_dependencies(cryptbase psdk)
add_cd_file(TARGET cryptbase DESTINATION reactos/system32 FOR all)
