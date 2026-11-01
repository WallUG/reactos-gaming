list(APPEND SOURCE
    wddm_vulkan.c
)

add_library(wddm_vulkan ${SOURCE})
target_include_directories(wddm_vulkan PRIVATE ${REACTOS_SOURCE_DIR}/sdk/include/reactos)
