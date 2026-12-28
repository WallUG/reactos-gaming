#
# PROJECT:     ReactOS Gaming
# LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
# PURPOSE:     Definitions of the modules that come from the WDDM stack of LiberNT
#
# These modules are written for the WDDM 3.2 contract and for the kernel and
# SDK declarations of NT 10. The rest of the tree keeps the NT 6.0 level: only
# the directories that call this macro see the headers of sdk/include/wddm.
#

set(REACTOS_WDDM_TARGET_LEVEL 3200)
set(REACTOS_WDDM_TARGET_INTERFACE_VERSION 0x11007)
set(REACTOS_WDDM_EFFECTIVE_UMD_INTERFACE_VERSION 0x6003)

macro(use_wddm_headers)
    remove_definitions(-DD3D_UMD_INTERFACE_VERSION=0x000C
                       -DDXGKDDI_INTERFACE_VERSION=0x1052
                       -DWINVER=${REACTOS_TARGET_NT}
                       -D_WIN32_WINNT=${REACTOS_TARGET_NT}
                       -DNTDDI_VERSION=${REACTOS_TARGET_NTDDI})
    add_definitions(-D__LIBERNT__
                    -DWINVER=0xA00
                    -D_WIN32_WINNT=0xA00
                    -DNTDDI_VERSION=0x0A000010
                    -DDXGKDDI_INTERFACE_VERSION=${REACTOS_WDDM_TARGET_INTERFACE_VERSION}
                    -DD3D_UMD_INTERFACE_VERSION=${REACTOS_WDDM_EFFECTIVE_UMD_INTERFACE_VERSION})
    include_directories(BEFORE ${REACTOS_SOURCE_DIR}/sdk/include/wddm)
endmacro()
