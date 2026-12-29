
add_library(dxguid dx8guid.c dx9guid.c dx10guid.c dxguid.c)
add_library(dx10guid dx10guid.c)

# dx10guid.c reaches d3dcommon.h, which comes from the D3D IDL files
add_dependencies(dxguid psdk d3d_idl_headers)
add_dependencies(dx10guid psdk d3d_idl_headers)
