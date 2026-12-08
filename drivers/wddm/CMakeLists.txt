
if(DLL_EXPORT_VERSION GREATER_EQUAL 0x600 AND NOT ARCH STREQUAL "amd64")
    add_subdirectory(dxgkrnl)
endif()
