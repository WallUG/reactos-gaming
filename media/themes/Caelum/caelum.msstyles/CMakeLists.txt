
list(APPEND TEXTFILES
    textfiles/ExtraLargeCaelum.INI
    textfiles/LargeFontsCaelum.INI
    textfiles/NormalCaelum.INI)

file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/textfiles)
foreach(_file ${TEXTFILES})
    get_filename_component(_file_name ${_file} NAME_WE)
    get_filename_component(_subdir ${_file} DIRECTORY)
    file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/${_subdir})
    set(_converted_file ${CMAKE_CURRENT_BINARY_DIR}/${_subdir}/${_file_name}_utf16.INI)
    utf16le_convert(${CMAKE_CURRENT_SOURCE_DIR}/${_file} ${_converted_file})
    list(APPEND _converted_files ${_converted_file})
endforeach()

set_source_files_properties(caelum.rc PROPERTIES OBJECT_DEPENDS "${_converted_files}")
add_library(caelum.msstyles MODULE caelum.rc)
set_module_type(caelum.msstyles module)
add_dependencies(caelum.msstyles xdk)
set_target_properties(caelum.msstyles PROPERTIES SUFFIX "")
add_cd_file(TARGET caelum.msstyles DESTINATION reactos/Resources/Themes/Caelum FOR all)
