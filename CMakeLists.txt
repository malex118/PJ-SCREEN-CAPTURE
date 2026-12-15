cmake_minimum_required(VERSION 3.20)
project(PJPScreenCapture CXX)
set(CMAKE_CXX_STANDARD 17)

# SDK FFGL di-clone ke folder ./ffgl (dilakukan otomatis oleh GitHub Actions)
set(FFGL_ROOT "${CMAKE_SOURCE_DIR}/ffgl" CACHE PATH "Lokasi resolume/ffgl")

file(GLOB FFGL_SRC
  ${FFGL_ROOT}/source/lib/ffgl/*.cpp
  ${FFGL_ROOT}/source/lib/ffglex/*.cpp)

add_library(PJPScreenCapture SHARED
  src/ScreenCapture.cpp src/ScreenCapture.h ${FFGL_SRC})

target_include_directories(PJPScreenCapture PRIVATE
  ${FFGL_ROOT}/source/lib
  ${FFGL_ROOT}/source/lib/ffgl
  ${FFGL_ROOT}/source/lib/ffglex)

target_compile_definitions(PJPScreenCapture PRIVATE
  NOMINMAX _CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN)

target_link_libraries(PJPScreenCapture PRIVATE opengl32 d3d11 dxgi)
