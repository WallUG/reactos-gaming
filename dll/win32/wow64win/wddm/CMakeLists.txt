
# The D3DKMT thunks are written for the structures of WDDM 3.2
use_wddm_headers()

add_library(wow64win_wddm STATIC
    d3dkmt.c
    d3dkmt_wine.c)
add_dependencies(wow64win_wddm psdk)
