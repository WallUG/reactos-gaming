
add_subdirectory(packages)

# Setup settings file
add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/txtsetup.sif DESTINATION reactos NO_CAB FOR bootcd regtest)

add_custom_target(converted_caroots_inf DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/caroots.inf)
utf16le_convert(${CMAKE_CURRENT_SOURCE_DIR}/caroots.inf ${CMAKE_CURRENT_BINARY_DIR}/caroots.inf)
add_cd_file(TARGET converted_caroots_inf FILE ${CMAKE_CURRENT_BINARY_DIR}/caroots.inf DESTINATION reactos NO_CAB FOR bootcd regtest)

# Common hives
add_registry_inf(
    hivecls.inf
    hivedef.inf
    hivesft.inf
    hivesys.inf
    hivebcd.inf)

# WDDM graphics kernel service: only in the builds with the Vista export set
# (the driver is not built for amd64 yet: its structures assume the 32-bit layout)
if(DLL_EXPORT_VERSION GREATER_EQUAL 0x600 AND NOT ARCH STREQUAL "amd64")
    add_registry_inf(hivesys-dxgkrnl.inf)
endif()

# Driver propietario de NVIDIA para el banco de pruebas WDDM (QEMU con el
# dispositivo de pruebas presentado como una GT 710).
#
# Con -DNT6_NVIDIA_DRIVER=OFF la imagen sale sin el driver: sirve para
# reinstalar ReactOS limpio en una maquina con la GPU real y comprobar que
# el problema no es del driver de la GPU sino de lo que hay debajo.
option(NT6_NVIDIA_DRIVER "Incluir el driver propietario de NVIDIA en la imagen" ON)

#
# Con -DNT6_CHROME_AUTORUN=ON la imagen se instala sola, sin preguntar nada, y
# al terminar instala Google Chrome y lo abre. Sirve para probar el
# navegador en la maquina sin tener que tocar el raton. El instalador de
# Chrome se indica con -DNT6_CHROME_INSTALLER=<ruta al fichero>, que no se
# guarda en el repositorio porque son 160 MB.
option(NT6_CHROME_AUTORUN "Instalar Google Chrome y abrirlo al terminar la instalacion" OFF)
set(NT6_CHROME_INSTALLER "" CACHE FILEPATH "Instalador de Google Chrome para la imagen")

if(DLL_EXPORT_VERSION GREATER_EQUAL 0x600 AND NT6_NVIDIA_DRIVER AND
   EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/livecd/nvlddmkm.sys)
    add_registry_inf(hivesys-nvlddmkm.inf)
    # Sin NO_CAB: asi van en reactos.cab (para copiarse al disco duro al
    # instalar) y tambien en livecd (para el instalador grafico en vivo).
    add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/livecd/nvlddmkm.sys
               DESTINATION reactos/system32/drivers FOR all)
    # El ICD de OpenGL (nvoglv32.dll) es la contraparte de modo usuario del
    # KMD: lo carga el cargador de ICD de opengl32 con el nombre que anuncia
    # el propio miniport por el escape KMTQAITYPE_UMOPENGLINFO, y resuelve
    # las D3DKMT por GetProcAddress sobre gdi32.dll. Sin el, el ICD de
    # NVIDIA no llega a inicializar y las aplicaciones con OpenGL no abren.
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/livecd/nvoglv32.dll)
        add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/livecd/nvoglv32.dll
                   DESTINATION reactos/system32 FOR all)
    endif()
endif()

# Driver de funcion HD Audio de Realtek (el que trajo el usuario). Se instala
# en la clase MEDIA con el INF propio, porque el INF de Windows trae
# coinstaladores que no funcionan fuera de Windows.
option(NT6_REALTEK_HDA "Incluir el driver de funcion HD Audio de Realtek en la imagen" ON)

if(DLL_EXPORT_VERSION GREATER_EQUAL 0x600 AND NT6_REALTEK_HDA AND
   EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/livecd/RTKVHDA.sys)
    add_registry_inf(hivesys-rtkhda.inf)
    add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/livecd/RTKVHDA.sys
               DESTINATION reactos/system32/drivers FOR all)
endif()

option(NT6_REALTEK_NET "Incluir el driver de red NDIS 6.0 de Realtek en la imagen" ON)

if(DLL_EXPORT_VERSION GREATER_EQUAL 0x600 AND NT6_REALTEK_NET AND
   EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/livecd/rtlh86.sys)
    add_registry_inf(hivesys-rtlh86.inf)
    add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/livecd/rtlh86.sys
               DESTINATION reactos/system32/drivers FOR all)
endif()

# Regtest
add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/bootcdregtest/regtest.cmd DESTINATION reactos/bin FOR all)

