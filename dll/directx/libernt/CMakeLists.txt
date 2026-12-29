#
# PROJECT:     ReactOS Gaming
# LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
# PURPOSE:     The Direct3D 10-12 runtimes of LiberNT over WDDM drivers
#
# These replace the DXGI, Direct3D 10, 11 and 12 of Wine in the builds with
# NT6_WDDM_LIBERNT: they load the user mode driver of the adapter instead of
# drawing with OpenGL or Vulkan. Direct3D 8 and 9 stay with Wine.
#

use_wddm_headers()

include_directories(BEFORE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_BINARY_DIR}/include
    ${CMAKE_CURRENT_BINARY_DIR}/include/wine
    ${REACTOS_SOURCE_DIR}/sdk/include/wddm/libernt)

add_custom_target(dx_runtime_headers)
add_subdirectory(include)
add_subdirectory(include/wine)
add_dependencies(dx_runtime_headers dx_runtime_idl dx_runtime_wine_idl)

add_subdirectory(vkd3d)
add_subdirectory(d3dumdrt)
add_subdirectory(dxgi)
add_subdirectory(d3d11)
add_subdirectory(d3d12)
add_subdirectory(d3d10core)
add_subdirectory(d3d10)
add_subdirectory(d3d10_1)
add_subdirectory(d3d10_1core)
