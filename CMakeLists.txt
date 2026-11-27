cmake_minimum_required(VERSION 3.16)
project(owon-multimeter LANGUAGES C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# The OBS headers require the SIMDe headers (header-only). Install them with
#   sudo apt install libsimde-dev
# or point CMake at a local copy:
#   cmake -DSIMDe_INCLUDE_DIR=/path/to/simde ..
find_package(libobs REQUIRED)   # provides OBS::libobs + pulls SIMDe

find_package(PkgConfig REQUIRED)
pkg_check_modules(GIO REQUIRED gio-2.0)

add_library(owon-multimeter MODULE
  src/owon_protocol.c
  src/owon_display.c
  src/owon_ble.c
  src/owon_source.c)

set_target_properties(owon-multimeter PROPERTIES PREFIX "" SUFFIX ".so")

target_include_directories(owon-multimeter PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${GIO_INCLUDE_DIRS})

target_link_libraries(owon-multimeter PRIVATE
  OBS::libobs
  ${GIO_LIBRARIES})

target_compile_options(owon-multimeter PRIVATE -Wall -Wextra)

include(GNUInstallDirs)
set(USER_PLUGIN_DIR "$ENV{HOME}/.config/obs-studio/plugins" CACHE PATH
    "OBS user plugin directory")
install(TARGETS owon-multimeter LIBRARY DESTINATION "${USER_PLUGIN_DIR}/owon-multimeter/bin/64bit")
