set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(rtc_core SHARED
    src/rtc_core.cpp
    src/config.cpp
    src/transport/webrtc_transport.cpp
    src/transport/data_channel_manager.cpp
    src/session/session_impl.cpp
    src/ssh/ssh_client.cpp
    src/core/callback_bridge.cpp
)

target_include_directories(rtc_core
    PUBLIC include
    PRIVATE src
)

target_link_libraries(rtc_core PRIVATE
    LibDataChannel::LibDataChannel
    Libssh2::libssh2
    spdlog::spdlog
)

if(WIN32)
    target_link_libraries(rtc_core PRIVATE ws2_32)
endif()

target_compile_definitions(rtc_core PRIVATE RTC_CORE_EXPORTS)

set_target_properties(rtc_core PROPERTIES DEBUG_POSTFIX d)

# ---- Install (DLL only, no headers / no import lib) ----
install(TARGETS rtc_core
    RUNTIME DESTINATION .
)
