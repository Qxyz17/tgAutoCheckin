cmake_minimum_required(VERSION 3.20)
project(tgAutoCheckin LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)

if(NOT MSVC AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "tgAutoCheckin 仅支持 Windows MSVC 或 Linux GCC/Clang 构建")
endif()

if(NOT MSVC)
    add_compile_definitions(_GNU_SOURCE)
endif()

option(TGC_BUILD_TESTS "构建协议自测程序" ON)
option(TGC_BUILD_TUI "构建终端版 tgAutoCheckin-tui" ON)
option(TGC_BUILD_LINUX_GUI "构建 Linux GTK3 图形界面" ON)

set(TGC_TP ${CMAKE_CURRENT_SOURCE_DIR}/third_party)

# mbedtls 最小模块集
add_library(mbedtls_min STATIC
    ${TGC_TP}/mbedtls/library/aes.c
    ${TGC_TP}/mbedtls/library/aesni.c
    ${TGC_TP}/mbedtls/library/bignum.c
    ${TGC_TP}/mbedtls/library/constant_time.c
    ${TGC_TP}/mbedtls/library/md.c
    ${TGC_TP}/mbedtls/library/sha1.c
    ${TGC_TP}/mbedtls/library/sha256.c
    ${TGC_TP}/mbedtls/library/sha512.c
    ${TGC_TP}/mbedtls/library/pkcs5.c
    ${TGC_TP}/mbedtls/library/platform.c
    ${TGC_TP}/mbedtls/library/platform_util.c
    ${TGC_TP}/mbedtls/library/error.c
)
target_include_directories(mbedtls_min PUBLIC
    ${TGC_TP}/mbedtls/include
    ${TGC_TP}/mbedtls_config
    ${TGC_TP}/mbedtls/library
)
target_compile_definitions(mbedtls_min PUBLIC MBEDTLS_CONFIG_FILE="tg_config.h")
if(MSVC)
    target_compile_options(mbedtls_min PRIVATE /W3 /wd4244 /wd4267 /wd4100 /wd4127 /wd4701 /wd4703)
else()
    target_compile_options(mbedtls_min PRIVATE -w)
endif()

# zlib（仅 inflate）
add_library(zlib_min STATIC
    ${TGC_TP}/zlib/adler32.c
    ${TGC_TP}/zlib/crc32.c
    ${TGC_TP}/zlib/inflate.c
    ${TGC_TP}/zlib/inftrees.c
    ${TGC_TP}/zlib/inffast.c
    ${TGC_TP}/zlib/zutil.c
)
target_include_directories(zlib_min PUBLIC ${TGC_TP}/zlib)
if(MSVC)
    target_compile_options(zlib_min PRIVATE /W3 /wd4244 /wd4267 /wd4100 /wd4127 /wd4701 /wd4996)
else()
    target_compile_options(zlib_min PRIVATE -w)
endif()

# 二维码生成（C++）
add_library(qrcodegen STATIC ${TGC_TP}/qrcodegen/qrcodegen.cpp)
target_include_directories(qrcodegen PUBLIC ${TGC_TP}/qrcodegen)
if(MSVC)
    target_compile_options(qrcodegen PRIVATE /W3 /wd4100 /wd4244)
else()
    target_compile_options(qrcodegen PRIVATE -w)
endif()

set(TGC_TL_SOURCES
    src/crypto.cpp
    src/tl.cpp
    src/mtproto.cpp
    src/telegram.cpp
    src/config.cpp
    src/profile.cpp
    src/scheduler.cpp
    src/util.cpp
    src/worker.cpp
)

add_library(tgcore STATIC ${TGC_TL_SOURCES})
target_include_directories(tgcore PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${TGC_TP}
)
target_compile_definitions(tgcore PUBLIC _CRT_SECURE_NO_WARNINGS NOMINMAX UNICODE _UNICODE)
if(MSVC)
    target_link_libraries(tgcore PUBLIC mbedtls_min zlib_min ws2_32 bcrypt)
    target_compile_options(tgcore PRIVATE /utf-8 /W3 /wd4244 /wd4267 /wd4100 /wd4996 /wd4018 /wd4389)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(tgcore PUBLIC mbedtls_min zlib_min Threads::Threads)
    target_compile_options(tgcore PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# Windows 托盘 GUI
if(WIN32)
    add_executable(tgAutoCheckin WIN32 src/winmain.cpp src/gui.cpp src/qrwnd.cpp src/resource.rc)
    target_link_libraries(tgAutoCheckin PRIVATE tgcore qrcodegen comctl32 shell32 gdi32 ole32 user32 advapi32 crypt32 winhttp)
    target_include_directories(tgAutoCheckin PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_definitions(tgAutoCheckin PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX UNICODE _UNICODE)
    target_compile_options(tgAutoCheckin PRIVATE /utf-8 /W3 /wd4244 /wd4267 /wd4996)
    if(CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo")
        target_link_options(tgAutoCheckin PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:wWinMainCRTStartup)
    endif()
endif()

# 终端 TUI（Windows 与 Linux 共用同一份源码）
if(TGC_BUILD_TUI)
    add_executable(tgAutoCheckin-tui src/tui.cpp)
    target_link_libraries(tgAutoCheckin-tui PRIVATE tgcore qrcodegen)
    target_include_directories(tgAutoCheckin-tui PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${TGC_TP})
    target_compile_definitions(tgAutoCheckin-tui PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX UNICODE _UNICODE)
    if(MSVC)
        target_compile_options(tgAutoCheckin-tui PRIVATE /utf-8 /W3 /wd4244 /wd4267 /wd4996)
    else()
        target_compile_options(tgAutoCheckin-tui PRIVATE -Wall -Wextra -Wno-unused-parameter)
    endif()
endif()

# Linux GTK3 GUI
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND TGC_BUILD_LINUX_GUI)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GTK3 REQUIRED IMPORTED_TARGET gtk+-3.0)
    add_executable(tgAutoCheckin-gui src/gui_gtk.cpp)
    target_link_libraries(tgAutoCheckin-gui PRIVATE tgcore qrcodegen PkgConfig::GTK3)
    target_include_directories(tgAutoCheckin-gui PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${TGC_TP})
    target_compile_definitions(tgAutoCheckin-gui PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX UNICODE _UNICODE)
    target_compile_options(tgAutoCheckin-gui PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

if(TGC_BUILD_TESTS)
    add_executable(tg-selftest tests/selftest.cpp)
    target_link_libraries(tg-selftest PRIVATE tgcore)
    target_compile_definitions(tg-selftest PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX UNICODE _UNICODE)
    if(MSVC)
        target_compile_options(tg-selftest PRIVATE /utf-8 /W3 /wd4244 /wd4267 /wd4996)
    else()
        target_compile_options(tg-selftest PRIVATE -Wall -Wextra -Wno-unused-parameter)
    endif()
endif()
