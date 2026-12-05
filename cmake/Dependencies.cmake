# Third-party dependencies, all pinned to exact release tarballs with hashes.
include(FetchContent)
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()
set(FETCHCONTENT_QUIET ON)

# --- nlohmann/json (MIT) ----------------------------------------------------
FetchContent_Declare(nlohmann_json
  URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
  URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d)
set(JSON_BuildTests OFF CACHE INTERNAL "")
set(JSON_Install OFF CACHE INTERNAL "")
FetchContent_MakeAvailable(nlohmann_json)

# --- Nayuki QR-Code-generator (MIT) ----------------------------------------
FetchContent_Declare(qrcodegen
  URL https://github.com/nayuki/QR-Code-generator/archive/refs/tags/v1.8.0.tar.gz
  URL_HASH SHA256=2ec0a4d33d6f521c942eeaf473d42d5fe139abcfa57d2beffe10c5cf7d34ae60
  SOURCE_SUBDIR _no_cmake)
FetchContent_MakeAvailable(qrcodegen)
add_library(wp_qrcodegen STATIC ${qrcodegen_SOURCE_DIR}/cpp/qrcodegen.cpp)
target_include_directories(wp_qrcodegen SYSTEM PUBLIC ${qrcodegen_SOURCE_DIR}/cpp)
set_target_properties(wp_qrcodegen PROPERTIES POSITION_INDEPENDENT_CODE ON)

# --- JPEG encoder -----------------------------------------------------------
add_library(wp_jpeg INTERFACE)
if(WIREPLAY_JPEG_STB)
  set(_stb_dir ${CMAKE_BINARY_DIR}/_deps/stb)
  if(NOT EXISTS ${_stb_dir}/stb_image_write.h)
    file(DOWNLOAD
      https://raw.githubusercontent.com/nothings/stb/6b5799bae8a1fe3792691ef4b72ae26434c3e799/stb_image_write.h
      ${_stb_dir}/stb_image_write.h
      EXPECTED_HASH SHA256=5d89edc8bffd848f3e138b2a1dbec67aadbed591894bde16ade7c83dc233af9b)
  endif()
  target_include_directories(wp_jpeg SYSTEM INTERFACE ${_stb_dir})
  target_compile_definitions(wp_jpeg INTERFACE WIREPLAY_JPEG_STB=1)
  message(STATUS "Wireplay: JPEG via stb_image_write (fallback)")
elseif(WIREPLAY_BUNDLED_JPEG)
  # libjpeg-turbo refuses add_subdirectory(), so it is built as an external
  # project. SIMD is used when NASM is found; otherwise libjpeg-turbo turns it
  # off by itself (with a warning) and still builds.
  include(ExternalProject)
  set(_ljt_prefix ${CMAKE_BINARY_DIR}/_deps/libjpeg-turbo)
  set(_ljt_install ${_ljt_prefix}/install)
  if(MSVC)
    set(_ljt_lib ${_ljt_install}/lib/jpeg-static.lib)
  else()
    set(_ljt_lib ${_ljt_install}/lib/libjpeg.a)
  endif()
  if(CMAKE_CONFIGURATION_TYPES)
    set(_ljt_build_type Release)
  elseif(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(_ljt_build_type Debug)
  else()
    set(_ljt_build_type Release)
  endif()
  if(MSVC AND WIREPLAY_STATIC_RUNTIME)
    set(_ljt_crt_dll OFF)
  else()
    set(_ljt_crt_dll ON)
  endif()
  ExternalProject_Add(libjpeg_turbo_ext
    URL https://github.com/libjpeg-turbo/libjpeg-turbo/archive/refs/tags/3.1.4.1.tar.gz
    URL_HASH SHA256=a7da42b640377c2a9a9665e2c4b0ea60cd5599afb48c2521e6df0c9dc9d15a25
    PREFIX ${_ljt_prefix}
    INSTALL_DIR ${_ljt_install}
    UPDATE_COMMAND ""
    CMAKE_ARGS
      -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
      -DCMAKE_INSTALL_LIBDIR=lib
      -DCMAKE_BUILD_TYPE=${_ljt_build_type}
      -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}
      -DCMAKE_POSITION_INDEPENDENT_CODE=ON
      -DENABLE_SHARED=OFF
      -DENABLE_STATIC=ON
      -DWITH_TURBOJPEG=OFF
      -DWITH_TOOLS=OFF
      -DWITH_TESTS=OFF
      -DWITH_CRT_DLL=${_ljt_crt_dll}
    BUILD_BYPRODUCTS ${_ljt_lib})
  file(MAKE_DIRECTORY ${_ljt_install}/include)
  target_include_directories(wp_jpeg SYSTEM INTERFACE ${_ljt_install}/include)
  target_link_libraries(wp_jpeg INTERFACE ${_ljt_lib})
  target_compile_definitions(wp_jpeg INTERFACE WIREPLAY_JPEG_LIBJPEG=1)
  add_dependencies(wp_jpeg libjpeg_turbo_ext)
  message(STATUS "Wireplay: JPEG via bundled libjpeg-turbo 3.1.4.1")
