cmake_minimum_required(VERSION 3.20)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(pm-lang
    VERSION 0.1.0
    DESCRIPTION "Polymech content language"
    LANGUAGES CXX)
endif()

# CLI11, nlohmann, and yaml-cpp are fetched only for a standalone build.
# A host already has them. Curl and glob belonged to the CMS client this tree
# was copied from; this library does not speak HTTP.
if(NOT TARGET nlohmann_json::nlohmann_json OR NOT TARGET yaml-cpp::yaml-cpp)
  include(FetchContent)
endif()
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR AND NOT TARGET CLI11::CLI11)
  include(FetchContent)
endif()

if(NOT TARGET CLI11::CLI11 AND CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(CLI11_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(CLI11_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(cli11
    GIT_REPOSITORY https://github.com/CLIUtils/CLI11.git
    GIT_TAG v2.4.2
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(cli11)
endif()

if(NOT TARGET nlohmann_json::nlohmann_json)
  set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(nlohmann_json)
endif()

if(NOT TARGET yaml-cpp::yaml-cpp)
  set(YAML_CPP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(YAML_CPP_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
  set(YAML_CPP_BUILD_CONTRIB OFF CACHE BOOL "" FORCE)
  set(YAML_CPP_INSTALL OFF CACHE BOOL "" FORCE)
  set(YAML_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
  set(YAML_CPP_FORMAT_SOURCE OFF CACHE BOOL "" FORCE)
  set(_pm_lang_saved_shared "${BUILD_SHARED_LIBS}")
  set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(yaml-cpp
    GIT_REPOSITORY https://github.com/jbeder/yaml-cpp.git
    GIT_TAG yaml-cpp-0.9.0
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(yaml-cpp)
  if(_pm_lang_saved_shared STREQUAL "")
    unset(BUILD_SHARED_LIBS CACHE)
  else()
    set(BUILD_SHARED_LIBS "${_pm_lang_saved_shared}" CACHE BOOL "" FORCE)
  endif()
endif()

add_library(pm-lang-lib STATIC
  src/catalog.cpp
  src/scan.cpp
  src/parse.cpp
  src/resolve.cpp)
add_library(pm::lang ALIAS pm-lang-lib)
target_include_directories(pm-lang-lib
  PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
  PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(pm-lang-lib PUBLIC cxx_std_20)
target_link_libraries(pm-lang-lib
  PUBLIC nlohmann_json::nlohmann_json
  PRIVATE yaml-cpp::yaml-cpp)

# Commons is a sibling. Do not add_subdirectory it. Header-only helpers
# (json parse, clip_text) come from its include root. A host that already
# built pm-commons-lib links that target instead of a second copy.
get_filename_component(PM_LANG_COMMONS_DIR
  "${CMAKE_CURRENT_SOURCE_DIR}/../commons.cpp" ABSOLUTE)
if(NOT TARGET pm::commons)
  if(TARGET pm-commons-lib)
    add_library(pm::commons ALIAS pm-commons-lib)
  else()
    find_package(pm-commons CONFIG QUIET)
  endif()
endif()
if(TARGET pm::commons)
  target_link_libraries(pm-lang-lib PUBLIC pm::commons)
elseif(EXISTS "${PM_LANG_COMMONS_DIR}/src/json/json_utils.hpp")
  target_include_directories(pm-lang-lib PUBLIC "${PM_LANG_COMMONS_DIR}/src")
else()
  message(FATAL_ERROR "pm-lang-lib requires packages/commons.cpp or an installed pm-commons")
endif()

if(MSVC)
  target_compile_definitions(pm-lang-lib PRIVATE
    _CRT_SECURE_NO_WARNINGS
    NOMINMAX
    _WIN32_WINNT=0x0A00)
  target_compile_options(pm-lang-lib PRIVATE /W3 /utf-8 /EHsc)
else()
  target_compile_options(pm-lang-lib PRIVATE -Wall -Wextra)
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  add_executable(pm-lang cli/main.cpp cli/spawn.cpp cli/http.cpp)
  target_link_libraries(pm-lang PRIVATE pm-lang-lib CLI11::CLI11)
  if(WIN32)
    target_link_libraries(pm-lang PRIVATE winhttp)
  endif()
  target_compile_features(pm-lang PRIVATE cxx_std_20)
  if(MSVC)
    target_compile_definitions(pm-lang PRIVATE
      _CRT_SECURE_NO_WARNINGS
      NOMINMAX
      WIN32_LEAN_AND_MEAN
      _WIN32_WINNT=0x0A00)
    target_compile_options(pm-lang PRIVATE /W3 /utf-8 /EHsc)
  else()
    target_compile_options(pm-lang PRIVATE -Wall -Wextra)
  endif()
endif()
