cmake_minimum_required(VERSION 3.13)
project(benchkit-lyra CXX)

# Build natively on the Lyra, with the Luckfox SDK / Yocto toolchain, or with
# build.ps1 / build.sh (zig c++, fully static armv7 binary, no SDK needed).
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(BENCHKIT_VERSION "2.0.0" CACHE STRING "version string")

file(GLOB SRC src/*.cpp src/core/*.cpp src/apps/*.cpp)
add_executable(benchkit ${SRC})
target_compile_definitions(benchkit PRIVATE BENCHKIT_VERSION="${BENCHKIT_VERSION}")
target_compile_options(benchkit PRIVATE -Wall -O2)
find_package(Threads REQUIRED)
target_link_libraries(benchkit PRIVATE Threads::Threads)
install(TARGETS benchkit DESTINATION bin)
