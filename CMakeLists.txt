cmake_minimum_required(VERSION 3.20)
project(tgAutoCheckin LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)

if(NOT MSVC)
    message(FATAL_ERROR "tgAutoCheckin 仅支持 MSVC 构建")
endif()

option(TGC_BUILD_TESTS "构建协议自测程序" ON)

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
endif()

# 二维码生成（C++）
add_library(qrcodegen STATIC ${TGC_TP}/qrcodegen/qrcodegen.cpp)
target_include_directories(qrcodegen PUBLIC ${TGC_TP}/qrcodegen)
target_compile_options(qrcodegen PRIVATE /W3 /wd4100 /wd4244)

set(TGC_TL_SOURCES
    src/crypto.cpp
    src/tl.cpp
    src/mtproto.cpp
    src/telegram.cpp
    src/config.cpp
    src/scheduler.cpp
    src/util.cpp
)

add_library(tgcore STATIC ${TGC_TL_SOURCES})
target_include_directories(tgcore PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${TGC_TP}
)
target_link_libraries(tgcore PUBLIC mbedtls_min zlib_min ws2_32 bcrypt)
target_compile_definitions(tgcore PUBLIC _CRT_SECURE_NO_WARNINGS NOMINMAX UNICODE _UNICODE)
target_compile_options(tgcore PRIVATE /utf-8 /W3 /wd4244 /wd4267 /wd4100 /wd4996 /wd4267 /wd4018 /wd4389)

add_executable(tgAutoCheckin WIN32 src/winmain.cpp src/gui.cpp src/worker.cpp src/qrwnd.cpp src/resource.rc)
target_link_libraries(tgAutoCheckin PRIVATE tgcore qrcodegen comctl32 shell32 gdi32 ole32 user32 advapi32 crypt32 winhttp)
target_include_directories(tgAutoCheckin PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(tgAutoCheckin PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX UNICODE _UNICODE)
target_compile_options(tgAutoCheckin PRIVATE /utf-8 /W3 /wd4244 /wd4267 /wd4996)
if(CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo")
    target_link_options(tgAutoCheckin PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:wWinMainCRTStartup)
endif()

if(TGC_BUILD_TESTS)
    add_executable(tg-selftest tests/selftest.cpp)
    target_link_libraries(tg-selftest PRIVATE tgcore)
    target_compile_definitions(tg-selftest PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX UNICODE _UNICODE)
    target_compile_options(tg-selftest PRIVATE /utf-8 /W3 /wd4244 /wd4267 /wd4996)
endif()
