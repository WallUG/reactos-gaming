remove_definitions(-D_WIN32_WINNT=${REACTOS_TARGET_NT})
add_definitions(-D_WIN32_WINNT=0x600)
add_definitions(-DUNICODE -D_UNICODE -D_RDDM_ -D_NTSYSTEM_)

# The KMDOD entry point (DxgkInitializeDisplayOnlyDriver) only exists from
# the Win8 WDDM contract on, and the tree defaults to the Vista one.
remove_definitions(-DDXGKDDI_INTERFACE_VERSION=0x1052)
# La misma version que dxgkrnl (E6.30): las estructuras que cruzan la
# frontera del DDI tienen que coincidir en las dos caras.
add_definitions(-DDXGKDDI_INTERFACE_VERSION=0x4002)

list(APPEND SOURCE
     Dxgk.c)

add_library(displib ${SOURCE})
add_dependencies(displib bugcodes xdk)
