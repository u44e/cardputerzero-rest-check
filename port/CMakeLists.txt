# port/CMakeLists.txt — standalone RestCheck binary + .deb for the CardputerZero
# AppStore. Build inside an arm64 Debian Bookworm environment (matches the device
# ABI). LVGL v9.5 is provided via -DLVGL_DIR. See port/build.sh.
cmake_minimum_required(VERSION 3.20)
project(restcheck VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(PORT_FBDEV "Build the on-device (fbdev + evdev) variant" OFF)
set(LVGL_DIR "" CACHE PATH "Path to an LVGL v9.5 source tree")
set(APP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." CACHE PATH "Repo root (holds src/, emu/, share/)")

if(NOT LVGL_DIR OR NOT EXISTS "${LVGL_DIR}/lvgl.h")
    message(FATAL_ERROR "Set -DLVGL_DIR to an LVGL v9.5 source tree")
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(CURL REQUIRED libcurl)

# Our lv_conf.h drives LVGL (built-in fonts, fbdev/evdev drivers; no SDL/freetype).
set(LV_CONF_PATH "${CMAKE_CURRENT_SOURCE_DIR}/lv_conf.h" CACHE FILEPATH "" FORCE)
add_subdirectory("${LVGL_DIR}" "${CMAKE_BINARY_DIR}/lvgl" EXCLUDE_FROM_ALL)

add_executable(restcheck
    "${CMAKE_CURRENT_SOURCE_DIR}/main.c"
    "${APP_ROOT}/src/main.c"     "${APP_ROOT}/src/http.c"
    "${APP_ROOT}/src/jsonfmt.c"  "${APP_ROOT}/src/store.c"
    "${APP_ROOT}/third_party/cJSON.c"
)
target_include_directories(restcheck PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}" "${APP_ROOT}/src" "${APP_ROOT}/emu"
    "${APP_ROOT}/third_party" "${LVGL_DIR}" ${CURL_INCLUDE_DIRS})
target_compile_definitions(restcheck PRIVATE
    LV_CONF_INCLUDE_SIMPLE LV_LVGL_H_INCLUDE_SIMPLE)   # production: no test hooks
target_link_libraries(restcheck PRIVATE lvgl ${CURL_LIBRARIES} pthread m)
if(PORT_FBDEV)
    target_compile_definitions(restcheck PRIVATE PORT_FBDEV)
    target_sources(restcheck PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/evdev_kbd.c")
endif()

# ---- install layout: /usr/share/APPLaunch (Exec=bin/restcheck is relative) ----
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/restcheck.desktop"
"[Desktop Entry]\nName=RestCheck\nExec=bin/restcheck\nTerminal=false\nIcon=share/images/restcheck.png\nType=Application\n")

install(TARGETS restcheck RUNTIME DESTINATION share/APPLaunch/bin)
install(FILES "${APP_ROOT}/share/images/restcheck.png"
        DESTINATION share/APPLaunch/share/images)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/restcheck.desktop"
        DESTINATION share/APPLaunch/applications)

# ---- CPack: arm64 .deb (Maintainer must equal the PR author at publish) ----
set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_PACKAGE_NAME "restcheck")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_DEBIAN_PACKAGE_NAME "restcheck")
set(CPACK_DEBIAN_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "arm64")
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "u44e <u44e@users.noreply.github.com>")
set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_DESCRIPTION "RestCheck — REST API verification tool for CardputerZero")
set(CPACK_DEBIAN_PACKAGE_DEPENDS "libc6, libcurl4")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS OFF)
set(CPACK_STRIP_FILES TRUE)   # ship a stripped production binary
set(CPACK_PACKAGE_FILE_NAME "restcheck_${PROJECT_VERSION}_arm64")
set(CPACK_PACKAGE_DIRECTORY "${APP_ROOT}/port/dist")
include(CPack)
