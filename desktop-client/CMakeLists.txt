cmake_minimum_required(VERSION 3.21)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network Svg OpenGLWidgets)

add_definitions(-DSPDLOG_ACTIVE_LEVEL=0)

add_executable(crc_agent
    WIN32
    main.cpp
    ui/main_window.cpp
    ui/main_window_tabs.cpp
    ui/main_window_signaling.cpp
    ui/main_window_rtc.cpp
    ui/login_dialog.cpp
    ui/title_bar.cpp
    ui/theme.cpp
    ui/remote_view_widget.cpp
    ui/remote_session_panel.cpp
    ui/terminal_widget.cpp
    ui/remote_terminal_widget.cpp
    ui/ssh_creds_dialog.cpp
    resources/resources.qrc
    controlled/screen_capture.cpp
    controlled/video_encoder.cpp
    controlled/input_injector.cpp
    controlled/signaling_client.cpp
    common/config.cpp
    common/http_client.cpp
    common/secure_store.cpp
    common/codec_capability.cpp
    ui/change_password_dialog.cpp
    video/ffmpeg_decoder.cpp
    terminal/term_emulator.cpp
    terminal/shell_frame.cpp
)

target_include_directories(crc_agent PRIVATE
    .
    ${CMAKE_SOURCE_DIR}/core-sdk/include
)

target_link_libraries(crc_agent PRIVATE
    Qt6::Widgets
    Qt6::Network
    Qt6::Svg
    Qt6::OpenGLWidgets
    rtc_core
    spdlog::spdlog
    advapi32
    ffmpeg::ffmpeg
    libvterm
    d3dcompiler
)

# =============================================
# Install rules
# =============================================

install(TARGETS crc_agent
    RUNTIME DESTINATION .
)

if(WIN32)
    # Find windeployqt to gather Qt6 runtime dependencies
    find_program(WINDEPLOYQT windeployqt
        HINTS
            "${Qt6_DIR}/../../../bin"
            "${Qt6_DIR}/../../bin"
            "${Qt6_DIR}/bin"
            "$ENV{QTDIR}/bin"
            "$ENV{QT_DIR}/bin"
            "$ENV{Qt6_DIR}/bin"
    )

    if(WINDEPLOYQT)
        message(STATUS "windeployqt found: ${WINDEPLOYQT}")
        install(CODE "
            message(STATUS \"Running windeployqt...\")
            execute_process(
                COMMAND \"${WINDEPLOYQT}\"
                    \"\${CMAKE_INSTALL_PREFIX}/crc_agent.exe\"
                    --no-translations
                    --no-compiler-runtime
                RESULT_VARIABLE _wdqt_result
                OUTPUT_VARIABLE _wdqt_output
                ERROR_VARIABLE _wdqt_error
            )
            if(NOT _wdqt_result EQUAL 0)
                message(WARNING \"windeployqt failed (exit code \${_wdqt_result})\")
                message(STATUS \"windeployqt output: \${_wdqt_output}\")
                message(STATUS \"windeployqt error: \${_wdqt_error}\")
            else()
                message(STATUS \"windeployqt completed successfully\")
            endif()
        ")
    else()
        message(WARNING "windeployqt not found. Qt6 runtime DLLs will not be installed automatically.")
        message(STATUS "You may need to run windeployqt manually on the installed executable.")
    endif()
endif()
