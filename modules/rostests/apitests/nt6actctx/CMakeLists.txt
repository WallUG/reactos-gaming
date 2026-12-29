# The implicit activation context with the common-controls version 6 and the
# API set redirection only exist in the NT 6.0 variant.
if(NT6_PRODUCT_VERSION)
    list(APPEND SOURCE
        nt6actctx.c
        testlist.c)

    add_executable(nt6actctx_apitest
        ${SOURCE}
        nt6actctx.rc)

    target_link_libraries(nt6actctx_apitest wine ${PSEH_LIB})
    set_module_type(nt6actctx_apitest win32cui)
    add_importlibs(nt6actctx_apitest msvcrt kernel32 ntdll user32)
    add_rostests_file(TARGET nt6actctx_apitest)
    add_rostests_file(FILE "${CMAKE_CURRENT_SOURCE_DIR}/nt6actctx.exe.manifest")
endif()
