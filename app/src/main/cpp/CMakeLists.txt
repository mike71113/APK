cmake_minimum_required(VERSION 3.22.1)
project(glassbound_quest LANGUAGES C CXX)

set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_API_LAYERS OFF CACHE BOOL "" FORCE)
set(BUILD_LOADER ON CACHE BOOL "" FORCE)
set(BUILD_ALL_EXTENSIONS OFF CACHE BOOL "" FORCE)
set(BUILD_CONFORMANCE_TESTS OFF CACHE BOOL "" FORCE)
if(NOT ANDROID_NDK)
    set(ANDROID_NDK "${CMAKE_ANDROID_NDK}")
endif()

include(FetchContent)
FetchContent_Declare(
    openxr_sdk
    GIT_REPOSITORY https://github.com/KhronosGroup/OpenXR-SDK-Source.git
    GIT_TAG release-1.1.65
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(openxr_sdk)

add_library(
    glassbound SHARED
    main.cpp
    $<TARGET_OBJECTS:android_native_app_glue>
)
target_compile_features(glassbound PRIVATE cxx_std_17)
target_compile_definitions(
    glassbound PRIVATE XR_USE_PLATFORM_ANDROID XR_USE_GRAPHICS_API_OPENGL_ES
)
target_include_directories(
    glassbound PRIVATE "${ANDROID_NATIVE_APP_GLUE}"
)
target_link_libraries(
    glassbound PRIVATE
    OpenXR::openxr_loader
    android
    log
    EGL
    GLESv3
)
