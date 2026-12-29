cmake_minimum_required(VERSION 3.16)
project(RTTV CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON) # lets VS Code find the include paths

find_package(glfw3 REQUIRED)
find_package(OpenGL REQUIRED)

# Download Dear ImGui into build/ (it has no CMakeLists.txt, so we compile its sources ourselves)
include(FetchContent)
FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.93.1
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(imgui)

add_executable(rttv
    src/main.cpp
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp)

target_include_directories(rttv PRIVATE ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(rttv PRIVATE glfw OpenGL::GL ${CMAKE_DL_LIBS})
