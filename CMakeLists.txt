cmake_minimum_required(VERSION 3.20)

project(wireplay
  VERSION 0.1.0
  DESCRIPTION "Wireplay PC server: turns an Android phone into a game controller"
  LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

# ---------------------------------------------------------------------------
# Options
# ---------------------------------------------------------------------------
option(WIREPLAY_BUILD_GUI   "Build the Dear ImGui / GLFW user interface" ON)
option(WIREPLAY_BUILD_TESTS "Build the unit tests (ctest)" ON)
option(WIREPLAY_BUILD_TOOLS "Build wireplay-fakephone and wireplay-bench" ON)
if(WIN32)
  set(_wp_bundled_jpeg_default ON)
else()
  set(_wp_bundled_jpeg_default OFF)
endif()
option(WIREPLAY_BUNDLED_JPEG "Build libjpeg-turbo from source instead of using the system libjpeg"
       ${_wp_bundled_jpeg_default})
option(WIREPLAY_JPEG_STB "Use stb_image_write for JPEG encoding (slow fallback, no libjpeg needed)" OFF)
option(WIREPLAY_WERROR "Treat compiler warnings as errors" OFF)
option(WIREPLAY_STATIC_RUNTIME "MSVC: link the C/C++ runtime statically (portable .exe, no VC++ redist needed)" ON)
set(WIREPLAY_SANITIZE "" CACHE STRING "Sanitizers to enable with GCC/Clang, e.g. address,undefined")

if(WIN32)
  enable_language(RC)
endif()

if(MSVC AND WIREPLAY_STATIC_RUNTIME)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)
include(Dependencies)

find_package(Threads REQUIRED)

