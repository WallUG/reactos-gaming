
# storport.sys and the NVM Express miniport from LiberNT
# Extended SRBs and the storport.h of NT 10
use_wddm_headers()
remove_definitions(-D__LIBERNT__)
include_directories(BEFORE ${CMAKE_CURRENT_SOURCE_DIR}/include)
add_subdirectory(storport)
add_subdirectory(stornvme)
