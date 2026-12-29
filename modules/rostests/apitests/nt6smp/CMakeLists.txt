list(APPEND SOURCE
    smp.c
    testlist.c)

add_executable(nt6smp_apitest ${SOURCE})
target_link_libraries(nt6smp_apitest ${PSEH_LIB})
set_module_type(nt6smp_apitest win32cui)
add_importlibs(nt6smp_apitest setupapi advapi32 msvcrt kernel32 ntdll)
add_rostests_file(TARGET nt6smp_apitest)
