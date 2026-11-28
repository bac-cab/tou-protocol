cmake_minimum_required(VERSION 3.18)
project(protocol LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS on)

find_package(Threads REQUIRED)
find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)

enable_testing()

# Component tests need no privileges or remote services.
add_executable(test_udp_socket test/unit/test_udp_socket.cpp src/udp_socket.cpp)
add_executable(test_packet test/unit/test_packet.cpp src/packet.cpp)
set(unit_tests test_udp_socket test_packet)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test/unit/test_packet_trace.cpp")
  add_executable(test_packet_trace test/unit/test_packet_trace.cpp)
  target_compile_definitions(test_packet_trace PRIVATE $<$<CONFIG:Debug>:TOU_DEBUG_TRACE>)
  list(APPEND unit_tests test_packet_trace)
endif()

set(workloads echo_client echo_server parallel_client_server)
foreach(target ${workloads})
  add_executable(${target} test/end-to-end/workloads/${target}.cpp src/connection.cpp src/packet.cpp src/udp_socket.cpp)
  target_compile_definitions(${target} PRIVATE $<$<CONFIG:Debug>:TOU_DEBUG_TRACE>)
  target_include_directories(${target} PRIVATE src)
  target_link_libraries(${target} PRIVATE Threads::Threads)
endforeach()

foreach(target ${unit_tests})
  target_include_directories(${target} PRIVATE src)
  target_link_libraries(${target} PRIVATE Threads::Threads)
  # Assertions must execute in Release too; some socket checks perform I/O.
  target_compile_options(${target} PRIVATE -UNDEBUG)
  add_test(NAME ${target} COMMAND ${target})
  set_tests_properties(${target} PROPERTIES LABELS unit TIMEOUT 15)
endforeach()

set(workload_pytest ${CMAKE_COMMAND} -E env PYTHONDONTWRITEBYTECODE=1
  ${Python3_EXECUTABLE} -m pytest -q -p no:cacheprovider
  ${CMAKE_CURRENT_SOURCE_DIR}/test/end-to-end/test_workloads.py)
add_custom_target(test_workloads.py
  COMMAND ${workload_pytest}
  DEPENDS ${workloads}
  WORKING_DIRECTORY $<TARGET_FILE_DIR:echo_client>
  USES_TERMINAL VERBATIM)

add_test(NAME test_workloads.py COMMAND ${workload_pytest} -k test_loopback)
set_tests_properties(test_workloads.py PROPERTIES LABELS integration TIMEOUT 50
  RESOURCE_LOCK echo_ports WORKING_DIRECTORY $<TARGET_FILE_DIR:echo_client>)
