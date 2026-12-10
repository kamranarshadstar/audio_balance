cmake_minimum_required(VERSION 3.20)
project(VocalRiderEngine VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(VGR_BUILD_TESTS "Build DSP unit tests" ON)
option(VGR_BUILD_TOOLS "Build the offline WAV processor" ON)

# Static C/C++ runtime on MSVC: the DLL then needs no VC++ redistributable.
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  add_compile_options(/W4 /permissive- /utf-8 /EHsc)
else()
  add_compile_options(-Wall -Wextra)
endif()

# ---- Portable DSP core (header-only) --------------------------------------------------------
add_library(vgr_dsp INTERFACE)
target_include_directories(vgr_dsp INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/include)

# ---- Windows engine DLL ---------------------------------------------------------------------
if(WIN32)
  enable_language(RC)
  add_library(vocalrider_engine SHARED
    src/win/Api.cpp
    src/win/Devices.cpp
    src/win/Engine.cpp
    src/win/Streams.cpp
    src/win/SessionMuter.cpp
    src/win/engine.rc)
  target_link_libraries(vocalrider_engine PRIVATE vgr_dsp ole32 avrt uuid)
  target_compile_definitions(vocalrider_engine PRIVATE VGR_BUILDING_DLL UNICODE _UNICODE
                             _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=0x0A000008)
  if(MINGW)
    target_link_options(vocalrider_engine PRIVATE -static -static-libgcc -static-libstdc++)
  endif()
  set_target_properties(vocalrider_engine PROPERTIES PREFIX "")
  install(TARGETS vocalrider_engine RUNTIME DESTINATION .)

  # Integration probe for the no-extra-software routing (needs a playback device; run in CI).
  add_executable(vgr_wasapi_probe tools/wasapi_probe.cpp src/win/Streams.cpp src/win/SessionMuter.cpp)
  target_link_libraries(vgr_wasapi_probe PRIVATE vgr_dsp vocalrider_engine ole32 avrt uuid)
  target_compile_definitions(vgr_wasapi_probe PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=0x0A000008)
  if(MINGW)
    target_link_options(vgr_wasapi_probe PRIVATE -municode -static)
  endif()
endif()

# ---- Tests & tools ----------------------------------------------------------------------------
if(VGR_BUILD_TESTS)
  enable_testing()
  find_package(Threads REQUIRED)
  add_executable(vgr_tests tests/test_dsp.cpp)
  target_link_libraries(vgr_tests PRIVATE vgr_dsp Threads::Threads)
  add_test(NAME dsp COMMAND vgr_tests)
endif()

if(VGR_BUILD_TOOLS)
  add_executable(vgr_offline tools/vgr_offline.cpp)
  target_link_libraries(vgr_offline PRIVATE vgr_dsp)
endif()
