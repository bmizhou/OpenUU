cmake_minimum_required(VERSION 3.25)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/version.txt" OPENUU_VERSION LIMIT_COUNT 1)
project(OpenUUInstaller VERSION ${OPENUU_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Self-contained bootstrapper: static CRT (/MT) so setup runs without VC++ redist.
if(NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

if(NOT MSVC)
    message(FATAL_ERROR "OpenUU Installer requires MSVC (Windows SDK / Direct2D)")
endif()

add_compile_options(/utf-8 /permissive- /W4 /EHsc)
add_compile_definitions(
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _WIN32_WINNT=0x0603
    WINVER=0x0603
    _WIN32_IE=0x0A00
    NTDDI_VERSION=NTDDI_WIN10_NI
)

add_subdirectory(src/setup)
