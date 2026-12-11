cmake_minimum_required(VERSION 3.16)
project(Lab4 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(logger main.cpp serial.cpp storage.cpp)
add_executable(simulator simulator.cpp serial.cpp)

if(WIN32 AND MINGW)
    target_link_options(logger PRIVATE -static)
    target_link_options(simulator PRIVATE -static)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(logger PRIVATE -Wall -Wextra)
    target_compile_options(simulator PRIVATE -Wall -Wextra)
endif()
