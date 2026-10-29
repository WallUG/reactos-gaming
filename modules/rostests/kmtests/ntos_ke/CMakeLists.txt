include_directories(../include)

# The processor numbering contract is only exported by the kernel with the
# Vista export set, so the test is only built for the images that have it.
if (DLL_EXPORT_VERSION GREATER_EQUAL 0x600)

# The processor numbering contract is a Windows 7 API in the Windows SDK, so
# the headers that declare it are only visible from that SDK level on.
remove_definitions(-D_WIN32_WINNT=0x502)
add_definitions(-D_WIN32_WINNT=0x601)

#
# KeProcessorNumber
#
list(APPEND KEPROCESSORNUMBER_DRV_SOURCE
    ../kmtest_drv/kmtest_standalone.c
    KeProcessorNumber_drv.c)

add_library(KeProcessorNumber_drv MODULE ${KEPROCESSORNUMBER_DRV_SOURCE})
set_module_type(KeProcessorNumber_drv kernelmodedriver)
target_link_libraries(KeProcessorNumber_drv kmtest_printf ${PSEH_LIB})
add_importlibs(KeProcessorNumber_drv ntoskrnl hal)
target_compile_definitions(KeProcessorNumber_drv PRIVATE KMT_STANDALONE_DRIVER)
add_rostests_file(TARGET KeProcessorNumber_drv)

endif()
