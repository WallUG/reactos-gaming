
use_wddm_headers()

add_library(gdi32_wddm STATIC d3dkmtwddm.c)
add_dependencies(gdi32_wddm psdk)
