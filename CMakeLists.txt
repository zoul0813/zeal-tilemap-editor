cmake_minimum_required(VERSION 3.19)
set(ZOS_TOOLCHAIN sdcc)
include($ENV{ZOS_PATH}/cmake/zos_init.cmake)
project(ztme C)
find_program(GNU_OBJCOPY NAMES objcopy REQUIRED)
set(CMAKE_OBJCOPY ${GNU_OBJCOPY})
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/bin)
zos_use(zvb)
find_package(ZVB_SDK REQUIRED)
option(ZTME_PREVIEW "Build the lab feasibility preview instead of the editor" OFF)
if(ZTME_PREVIEW)
    add_executable(ztme src/screen.c src/preview.c)
else()
    add_executable(ztme src/screen.c src/main.c src/map.c src/paths.c src/files.c)
endif()
target_compile_options(ztme PRIVATE --opt-code-speed)
set_source_files_properties(src/map.c src/paths.c src/files.c src/screen.c
    PROPERTIES COMPILE_OPTIONS "--opt-code-size;--max-allocs-per-node;12000")
target_link_libraries(ztme PRIVATE zvb_gfx)
add_subdirectory(zui)
add_dependencies(ztme zeal_ui zeal_ui_suite)
target_include_directories(ztme PRIVATE zui/include)
target_link_libraries(ztme PRIVATE "-k ${CMAKE_CURRENT_BINARY_DIR}/zui" "-l zeal_ui.lib" "-l zeal_ui_suite.lib")
set_property(TARGET ztme APPEND PROPERTY LINK_DEPENDS
    "${CMAKE_CURRENT_BINARY_DIR}/zui/zeal_ui.lib"
    "${CMAKE_CURRENT_BINARY_DIR}/zui/zeal_ui_suite.lib")
zos_add_outputs(ztme)
# The screen module must run in page 1 while it temporarily maps page 2.
add_custom_command(TARGET ztme POST_BUILD
    COMMAND ${CMAKE_COMMAND} -DMAP=${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/ztme.map
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/check-screen-map.cmake
    VERBATIM)
