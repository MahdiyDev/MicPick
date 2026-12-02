cmake_minimum_required(VERSION 3.25)
project(MicPick VERSION 0.3.0 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT WIN32)
  message(FATAL_ERROR "The MicPick Windows components require Windows.")
endif()

if(MSVC)
  add_compile_options(/W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus)
  # Static CRT: the receiver runs on machines without the VC++ redistributable.
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)

# --- protocol: pure C++, no OS dependencies -------------------------------------------------
add_library(micpick_protocol STATIC src/protocol/micpick_protocol.cpp)
target_include_directories(micpick_protocol PUBLIC src)

# --- core: session logic, transports, audio helpers -----------------------------------------
add_library(micpick_core STATIC
  src/session/clock.cpp
  src/session/clock_sync.cpp
  src/session/stream_stats.cpp
  src/session/receiver_session.cpp
  src/transport/memory_pipe.cpp
  src/transport/bt_rfcomm_server.cpp
  src/audio/wav_writer.cpp
  src/audio/resampler.cpp
  src/audio/voice_filter.cpp)
target_link_libraries(micpick_core PUBLIC micpick_protocol ws2_32 bthprops)

# --- Phase 2 console receiver ---------------------------------------------------------------
add_executable(micpick-receiver src/apps/receiver/main.cpp)
target_link_libraries(micpick-receiver PRIVATE micpick_core)

# --- Desktop app: Win32 + Direct2D UI, tray icon ---------------------------------------------
add_executable(micpick WIN32
  src/apps/gui/main.cpp
  src/apps/gui/main_window.cpp
  src/apps/gui/receiver_controller.cpp
  src/apps/gui/app_icon.cpp
  src/apps/gui/demo_phone.cpp
  src/apps/gui/i18n.cpp
  src/apps/gui/user_setup.cpp
  res/micpick.rc
  src/audio/virtual_mic_sink.cpp
  src/audio/wasapi_sink.cpp)
target_link_libraries(micpick PRIVATE micpick_core d2d1 dwrite dwmapi shell32 ole32 cfgmgr32 propsys)

# --- uninstall.exe (Start menu "Uninstall MicPick") -----------------------------------------
add_executable(uninstall WIN32 src/apps/uninstall/main.cpp res/micpick.rc)
target_link_libraries(uninstall PRIVATE msi shell32)

# --- Driver installer helper (used by the setup program) ------------------------------------
add_executable(micpick-driver-setup src/apps/driver_setup/main.cpp)
target_link_libraries(micpick-driver-setup PRIVATE setupapi newdev cfgmgr32)

# --- tests ----------------------------------------------------------------------------------
enable_testing()
add_executable(micpick_tests tests/test_main.cpp tests/test_protocol.cpp tests/test_session.cpp
  tests/test_resampler.cpp
  tests/test_voice_filter.cpp
  tests/test_latency_control.cpp
  tests/test_channel_mix.cpp)
target_link_libraries(micpick_tests PRIVATE micpick_core)
target_compile_definitions(micpick_tests PRIVATE
  MICPICK_VECTORS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../protocol/test-vectors")
add_test(NAME micpick_tests COMMAND micpick_tests)
