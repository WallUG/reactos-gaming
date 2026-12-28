
# The WDDM 3.2 graphics kernel of LiberNT. It replaces drivers/wddm/dxgkrnl.
use_wddm_headers()

add_subdirectory(dxgmms2)
add_subdirectory(dxgkrnl)
add_subdirectory(softgpu)

# The display stays with the driver that it had: BasicDisplay is built, but it
# only takes the screen if softgpu/basicdisplay_reg.inf is in the hive.
add_registry_inf(softgpu/basicrender_reg.inf)

# The user mode half of BasicRender: Mesa llvmpipe as a Direct3D 10/11 and 12
# driver, compiled from the Mesa submodule of LiberNT. The files of its release
# package do not work here, they only start on LiberNT.
if(NT6_BASICRENDER_DIR)
    foreach(_file softgpud3d.dll softgpud3d12.dll mesa_swcore.dll)
        if(NOT EXISTS ${NT6_BASICRENDER_DIR}/${_file})
            message(FATAL_ERROR "NT6_BASICRENDER_DIR: no ${_file} in ${NT6_BASICRENDER_DIR}")
        endif()
        add_cd_file(FILE ${NT6_BASICRENDER_DIR}/${_file} DESTINATION reactos/system32 FOR all)
    endforeach()
endif()
