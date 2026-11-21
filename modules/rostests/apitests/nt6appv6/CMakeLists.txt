if(NT6_PRODUCT_VERSION)
    list(APPEND SOURCE
        nt6appv6.c
        testlist.c)

    add_executable(nt6appv6_apitest
        ${SOURCE}
        nt6appv6.rc)

    target_link_libraries(nt6appv6_apitest wine ${PSEH_LIB})
    set_module_type(nt6appv6_apitest win32cui)
    add_importlibs(nt6appv6_apitest msvcrt kernel32 ntdll user32)
    add_rostests_file(TARGET nt6appv6_apitest)
endif()
