
# The WDDM 3.2 graphics kernel of LiberNT. It replaces drivers/wddm/dxgkrnl.
use_wddm_headers()

add_subdirectory(dxgmms2)
add_subdirectory(dxgkrnl)
add_subdirectory(softgpu)
