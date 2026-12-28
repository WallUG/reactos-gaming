
# The bridge between win32k and the dxgkrnl of drivers/directx. It is part of
# win32k.sys, but it is built with the declarations of WDDM 3.2: whatever needs
# the objects of win32k is in gdi/ntgdi/d3dkmtwin.c.
use_wddm_headers()
add_definitions(-DREACTOS_WDDM_TARGET_LEVEL=${REACTOS_WDDM_TARGET_LEVEL})

add_library(wddm_bridge STATIC
    d3dkmt.c
    d3dkmt_stubs.c
    ntgdi_dxg.c
    wddm_bridge.c)

target_link_libraries(wddm_bridge PRIVATE ${PSEH_LIB})
add_dependencies(wddm_bridge bugcodes xdk)
