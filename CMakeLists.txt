cmake_minimum_required(VERSION 3.16)
project(LeasingCalculatorAPI VERSION 1.0.0 LANGUAGES CXX)

if(POLICY CMP0167)
    cmake_policy(SET CMP0167 NEW)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Boost 1.75 REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(SQLite3 REQUIRED)
find_package(Python3 COMPONENTS Interpreter)

add_executable(leasing_api
    src/main.cpp
    src/database.cpp
)

target_include_directories(leasing_api PRIVATE include ${Boost_INCLUDE_DIRS})
target_compile_definitions(leasing_api PRIVATE BOOST_ERROR_CODE_HEADER_ONLY BOOST_JSON_NO_LIB)
target_link_libraries(leasing_api PRIVATE OpenSSL::Crypto SQLite::SQLite3)

if(MSVC)
    target_compile_options(leasing_api PRIVATE /W4 /permissive-)
else()
    target_compile_options(leasing_api PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(Python3_Interpreter_FOUND)
    enable_testing()
    add_test(NAME api_integration_tests
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tests/test_api.py $<TARGET_FILE:leasing_api>)
    set_tests_properties(api_integration_tests PROPERTIES TIMEOUT 90)
endif()
