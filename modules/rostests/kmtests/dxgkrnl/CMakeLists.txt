
include_directories(../include)

# WDDM headers require the Vista SDK level, the tree defaults to 0x502.
remove_definitions(-D_WIN32_WINNT=${REACTOS_TARGET_NT})
add_definitions(-D_WIN32_WINNT=0x600)

#
# DxgKrnlHandshake
#
list(APPEND DXGKRNLHANDSHAKE_DRV_SOURCE
    ../kmtest_drv/kmtest_standalone.c
    DxgKrnlHandshake_drv.c)

add_library(DxgKrnlHandshake_drv MODULE ${DXGKRNLHANDSHAKE_DRV_SOURCE})
set_module_type(DxgKrnlHandshake_drv kernelmodedriver)
target_link_libraries(DxgKrnlHandshake_drv kmtest_printf ${PSEH_LIB})
add_importlibs(DxgKrnlHandshake_drv ntoskrnl hal)
target_compile_definitions(DxgKrnlHandshake_drv PRIVATE KMT_STANDALONE_DRIVER)
add_rostests_file(TARGET DxgKrnlHandshake_drv)
