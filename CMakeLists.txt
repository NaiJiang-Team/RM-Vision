cmake_minimum_required(VERSION 3.16)
project(robomaster_vision_panel LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

find_package(OpenCV REQUIRED COMPONENTS core imgproc imgcodecs videoio highgui)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra -Wno-unused-parameter)
endif()

add_library(panel STATIC src/panel.cpp)
target_include_directories(panel PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include ${OpenCV_INCLUDE_DIRS})
target_link_libraries(panel PUBLIC ${OpenCV_LIBS})

add_executable(vision_test src/main.cpp)
target_link_libraries(vision_test PRIVATE panel)

add_executable(calibrate_glyph src/calibrate_glyph.cpp)
target_link_libraries(calibrate_glyph PRIVATE panel)

# 自测 + 回归（取代 tools/selftest.py、tools/regress.py）
add_executable(vision_selftest src/selftest.cpp)
target_link_libraries(vision_selftest PRIVATE panel)

if(OpenCV_VERSION VERSION_LESS 4.0)
  message(FATAL_ERROR "需要 OpenCV 4.x，当前 ${OpenCV_VERSION}")
endif()

message(STATUS "OpenCV ${OpenCV_VERSION} 已找到")
