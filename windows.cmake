cmake_minimum_required(VERSION 3.22)
if(NOT EXISTS "${MAKENSIS}")
    message(FATAL_ERROR "Set KOBALT_MAKENSIS to the path to makensis.exe.")
endif()

set(stage "${BUILD_DIR}/portable")
if(IS_SYMLINK "${stage}")
    message(FATAL_ERROR "Packaging directory must not be a symbolic link: ${stage}")
endif()
file(REMOVE_RECURSE "${stage}")
execute_process(COMMAND "${CMAKE_COMMAND}" --install "${BUILD_DIR}" --prefix "${stage}"
    COMMAND_ERROR_IS_FATAL ANY)
file(TO_NATIVE_PATH "${stage}" native_stage)
file(TO_NATIVE_PATH "${BUILD_DIR}/Kobalt-Installer-Windows.exe" output)
execute_process(COMMAND "${MAKENSIS}" "/DAPPDIR=${native_stage}" "/DOUTPUT=${output}"
    "${CMAKE_CURRENT_LIST_DIR}/portable.nsi" COMMAND_ERROR_IS_FATAL ANY)
