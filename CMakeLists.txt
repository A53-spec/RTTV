cmake_minimum_required(VERSION 3.16)
project(RTTV CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Optimized build unless asked otherwise
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(glfw3 REQUIRED)
find_package(OpenGL REQUIRED)

include(FetchContent)
FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.93.1
    GIT_SHALLOW TRUE)
# Reads image files
FetchContent_Declare(stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG 21866938dc8288aec83f31bb02e655a0d3847cd7)
FetchContent_MakeAvailable(imgui stb)

# ImGui
add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp)
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui PUBLIC glfw OpenGL::GL ${CMAKE_DL_LIBS})

file(GLOB_RECURSE CORE_SOURCES CONFIGURE_DEPENDS src/*.cpp)
list(REMOVE_ITEM CORE_SOURCES ${PROJECT_SOURCE_DIR}/src/main.cpp)
add_library(core STATIC ${CORE_SOURCES})
target_include_directories(core PUBLIC inc)
target_include_directories(core SYSTEM PRIVATE ${stb_SOURCE_DIR})
target_link_libraries(core PUBLIC imgui)

add_executable(rttv src/main.cpp)
target_link_libraries(rttv PRIVATE core)

# One test program per .cpp file in test/
enable_testing()
add_custom_target(tests) # builds every test
file(GLOB_RECURSE TEST_SOURCES CONFIGURE_DEPENDS RELATIVE ${PROJECT_SOURCE_DIR}/test test/*.cpp)
foreach(test_file ${TEST_SOURCES})
    string(REGEX REPLACE "[/.]" "_" name "test/${test_file}")
    string(REGEX REPLACE "_cpp$" "" name ${name})
    add_executable(${name} test/${test_file})
    target_link_libraries(${name} PRIVATE core)
    add_test(NAME ${name} COMMAND ${name})
    add_dependencies(tests ${name})
endforeach()
