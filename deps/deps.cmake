# --------------------------------------------------------------------
# Pre-built dependency imported targets
# All libraries are expected under ${DEPS_ROOT}/<name>/
# Each has: include/  lib/  bin/
# --------------------------------------------------------------------

# ---- spdlog (header-only) ----
add_library(spdlog::spdlog INTERFACE IMPORTED)
target_include_directories(spdlog::spdlog INTERFACE ${DEPS_ROOT}/spdlog/include)

# ---- libvterm (static) ----
add_library(libvterm STATIC IMPORTED)
set_target_properties(libvterm PROPERTIES
    IMPORTED_LOCATION "${DEPS_ROOT}/libvterm/lib/vterm.lib"
)
target_include_directories(libvterm INTERFACE ${DEPS_ROOT}/libvterm/include)

# ---- libdatachannel (shared) ----
add_library(LibDataChannel::LibDataChannel SHARED IMPORTED)
set_target_properties(LibDataChannel::LibDataChannel PROPERTIES
    IMPORTED_LOCATION_DEBUG          "${DEPS_ROOT}/datachannel/bin/datachanneld.dll"
    IMPORTED_IMPLIB_DEBUG            "${DEPS_ROOT}/datachannel/lib/datachanneld.lib"
    IMPORTED_LOCATION_RELEASE        "${DEPS_ROOT}/datachannel/bin/datachannel.dll"
    IMPORTED_IMPLIB_RELEASE          "${DEPS_ROOT}/datachannel/lib/datachannel.lib"
    MAP_IMPORTED_CONFIG_RELWITHDEBINFO Release
    MAP_IMPORTED_CONFIG_MINSIZEREL    Release
)
target_include_directories(LibDataChannel::LibDataChannel INTERFACE ${DEPS_ROOT}/datachannel/include)

# ---- libssh2 (shared) ----
add_library(Libssh2::libssh2 SHARED IMPORTED)
set_target_properties(Libssh2::libssh2 PROPERTIES
    IMPORTED_LOCATION "${DEPS_ROOT}/libssh2/bin/libssh2.dll"
    IMPORTED_IMPLIB   "${DEPS_ROOT}/libssh2/lib/libssh2.lib"
)
target_include_directories(Libssh2::libssh2 INTERFACE ${DEPS_ROOT}/libssh2/include)

# ---- FFmpeg (aggregate interface over individually imported shared libs) ----
add_library(ffmpeg::ffmpeg INTERFACE IMPORTED)
target_include_directories(ffmpeg::ffmpeg INTERFACE ${DEPS_ROOT}/ffmpeg/include)

file(GLOB ffmpeg_lib_files "${DEPS_ROOT}/ffmpeg/lib/*.lib")
foreach(lib_file ${ffmpeg_lib_files})
    get_filename_component(lib_name ${lib_file} NAME_WE)
    # DLL name includes a version suffix (e.g. avcodec-62.dll), glob for it
    file(GLOB dll_candidates "${DEPS_ROOT}/ffmpeg/bin/${lib_name}*.dll")
    list(LENGTH dll_candidates dll_count)
    if(dll_count EQUAL 0)
        message(WARNING "No DLL found for ${lib_name}.lib, skipping")
        continue()
    endif()
    list(GET dll_candidates 0 dll_file)

    add_library(FFmpeg::${lib_name} SHARED IMPORTED)
    set_target_properties(FFmpeg::${lib_name} PROPERTIES
        IMPORTED_LOCATION "${dll_file}"
        IMPORTED_IMPLIB   "${lib_file}"
    )
    target_link_libraries(ffmpeg::ffmpeg INTERFACE FFmpeg::${lib_name})
endforeach()

# ---- Install rules for dependency runtime binaries ----
# Each dep installs its DLL(s) to the same directory as the executables.
# datachannel ships separate debug (datachanneld) and release (datachannel) binaries.

install(FILES "${DEPS_ROOT}/datachannel/bin/datachannel.dll"
    DESTINATION .
    CONFIGURATIONS Release RelWithDebInfo MinSizeRel
)
install(FILES "${DEPS_ROOT}/datachannel/bin/datachanneld.dll"
    DESTINATION .
    CONFIGURATIONS Debug
)

install(FILES "${DEPS_ROOT}/libssh2/bin/libssh2.dll"
    DESTINATION .
)

# FFmpeg DLLs (all configs use the same files)
file(GLOB _ffmpeg_dlls "${DEPS_ROOT}/ffmpeg/bin/*.dll")
install(FILES ${_ffmpeg_dlls}
    DESTINATION .
)
