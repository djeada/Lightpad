# A sample AI extension for Lightpad: one read-only tool and one model server.
#
#   cmake -S examples/ai-extension -B build-example
#   cmake --build build-example
#
# Copy the library into a plugin folder afterwards; see docs/AI_EXTENSIONS.md.
cmake_minimum_required(VERSION 3.16)
project(lightpad_sample_ai_extension CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 REQUIRED COMPONENTS Core)

add_library(sampleaiextension MODULE sampleaiextension.cpp)
# Only a header is needed from Lightpad, nothing is linked.
target_include_directories(sampleaiextension PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../App/ai")
target_link_libraries(sampleaiextension PRIVATE Qt6::Core)
