
spec2def(ncrypt.dll ncrypt.spec ADD_IMPORTLIB)

list(APPEND SOURCE
    ncrypt_main.c
    ${CMAKE_CURRENT_BINARY_DIR}/ncrypt.def)

add_library(ncrypt MODULE ${SOURCE})
set_module_type(ncrypt win32dll ENTRYPOINT 0)
add_importlibs(ncrypt kernel32 ntdll)
add_cd_file(TARGET ncrypt DESTINATION reactos/system32 FOR all)
