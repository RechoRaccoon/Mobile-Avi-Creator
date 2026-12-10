cmake_minimum_required(VERSION 3.22.1)
project(avicore C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CORE ${CMAKE_CURRENT_SOURCE_DIR}/../../../../../core)

add_library(avicore SHARED
    jni.cpp
    select_jni.cpp
    paint_jni.cpp
    ${CORE}/paint.cpp
    ${CORE}/camera.cpp
    ${CORE}/renderer_gles.cpp
    ${CORE}/fbx_import.cpp
    ${CORE}/blend_import.cpp
    ${CORE}/unitypackage_import.cpp
    ${CORE}/mavi_import.cpp
    ${CORE}/png.cpp
    ${CORE}/scene_build.cpp
    ${CORE}/decompress.cpp
    ${CORE}/third_party/zstddeclib.c
    ${CORE}/selection.cpp
    ${CORE}/pick.cpp
    ${CORE}/select_tool.cpp
    ${CORE}/selection_overlay_gles.cpp
    ${CORE}/third_party/ufbx.c
    ${CORE}/mesh.cpp
    ${CORE}/builder.cpp
    ${CORE}/builder_gles.cpp
    builder_jni.cpp)
target_include_directories(avicore PRIVATE ${CORE})
set_source_files_properties(${CORE}/third_party/ufbx.c ${CORE}/third_party/zstddeclib.c PROPERTIES COMPILE_OPTIONS "-w")
target_compile_options(avicore PRIVATE -O2 -fvisibility=hidden -ffunction-sections -fdata-sections)
target_link_options(avicore PRIVATE -Wl,--gc-sections -Wl,-s)
target_link_libraries(avicore GLESv3 EGL z)
