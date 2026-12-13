cmake_minimum_required(VERSION 3.25)
project(fractal_viewer VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(FetchContent)

# ---- Third-party dependencies (pinned archives, verified by hash) -------------
set(GLFW_BUILD_DOCS     OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL        OFF CACHE BOOL "" FORCE)

FetchContent_Declare(glfw
  URL https://github.com/glfw/glfw/releases/download/3.5.1/glfw-3.5.1.zip
  URL_HASH SHA256=ea79bc5feffc254c87291980c2d0bce9acebb68c4983b79f961dcd2cb8a611a0)
FetchContent_Declare(imgui
  URL https://github.com/ocornut/imgui/archive/refs/tags/v1.93.1.tar.gz
  URL_HASH SHA256=ab054563b427b32d3096a1bd975813d355aaabecfeb537f13cfda9d1dedfe2af)
FetchContent_Declare(glad
  URL https://github.com/Dav1dde/glad/archive/refs/tags/v2.0.8.tar.gz
  URL_HASH SHA256=44f06f9195427c7017f5028d0894f57eb216b0a8f7c4eda7ce883732aeb2d0fc
  SOURCE_SUBDIR cmake)
FetchContent_Declare(stb
  URL https://github.com/nothings/stb/archive/21866938dc8288aec83f31bb02e655a0d3847cd7.tar.gz
  URL_HASH SHA256=53acae7521c3456309e5ca44a738819040e2c458b1a8e808d2950abbea5e146c)

FetchContent_MakeAvailable(glfw imgui glad stb)

glad_add_library(glad_gl STATIC REPRODUCIBLE API gl:core=4.6)

add_library(imgui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp)
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui PUBLIC glfw)

add_library(stb INTERFACE)
target_include_directories(stb SYSTEM INTERFACE ${stb_SOURCE_DIR})

# ---- Embedded shaders ---------------------------------------------------------
set(FV_SHADER_DIR ${CMAKE_CURRENT_SOURCE_DIR}/shaders)
file(GLOB_RECURSE FV_SHADER_FILES CONFIGURE_DEPENDS
  ${FV_SHADER_DIR}/*.glsl ${FV_SHADER_DIR}/*.comp ${FV_SHADER_DIR}/*.vert ${FV_SHADER_DIR}/*.frag)
set(FV_SHADER_CPP ${CMAKE_CURRENT_BINARY_DIR}/generated/EmbeddedShaders.cpp)
add_custom_command(
  OUTPUT ${FV_SHADER_CPP}
  COMMAND ${CMAKE_COMMAND} -DROOT=${FV_SHADER_DIR} -DOUT=${FV_SHADER_CPP}
          -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedShaders.cmake
  DEPENDS ${FV_SHADER_FILES} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedShaders.cmake
  COMMENT "Embedding shaders"
  VERBATIM)

# ---- Application --------------------------------------------------------------
add_executable(fractal-viewer
  src/main.cpp
  src/app/App.cpp
  src/cpu/CpuRenderer.cpp
  src/cpu/MandelbrotKernels.cpp
  src/cpu/ThreadPool.cpp
  src/fractals/Fractals.cpp
  src/perturb/BigFixed.cpp
  src/perturb/Perturbation.cpp
  src/render/EmbeddedShaders.cpp
  src/render/GlUtil.cpp
  src/render/GpuRenderer.cpp
  src/render/Palette.cpp
  ${FV_SHADER_CPP})

target_include_directories(fractal-viewer PRIVATE src)
target_link_libraries(fractal-viewer PRIVATE glad_gl glfw imgui stb)
target_compile_options(fractal-viewer PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_compile_definitions(fractal-viewer PRIVATE GLFW_INCLUDE_NONE)

if(WIN32)
  # Release builds are GUI-subsystem (no console window); debug keeps a console.
  set_target_properties(fractal-viewer PROPERTIES WIN32_EXECUTABLE $<CONFIG:Release>)
  if(MINGW)
    # Self-contained .exe: link libc++, libunwind and winpthreads statically.
    target_link_options(fractal-viewer PRIVATE -static)
  endif()
endif()
