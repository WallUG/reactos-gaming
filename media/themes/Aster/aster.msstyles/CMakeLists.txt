file(GLOB_RECURSE aster_rc_deps
    ${CMAKE_CURRENT_SOURCE_DIR}/bitmaps/*
    ${CMAKE_CURRENT_SOURCE_DIR}/lang/*
    ${CMAKE_CURRENT_SOURCE_DIR}/../../Modern/modern.msstyles/bitmaps/Dark/*)

list(APPEND TEXTFILES
    textfiles/Aster/RegularAster.INI)

file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/textfiles/Aster)
foreach(_file ${TEXTFILES})
    get_filename_component(_file_name ${_file} NAME_WE)
    get_filename_component(_subdir ${_file} DIRECTORY)
    file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/${_subdir})
    set(_converted_file ${CMAKE_CURRENT_BINARY_DIR}/${_subdir}/${_file_name}_utf16.INI)
    utf16le_convert(${CMAKE_CURRENT_SOURCE_DIR}/${_file} ${_converted_file})
    list(APPEND aster_rc_deps ${_converted_file})
endforeach()

set_source_files_properties(aster.rc PROPERTIES OBJECT_DEPENDS "${aster_rc_deps}")
add_library(aster.msstyles MODULE aster.rc)
set_module_type(aster.msstyles module)
add_dependencies(aster.msstyles xdk)
set_target_properties(aster.msstyles PROPERTIES SUFFIX "")
add_cd_file(TARGET aster.msstyles DESTINATION reactos/Resources/Themes/Aster FOR all)
