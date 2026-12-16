cmake_minimum_required(VERSION 3.20)
project(PJPScreenCapture CXX)
set(CMAKE_CXX_STANDARD 17)

# CRT statis: DLL jalan di PC mana pun tanpa install Visual C++ Redistributable
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# SDK FFGL di-clone ke folder ./ffgl (dilakukan otomatis oleh GitHub Actions)
set(FFGL_ROOT "${CMAKE_SOURCE_DIR}/ffgl" CACHE PATH "Lokasi resolume/ffgl")

# SDK FFGL butuh GLEW (<GL/glew.h>), di-install lewat vcpkg oleh workflow
find_package(GLEW REQUIRED)

# FFGLSDK.cpp = satu file yang meng-include seluruh source SDK (sama seperti build resmi Resolume)
add_library(PJPScreenCapture SHARED
  src/ScreenCapture.cpp src/ScreenCapture.h
  ${FFGL_ROOT}/source/lib/FFGLSDK.cpp)

target_include_directories(PJPScreenCapture PRIVATE ${FFGL_ROOT}/source/lib)

target_compile_definitions(PJPScreenCapture PRIVATE
  NOMINMAX _CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN GLEW_STATIC)

target_link_libraries(PJPScreenCapture PRIVATE GLEW::GLEW opengl32 d3d11 dxgi dwmapi gdi32 user32)
