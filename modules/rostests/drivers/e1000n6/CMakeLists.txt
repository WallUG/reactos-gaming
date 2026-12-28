
# NDIS 6 test miniport: the in-tree Intel PRO/1000 hardware code (drivers/network/dd/e1000)
# behind an NDIS 6.0 miniport interface, to exercise ndis.sys's NDIS 6 support on the
# e1000 that QEMU emulates. Not installed by setup: tools/nt6 binds it to the device.

remove_definitions(-D_WIN32_WINNT=${REACTOS_TARGET_NT})
add_definitions(
    -D_WIN32_WINNT=0x600
    -DNDIS60_MINIPORT
    -DNDIS_MINIPORT_DRIVER
    -DNDIS_LEGACY_MINIPORT=1)

set(E1000_DIR ${REACTOS_SOURCE_DIR}/drivers/network/dd/e1000)
include_directories(BEFORE ${E1000_DIR})

list(APPEND SOURCE
    e1000n6.c
    ${E1000_DIR}/hardware.c
    ${E1000_DIR}/info.c
    ${E1000_DIR}/debug.c)

add_library(e1000n6 MODULE ${SOURCE})
set_module_type(e1000n6 kernelmodedriver)
add_importlibs(e1000n6 ndis ntoskrnl hal)
add_rostests_file(TARGET e1000n6)
