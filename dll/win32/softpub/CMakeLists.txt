
spec2def(softpub.dll softpub.spec)

add_library(softpub MODULE
    softpub.rc
    ${CMAKE_CURRENT_BINARY_DIR}/softpub.def)

# Sin un fuente C, CMake usa el enlazador RC y no marca IMAGE_FILE_DLL.
set_target_properties(softpub PROPERTIES LINKER_LANGUAGE C)
set_module_type(softpub win32dll ENTRYPOINT 0 )
target_link_libraries(softpub wine)
add_importlibs(softpub wintrust)
add_cd_file(TARGET softpub DESTINATION reactos/system32 FOR all)
set_wine_module(softpub)
