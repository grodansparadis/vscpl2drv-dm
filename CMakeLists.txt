# CMakeLists.txt
#
# Build instructions for the vscpl2drv-dm driver (the decision matrix): Linux (also the
# Raspberry Pi, 32-bit and 64-bit), Windows and macOS.
#
# Copyright (c) 2000-2026 Åke Hedman and contributors, the VSCP Project
#
# SPDX-License-Identifier: MIT
#
# This file is distributed under the MIT license.
# See LICENSE for the complete license text.
#

cmake_minimum_required(VERSION 3.16)

# Parse the version from src/version.h first
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/src/version.h" VERSION_H_CONTENT)

foreach(COMPONENT MAJOR MINOR PATCH)
  string(REGEX MATCH "#define[ \t]+VSCPL2DRV_DM_${COMPONENT}_VERSION[ \t]+([0-9]+)" VERSION_MATCH "${VERSION_H_CONTENT}")
  if(NOT VERSION_MATCH)
    message(FATAL_ERROR "Missing or invalid VSCPL2DRV_DM_${COMPONENT}_VERSION in src/version.h")
  endif()
  set(VERSION_${COMPONENT} "${CMAKE_MATCH_1}")
endforeach()

set(PROJECT_VERSION "${VERSION_MAJOR}.${VERSION_MINOR}.${VERSION_PATCH}")

project(vscpl2drv-dm VERSION ${PROJECT_VERSION} LANGUAGES CXX C)
set(PACKAGE_AUTHOR "Ake Hedman, the VSCP Project")

message(STATUS "Project version: ${PROJECT_VERSION}")

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/cmake")
configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/cmake/version.h.in"
  "${CMAKE_CURRENT_BINARY_DIR}/version_generated.h"
  @ONLY
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# readdir/stat on 32-bit systems (armhf) with large inode numbers
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_compile_definitions(_FILE_OFFSET_BITS=64)
endif()

if(MSVC)
  # spdlog/fmt need UTF-8 source
  add_compile_options(/utf-8)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}")
# Visual Studio puts files in Release/ unless told otherwise
foreach(CONFIG_TYPE Debug Release RelWithDebInfo MinSizeRel)
  string(TOUPPER ${CONFIG_TYPE} CONFIG_UPPER)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${CONFIG_UPPER} "${PROJECT_BINARY_DIR}")
  set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_${CONFIG_UPPER} "${PROJECT_BINARY_DIR}")
  set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_${CONFIG_UPPER} "${PROJECT_BINARY_DIR}")
endforeach()

option(BUILD_TESTING "Build the tests" ON)

set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# On Linux the files go where a Debian package puts them (/usr/share/...),
# unless another prefix is given
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
  set(CMAKE_INSTALL_PREFIX "/usr" CACHE PATH "Install prefix" FORCE)
endif()

include(GNUInstallDirs)

# Where the VSCP daemon looks for Level II drivers (Linux)
set(VSCP_LEVEL2_DRV_DIR /var/lib/vscp/drivers/level2)

# Man page (Linux and macOS, needs pandoc)
if(NOT WIN32)
  add_subdirectory(man)
endif()

#   ===========================  Dependencies  ===========================
#
# Only the VSCP headers (the event structure, classes, types and error codes)
# are used: no VSCP source file is compiled in. JerryScript (the JavaScript
# engine of the script action) is compiled into the driver, so it needs no
# other library on any system.

include(FetchContent)

set(VSCP_FETCH_CONTENT_OPTIONS)
if(NOT CMAKE_VERSION VERSION_LESS "3.18")
  list(APPEND VSCP_FETCH_CONTENT_OPTIONS SOURCE_SUBDIR "__vscp_sources_only__")
