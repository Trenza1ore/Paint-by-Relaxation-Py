cmake_minimum_required(VERSION 3.18)
project(paint_by_relaxation VERSION 1.1.0 LANGUAGES CXX)

option(PBR_BUILD_PYTHON "Build the optional pybind11 module" OFF)
option(PBR_BUILD_CLI "Build the PPM command line program" ON)
include(CTest)

add_library(paint_by_relaxation STATIC
    src/image.cpp src/geometry.cpp src/paint.cpp src/search.cpp src/render.cpp src/flow.cpp)
add_library(pbr::paint_by_relaxation ALIAS paint_by_relaxation)
target_compile_features(paint_by_relaxation PUBLIC cxx_std_17)
set_target_properties(paint_by_relaxation PROPERTIES
    POSITION_INDEPENDENT_CODE ON CXX_EXTENSIONS OFF)
target_include_directories(paint_by_relaxation PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)

if(PBR_BUILD_CLI)
    add_executable(relax src/main.cpp)
    target_link_libraries(relax PRIVATE paint_by_relaxation)
    install(TARGETS relax RUNTIME DESTINATION bin)
endif()

if(PBR_BUILD_PYTHON)
    find_package(Python 3.9 REQUIRED COMPONENTS Interpreter Development.Module)
    if(NOT pybind11_DIR)
        execute_process(COMMAND "${Python_EXECUTABLE}" -m pybind11 --cmakedir
            OUTPUT_VARIABLE pybind11_hint OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    endif()
    find_package(pybind11 CONFIG REQUIRED HINTS "${pybind11_hint}")
    pybind11_add_module(pbr_python MODULE NO_EXTRAS python/bindings.cpp)
    set_target_properties(pbr_python PROPERTIES OUTPUT_NAME paint_by_relaxation)
    target_link_libraries(pbr_python PRIVATE paint_by_relaxation)
endif()

if(BUILD_TESTING)
    add_executable(pbr_tests tests/test.cpp)
    target_include_directories(pbr_tests PRIVATE src)
    target_link_libraries(pbr_tests PRIVATE paint_by_relaxation)
    add_test(NAME core COMMAND pbr_tests)
    if(PBR_BUILD_PYTHON)
        add_test(NAME python COMMAND "${CMAKE_COMMAND}" -E env
            "PYTHONPATH=$<TARGET_FILE_DIR:pbr_python>"
            "${Python_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_python.py")
    endif()
endif()

install(TARGETS paint_by_relaxation ARCHIVE DESTINATION lib)
install(DIRECTORY include/ DESTINATION include)
