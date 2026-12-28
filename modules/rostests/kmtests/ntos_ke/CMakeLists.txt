include_directories(../include)

# The processor numbering and processor group contracts are only exported by
# the kernel with the Vista export set, so the tests are only built for the
# images that have it.
if (DLL_EXPORT_VERSION GREATER_EQUAL 0x600)

# The processor numbering and processor group contracts are Windows 7 APIs in
# the Windows SDK, so the headers that declare them are only visible from that
# SDK level on.
remove_definitions(-D_WIN32_WINNT=${REACTOS_TARGET_NT})
add_definitions(-D_WIN32_WINNT=0x601)

#
# KeProcessorNumber
#
list(APPEND KEPROCESSORNUMBER_DRV_SOURCE
    ../kmtest_drv/kmtest_standalone.c
    KeProcessorNumber_drv.c)

add_library(KeProcessorNumber_drv MODULE ${KEPROCESSORNUMBER_DRV_SOURCE})
set_module_type(KeProcessorNumber_drv kernelmodedriver)
target_link_libraries(KeProcessorNumber_drv kmtest_printf ${PSEH_LIB})
add_importlibs(KeProcessorNumber_drv ntoskrnl hal)
target_compile_definitions(KeProcessorNumber_drv PRIVATE KMT_STANDALONE_DRIVER)
add_rostests_file(TARGET KeProcessorNumber_drv)

#
# KeProcessorGroup
#
list(APPEND KEPROCESSORGROUP_DRV_SOURCE
    ../kmtest_drv/kmtest_standalone.c
    KeProcessorGroup_drv.c)

add_library(KeProcessorGroup_drv MODULE ${KEPROCESSORGROUP_DRV_SOURCE})
set_module_type(KeProcessorGroup_drv kernelmodedriver)
target_link_libraries(KeProcessorGroup_drv kmtest_printf ${PSEH_LIB})
add_importlibs(KeProcessorGroup_drv ntoskrnl hal)
target_compile_definitions(KeProcessorGroup_drv PRIVATE KMT_STANDALONE_DRIVER)
add_rostests_file(TARGET KeProcessorGroup_drv)

#
# KeProcessorNode
#
list(APPEND KEPROCESSORNODE_DRV_SOURCE
    ../kmtest_drv/kmtest_standalone.c
    KeProcessorNode_drv.c)

add_library(KeProcessorNode_drv MODULE ${KEPROCESSORNODE_DRV_SOURCE})
set_module_type(KeProcessorNode_drv kernelmodedriver)
target_link_libraries(KeProcessorNode_drv kmtest_printf ${PSEH_LIB})
add_importlibs(KeProcessorNode_drv ntoskrnl hal)
target_compile_definitions(KeProcessorNode_drv PRIVATE KMT_STANDALONE_DRIVER)
add_rostests_file(TARGET KeProcessorNode_drv)

#
# KeThreadAffinity
#
list(APPEND KETHREADAFFINITY_DRV_SOURCE
    ../kmtest_drv/kmtest_standalone.c
    KeThreadAffinity_drv.c)

add_library(KeThreadAffinity_drv MODULE ${KETHREADAFFINITY_DRV_SOURCE})
set_module_type(KeThreadAffinity_drv kernelmodedriver)
target_link_libraries(KeThreadAffinity_drv kmtest_printf ${PSEH_LIB})
add_importlibs(KeThreadAffinity_drv ntoskrnl hal)
target_compile_definitions(KeThreadAffinity_drv PRIVATE KMT_STANDALONE_DRIVER)
add_rostests_file(TARGET KeThreadAffinity_drv)

#
# KeLogicalProcessorRelationship
#
list(APPEND KELOGICALPROCESSORRELATIONSHIP_DRV_SOURCE
    ../kmtest_drv/kmtest_standalone.c
    KeLogicalProcessorRelationship_drv.c)

add_library(KeLogicalProcessorRelationship_drv MODULE ${KELOGICALPROCESSORRELATIONSHIP_DRV_SOURCE})
set_module_type(KeLogicalProcessorRelationship_drv kernelmodedriver)
target_link_libraries(KeLogicalProcessorRelationship_drv kmtest_printf ${PSEH_LIB})
add_importlibs(KeLogicalProcessorRelationship_drv ntoskrnl hal)
target_compile_definitions(KeLogicalProcessorRelationship_drv PRIVATE KMT_STANDALONE_DRIVER)
add_rostests_file(TARGET KeLogicalProcessorRelationship_drv)

#
# KeProcessorChangeCallback
#
list(APPEND KEPROCESSORCHANGECALLBACK_DRV_SOURCE
    ../kmtest_drv/kmtest_standalone.c
    KeProcessorChangeCallback_drv.c)

add_library(KeProcessorChangeCallback_drv MODULE ${KEPROCESSORCHANGECALLBACK_DRV_SOURCE})
set_module_type(KeProcessorChangeCallback_drv kernelmodedriver)
target_link_libraries(KeProcessorChangeCallback_drv kmtest_printf ${PSEH_LIB})
add_importlibs(KeProcessorChangeCallback_drv ntoskrnl hal)
target_compile_definitions(KeProcessorChangeCallback_drv PRIVATE KMT_STANDALONE_DRIVER)
add_rostests_file(TARGET KeProcessorChangeCallback_drv)

#
# KeTargetProcessorDpc
#
list(APPEND KETARGETPROCESSORDPC_DRV_SOURCE
    ../kmtest_drv/kmtest_standalone.c
    KeTargetProcessorDpc_drv.c)

add_library(KeTargetProcessorDpc_drv MODULE ${KETARGETPROCESSORDPC_DRV_SOURCE})
set_module_type(KeTargetProcessorDpc_drv kernelmodedriver)
target_link_libraries(KeTargetProcessorDpc_drv kmtest_printf ${PSEH_LIB})
add_importlibs(KeTargetProcessorDpc_drv ntoskrnl hal)
target_compile_definitions(KeTargetProcessorDpc_drv PRIVATE KMT_STANDALONE_DRIVER)
add_rostests_file(TARGET KeTargetProcessorDpc_drv)

#
# KeExtendedProcessorState
#
list(APPEND KEEXTENDEDPROCESSORSTATE_DRV_SOURCE
    ../kmtest_drv/kmtest_standalone.c
    KeExtendedProcessorState_drv.c)

add_library(KeExtendedProcessorState_drv MODULE ${KEEXTENDEDPROCESSORSTATE_DRV_SOURCE})
set_module_type(KeExtendedProcessorState_drv kernelmodedriver)
target_link_libraries(KeExtendedProcessorState_drv kmtest_printf ${PSEH_LIB})
add_importlibs(KeExtendedProcessorState_drv ntoskrnl hal)
target_compile_definitions(KeExtendedProcessorState_drv PRIVATE KMT_STANDALONE_DRIVER)
add_rostests_file(TARGET KeExtendedProcessorState_drv)

endif()
