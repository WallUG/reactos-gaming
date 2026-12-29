# Intel PRO/1000, I21x and I22x on PCI Express, from LiberNT (Ahmed ARIF): an NDIS 6
# miniport. The PCI ones stay with ../e1000, which is NDIS 5.

add_definitions(
    -DNDIS60_MINIPORT
    -DNDIS_MINIPORT_DRIVER
    -DNDIS_LEGACY_DRIVER=1
    -DNDIS_LEGACY_MINIPORT=1)

list(APPEND SOURCE
    init.c
    hardware.c
    pchlan.c
    igc.c
    interrupt_ndis6.c
    send_ndis6.c
    receive_ndis6.c
    oid_ndis6.c
    control_ndis6.c
    power_ndis6.c
    e1000.h
    e1000hw.h
    pchlan.h
    igc.h
    ndis6_compat.h)

add_library(e1000e MODULE ${SOURCE} e1000e.rc)
add_pch(e1000e e1000.h SOURCE)
set_module_type(e1000e kernelmodedriver)

if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
    target_compile_options(e1000e PRIVATE
        -Wno-unused-function
        -Wno-unused-variable
        -Wno-unused-but-set-variable
        -Wno-enum-compare)
endif()

target_link_libraries(e1000e wdmguid)
add_importlibs(e1000e ndis ntoskrnl hal)
add_cd_file(TARGET e1000e DESTINATION reactos/system32/drivers FOR all)
add_driver_inf(e1000e nete1000e.inf)
