cmake_minimum_required(VERSION 3.22)
project(kicad2eda VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(MSVC)
    add_compile_options(/utf-8)
endif()

add_library(miniz STATIC
    third_party/miniz/miniz.c third_party/miniz/miniz_tdef.c
    third_party/miniz/miniz_tinfl.c third_party/miniz/miniz_zip.c)
target_include_directories(miniz SYSTEM PUBLIC third_party/miniz)
target_compile_definitions(miniz PUBLIC MINIZ_NO_STDIO MINIZ_NO_ZLIB_COMPATIBLE_NAMES)

add_library(clipper2 STATIC
    third_party/clipper2/src/clipper.engine.cpp
    third_party/clipper2/src/clipper.offset.cpp
    third_party/clipper2/src/clipper.rectclip.cpp
    third_party/clipper2/src/clipper.triangulation.cpp)
target_include_directories(clipper2 SYSTEM PUBLIC third_party/clipper2/include)

add_library(converter STATIC src/sexpr.cpp src/geometry.cpp src/font.cpp
    src/converter.cpp src/project.cpp)
target_include_directories(converter PUBLIC src PRIVATE resources)
target_include_directories(converter SYSTEM PUBLIC third_party/json)
target_link_libraries(converter PUBLIC miniz PRIVATE clipper2)
if(MSVC)
    target_compile_options(converter PRIVATE /W4)
endif()

add_executable(kicad2eda src/main.cpp src/eda.cpp)
target_link_libraries(kicad2eda PRIVATE converter)
if(WIN32)
    target_compile_definitions(kicad2eda PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(kicad2eda PRIVATE shell32)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(kicad2eda_tests tests/tests.cpp)
    target_link_libraries(kicad2eda_tests PRIVATE converter)
    add_test(NAME kicad2eda.unit COMMAND kicad2eda_tests)
    add_test(NAME kicad2eda.help COMMAND kicad2eda --help)
endif()
