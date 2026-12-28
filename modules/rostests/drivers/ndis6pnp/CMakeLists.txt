remove_definitions(-D_WIN32_WINNT=${REACTOS_TARGET_NT})
add_definitions(
    -D_WIN32_WINNT=0x600
    -DNDIS60_MINIPORT
    -DNDIS_MINIPORT_DRIVER
    -DNDIS_LEGACY_MINIPORT=1)

add_library(ndis6pnp MODULE ndis6pnp.c)
set_module_type(ndis6pnp kernelmodedriver)
add_importlibs(ndis6pnp ndis ntoskrnl hal)
add_rostests_file(TARGET ndis6pnp)
