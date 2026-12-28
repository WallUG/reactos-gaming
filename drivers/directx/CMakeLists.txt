
# The WDDM 3.2 graphics kernel of LiberNT. It replaces drivers/wddm/dxgkrnl.
use_wddm_headers()

add_subdirectory(dxgmms2)
add_subdirectory(dxgkrnl)
add_subdirectory(softgpu)

# The display stays with the driver that it had: BasicDisplay is built, but it
# only takes the screen if softgpu/basicdisplay_reg.inf is in the hive.
add_registry_inf(softgpu/basicrender_reg.inf)

# The user mode half of BasicRender: Mesa llvmpipe as a Direct3D 10/11 and 12,
# OpenGL and Vulkan driver, compiled from the Mesa submodule of LiberNT with tools/nt6/mesa/build.sh.
# The files of its release package do not work here, they only start on LiberNT.
function(add_basicrender_files _arch _destination)
    foreach(_file softgpud3d.dll softgpud3d12.dll mesa_llvmpipe.dll vulkan_lvp.dll lvp_icd.json mesa_swcore.dll)
        set(_path ${NT6_BASICRENDER_DIR}/${_arch}/${_file})
        if(NOT EXISTS ${_path})
            message(FATAL_ERROR "NT6_BASICRENDER_DIR: ${_path} is missing")
        endif()
        add_cd_file(FILE ${_path} DESTINATION ${_destination} FOR all)
    endforeach()
endfunction()

if(NT6_BASICRENDER_DIR)
    add_basicrender_files(${ARCH} reactos/system32)
    if(ENABLE_WOW64)
        add_basicrender_files(i386 reactos/SysWOW64)
    endif()
endif()
