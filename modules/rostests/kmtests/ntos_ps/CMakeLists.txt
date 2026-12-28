include_directories(../include)

# The NT 6.0 layout contract of the executive thread and process objects is
# only exported by the kernel with the Vista export set, so the test is only
# built for the images that have it.
if (DLL_EXPORT_VERSION GREATER_EQUAL 0x600)

# The layout contract that this test checks is the Windows NT 6.0 one, so the
# driver is compiled with the Vista level of the SDK.
remove_definitions(-D_WIN32_WINNT=${REACTOS_TARGET_NT})
add_definitions(-D_WIN32_WINNT=0x600)

#
# PsProcessLayout
#
list(APPEND PSPROCESSLAYOUT_DRV_SOURCE
    ../kmtest_drv/kmtest_standalone.c
    PsProcessLayout_drv.c)

add_library(PsProcessLayout_drv MODULE ${PSPROCESSLAYOUT_DRV_SOURCE})
set_module_type(PsProcessLayout_drv kernelmodedriver)
target_link_libraries(PsProcessLayout_drv kmtest_printf ${PSEH_LIB})
add_importlibs(PsProcessLayout_drv ntoskrnl hal)
target_compile_definitions(PsProcessLayout_drv PRIVATE KMT_STANDALONE_DRIVER)
add_rostests_file(TARGET PsProcessLayout_drv)

endif()
