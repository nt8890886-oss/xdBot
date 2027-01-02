cmake_minimum_required(VERSION 3.21)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)

project(xdBot2 VERSION 1.0.0)

file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS src/*.cpp)
add_library(${PROJECT_NAME} SHARED ${SOURCES})

# Bộ ghi video native cho iOS
if (IOS OR CMAKE_SYSTEM_NAME STREQUAL "iOS")
    enable_language(OBJCXX)
    set(IOS_RECORDER ${CMAKE_CURRENT_SOURCE_DIR}/src/renderer/ios/ios_recorder.mm)
    target_sources(${PROJECT_NAME} PRIVATE ${IOS_RECORDER})
    set_source_files_properties(${IOS_RECORDER} PROPERTIES
        COMPILE_FLAGS "-fobjc-arc -std=c++20"
        SKIP_PRECOMPILE_HEADERS ON)
    target_link_libraries(${PROJECT_NAME}
        "-framework OpenGLES" "-framework Accelerate" "-framework AVFoundation" "-framework CoreMedia" "-framework CoreVideo" "-framework Foundation")
endif()
# hiện toàn bộ lỗi trong một lần build
target_compile_options(${PROJECT_NAME} PRIVATE -ferror-limit=0)

if (NOT DEFINED ENV{GEODE_SDK})
    message(FATAL_ERROR "Unable to find Geode SDK! Please define GEODE_SDK environment variable to point to Geode")
else()
    message(STATUS "Found Geode: $ENV{GEODE_SDK}")
endif()

add_subdirectory($ENV{GEODE_SDK} ${CMAKE_CURRENT_BINARY_DIR}/geode)

setup_geode_mod(${PROJECT_NAME})
