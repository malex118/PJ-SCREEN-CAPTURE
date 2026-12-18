cmake_minimum_required(VERSION 3.20)
project(PJPScreenCapture CXX)
set(CMAKE_CXX_STANDARD 17)

# Runtime statis: DLL tidak butuh Visual C++ Redistributable di PC target
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

set(FFGL_ROOT "${CMAKE_SOURCE_DIR}/ffgl" CACHE PATH "Lokasi resolume/ffgl")

# SDK FFGL butuh GLEW (GL/glew.h). Diinstall via vcpkg (triplet x64-windows-static)
find_package(GLEW REQUIRED)

file(GLOB FFGL_SRC
  ${FFGL_ROOT}/source/lib/ffgl/*.cpp
  ${FFGL_ROOT}/source/lib/ffglex/*.cpp)
# kalau SDK punya file .def (daftar export plugMain), ikut di-link
file(GLOB FFGL_DEF ${FFGL_ROOT}/source/lib/ffgl/*.def)

add_library(PJPScreenCapture SHARED
  src/ScreenCapture.cpp src/ScreenCapture.h ${FFGL_SRC} ${FFGL_DEF})

target_include_directories(PJPScreenCapture PRIVATE
  ${FFGL_ROOT}/source/lib
  ${FFGL_ROOT}/source/lib/ffgl
  ${FFGL_ROOT}/source/lib/ffglex)

target_compile_definitions(PJPScreenCapture PRIVATE
  NOMINMAX _CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN GLEW_STATIC)

target_link_libraries(PJPScreenCapture PRIVATE GLEW::GLEW opengl32 d3d11 dxgi)