endif()
if(NOT CMAKE_VERSION VERSION_LESS "3.24")
  list(APPEND VSCP_FETCH_CONTENT_OPTIONS DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
endif()

FetchContent_Declare(
  vscp
  # A pinned source tarball: no git history or submodules are fetched.
  # curl -sL https://codeload.github.com/grodansparadis/vscp/tar.gz/<commit> | sha256sum
  URL https://codeload.github.com/grodansparadis/vscp/tar.gz/1071f20f5335bfacc96708e138304da9a2678e33
  URL_HASH SHA256=48072258dc476030667bab6559d43c1162b1e2a861eb455144f475b862089d5e
  ${VSCP_FETCH_CONTENT_OPTIONS}
)
if(CMAKE_VERSION VERSION_LESS "3.18")
  FetchContent_GetProperties(vscp)
  if(NOT vscp_POPULATED)
    FetchContent_Populate(vscp)
  endif()
else()
  FetchContent_MakeAvailable(vscp)
endif()

FetchContent_Declare(
  spdlog
  GIT_REPOSITORY https://github.com/gabime/spdlog.git
  GIT_TAG v1.17.0
)
FetchContent_MakeAvailable(spdlog)

FetchContent_Declare(
  nlohmann_json
  GIT_REPOSITORY https://github.com/nlohmann/json.git
  GIT_TAG v3.12.0
)
FetchContent_MakeAvailable(nlohmann_json)

# JerryScript for the script action: only its engine and the port functions
# for dates are compiled, into a static library with hidden symbols.
FetchContent_Declare(
  jerryscript
  URL https://github.com/jerryscript-project/jerryscript/archive/refs/tags/v3.0.0.tar.gz
  URL_HASH SHA256=4d586d922ba575d95482693a45169ebe6cb539c4b5a0d256a6651a39e47bf0fc
  ${VSCP_FETCH_CONTENT_OPTIONS}
)
FetchContent_GetProperties(jerryscript)
if(NOT jerryscript_POPULATED)
  if(CMAKE_VERSION VERSION_LESS "3.18")
    FetchContent_Populate(jerryscript)
  else()
    FetchContent_MakeAvailable(jerryscript)
  endif()
endif()

# The JavaScript heap of each driver instance, in KB
set(DM_JS_HEAP_KB 1024 CACHE STRING "The JavaScript heap of the script action, in KB")

set(JERRY_DIR ${jerryscript_SOURCE_DIR})
file(GLOB_RECURSE JERRY_CORE_SOURCES ${JERRY_DIR}/jerry-core/*.c)
if(WIN32)
  file(GLOB JERRY_PORT_SOURCES ${JERRY_DIR}/jerry-port/win/*.c)
  # The driver's own jerry_port_sleep (see the file). The path functions
  # come from common/jerry-port-fs.c: MSVC has no weak symbols, so the
  # Windows copies would clash with them.
  list(FILTER JERRY_PORT_SOURCES EXCLUDE REGEX "jerry-port-win-(process|fs)\\.c$")
  list(APPEND JERRY_PORT_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/jerry-port/jerry-port-win-sleep.c)
else()
  file(GLOB JERRY_PORT_SOURCES ${JERRY_DIR}/jerry-port/unix/*.c)
endif()
# The context functions are the driver's own (one context for each thread)
list(APPEND JERRY_PORT_SOURCES
  ${JERRY_DIR}/jerry-port/common/jerry-port-fs.c
  ${JERRY_DIR}/jerry-port/common/jerry-port-io.c
  ${JERRY_DIR}/jerry-port/common/jerry-port-process.c
)
add_library(jerry-static STATIC ${JERRY_CORE_SOURCES} ${JERRY_PORT_SOURCES})
file(GLOB_RECURSE JERRY_ALL_DIRS LIST_DIRECTORIES true ${JERRY_DIR}/jerry-core/*)
set(JERRY_PRIVATE_INCLUDES ${JERRY_DIR}/jerry-core)
foreach(JERRY_D ${JERRY_ALL_DIRS})
  if(IS_DIRECTORY ${JERRY_D})
    list(APPEND JERRY_PRIVATE_INCLUDES ${JERRY_D})
  endif()
endforeach()
target_include_directories(jerry-static PRIVATE ${JERRY_PRIVATE_INCLUDES})
target_include_directories(jerry-static PUBLIC ${JERRY_DIR}/jerry-core/include)
target_compile_definitions(jerry-static PUBLIC
  JERRY_NDEBUG
  JERRY_EXTERNAL_CONTEXT=1
  JERRY_VM_HALT=1
  JERRY_ERROR_MESSAGES=1
  JERRY_LINE_INFO=0
  JERRY_CPOINTER_32_BIT=1
  JERRY_MODULE_SYSTEM=0
  JERRY_GLOBAL_HEAP_SIZE=${DM_JS_HEAP_KB}
)
set_target_properties(jerry-static PROPERTIES C_VISIBILITY_PRESET hidden C_STANDARD 99)
if(MSVC)
  target_compile_options(jerry-static PRIVATE /W0)
else()
  target_compile_options(jerry-static PRIVATE -w)
endif()
if(NOT WIN32)
  target_link_libraries(jerry-static PUBLIC m)
endif()

set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)

#   ===========================  The driver  ===========================

# The parts that are tested on their own
add_library(dm-core STATIC
  ./src/measurement.cpp
  ./src/dmcore.cpp
  ./src/jsengine.cpp
  ./src/procrun.cpp
)
target_include_directories(dm-core PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/include
  ${vscp_SOURCE_DIR}/src/vscp/common
)
target_link_libraries(dm-core PUBLIC nlohmann_json::nlohmann_json jerry-static Threads::Threads)
set_target_properties(dm-core PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)

add_library(${PROJECT_NAME} SHARED
  ./src/vscpl2drv-dm.cpp
  ./src/dm.cpp
)

target_compile_definitions(${PROJECT_NAME} PRIVATE
  PROJECT_VERSION_MAJOR=${VERSION_MAJOR}
  PROJECT_VERSION_MINOR=${VERSION_MINOR}
  PROJECT_VERSION_PATCH=${VERSION_PATCH}
)

target_include_directories(${PROJECT_NAME} PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_BINARY_DIR}
  ${vscp_SOURCE_DIR}/src/vscp/common
)

# Only the driver API (VSCPOpen, VSCPRead, ...) is exported
set_target_properties(${PROJECT_NAME} PROPERTIES
  CXX_VISIBILITY_PRESET hidden
  VISIBILITY_INLINES_HIDDEN ON
)

target_link_libraries(${PROJECT_NAME} PRIVATE
  dm-core
  spdlog::spdlog_header_only
  nlohmann_json::nlohmann_json
  Threads::Threads
  ${CMAKE_DL_LIBS}
)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  # Keep the driver's own copies of spdlog/fmt symbols private
  target_link_options(${PROJECT_NAME} PRIVATE -Wl,--exclude-libs,ALL)
endif()

#   ===========================  Tests  ===========================
#
# test-dmcore checks the matching, the event texts, the templates, the
# script engine and the program runner. test-dm loads the driver through the
# Level II driver API and runs every action, also a library action from
# test-action (a shared library made for the test).

if(BUILD_TESTING)
  enable_testing()
  add_executable(test-dmcore ./tests/test-dmcore.cpp)
  target_link_libraries(test-dmcore PRIVATE dm-core)
  add_test(NAME test-dmcore COMMAND test-dmcore)

  add_library(test-action SHARED ./tests/test-action.c)
  target_include_directories(test-action PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
  set_target_properties(test-action PROPERTIES C_VISIBILITY_PRESET hidden PREFIX "")

  add_executable(test-dm ./tests/test-dm.cpp)
  target_link_libraries(test-dm PRIVATE dm-core Threads::Threads ${CMAKE_DL_LIBS})
  add_dependencies(test-dm ${PROJECT_NAME} test-action)
  add_test(NAME test-dm COMMAND test-dm $<TARGET_FILE:${PROJECT_NAME}> $<TARGET_FILE:test-action>)
  set_tests_properties(test-dmcore test-dm PROPERTIES TIMEOUT 300)
endif()

#   ===========================  Install  ===========================

if(WIN32)
  install(TARGETS ${PROJECT_NAME}
          RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
          LIBRARY DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(FILES ${CMAKE_SOURCE_DIR}/LICENSE ${CMAKE_SOURCE_DIR}/README.md DESTINATION .)
  install(FILES ${CMAKE_SOURCE_DIR}/include/vscpl2drv-dm-action.h DESTINATION include)
  install(FILES ${CMAKE_SOURCE_DIR}/resources/windows/dm.json ${CMAKE_SOURCE_DIR}/resources/scripts/frost-guard.js
          DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/vscpl2drv-dm/")
elseif(APPLE)
  install(TARGETS ${PROJECT_NAME} LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR})
  install(FILES ${CMAKE_SOURCE_DIR}/LICENSE ${CMAKE_SOURCE_DIR}/README.md
          DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/vscpl2drv-dm/")
  install(FILES ${CMAKE_SOURCE_DIR}/include/vscpl2drv-dm-action.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(FILES ${CMAKE_SOURCE_DIR}/resources/macos/dm.json ${CMAKE_SOURCE_DIR}/resources/scripts/frost-guard.js
          DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/vscpl2drv-dm/")
else()
  install(TARGETS ${PROJECT_NAME} LIBRARY DESTINATION ${VSCP_LEVEL2_DRV_DIR})
  install(FILES ${CMAKE_SOURCE_DIR}/include/vscpl2drv-dm-action.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(FILES ${CMAKE_SOURCE_DIR}/resources/linux/dm.json ${CMAKE_SOURCE_DIR}/resources/scripts/frost-guard.js
          DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/vscpl2drv-dm/")
endif()

#   ===========================  cpack  ===========================

set(CPACK_PACKAGE_NAME ${PROJECT_NAME})
set(CPACK_PACKAGE_DESCRIPTION "A very fast decision matrix for VSCP Level II events")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "VSCP Level II driver: a very fast decision matrix whose rows match any part of an event and send events, run programs, call library functions or run JavaScript")
set(CPACK_PACKAGE_VENDOR "the VSCP Project")
set(CPACK_PACKAGE_CONTACT "akhe@vscp.org")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_SOURCE_DIR}/LICENSE")
set(CPACK_PACKAGE_VERSION_MAJOR "${VERSION_MAJOR}")
set(CPACK_PACKAGE_VERSION_MINOR "${VERSION_MINOR}")
set(CPACK_PACKAGE_VERSION_PATCH "${VERSION_PATCH}")
set(CPACK_PACKAGE_FILE_NAME "${PROJECT_NAME}_${PROJECT_VERSION}")
set(CPACK_SOURCE_PACKAGE_FILE_NAME "${PROJECT_NAME}_${PROJECT_VERSION}")

if(WIN32)
  set(CPACK_GENERATOR "ZIP")
elseif(APPLE)
  set(CPACK_GENERATOR "TGZ")
else()
  set(CPACK_GENERATOR "DEB;TGZ")
  set(CPACK_SET_DESTDIR ON)
  set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
  set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
  set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
  set(CPACK_DEBIAN_PACKAGE_SECTION "net")
endif()

include(CPack)
