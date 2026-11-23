cmake_minimum_required(VERSION 3.22)

if(NOT ARCH MATCHES "^(x86_64|aarch64)$" OR NOT EXISTS "${APPIMAGETOOL}"
    OR NOT EXISTS "${RUNTIME}")
    message(FATAL_ERROR "Set KOBALT_APPIMAGETOOL and KOBALT_APPIMAGE_RUNTIME for the native Linux architecture.")
endif()

set(stage "${BUILD_DIR}/KobaltInstaller.AppDir")
if(IS_SYMLINK "${stage}")
    message(FATAL_ERROR "Packaging directory must not be a symbolic link: ${stage}")
endif()
file(REMOVE_RECURSE "${stage}")
execute_process(COMMAND "${CMAKE_COMMAND}" --install "${BUILD_DIR}" --prefix "${stage}/usr"
    COMMAND_ERROR_IS_FATAL ANY)
set(id be.nicoverbruggen.kobalt.installer)
file(COPY "${stage}/usr/share/applications/${id}.desktop" DESTINATION "${stage}")
file(COPY "${stage}/usr/share/icons/hicolor/scalable/apps/${id}.svg" DESTINATION "${stage}")
file(WRITE "${stage}/AppRun" "#!/bin/sh
root=\$(CDPATH='' cd -- \"\$(dirname -- \"\$0\")\" && pwd)
export LD_LIBRARY_PATH=\"\$root/usr/${LIBDIR}\${LD_LIBRARY_PATH:+:\$LD_LIBRARY_PATH}\"
exec \"\$root/usr/bin/kobalt-installer\" \"\$@\"
")
file(CHMOD "${stage}/AppRun" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ
    GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
execute_process(COMMAND "${CMAKE_COMMAND}" -E env "ARCH=${ARCH}"
    "APPIMAGE_EXTRACT_AND_RUN=1" "${APPIMAGETOOL}" --runtime-file "${RUNTIME}"
    --mksquashfs-opt -no-xattrs
    "${stage}" "${BUILD_DIR}/Kobalt-Installer-${ARCH}.AppImage"
    COMMAND_ERROR_IS_FATAL ANY)
