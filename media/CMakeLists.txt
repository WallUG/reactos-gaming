
add_subdirectory(fonts)
add_subdirectory(inf)
add_subdirectory(nls)
add_subdirectory(sdb)
add_subdirectory(sounds)
add_subdirectory(themes)
add_subdirectory(vgafonts)

add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/drivers/etc/hosts DESTINATION reactos/system32/drivers/etc FOR all)
add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/drivers/etc/KDBinit DESTINATION reactos/system32/drivers/etc FOR all)
add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/drivers/etc/networks DESTINATION reactos/system32/drivers/etc FOR all)
add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/drivers/etc/protocol DESTINATION reactos/system32/drivers/etc FOR all)
add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/drivers/etc/services DESTINATION reactos/system32/drivers/etc FOR all)

# El contexto de activacion implicito (el que usa el sistema) se construye
# con el manifiesto "systemcompatible.manifest". En la variante que se
# identifica como Windows NT 6.0, los common-controls tienen que ser la
# version 6, para que las clases se redirijan con su version, como en NT 6.0.
# El contexto de activacion implicito (el que usa el sistema) se construye
# con el manifiesto "systemcompatible.manifest". En la variante que se
# identifica como Windows NT 6.0, los common-controls tienen que ser la
# version 6, para que las clases se redirijan con su version, como en NT 6.0.
# Cada build usa el suyo, que el ntdll elige segun la variante.
add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/systemcompatible.manifest DESTINATION reactos/winsxs/manifests FOR all)

if(NT6_PRODUCT_VERSION)
    add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/systemcompatible-nt6.manifest DESTINATION reactos/winsxs/manifests FOR all)
endif()
