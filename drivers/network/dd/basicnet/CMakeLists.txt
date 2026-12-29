# Ethernet adapters driven by polling, for the Realtek 81xx and the Intel e100
# and e1000 families until the driver of the manufacturer is installed
add_definitions(
    -DNDIS60_MINIPORT
    -DNDIS_MINIPORT_DRIVER
    -DNDIS_LEGACY_DRIVER=1
    -DNDIS_LEGACY_MINIPORT=1)

include_directories(${REACTOS_SOURCE_DIR}/sdk/include/reactos)

list(APPEND SOURCE
    basicnet.c
    hardware.c
    basicnic/basicnic.c
    basicnic/e100.c
    basicnic/e1000.c
    basicnic/realtek.c)

add_library(basicnet MODULE ${SOURCE} basicnet.rc)
set_module_type(basicnet kernelmodedriver)
target_link_libraries(basicnet libcntpr)
add_importlibs(basicnet ndis ntoskrnl hal)
add_cd_file(TARGET basicnet DESTINATION reactos/system32/drivers FOR all)
add_driver_inf(basicnet netbasic.inf)
