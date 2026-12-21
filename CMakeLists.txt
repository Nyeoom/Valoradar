cmake_minimum_required(VERSION 3.20)
project(SoundRadar VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")

add_executable(SoundRadar WIN32
    src/main.cpp
    src/audio.cpp
    src/dsp.cpp
    src/config.cpp
    src/json.cpp
    src/radar.cpp
    src/overlay.cpp
    src/ui.cpp
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_win32.cpp
    ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp
)

target_include_directories(SoundRadar PRIVATE
    src
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends
)

target_compile_definitions(SoundRadar PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _WIN32_WINNT=0x0A00
)

target_link_libraries(SoundRadar PRIVATE
    d3d11
    dxgi
    d3dcompiler
    dwmapi
    gdiplus
    ksguid
    ole32
    uuid
    shell32
)

if(MINGW)
    target_link_options(SoundRadar PRIVATE -static -static-libgcc -static-libstdc++)
endif()

if(MSVC)
    target_compile_options(SoundRadar PRIVATE /W4 /permissive-)
else()
    target_compile_options(SoundRadar PRIVATE -Wall -Wextra)
endif()
