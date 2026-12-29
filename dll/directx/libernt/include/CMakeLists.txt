
# The Direct3D 10-12, DXGI and DirectComposition interfaces that the runtimes
# of this directory implement. Those of sdk/include/psdk are older, and the
# DLLs of Wine keep them.
add_idl_headers(dx_runtime_idl
    asyncinfo.idl
    d3dcommon.idl
    d3d10.idl
    d3d10_1.idl
    d3d10effect.idl
    d3d10sdklayers.idl
    d3d10shader.idl
    d3d11.idl
    d3d11_1.idl
    d3d11_2.idl
    d3d11_3.idl
    d3d11_4.idl
    d3d11on12.idl
    d3d11sdklayers.idl
    d3d12.idl
    d3d12sdklayers.idl
    d3d12shader.idl
    d3d12video.idl
    dcomp.idl
    dcompanimation.idl
    dcomptypes.idl
    dxgi.idl
    dxgi1_2.idl
    dxgi1_3.idl
    dxgi1_4.idl
    dxgi1_5.idl
    dxgi1_6.idl
    dxgicommon.idl
    dxgidebug.idl
    dxgitype.idl
    eventtoken.idl
    inspectable.idl
    ivectorchangedeventargs.idl
    weakreference.idl
    windows.foundation.collections.idl
    windows.foundation.idl
    windows.graphics.directx.idl
    windows.graphics.directx.direct3d11.idl
    windows.graphics.directx.direct3d11.interop.idl
    windowscontracts.idl)
add_dependencies(dx_runtime_idl psdk)

add_library(dx_runtime_guid STATIC dx10guid.c)
add_dependencies(dx_runtime_guid dx_runtime_headers)
