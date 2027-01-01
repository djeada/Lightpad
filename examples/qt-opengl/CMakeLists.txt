cmake_minimum_required(VERSION 3.16)
project(PaperBoat LANGUAGES CXX)

find_package(Qt6 REQUIRED COMPONENTS Gui OpenGL)
qt_add_executable(PaperBoat main.cpp scene.h)
target_link_libraries(PaperBoat PRIVATE Qt6::Gui Qt6::OpenGL)
target_compile_features(PaperBoat PRIVATE cxx_std_17)
