cmake_minimum_required(VERSION 3.26)

project(pebblemedia VERSION 0.1.0 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(wil CONFIG REQUIRED)
find_package(unofficial-webview2 CONFIG REQUIRED)
find_package(LibtorrentRasterbar CONFIG REQUIRED)

add_executable(pebblemedia WIN32
  src/main.cpp
  src/mpv_engine.cpp
  src/torrent_engine.cpp
  src/webview_host.cpp
  src/player_window.cpp
  src/app.rc
)

target_compile_features(pebblemedia PRIVATE cxx_std_23)

target_compile_definitions(pebblemedia PRIVATE
  UNICODE
  _UNICODE
  NOMINMAX
  WIN32_LEAN_AND_MEAN
  _CRT_SECURE_NO_WARNINGS
)

target_compile_options(pebblemedia PRIVATE
  $<$<CXX_COMPILER_ID:MSVC>:/W4 /utf-8 /EHsc /permissive->
)

target_include_directories(pebblemedia PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party/httplib
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party/libmpv/include
)

target_link_libraries(pebblemedia PRIVATE
  WIL::WIL
  unofficial::webview2::webview2
  LibtorrentRasterbar::torrent-rasterbar
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party/libmpv/libmpv.lib
  ws2_32
  iphlpapi
  crypt32
  dcomp
  d3d11
  dxgi
  dwmapi
  shell32
  ole32
  oleaut32
  shlwapi
  uxtheme
  user32
  gdi32
)

# Copy libmpv-2.dll, WebView2Loader.dll, and ui/ bundle beside the executable
add_custom_command(TARGET pebblemedia POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libmpv/libmpv-2.dll"
    "$<TARGET_FILE_DIR:pebblemedia>/libmpv-2.dll"
  COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${CMAKE_CURRENT_SOURCE_DIR}/ui"
    "$<TARGET_FILE_DIR:pebblemedia>/ui"
)
