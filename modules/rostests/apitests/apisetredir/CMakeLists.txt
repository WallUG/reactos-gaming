list(APPEND SOURCE
    ApiSet.c
    testlist.c)

add_executable(apisetredir_apitest
    ${SOURCE}
    apisetredir.rc)

target_link_libraries(apisetredir_apitest wine ${PSEH_LIB})
set_module_type(apisetredir_apitest win32cui)
add_importlibs(apisetredir_apitest msvcrt kernel32 ntdll)
add_rostests_file(TARGET apisetredir_apitest)
add_rostests_file(FILE "${CMAKE_CURRENT_SOURCE_DIR}/apisetredir.exe.manifest")
