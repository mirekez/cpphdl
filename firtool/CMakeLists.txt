# These tools use LLVM Support, but do not need MLIR or CIRCT.
set(CMAKE_CXX_LINK_FLAGS "")
set(support LLVMSupport)
if(TARGET LLVM)
  set(support LLVM)
endif()
find_package(Threads REQUIRED)
add_executable(cpphdl-graph-partitions GraphPartitions.cpp)
target_link_libraries(cpphdl-graph-partitions PRIVATE ${support} Threads::Threads)
set_target_properties(cpphdl-graph-partitions PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

if(CPPHDL_BUILD_TESTS AND BUILD_TESTING)
  add_executable(firtool_partition_checks tests/PartitionChecks.cpp)
  target_link_libraries(firtool_partition_checks PRIVATE ${support})
  add_dependencies(firtool_partition_checks cpphdl-graph-partitions ${CPPHDL_TEST_TARGET})
  add_test(NAME cpp_graph_firtool_partitions COMMAND firtool_partition_checks
    "$<TARGET_FILE:cpphdl-graph-partitions>" "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" 1)
  add_test(NAME cpp_graph_firtool_partition_threads COMMAND firtool_partition_checks
    "$<TARGET_FILE:cpphdl-graph-partitions>" "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" 3)
  set_tests_properties(cpp_graph_firtool_partitions cpp_graph_firtool_partition_threads
    PROPERTIES TIMEOUT 240 LABELS "firtool;rtl")
endif()
cpphdl_strip_test_executable_properties()

if(CPPHDL_MAKE_FIRTOOL)
  if(NOT BUILD_TESTING)
    message(FATAL_ERROR "CPPHDL_MAKE_FIRTOOL requires BUILD_TESTING=ON")
  endif()
  add_subdirectory(tests)
endif()
