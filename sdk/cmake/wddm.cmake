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

if(NT6_WDDM_LIBERNT)
    add_definitions(-DNT6_WDDM_LIBERNT=1)
endif()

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

# spec2def() with what the binaries for NT 10 import and an NT 6.0 module does
# not export: _extra is another .spec file. The lines of the main one that match
# the regular expression that can follow are left out.
macro(wddm_spec2def _dll _spec _extra)
    if(NT6_WDDM_LIBERNT)
        get_filename_component(_wddm_name ${_spec} NAME_WE)
        set(_wddm_out ${CMAKE_CURRENT_BINARY_DIR}/${_wddm_name}_nt10.spec)
        get_filename_component(_wddm_spec ${_spec} ABSOLUTE)
        get_filename_component(_wddm_extra ${_extra} ABSOLUTE)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_wddm_spec} ${_wddm_extra})
        file(READ ${_wddm_spec} _wddm_text)
        file(READ ${_wddm_extra} _wddm_extra_text)
        if(NOT "${ARGN}" STREQUAL "")
            string(REGEX REPLACE "${ARGN}" "" _wddm_text "${_wddm_text}")
        endif()
        file(GENERATE OUTPUT ${_wddm_out} CONTENT "${_wddm_text}\n${_wddm_extra_text}")
        file(RELATIVE_PATH _wddm_out ${CMAKE_CURRENT_SOURCE_DIR} ${_wddm_out})
        spec2def(${_dll} ${_wddm_out} ADD_IMPORTLIB)
    else()
        spec2def(${_dll} ${_spec} ADD_IMPORTLIB)
    endif()
endmacro()
