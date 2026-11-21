
spec2def(ksecdd.sys ksecdd.spec ADD_IMPORTLIB)

set(KSECDD_MBEDTLS_DIR ${REACTOS_SOURCE_DIR}/dll/3rdparty/mbedtls)

list(APPEND MBEDTLS_KM_SOURCE
    ${KSECDD_MBEDTLS_DIR}/aes.c
    ${KSECDD_MBEDTLS_DIR}/bignum.c
    ${KSECDD_MBEDTLS_DIR}/ctr_drbg.c
    ${KSECDD_MBEDTLS_DIR}/md.c
    ${KSECDD_MBEDTLS_DIR}/md_wrap.c
    ${KSECDD_MBEDTLS_DIR}/oid.c
    ${KSECDD_MBEDTLS_DIR}/platform_util.c
    ${KSECDD_MBEDTLS_DIR}/rsa.c
    ${KSECDD_MBEDTLS_DIR}/rsa_internal.c
    ${KSECDD_MBEDTLS_DIR}/sha1.c
    ${KSECDD_MBEDTLS_DIR}/sha256.c
    ${KSECDD_MBEDTLS_DIR}/sha512.c)

add_library(ksecdd_mbedtls ${MBEDTLS_KM_SOURCE})
target_include_directories(ksecdd_mbedtls PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${REACTOS_SOURCE_DIR}/sdk/include/reactos/libs)
target_compile_definitions(ksecdd_mbedtls PRIVATE
    MBEDTLS_CONFIG_FILE="mbedtls_km_config.h")
add_dependencies(ksecdd_mbedtls xdk)

include_directories(
    ${REACTOS_SOURCE_DIR}/sdk/include/reactos/drivers/ksecdd
    ${REACTOS_SOURCE_DIR}/sdk/include/reactos/libs
    ${REACTOS_SOURCE_DIR}/sdk/lib/cryptlib)

list(APPEND SOURCE
    ksecdd.c
    dispatch.c
    crypt.c
    random.c
    bcrypt.c
    stubs.c
    ksecdd.rc
    ${CMAKE_CURRENT_BINARY_DIR}/ksecdd.def)

add_library(ksecdd MODULE ${SOURCE})
target_compile_definitions(ksecdd PRIVATE
    MBEDTLS_CONFIG_FILE="mbedtls_km_config.h")
target_link_libraries(ksecdd ksecdd_mbedtls cryptlib memcmp pseh)
set_module_type(ksecdd kernelmodedriver)
add_importlibs(ksecdd ntoskrnl hal)
add_cd_file(TARGET ksecdd DESTINATION reactos/system32/drivers NO_CAB FOR all)
add_registry_inf(ksecdd_reg.inf)
