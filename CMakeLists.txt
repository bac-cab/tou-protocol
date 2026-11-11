cmake_minimum_required(VERSION 3.18)
project(protocol LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS on)

# Asio and Boost.System are header-only in modern Boost releases.
find_path(BOOST_INCLUDE_DIR boost/asio.hpp REQUIRED)
find_package(Threads REQUIRED)

enable_testing()
add_executable(test_echo src/test_echo.cpp)
add_executable(test_tcp_connection test/test_tcp_connection.cpp)
add_executable(test_udp_socket test/test_udp_socket.cpp src/udp_socket.cpp)
foreach(target test_echo test_tcp_connection test_udp_socket)
  target_include_directories(${target} PRIVATE src)
  target_include_directories(${target} SYSTEM PRIVATE ${BOOST_INCLUDE_DIR})
  target_link_libraries(${target} PRIVATE Threads::Threads)
  add_test(NAME ${target} COMMAND ${target})
  set_tests_properties(${target} PROPERTIES TIMEOUT 15)
endforeach()
