# OpenUU setup bootstrapper (Direct2D/DirectWrite UI + LZMA2/XZ self-extractor).

foreach(lang C CXX)
    string(REPLACE "/O2" "/O1" CMAKE_${lang}_FLAGS_RELEASE "${CMAKE_${lang}_FLAGS_RELEASE}")
    string(REPLACE "/Ob2" "/Ob1" CMAKE_${lang}_FLAGS_RELEASE "${CMAKE_${lang}_FLAGS_RELEASE}")
endforeach()

get_directory_property(setup_dir_options COMPILE_OPTIONS)
list(REMOVE_ITEM setup_dir_options /W4)
set_directory_properties(PROPERTIES COMPILE_OPTIONS "${setup_dir_options}")

set(OPENUU_LZMA_DIR "${PROJECT_SOURCE_DIR}/third_party/lzma/C")
add_library(openuu_lzma_dec STATIC
    ${OPENUU_LZMA_DIR}/7zCrc.c ${OPENUU_LZMA_DIR}/7zCrcOpt.c ${OPENUU_LZMA_DIR}/Alloc.c
    ${OPENUU_LZMA_DIR}/Bra.c ${OPENUU_LZMA_DIR}/Bra86.c ${OPENUU_LZMA_DIR}/BraIA64.c
    ${OPENUU_LZMA_DIR}/CpuArch.c ${OPENUU_LZMA_DIR}/Delta.c ${OPENUU_LZMA_DIR}/Lzma2Dec.c
    ${OPENUU_LZMA_DIR}/LzmaDec.c ${OPENUU_LZMA_DIR}/Sha256.c ${OPENUU_LZMA_DIR}/Sha256Opt.c
    ${OPENUU_LZMA_DIR}/Xz.c ${OPENUU_LZMA_DIR}/XzCrc64.c ${OPENUU_LZMA_DIR}/XzCrc64Opt.c
    ${OPENUU_LZMA_DIR}/XzDec.c)
target_include_directories(openuu_lzma_dec PUBLIC ${OPENUU_LZMA_DIR})
target_compile_definitions(openuu_lzma_dec PUBLIC Z7_ST)
target_compile_options(openuu_lzma_dec PRIVATE /W0 /TC)

add_library(openuu_setup_payload STATIC setup_payload.cpp)
target_link_libraries(openuu_setup_payload PUBLIC openuu_lzma_dec)

add_executable(openuu_setup_p0 setup_p0_main.cpp)
target_link_libraries(openuu_setup_p0 PRIVATE openuu_setup_payload)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/setup.ico
    COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/tools/make_setup_icon.py
            ${PROJECT_SOURCE_DIR}/assets/app.ico ${CMAKE_CURRENT_BINARY_DIR}/setup.ico
    DEPENDS ${PROJECT_SOURCE_DIR}/assets/app.ico ${PROJECT_SOURCE_DIR}/tools/make_setup_icon.py
    VERBATIM)
set_source_files_properties(setup.rc PROPERTIES OBJECT_DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/setup.ico)

add_executable(openuu_setup WIN32
    setup_desktop_launch.cpp
    setup_file_locks.cpp
    setup_main.cpp
    setup_engine.cpp
    setup_common.cpp
    setup_log.cpp
    setup_options.cpp
    setup_process.cpp
    setup_registry.cpp
    setup_service.cpp
    setup_shortcut.cpp
    setup_transaction.cpp
    setup_strings.cpp
    setup_ui.cpp
    setup_uninstall.cpp
    setup.rc
    setup.manifest
    ${CMAKE_CURRENT_BINARY_DIR}/setup.ico)
target_include_directories(openuu_setup PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(openuu_setup PRIVATE
    openuu_setup_payload
    shell32 ole32 oleaut32 uuid advapi32 user32 gdi32 comctl32
    d2d1 dwrite windowscodecs dwmapi Rstrtmgr)
target_compile_definitions(openuu_setup PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_options(openuu_setup PRIVATE /MANIFESTUAC:level='asInvoker')

foreach(setup_target openuu_lzma_dec openuu_setup_payload openuu_setup_p0 openuu_setup)
    target_compile_options(${setup_target} PRIVATE $<$<CONFIG:Release>:/Gy /Gw>)
endforeach()
foreach(setup_target openuu_setup_payload openuu_setup_p0 openuu_setup)
    target_compile_options(${setup_target} PRIVATE /W4)
endforeach()
foreach(setup_target openuu_setup_p0 openuu_setup)
    set_target_properties(${setup_target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
    target_link_options(${setup_target} PRIVATE $<$<CONFIG:Release>:/OPT:REF /OPT:ICF>)
endforeach()
