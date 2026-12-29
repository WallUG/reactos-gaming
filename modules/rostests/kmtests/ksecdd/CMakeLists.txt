
include_directories(../include)

list(APPEND KSECBCRYPT_DRV_SOURCE
    ../kmtest_drv/kmtest_standalone.c
    KsecBCrypt_drv.c)

add_library(KsecBCrypt_drv MODULE ${KSECBCRYPT_DRV_SOURCE})
set_module_type(KsecBCrypt_drv kernelmodedriver)
target_link_libraries(KsecBCrypt_drv kmtest_printf ${PSEH_LIB})
add_importlibs(KsecBCrypt_drv ksecdd ntoskrnl hal)
target_compile_definitions(KsecBCrypt_drv PRIVATE KMT_STANDALONE_DRIVER)
add_rostests_file(TARGET KsecBCrypt_drv)