# NT6 regression harness: only in the images built with -DNT6_REGTEST=ON
if(NT6_REGTEST)
    add_registry_inf(livecd/nt6regtest.inf)
    add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/livecd/nt6regtest.cmd DESTINATION reactos/bin NO_CAB FOR all)
endif()

# autorun.inf
add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/autorun.inf DESTINATION root NO_CAB FOR bootcd)

# icon.ico
add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/icon.ico DESTINATION root NO_CAB FOR bootcd)

# readme.txt
add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/readme.txt DESTINATION root NO_CAB FOR bootcd)
add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/readme.txt DESTINATION reactos FOR all)

## NOTE: The root setup.exe file is a renamed welcome.exe for BootCD purposes.
# welcome.exe optional custom configuration (only for LiveImage)
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/welcome_config/)
    # Copy the main configuration file
    add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/welcome_config/welcome.ini DESTINATION reactos NO_CAB FOR livecd)

    # Convert the translation files (name format: xx-YY.ini) into UTF-16
    file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/welcome_config)
    file(GLOB I18N_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/welcome_config/ ${CMAKE_CURRENT_SOURCE_DIR}/welcome_config/*-*.ini)
    foreach(_file ${I18N_FILES})
        set(_converted_file ${CMAKE_CURRENT_BINARY_DIR}/welcome_config/${_file})
        set(_source_file ${CMAKE_CURRENT_SOURCE_DIR}/welcome_config/${_file})
        utf16le_convert(${_source_file} ${_converted_file})
        add_cd_file(TARGET converted_welcome_i18n_files FILE ${_converted_file} DESTINATION reactos/welcome NO_CAB NAME_ON_CD ${_file} FOR livecd)
        list(APPEND _converted_welcome_i18n_files ${_converted_file})
    endforeach(_file)
    add_custom_target(converted_welcome_i18n_files DEPENDS ${_converted_welcome_i18n_files})
endif()

# freeldr.ini
if(NT6_PRODUCT_VERSION)
    # The NT 6.0 kernel only accepts a loader that reports the same major
    # version, so the live boot entries have to request the Vista boot type.
    file(READ ${CMAKE_CURRENT_SOURCE_DIR}/bootcd.ini _bootcd_ini)
    string(REPLACE "BootType=Windows2003" "BootType=WindowsVista" _bootcd_ini "${_bootcd_ini}")
    file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/bootcd_nt6.ini "${_bootcd_ini}")
    add_cd_file(FILE ${CMAKE_CURRENT_BINARY_DIR}/bootcd_nt6.ini DESTINATION root NO_CAB NAME_ON_CD freeldr.ini FOR bootcd)
else()
    add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/bootcd.ini DESTINATION root NO_CAB NAME_ON_CD freeldr.ini FOR bootcd)
endif()
if(NT6_REGTEST)
    add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/bootcd_regtest_nt6.ini DESTINATION root NO_CAB NAME_ON_CD freeldr.ini FOR regtest)
else()
    add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/bootcd_regtest.ini DESTINATION root NO_CAB NAME_ON_CD freeldr.ini FOR regtest)
endif()

# Unattend
if(NT6_CHROME_AUTORUN)
    # This image installs itself without asking and then installs Google Chrome
    # and opens it, so that the browser can be tried on the machine.
    # The file has to be called unattend.inf: the live environment looks for
    # the installer in the directory of its architecture and reads the
    # unattended file from there.
    add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/bootcd/unattend-chrome.inf DESTINATION reactos NO_CAB NAME_ON_CD unattend.inf FOR bootcd)
    # The script and the installer go inside the cabinet, not loose on the CD:
    # only what is in the cabinet is copied to the disk when the system is
    # installed, and the unattended script runs after the installation, when
    # the CD may not be there anymore.
    add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/livecd/nt6chrome.cmd DESTINATION reactos/bin FOR bootcd)
    if(NT6_CHROME_INSTALLER)
        add_cd_file(FILE ${NT6_CHROME_INSTALLER} DESTINATION reactos/bin FOR bootcd)
    endif()
else()
    add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/bootcd/unattend.inf DESTINATION reactos NO_CAB FOR bootcd)
endif()
if(NT6_REGTEST)
    add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/bootcdregtest_nt6/unattend.inf DESTINATION reactos NO_CAB FOR regtest)
else()
    add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/bootcdregtest/unattend.inf DESTINATION reactos NO_CAB FOR regtest)
endif()
if(NT6_CHROME_AUTORUN)
    # The live environment falls back to the system directory when it does not
    # find the installer, so the unattended file has to be the same in both
    # places.
    add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/bootcd/unattend-chrome.inf DESTINATION reactos NO_CAB FOR livecd)
else()
    add_cd_file(FILE ${CMAKE_CURRENT_SOURCE_DIR}/livecd/unattend.inf DESTINATION reactos NO_CAB FOR livecd)
endif()

if(NT6_MESA_DIR)
    # Optional prebuilt x86 Mesa3D LLVMpipe fallback ICD (mesa_llvmpipe.dll and
    # any companion DLLs such as libgallium_wgl.dll). Loaded by opengl32.dll
    # only when no XDDM/WDDM hardware ICD (e.g. nvoglv32.dll) is active.
    file(GLOB _nt6_mesa_dlls "${NT6_MESA_DIR}/*.dll")
    foreach(_mesa_dll ${_nt6_mesa_dlls})
        add_cd_file(FILE ${_mesa_dll} DESTINATION reactos/system32 FOR all)
    endforeach()
endif()

# LiveImage shortcuts
add_custom_target(livecd_links)
function(add_livecd_shortcut name path)
    # Only handle DESTINATION; transfer all the other parameters verbatim to add_link()
    cmake_parse_arguments(_shortcut "" "" "DESTINATION" ${ARGN})
    if(NOT _shortcut_DESTINATION)
        message(FATAL_ERROR "You must provide at least one destination")
    endif()

    add_link(${name} ${path} ${_shortcut_UNPARSED_ARGUMENTS})
    # Only on CMake 3.20+: target_sources(livecd_links PRIVATE ...)
    set_property(TARGET livecd_links APPEND PROPERTY SOURCES "${CMAKE_CURRENT_BINARY_DIR}/${name}.lnk")

    foreach(dest ${_shortcut_DESTINATION})
        add_cd_file(FILE "${CMAKE_CURRENT_BINARY_DIR}/${name}.lnk"
                    TARGET livecd_links
                    DESTINATION ${dest}
                    FOR livecd)
    endforeach()
endfunction()

# Win32: Use pseudo-escape hacks to work-around variables expansion by CMD.EXE
if(CMAKE_HOST_WIN32)
    macro(cmdenvvar var name used_in_quotes)
        if(${used_in_quotes})
            set(${var} "%^${name}^%") # The name itself is surrounded by '^'
        else()
            set(${var} "^%${name}^%") # The '%' are pseudo-escaped to '^%'
        endif()
    endmacro()
else()
    macro(cmdenvvar var name used_in_quotes)
        set(${var} "%${name}%")
    endmacro()
endif()

cmdenvvar(envvar_systemroot "SystemRoot" FALSE)
cmdenvvar(envvar_homedrive  "HOMEDRIVE"  FALSE)
cmdenvvar(envvar_homepath   "HOMEPATH"   FALSE)

## NOTE: What would be nice is to create this list using /media/inf/shortcuts.inf
## and taking their default english translation!

set(dir_allusers_desktop        "Profiles/All Users/Desktop")
set(dir_startmenu_programs      "Profiles/All Users/Start Menu/Programs")
set(dir_startmenu_admintools    "${dir_startmenu_programs}/Administrative Tools")
set(dir_startmenu_accessories   "${dir_startmenu_programs}/Accessories")
set(dir_startmenu_games         "${dir_startmenu_programs}/Games")
set(dir_startmenu_accessibility "${dir_startmenu_accessories}/Accessibility")
set(dir_startmenu_comms         "${dir_startmenu_accessories}/Communications")
set(dir_startmenu_entertainment "${dir_startmenu_accessories}/Entertainment")
set(dir_startmenu_systemtools   "${dir_startmenu_accessories}/System Tools")
set(dir_quicklaunch             "Profiles/Default User/Application Data/Microsoft/Internet Explorer/Quick Launch")

cmdenvvar(envvar_systemdrive "SystemDrive" TRUE)
cmdenvvar(envvar_archdir     "PROCESSOR_ARCHITECTURE:x86=I386" TRUE)
add_livecd_shortcut("Install ReactOS"
    "shell:system\\cmd.exe"
    CMDLINE_ARGS "/D /E:ON /C \"start ${envvar_systemdrive}\\${envvar_archdir}\\reactos.exe\""
    ICON "${envvar_systemroot}\\system32\\msiexec.exe"
    MINIMIZE
    DESTINATION "${dir_allusers_desktop}")

add_livecd_shortcut("Read Me"
    "shell:windows\\readme.txt"
    ICON "${envvar_systemroot}\\system32\\shell32.dll" ICON_INDEX -152
    DESTINATION "${dir_allusers_desktop}")
add_livecd_shortcut("ReactOS Explorer"
    "shell:windows\\explorer.exe" ICON_INDEX 1
    WORKDIR "${envvar_homedrive}${envvar_homepath}"
    DESTINATION "${dir_startmenu_programs}" "${dir_quicklaunch}")
add_livecd_shortcut("Command Prompt"
    "shell:system\\cmd.exe" ICON_INDEX 0
    WORKDIR "${envvar_homedrive}${envvar_homepath}"
    DESTINATION "${dir_allusers_desktop}" "${dir_startmenu_accessories}" "${dir_quicklaunch}")
add_livecd_shortcut("Device Manager"
    "shell:system\\devmgmt.exe" ICON_INDEX 0
    DESTINATION "${dir_startmenu_admintools}")
add_livecd_shortcut("Event Viewer"
    "shell:system\\eventvwr.exe" ICON_INDEX 0
    DESTINATION "${dir_startmenu_admintools}")
add_livecd_shortcut("Service Manager"
    "shell:system\\servman.exe" ICON_INDEX 0
    DESTINATION "${dir_startmenu_admintools}")
add_livecd_shortcut("System Configuration"
    "shell:system\\msconfig.exe" ICON_INDEX 0
    DESTINATION "${dir_startmenu_admintools}")
add_livecd_shortcut("Accessibility Utility Manager"
    "shell:system\\utilman.exe" ICON_INDEX 0
    DESTINATION "${dir_startmenu_accessibility}")
add_livecd_shortcut("Magnify"
    "shell:system\\magnify.exe" ICON_INDEX 0
    DESTINATION "${dir_startmenu_accessibility}")
add_livecd_shortcut("On-Screen Keyboard"
    "shell:system\\osk.exe" ICON_INDEX 0
    DESTINATION "${dir_startmenu_accessibility}")
add_livecd_shortcut("Remote Desktop Connection"
    "shell:system\\mstsc.exe" ICON_INDEX 0
    WORKDIR "${envvar_homedrive}${envvar_homepath}"
    DESTINATION "${dir_startmenu_comms}")
add_livecd_shortcut("Multimedia Player"
    "shell:system\\mplay32.exe" ICON_INDEX 0
    WORKDIR "${envvar_homedrive}${envvar_homepath}"
    DESTINATION "${dir_startmenu_entertainment}")
add_livecd_shortcut("Sound Recorder"
    "shell:system\\sndrec32.exe" ICON_INDEX 0
    WORKDIR "${envvar_homedrive}${envvar_homepath}"
    DESTINATION "${dir_startmenu_entertainment}")
add_livecd_shortcut("Volume Control"
    "shell:system\\sndvol32.exe" ICON_INDEX 0
    DESTINATION "${dir_startmenu_entertainment}")
add_livecd_shortcut("Character Map"
    "shell:system\\charmap.exe" ICON_INDEX 0
    DESTINATION "${dir_startmenu_systemtools}")
add_livecd_shortcut("Clipboard Viewer"
    "shell:system\\clipbrd.exe" ICON_INDEX 0
    DESTINATION "${dir_startmenu_systemtools}")
add_livecd_shortcut("Keyboard Layout Switcher"
    "shell:system\\kbswitch.exe" ICON_INDEX 0
    DESTINATION "${dir_startmenu_systemtools}")
add_livecd_shortcut("ReactX Diagnostic"
    "shell:system\\dxdiag.exe" ICON_INDEX 0
    DESTINATION "${dir_startmenu_systemtools}")
add_livecd_shortcut("Registry Editor"
    "shell:windows\\regedit.exe" ICON_INDEX 0
    DESTINATION "${dir_startmenu_systemtools}")
add_livecd_shortcut("Task Manager"
    "shell:system\\taskmgr.exe" ICON_INDEX 0
    DESTINATION "${dir_startmenu_systemtools}")
add_livecd_shortcut("Calculator"
    "shell:system\\calc.exe" ICON_INDEX 0
    WORKDIR "${envvar_homedrive}${envvar_homepath}"
    DESTINATION "${dir_startmenu_accessories}")
add_livecd_shortcut("Paint"
    "shell:system\\mspaint.exe" ICON_INDEX 0
    WORKDIR "${envvar_homedrive}${envvar_homepath}"
    DESTINATION "${dir_startmenu_accessories}")
add_livecd_shortcut("Notepad"
    "shell:system\\notepad.exe" ICON_INDEX 0
    WORKDIR "${envvar_homedrive}${envvar_homepath}"
    DESTINATION "${dir_startmenu_accessories}")
add_livecd_shortcut("WordPad"
    "shell:system\\wordpad.exe" ICON_INDEX 0
    WORKDIR "${envvar_homedrive}${envvar_homepath}"
    DESTINATION "${dir_startmenu_accessories}")
add_livecd_shortcut("Solitaire"
    "shell:system\\sol.exe" ICON_INDEX 0
    DESTINATION "${dir_startmenu_games}")
add_livecd_shortcut("Spider Solitaire"
    "shell:system\\spider.exe" ICON_INDEX 0
    DESTINATION "${dir_startmenu_games}")
add_livecd_shortcut("WineMine"
    "shell:system\\winmine.exe" ICON_INDEX 0
    DESTINATION "${dir_startmenu_games}")
