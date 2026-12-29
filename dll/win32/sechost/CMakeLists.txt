
spec2def(sechost.dll sechost.spec)

add_library(sechost MODULE ${CMAKE_CURRENT_BINARY_DIR}/sechost.def)
set_target_properties(sechost PROPERTIES LINKER_LANGUAGE C)
set_module_type(sechost win32dll ENTRYPOINT 0)
add_importlibs(sechost advapi32 kernel32 ntdll)
add_dependencies(sechost psdk)
add_cd_file(TARGET sechost DESTINATION reactos/system32 FOR all)
