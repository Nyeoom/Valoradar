cmake_minimum_required(VERSION 3.20)
project(Valoradar VERSION 1.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")

add_executable(Valoradar WIN32
    src/main.cpp
    src/audio.cpp
    src/classifier.cpp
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

target_include_directories(Valoradar PRIVATE
    src
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends
)

target_compile_definitions(Valoradar PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _WIN32_WINNT=0x0A00
)

target_link_libraries(Valoradar PRIVATE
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
    target_link_options(Valoradar PRIVATE -static -static-libgcc -static-libstdc++)
endif()

if(MSVC)
    target_compile_options(Valoradar PRIVATE /W4 /permissive-)
else()
    target_compile_options(Valoradar PRIVATE -Wall -Wextra)
endif()

# Headless regression tests for the classifier, origin anchoring, anti-flash
# trigger and config round-trip. Built by default; run `ValoradarTests.exe`.
add_executable(ValoradarTests
    tests/tests.cpp
    src/audio.cpp
    src/classifier.cpp
    src/dsp.cpp
    src/config.cpp
    src/json.cpp
)
target_include_directories(ValoradarTests PRIVATE src)
target_compile_definitions(ValoradarTests PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _WIN32_WINNT=0x0A00
)
target_link_libraries(ValoradarTests PRIVATE ksguid ole32 uuid)
if(MINGW)
    target_link_options(ValoradarTests PRIVATE -static -static-libgcc -static-libstdc++)
endif()
if(MSVC)
    target_compile_options(ValoradarTests PRIVATE /W4 /permissive-)
else()
    target_compile_options(ValoradarTests PRIVATE -Wall -Wextra)
endif()
