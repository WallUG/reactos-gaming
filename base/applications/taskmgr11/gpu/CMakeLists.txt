
# The D3DKMT declarations of WDDM 3.2. The other files stay at NT 6.0 because
# they read structures of the kernel.
use_wddm_headers()
add_definitions(-DUNICODE -D_UNICODE)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/..)
add_library(taskmgr_gpu STATIC ../gpu.cpp)
add_dependencies(taskmgr_gpu psdk d3d_idl_headers)
