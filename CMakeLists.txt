cmake_minimum_required(VERSION 3.16)
project(SocketClipboard LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(clipboard_protocol cpp/protocol.cpp)
target_include_directories(clipboard_protocol PUBLIC cpp)

if(WIN32)
    add_executable(SocketClipboard cpp/main.cpp)
    target_link_libraries(SocketClipboard PRIVATE clipboard_protocol ws2_32)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(protocol_tests tests/protocol_tests.cpp)
    target_link_libraries(protocol_tests PRIVATE clipboard_protocol)
    add_test(NAME protocol_tests COMMAND protocol_tests)
endif()
