cmake_minimum_required(VERSION 3.18)
project(itachi-hal-tests CXX C)
set(CMAKE_CXX_STANDARD 17)

include_directories(../include ../tweetnacl ..)

add_library(tweetnacl_host STATIC ../tweetnacl/tweetnacl.c)

# State engine test (pure logic, no binder)
add_executable(test_state_engine test_state_engine.cpp)
target_compile_definitions(test_state_engine PRIVATE UNIT_TEST)

# Author gate test (requires tweetnacl)
add_executable(test_author_gate test_author_gate.cpp)
target_link_libraries(test_author_gate tweetnacl_host)
