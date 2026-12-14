cmake_minimum_required(VERSION 3.28)
project(SceneRoute VERSION 0.2.2 LANGUAGES CXX)

set(SCENEROUTE_OBS_MIN_VERSION "33.0.0")

if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "SceneRoute requires the MSVC Windows x64 toolchain.")
endif()

set(OBS_SOURCE_DIR "" CACHE PATH "OBS Studio 33.0.3 source tree")
set(OBS_IMPORT_DIR "" CACHE PATH "Import libraries generated from the OBS 33.0.3 release")
option(SCENEROUTE_PROTOTYPE "Build the experimental fixed-source prototype" OFF)

if(NOT EXISTS "${OBS_SOURCE_DIR}/libobs/obsconfig.h.in")
  message(FATAL_ERROR "Set OBS_SOURCE_DIR to the OBS Studio 33.0.3 checkout.")
endif()
set(OBS_RELEASE_CANDIDATE 0)
set(OBS_BETA 0)
configure_file("${OBS_SOURCE_DIR}/libobs/obsconfig.h.in" config/obsconfig.h @ONLY)

find_package(Qt6 6.11.1 EXACT REQUIRED COMPONENTS Widgets)
find_library(OBS_LIBRARY NAMES obs PATHS "${OBS_IMPORT_DIR}" NO_DEFAULT_PATH REQUIRED)
find_library(OBS_FRONTEND_LIBRARY NAMES obs-frontend-api PATHS "${OBS_IMPORT_DIR}" NO_DEFAULT_PATH REQUIRED)

add_library(sceneroute MODULE src/plugin.cpp src/record_button.cpp src/recording.cpp src/updates.cpp)
if(SCENEROUTE_PROTOTYPE)
  target_compile_definitions(sceneroute PRIVATE SCENEROUTE_PROTOTYPE)
else()
  target_sources(sceneroute PRIVATE src/routes.cpp src/routed_video.cpp src/routed_audio.cpp)
endif()
target_compile_features(sceneroute PRIVATE cxx_std_20)
target_compile_definitions(sceneroute PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN QT_NO_KEYWORDS
  SCENEROUTE_VERSION="${PROJECT_VERSION}"
  SCENEROUTE_OBS_MIN_VERSION="${SCENEROUTE_OBS_MIN_VERSION}")
target_compile_options(sceneroute PRIVATE /utf-8 /W4 /permissive- /Zc:__cplusplus)
target_include_directories(sceneroute SYSTEM PRIVATE
  "${OBS_SOURCE_DIR}/libobs" "${OBS_SOURCE_DIR}/frontend/api" "${CMAKE_CURRENT_BINARY_DIR}/config")
target_link_libraries(sceneroute PRIVATE "${OBS_LIBRARY}" "${OBS_FRONTEND_LIBRARY}" Qt6::Widgets winhttp)
set_target_properties(sceneroute PROPERTIES AUTOMOC ON)

install(TARGETS sceneroute RUNTIME DESTINATION sceneroute LIBRARY DESTINATION sceneroute)
install(DIRECTORY data/ DESTINATION sceneroute/data)
configure_file(packaging/manifest.json.in manifest.json @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/manifest.json" DESTINATION sceneroute/data)
