cmake_minimum_required(VERSION 3.22.1)
project(avicore CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CORE ${CMAKE_CURRENT_SOURCE_DIR}/../../../../../core)

add_library(avicore SHARED
    jni.cpp
    ${CORE}/camera.cpp
    ${CORE}/mesh.cpp
    ${CORE}/builder.cpp
    ${CORE}/renderer_gles.cpp)
target_include_directories(avicore PRIVATE ${CORE})
target_compile_options(avicore PRIVATE -O2 -fvisibility=hidden -ffunction-sections -fdata-sections)
target_link_options(avicore PRIVATE -Wl,--gc-sections -Wl,-s)
target_link_libraries(avicore GLESv3)