# ---------------------------------------------------------------------------
# Common compile settings
# ---------------------------------------------------------------------------
function(wireplay_target_defaults tgt)
  if(MSVC)
    target_compile_options(${tgt} PRIVATE /W4 /utf-8 /permissive- /Zc:__cplusplus /MP
      /wd4100 /wd4201 /wd4324)
    if(WIREPLAY_WERROR)
      target_compile_options(${tgt} PRIVATE /WX)
    endif()
    target_compile_definitions(${tgt} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN
      _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS _WINSOCK_DEPRECATED_NO_WARNINGS _WIN32_WINNT=0x0A00 UNICODE _UNICODE)
  else()
    target_compile_options(${tgt} PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
    if(WIREPLAY_WERROR)
      target_compile_options(${tgt} PRIVATE -Werror)
    endif()
    if(WIN32)
      target_compile_definitions(${tgt} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00
        UNICODE _UNICODE)
    endif()
  endif()
endfunction()

if(WIREPLAY_SANITIZE AND NOT MSVC)
  add_compile_options(-fsanitize=${WIREPLAY_SANITIZE} -fno-omit-frame-pointer)
  add_link_options(-fsanitize=${WIREPLAY_SANITIZE})
endif()

# ---------------------------------------------------------------------------
# Core library: protocol, networking, video pipeline, config (portable)
# ---------------------------------------------------------------------------
add_library(wireplay_core STATIC
  src/core/log.cpp
  src/core/protocol.cpp
  src/core/control.cpp
  src/core/pairing_uri.cpp
  src/core/video_frag.cpp
  src/core/scaler.cpp
  src/core/jpeg.cpp
  src/core/ff_tracker.cpp
  src/core/pad_mapping.cpp
  src/core/config.cpp
  src/core/qr.cpp
  src/core/paths.cpp
  src/net/socket.cpp
  src/net/netif.cpp
)
target_include_directories(wireplay_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(wireplay_core PUBLIC nlohmann_json::nlohmann_json wp_qrcodegen wp_jpeg Threads::Threads)
target_compile_definitions(wireplay_core PUBLIC WIREPLAY_VERSION="${PROJECT_VERSION}")
if(WIN32)
  target_link_libraries(wireplay_core PUBLIC ws2_32 iphlpapi shell32 ole32)
endif()
wireplay_target_defaults(wireplay_core)
# The per-pixel scaler loops benefit a lot from full optimisation (and
# auto-vectorisation) even in debug-ish builds.
if(NOT MSVC)
  set_source_files_properties(src/core/scaler.cpp PROPERTIES COMPILE_OPTIONS "-O3")
else()
  set_source_files_properties(src/core/scaler.cpp PROPERTIES COMPILE_OPTIONS "/O2")
endif()
if(TARGET libjpeg_turbo_ext)
  add_dependencies(wireplay_core libjpeg_turbo_ext)
endif()

# ---------------------------------------------------------------------------
# Platform backends: virtual pads, mouse, screen capture
# ---------------------------------------------------------------------------
add_library(wireplay_platform STATIC
  src/platform/null_backends.cpp
)
if(WIN32)
  target_sources(wireplay_platform PRIVATE
    src/platform/windows/vigem_pad.cpp
    src/platform/windows/sendinput_mouse.cpp
    src/platform/windows/win_capture.cpp
  )
  target_link_libraries(wireplay_platform PUBLIC wp_vigemclient setupapi d3d11 dxgi winmm user32 gdi32)
elseif(UNIX)
  find_package(X11 REQUIRED)
  target_sources(wireplay_platform PRIVATE
    src/platform/linux/uinput_common.cpp
    src/platform/linux/uinput_pad.cpp
    src/platform/linux/uinput_mouse.cpp
    src/platform/linux/x11_capture.cpp
  )
  if(NOT X11_Xext_FOUND OR NOT X11_Xrandr_FOUND)
    message(FATAL_ERROR "libXext and libXrandr development files are required (apt install libxext-dev libxrandr-dev)")
  endif()
  target_link_libraries(wireplay_platform PUBLIC X11::X11 X11::Xext X11::Xrandr)
  if(X11_Xfixes_FOUND)
    target_link_libraries(wireplay_platform PUBLIC X11::Xfixes)
    target_compile_definitions(wireplay_platform PRIVATE WIREPLAY_HAVE_XFIXES=1)
  endif()
endif()
target_link_libraries(wireplay_platform PUBLIC wireplay_core)
wireplay_target_defaults(wireplay_platform)

# ---------------------------------------------------------------------------
# Server: sessions, IO loop, video streamer
# ---------------------------------------------------------------------------
add_library(wireplay_server STATIC
  src/server/server.cpp
  src/server/video_streamer.cpp
)
target_link_libraries(wireplay_server PUBLIC wireplay_platform wireplay_core)
wireplay_target_defaults(wireplay_server)

# ---------------------------------------------------------------------------
# The application
# ---------------------------------------------------------------------------
add_executable(wireplay
  src/app/main.cpp
  src/app/headless.cpp
)
target_link_libraries(wireplay PRIVATE wireplay_server)
wireplay_target_defaults(wireplay)

if(WIREPLAY_BUILD_GUI)
  # Design-system assets (fonts, icon atlas, window icons) are embedded so the
  # executable is self-contained.
  set(_gen ${CMAKE_CURRENT_BINARY_DIR}/generated)
  set(WP_EMBEDDED_SOURCES)
  function(wp_embed file symbol)
    set(out ${_gen}/${symbol}.cpp)
    add_custom_command(
      OUTPUT ${out}
      COMMAND ${CMAKE_COMMAND} -DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/assets/${file}
              -DOUTPUT=${out} -DSYMBOL=${symbol} -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedFile.cmake
      DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets/${file} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedFile.cmake
      COMMENT "Embedding ${file}"
      VERBATIM)
    set(WP_EMBEDDED_SOURCES ${WP_EMBEDDED_SOURCES} ${out} PARENT_SCOPE)
  endfunction()
  wp_embed(fonts/PublicSans-Light.ttf        wp_font_public_sans_light)
  wp_embed(fonts/PublicSans-Regular.ttf      wp_font_public_sans_regular)
  wp_embed(fonts/PublicSans-Medium.ttf       wp_font_public_sans_medium)
  wp_embed(fonts/PublicSans-SemiBold.ttf     wp_font_public_sans_semibold)
  wp_embed(fonts/IBMPlexSansCondensed-Medium.ttf wp_font_plex_condensed_medium)
  wp_embed(icons/ui-atlas-128.png            wp_icon_atlas_png)
  wp_embed(icons/ui-atlas-128.json           wp_icon_atlas_json)
  wp_embed(icons/wireplay-48.png             wp_app_icon_48)
  wp_embed(icons/wireplay-256.png            wp_app_icon_256)
  wp_embed(shaders/xmb_wave_gl330.frag       wp_shader_xmb_wave)

  target_sources(wireplay PRIVATE
    src/ui/theme.cpp
    src/ui/gl_loader.cpp
    src/ui/wave_background.cpp
    src/ui/icons.cpp
    src/ui/widgets.cpp
    src/ui/xmb.cpp
    src/ui/pad_visualizer.cpp
    src/ui/gui_app.cpp
    ${WP_EMBEDDED_SOURCES}
  )
  target_include_directories(wireplay SYSTEM PRIVATE ${WP_STB_DIR})
  target_link_libraries(wireplay PRIVATE wp_imgui)
  target_compile_definitions(wireplay PRIVATE WIREPLAY_WITH_GUI=1)
endif()

if(WIN32)
  target_sources(wireplay PRIVATE packaging/windows/wireplay.rc)
  if(WIREPLAY_BUILD_GUI)
    set_target_properties(wireplay PROPERTIES WIN32_EXECUTABLE TRUE)
    if(MSVC)
      # Keep the standard main() entry point in a GUI-subsystem executable.
      target_link_options(wireplay PRIVATE /ENTRY:mainCRTStartup)
    else()
      target_link_options(wireplay PRIVATE -municode)
    endif()
  endif()
endif()

install(TARGETS wireplay RUNTIME DESTINATION bin)
if(UNIX AND NOT APPLE)
  install(FILES packaging/linux/wireplay.desktop DESTINATION share/applications)
  install(DIRECTORY packaging/linux/hicolor DESTINATION share/icons)
  install(FILES packaging/linux/60-wireplay-uinput.rules DESTINATION lib/udev/rules.d)
  install(FILES assets/fonts/OFL-PublicSans.txt assets/fonts/OFL-IBMPlexSansCondensed.txt
          DESTINATION share/doc/wireplay)
endif()

# ---------------------------------------------------------------------------
# Tools
# ---------------------------------------------------------------------------
if(WIREPLAY_BUILD_TOOLS)
  add_executable(wireplay-fakephone tools/fakephone/fakephone.cpp)
  target_link_libraries(wireplay-fakephone PRIVATE wireplay_core)
  wireplay_target_defaults(wireplay-fakephone)

  add_executable(wireplay-bench tools/bench/bench.cpp)
  target_link_libraries(wireplay-bench PRIVATE wireplay_platform)
  wireplay_target_defaults(wireplay-bench)
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(WIREPLAY_BUILD_TESTS)
  enable_testing()
  add_executable(wireplay_tests
    tests/test_main.cpp
    tests/test_protocol.cpp
    tests/test_control.cpp
    tests/test_uri.cpp
    tests/test_video.cpp
    tests/test_scaler.cpp
    tests/test_ff.cpp
    tests/test_mapping.cpp
    tests/test_config.cpp
    tests/test_server.cpp
  )
  target_link_libraries(wireplay_tests PRIVATE wireplay_server wp_doctest)
  # Standalone checkout keeps the vectors in pc/docs; the monorepo in ../docs.
  if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/docs/protocol-test-vectors.json)
    set(_wp_vectors ${CMAKE_CURRENT_SOURCE_DIR}/docs/protocol-test-vectors.json)
  else()
    set(_wp_vectors ${CMAKE_CURRENT_SOURCE_DIR}/../docs/protocol-test-vectors.json)
  endif()
  target_compile_definitions(wireplay_tests PRIVATE WIREPLAY_TEST_VECTORS="${_wp_vectors}")
  wireplay_target_defaults(wireplay_tests)
  add_test(NAME wireplay_tests COMMAND wireplay_tests)
  set_tests_properties(wireplay_tests PROPERTIES TIMEOUT 120)
endif()