else()
  find_package(JPEG REQUIRED)
  target_link_libraries(wp_jpeg INTERFACE JPEG::JPEG)
  target_compile_definitions(wp_jpeg INTERFACE WIREPLAY_JPEG_LIBJPEG=1)
  message(STATUS "Wireplay: JPEG via system libjpeg (${JPEG_LIBRARIES})")
endif()

# --- ViGEmClient (MIT), Windows only ---------------------------------------
if(WIN32)
  FetchContent_Declare(vigemclient
    URL https://github.com/nefarius/ViGEmClient/archive/b66d02d57e32cc8595369c53418b843e958649b4.tar.gz
    URL_HASH SHA256=c2bc824cc96ed18cf0620b734ae552474f107e7e680485e5c0cb63e675d9f72a
    SOURCE_SUBDIR _no_cmake)
  FetchContent_MakeAvailable(vigemclient)
  add_library(wp_vigemclient STATIC ${vigemclient_SOURCE_DIR}/src/ViGEmClient.cpp)
  target_include_directories(wp_vigemclient SYSTEM PUBLIC ${vigemclient_SOURCE_DIR}/include)
  target_include_directories(wp_vigemclient PRIVATE ${vigemclient_SOURCE_DIR}/src)
  target_compile_definitions(wp_vigemclient PRIVATE WIN32_LEAN_AND_MEAN UNICODE _UNICODE _LIB)
  target_link_libraries(wp_vigemclient PUBLIC setupapi)
  if(MSVC)
    target_compile_options(wp_vigemclient PRIVATE /W0 /utf-8)
  endif()
endif()

# --- GUI: GLFW 3.4 (zlib) + Dear ImGui 1.92.5 (MIT) ---------------------------
if(WIREPLAY_BUILD_GUI)
  find_package(OpenGL REQUIRED)
  FetchContent_Declare(glfw
    URL https://github.com/glfw/glfw/archive/refs/tags/3.4.tar.gz
    URL_HASH SHA256=c038d34200234d071fae9345bc455e4a8f2f544ab60150765d7704e08f3dac01)
  set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
  set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_X11 ON CACHE BOOL "" FORCE)
  if(MSVC AND WIREPLAY_STATIC_RUNTIME)
    set(USE_MSVC_RUNTIME_LIBRARY_DLL OFF CACHE BOOL "" FORCE)
  endif()
  FetchContent_MakeAvailable(glfw)

  FetchContent_Declare(imgui
    URL https://github.com/ocornut/imgui/archive/refs/tags/v1.92.5.tar.gz
    URL_HASH SHA256=0eb50fe9aeba1a51f96b5843c7f630a32ed2e9362d693c61b87e4fa870cf826d
    SOURCE_SUBDIR _no_cmake)
  FetchContent_MakeAvailable(imgui)
  add_library(wp_imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp)
  target_include_directories(wp_imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
  target_compile_definitions(wp_imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS IMGUI_DISABLE_DEMO_WINDOWS)
  target_link_libraries(wp_imgui PUBLIC glfw OpenGL::GL)
  # stb_image (public domain / MIT) decodes the embedded PNG icon atlas and
  # the window icons.
  set(WP_STB_DIR ${CMAKE_BINARY_DIR}/_deps/stb_image)
  if(NOT EXISTS ${WP_STB_DIR}/stb_image.h)
    file(DOWNLOAD
      https://raw.githubusercontent.com/nothings/stb/6b5799bae8a1fe3792691ef4b72ae26434c3e799/stb_image.h
      ${WP_STB_DIR}/stb_image.h
      EXPECTED_HASH SHA256=dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020)
  endif()
endif()

# --- doctest (MIT), tests only ----------------------------------------------
if(WIREPLAY_BUILD_TESTS)
  FetchContent_Declare(doctest
    URL https://github.com/doctest/doctest/archive/refs/tags/v2.4.11.tar.gz
    URL_HASH SHA256=632ed2c05a7f53fa961381497bf8069093f0d6628c5f26286161fbd32a560186
    SOURCE_SUBDIR _no_cmake)
  FetchContent_MakeAvailable(doctest)
  add_library(wp_doctest INTERFACE)
  target_include_directories(wp_doctest SYSTEM INTERFACE ${doctest_SOURCE_DIR})
endif()
