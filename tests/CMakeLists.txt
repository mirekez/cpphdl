cmake_minimum_required(VERSION 3.15)
project(tests LANGUAGES CXX)
add_executable(wide_cat_arithmetic datatypes/WideCatArithmetic.cpp)
target_include_directories(wide_cat_arithmetic PRIVATE "${CMAKE_SOURCE_DIR}/include")
target_compile_features(wide_cat_arithmetic PRIVATE cxx_std_17)
add_test(NAME wide_cat_arithmetic COMMAND wide_cat_arithmetic)
add_executable(cpp_graph_environment graph/CppGraphEnvironmentChecks.cc)
target_include_directories(cpp_graph_environment PRIVATE "${CMAKE_SOURCE_DIR}")
target_compile_features(cpp_graph_environment PRIVATE cxx_std_23)
add_test(NAME cpp_graph_environment COMMAND cpp_graph_environment)
set_tests_properties(cpp_graph_environment PROPERTIES TIMEOUT 120)
add_test(NAME cpp_graph_clocked_boundary_rejected COMMAND "${CMAKE_COMMAND}"
    "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
    "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/clocked-boundary"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/graph/ClockedBoundary.cmake")
set_tests_properties(cpp_graph_clocked_boundary_rejected PROPERTIES TIMEOUT 60 LABELS "hls;expected-rejection")
add_test(NAME optimizer_generated_helper COMMAND bash
    "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/GeneratedHelperTest.sh"
    "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "${CMAKE_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/optimizer" "${CPPHDL_TEST_CXX}")
set_tests_properties(optimizer_generated_helper PROPERTIES TIMEOUT 120)

add_test(NAME optimizer_template_helper COMMAND bash
    "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/TemplateHelperTest.sh"
    "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "${CMAKE_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/optimizer" "${CPPHDL_TEST_CXX}")
add_test(NAME optimizer_indexed_proof COMMAND bash
    "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/IndexedProofTest.sh"
    "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "${CMAKE_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/optimizer" "${CPPHDL_TEST_CXX}")
find_package(Threads REQUIRED)
add_executable(cpp_graph_native_affinity graph/NativeAffinity.cc)
target_include_directories(cpp_graph_native_affinity PRIVATE "${CMAKE_SOURCE_DIR}/include")
target_compile_features(cpp_graph_native_affinity PRIVATE cxx_std_23)
target_link_libraries(cpp_graph_native_affinity PRIVATE Threads::Threads)
add_test(NAME cpp_graph_native_affinity COMMAND cpp_graph_native_affinity)
set_tests_properties(cpp_graph_native_affinity PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77)
add_executable(cpp_graph_native_dispatch_profile graph/NativeDispatchProfile.cc)
target_include_directories(cpp_graph_native_dispatch_profile PRIVATE "${CMAKE_SOURCE_DIR}/include")
target_compile_features(cpp_graph_native_dispatch_profile PRIVATE cxx_std_23)
target_link_libraries(cpp_graph_native_dispatch_profile PRIVATE Threads::Threads)
add_test(NAME cpp_graph_native_dispatch_profile COMMAND cpp_graph_native_dispatch_profile)
set_tests_properties(cpp_graph_native_dispatch_profile PROPERTIES TIMEOUT 120)
add_test(NAME cpp_graph_native_quiet_probes COMMAND bash
    "${CMAKE_CURRENT_SOURCE_DIR}/graph/NativeQuietProbesChecks.sh" "${CPPHDL_TEST_CXX}")
set_tests_properties(cpp_graph_native_quiet_probes PROPERTIES TIMEOUT 900)
add_test(NAME cpp_graph_native_settle_tasks COMMAND bash
    "${CMAKE_CURRENT_SOURCE_DIR}/graph/NativeSettleTasksChecks.sh" "${CPPHDL_TEST_CXX}")
set_tests_properties(cpp_graph_native_settle_tasks PROPERTIES TIMEOUT 600)
add_executable(cpp_graph_native_pending_events graph/NativePendingEvents.cc)
target_include_directories(cpp_graph_native_pending_events PRIVATE "${CMAKE_SOURCE_DIR}/include")
target_compile_features(cpp_graph_native_pending_events PRIVATE cxx_std_23)
target_link_libraries(cpp_graph_native_pending_events PRIVATE Threads::Threads)
add_test(NAME cpp_graph_native_pending_events COMMAND cpp_graph_native_pending_events)
set_tests_properties(cpp_graph_native_pending_events PROPERTIES TIMEOUT 60)
add_executable(cpp_graph_native_thread_runtime graph/NativeThreadRuntime.cc)
target_include_directories(cpp_graph_native_thread_runtime PRIVATE "${CMAKE_SOURCE_DIR}/include")
target_compile_features(cpp_graph_native_thread_runtime PRIVATE cxx_std_23)
target_link_libraries(cpp_graph_native_thread_runtime PRIVATE Threads::Threads)
add_executable(cpp_graph_native_thread_runtime_stall_fix graph/NativeThreadRuntime.cc)
target_include_directories(cpp_graph_native_thread_runtime_stall_fix PRIVATE "${CMAKE_SOURCE_DIR}/include")
target_compile_features(cpp_graph_native_thread_runtime_stall_fix PRIVATE cxx_std_23)
target_compile_definitions(cpp_graph_native_thread_runtime_stall_fix PRIVATE FIX_SYNCHRO_STALLING_LOCK)
target_link_libraries(cpp_graph_native_thread_runtime_stall_fix PRIVATE Threads::Threads)
add_executable(cpp_graph_native_notify_ordering graph/NativeNotifyOrdering.cc)
target_compile_features(cpp_graph_native_notify_ordering PRIVATE cxx_std_20)
target_link_libraries(cpp_graph_native_notify_ordering PRIVATE Threads::Threads)
add_test(NAME cpp_graph_native_notify_ordering COMMAND cpp_graph_native_notify_ordering)
set_tests_properties(cpp_graph_native_notify_ordering PROPERTIES TIMEOUT 120)
foreach(spins 0 64 1024)
    add_test(NAME cpp_graph_native_thread_runtime_${spins}
        COMMAND "${CMAKE_COMMAND}" -E env "CPPHDL_NATIVE_SPIN=${spins}"
            "$<TARGET_FILE:cpp_graph_native_thread_runtime>")
    set_tests_properties(cpp_graph_native_thread_runtime_${spins} PROPERTIES TIMEOUT 120)
    add_test(NAME cpp_graph_native_thread_runtime_stall_fix_${spins}
        COMMAND "${CMAKE_COMMAND}" -E env "CPPHDL_NATIVE_SPIN=${spins}"
            "$<TARGET_FILE:cpp_graph_native_thread_runtime_stall_fix>")
    set_tests_properties(cpp_graph_native_thread_runtime_stall_fix_${spins} PROPERTIES TIMEOUT 120)
endforeach()
foreach(workers 1 2 4 30)
    add_test(NAME cpp_graph_native_task_workers_${workers}
        COMMAND "${CMAKE_COMMAND}" -E env "CPPHDL_NATIVE_TASK_WORKERS=${workers}" "CPPHDL_NATIVE_SPIN=64"
            "$<TARGET_FILE:cpp_graph_native_thread_runtime>")
    set_tests_properties(cpp_graph_native_task_workers_${workers} PROPERTIES TIMEOUT 120)
endforeach()
foreach(workers invalid 0 -1 257)
    add_test(NAME cpp_graph_native_task_workers_invalid_${workers}
        COMMAND "${CMAKE_COMMAND}" -E env "CPPHDL_NATIVE_TASK_WORKERS=${workers}"
            "$<TARGET_FILE:cpp_graph_native_thread_runtime>" --invalid-setting)
    set_tests_properties(cpp_graph_native_task_workers_invalid_${workers} PROPERTIES TIMEOUT 10)
endforeach()
foreach(spins invalid -1 65537)
    add_test(NAME cpp_graph_native_thread_invalid_spin_${spins}
        COMMAND "${CMAKE_COMMAND}" -E env "CPPHDL_NATIVE_SPIN=${spins}"
            "$<TARGET_FILE:cpp_graph_native_thread_runtime>" --invalid-spin)
    set_tests_properties(cpp_graph_native_thread_invalid_spin_${spins} PROPERTIES TIMEOUT 10)
endforeach()
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME optimizer_test_compiler COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/CompilerChecks.py"
        --ctest "${CMAKE_CTEST_COMMAND}" --build "${CMAKE_BINARY_DIR}"
        --cxx "${CPPHDL_TEST_CXX}")
    set_tests_properties(optimizer_test_compiler PROPERTIES TIMEOUT 150 LABELS "optimizer;cmake")
    add_test(NAME header_test_options COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/HeaderTestOptions.py"
        --cmake "${CMAKE_COMMAND}")
    set_tests_properties(header_test_options PROPERTIES TIMEOUT 60 LABELS "cmake")
    add_test(NAME optimizer_assign_initialization COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/AssignInitializationChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}")
    set_tests_properties(optimizer_assign_initialization PROPERTIES TIMEOUT 240 LABELS "optimizer")
    add_test(NAME optimizer_template_port_initializer COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/TemplatePortInitializerChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}")
    set_tests_properties(optimizer_template_port_initializer PROPERTIES TIMEOUT 240 LABELS "optimizer")
    add_test(NAME analog_test_options COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/AnalogTestOptions.py"
        --cmake "${CMAKE_COMMAND}" --ctest "${CMAKE_CTEST_COMMAND}"
        --cxx "${CPPHDL_TEST_CXX}")
    set_tests_properties(analog_test_options PROPERTIES TIMEOUT 180 LABELS "cmake")
    add_test(NAME hdlcpp_slang_pin COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/hdlcpp/SlangPinChecks.py")
    set_tests_properties(hdlcpp_slang_pin PROPERTIES TIMEOUT 60)
    find_program(CONSTANTS_VERILATOR verilator)
    if(CONSTANTS_VERILATOR)
        add_test(NAME tuple_execute_arithmetic COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tuple/ExecuteArithmeticChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CONSTANTS_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/tuple-execute-arithmetic")
        set_tests_properties(tuple_execute_arithmetic PROPERTIES TIMEOUT 600 LABELS "rtl;tuple")
    endif()
    add_test(NAME static_test_registration COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/StaticTestRegistrationChecks.py")
    set_tests_properties(static_test_registration PROPERTIES TIMEOUT 30 LABELS "cmake;toolchain")
    add_test(NAME elf_tool_output COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ElfToolsChecks.py")
    set_tests_properties(elf_tool_output PROPERTIES TIMEOUT 30 LABELS "cmake;toolchain")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$"
       AND CPPHDL_BUILD_HLS_TESTS)
        find_program(TEST_ISA_CXX NAMES clang++ HINTS "${CMAKE_SOURCE_DIR}/.conda/bin" REQUIRED)
        find_program(TEST_READELF NAMES llvm-readelf readelf REQUIRED)
        add_test(NAME hls_gnu_property COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/GnuPropertyChecks.py"
            --cmake "${CMAKE_COMMAND}" --real-cxx "${TEST_ISA_CXX}" --readelf "${TEST_READELF}")
        set_tests_properties(hls_gnu_property PROPERTIES TIMEOUT 300 LABELS "cmake;toolchain;hls")
    endif()
    if(CPPHDL_STATIC_TESTS)
        find_program(TEST_READELF NAMES llvm-readelf readelf REQUIRED)
        set(static_runtime_args)
        if(CONSTANTS_VERILATOR)
            list(APPEND static_runtime_args --verilator "${CONSTANTS_VERILATOR}")
        endif()
        if(CPPHDL_BUILD_HLS_TESTS)
            list(APPEND static_runtime_args --libcxx-probe "${CMAKE_BINARY_DIR}/hls/tests/libcxx-check")
        endif()
        add_test(NAME static_test_toolchain COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/StaticTestToolchain.py"
            --cxx "${CPPHDL_TEST_CXX}" --real-cxx "${CMAKE_CXX_COMPILER}"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            --ctest "${CMAKE_CTEST_COMMAND}" --build "${CMAKE_BINARY_DIR}"
            --readelf "${TEST_READELF}" ${static_runtime_args})
        set_tests_properties(static_test_toolchain PROPERTIES TIMEOUT 300 LABELS "cmake;toolchain")
    endif()
    if(CONSTANTS_VERILATOR)
        add_test(NAME hls_memory_map_interfaces COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/memory_map/Checks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CONSTANTS_VERILATOR}" --work "${CMAKE_CURRENT_BINARY_DIR}/memory-map")
        set_tests_properties(hls_memory_map_interfaces PROPERTIES TIMEOUT 600 LABELS "hls;rtl;memory")
        add_test(NAME templates_namespaced_methods COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/templates/NamespacedMethodsChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CONSTANTS_VERILATOR}" --work "${CMAKE_CURRENT_BINARY_DIR}/namespaced-methods")
        set_tests_properties(templates_namespaced_methods PROPERTIES TIMEOUT 180 LABELS "rtl;templates")
        add_test(NAME child_local_clocks COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/cdc/LocalClocksChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --ctest "${CMAKE_CTEST_COMMAND}" --build "${CMAKE_BINARY_DIR}"
            --verilator "${CONSTANTS_VERILATOR}" --work "${CMAKE_CURRENT_BINARY_DIR}/local-clocks")
        set_tests_properties(child_local_clocks PROPERTIES TIMEOUT 240 LABELS "rtl;cdc")
        add_test(NAME child_clock_sources COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/cdc/ChildClockChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CONSTANTS_VERILATOR}" --work "${CMAKE_CURRENT_BINARY_DIR}/child-clock")
        set_tests_properties(child_clock_sources PROPERTIES TIMEOUT 240 LABELS "rtl;cdc")
        add_test(NAME child_reset_expressions COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/cdc/ChildResetChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CONSTANTS_VERILATOR}" --work "${CMAKE_CURRENT_BINARY_DIR}/child-reset")
        set_tests_properties(child_reset_expressions PROPERTIES TIMEOUT 240 LABELS "rtl;cdc")
        add_test(NAME templates_port_aliases COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/templates/PortAliasesChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CONSTANTS_VERILATOR}" --work "${CMAKE_CURRENT_BINARY_DIR}/port-aliases")
        set_tests_properties(templates_port_aliases PROPERTIES TIMEOUT 180 LABELS "rtl;templates")
        add_test(NAME templates_namespace_constants COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/templates/NamespaceConstantsChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CONSTANTS_VERILATOR}")
        set_tests_properties(templates_namespace_constants PROPERTIES TIMEOUT 120 LABELS "rtl;templates")
    endif()
    foreach(fixture WideSliceMatrix ZeroConcatCases)
        string(TOLOWER ${fixture} fixture_name)
        add_test(NAME cpp_graph_${fixture_name} COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/${fixture}Checks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/${fixture_name}")
        set_tests_properties(cpp_graph_${fixture_name} PROPERTIES TIMEOUT 480)
    endforeach()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME cpp_graph_acceleration_scaling COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/CppGraphAccelerationChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            --work "${CMAKE_CURRENT_BINARY_DIR}/cpp-graph-acceleration")
        set_tests_properties(cpp_graph_acceleration_scaling PROPERTIES TIMEOUT 240)
    endif()
    foreach(flow cpp graph effects)
        if(flow STREQUAL "effects" AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
            continue()
        endif()
        add_test(NAME switch_control_legacy_${flow} COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/SwitchControlLegacyChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/switch-control-legacy" --flow ${flow})
        set_tests_properties(switch_control_legacy_${flow} PROPERTIES TIMEOUT 240)
    endforeach()
    add_test(NAME cpp_graph_unary_cat COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/UnaryCatNegationChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/unary-cat")
    set_tests_properties(cpp_graph_unary_cat PROPERTIES TIMEOUT 240)
    add_test(NAME cpp_graph_switch_complete COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/SwitchCompleteChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/switch-complete")
    set_tests_properties(cpp_graph_switch_complete PROPERTIES TIMEOUT 240)
    add_test(NAME cpp_graph_wide_write COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/WideWriteChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/wide-write")
    set_tests_properties(cpp_graph_wide_write PROPERTIES TIMEOUT 300)
    add_test(NAME cpp_graph_local_reg_copy COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/LocalRegCopyChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/local-reg-copy")
    set_tests_properties(cpp_graph_local_reg_copy PROPERTIES TIMEOUT 240)
    add_test(NAME cpp_graph_empty_repeat_cast COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/EmptyRepeatCastChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/empty-repeat-cast")
    set_tests_properties(cpp_graph_empty_repeat_cast PROPERTIES TIMEOUT 240)
    add_test(NAME test_toolchain_setup COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/TestToolchainChecks.py")
    if(CONSTANTS_VERILATOR)
        add_test(NAME templates_root_instance COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/templates/TemplateRootInstanceChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CONSTANTS_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/template-root-instance")
        set_tests_properties(templates_root_instance PROPERTIES TIMEOUT 180 LABELS "rtl;templates")
    endif()
    add_test(NAME cpp_graph_closure_scope COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/ClosureScopeChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/closure-scope")
    set_tests_properties(cpp_graph_closure_scope PROPERTIES TIMEOUT 240)
    add_test(NAME cpp_graph_signed_arithmetic COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/SignedArithmeticChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/signed-arithmetic")
    set_tests_properties(cpp_graph_signed_arithmetic PROPERTIES TIMEOUT 240)
    add_test(NAME cpp_graph_wide_slice COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/WideSliceChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/wide-slice")
    set_tests_properties(cpp_graph_wide_slice PROPERTIES TIMEOUT 480)
    add_test(NAME code_slice_widths_cpp COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/code/SliceWidthsChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/slice-widths")
    set_tests_properties(code_slice_widths_cpp PROPERTIES TIMEOUT 240)
    add_test(NAME cpp_graph_port_binding COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/PortBindingChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/port-binding")
    set_tests_properties(cpp_graph_port_binding PROPERTIES TIMEOUT 240)
    add_test(NAME code_slice_casts_cpp COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/code/SliceCastsChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/slice-casts")
    set_tests_properties(code_slice_casts_cpp PROPERTIES TIMEOUT 240)
    add_test(NAME structs_sizeof_imports_cpp COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/structs/SizeofImportsChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/sizeof-imports")
    set_tests_properties(structs_sizeof_imports_cpp PROPERTIES TIMEOUT 240)
    add_test(NAME structs_empty_init_cpp COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/structs/EmptyInitChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/empty-init")
    set_tests_properties(structs_empty_init_cpp PROPERTIES TIMEOUT 240)
    add_test(NAME code_buffer_casts_cpp COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/code/BufferCastsChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/buffer-casts")
    set_tests_properties(code_buffer_casts_cpp PROPERTIES TIMEOUT 240)
    add_test(NAME code_lazy_comb_cpp COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/code/LazyCombChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/lazy-comb")
    set_tests_properties(code_lazy_comb_cpp PROPERTIES TIMEOUT 240)
    add_test(NAME interface_hierarchy_imports_cpp COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/interface/HierarchyImportsChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/hierarchy-imports")
    set_tests_properties(interface_hierarchy_imports_cpp PROPERTIES TIMEOUT 240)
    add_test(NAME cpp_graph_owned_hierarchy COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/OwnedHierarchyChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/owned-hierarchy")
    set_tests_properties(cpp_graph_owned_hierarchy PROPERTIES TIMEOUT 240)
    add_test(NAME cpp_graph_firtool_partitions COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/../firtool/tests/test_graph_partitions.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}")
    set_tests_properties(cpp_graph_firtool_partitions PROPERTIES TIMEOUT 240)
    add_test(NAME cpp_graph_firtool_partition_threads COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/../firtool/tests/test_graph_partitions.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}" --threads 3)
    set_tests_properties(cpp_graph_firtool_partition_threads PROPERTIES TIMEOUT 240)
    add_test(NAME firtool_chipyard_patch COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/../firtool/tests/test_chipyard_patch.py")
    set_tests_properties(firtool_chipyard_patch PROPERTIES TIMEOUT 30)
    add_test(NAME firtool_rocket_backends COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/../firtool/tests/test_rocket_backends.py")
    set_tests_properties(firtool_rocket_backends PROPERTIES TIMEOUT 30)
    add_test(NAME firtool_versions COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/../firtool/tests/test_versions.py")
    set_tests_properties(firtool_versions PROPERTIES TIMEOUT 30)
    add_test(NAME firtool_reuse_chipyard COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/../firtool/tests/test_reuse_chipyard.py")
    set_tests_properties(firtool_reuse_chipyard PROPERTIES TIMEOUT 30)
    add_test(NAME firtool_build_all COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/../firtool/tests/test_build_all.py")
    set_tests_properties(firtool_build_all PROPERTIES TIMEOUT 30)
    add_test(NAME firtool_emitter_support COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/../firtool/tests/test_emitter.py" --cxx "${CPPHDL_TEST_CXX}")
    set_tests_properties(firtool_emitter_support PROPERTIES TIMEOUT 180)
    find_program(FIRTOOL_CPPHDL NAMES firtool-cpphdl
        HINTS "${CMAKE_SOURCE_DIR}/firtool/chipyard/tools/firtool-cpphdl/build")
    if(FIRTOOL_CPPHDL)
        foreach(case external_parameters wide_multiply)
            set(firtool_args --firtool "${FIRTOOL_CPPHDL}" --cxx "${CPPHDL_TEST_CXX}")
            if(case STREQUAL "wide_multiply")
                list(APPEND firtool_args --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>")
            endif()
            add_test(NAME firtool_${case} COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_SOURCE_DIR}/firtool/tests/test_${case}.py" ${firtool_args})
            set_tests_properties(firtool_${case} PROPERTIES TIMEOUT 180 LABELS "firtool;rtl")
        endforeach()
    endif()
    add_test(NAME cpp_graph_wide_shift COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/WideShiftChecks.py"
        --cxx "${CPPHDL_TEST_CXX}")
    set_tests_properties(cpp_graph_wide_shift PROPERTIES TIMEOUT 240)
    add_test(NAME cpp_graph_power_of_two COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/PowerOfTwoChecks.py"
        --cxx "${CPPHDL_TEST_CXX}")
    set_tests_properties(cpp_graph_power_of_two PROPERTIES TIMEOUT 120)
    add_test(NAME cpp_graph_power_of_two_folding COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/PowerOfTwoFoldingChecks.py"
        --cxx "${CPPHDL_TEST_CXX}")
    set_tests_properties(cpp_graph_power_of_two_folding PROPERTIES TIMEOUT 120)
    foreach(check Memoization Batch Broadcast Settle WidePort BitGather Link DependencyDepth RuntimeSplit ConeStorage WriteTracking MemoryTransactions ParallelMemory StateTransactions LocalTasks ManyWorkers)
        string(TOLOWER "${check}" check_name)
        add_test(NAME "cpp_graph_native_${check_name}" COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/Native${check}Checks.py"
            --cxx "${CPPHDL_TEST_CXX}")
        set_tests_properties("cpp_graph_native_${check_name}" PROPERTIES TIMEOUT 600)
    endforeach()
    add_test(NAME cpp_graph_native_active_memory_commits COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/NativeParallelMemoryChecks.py"
        --cxx "${CPPHDL_TEST_CXX}" --active-commits --task-workers 1 4)
    set_tests_properties(cpp_graph_native_active_memory_commits PROPERTIES TIMEOUT 600)
    add_test(NAME cpp_graph_native_ram_memoization COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/NativeRamMemoizationChecks.py"
        --cxx "${CPPHDL_TEST_CXX}" --work "${CMAKE_CURRENT_BINARY_DIR}/native-ram-memoization")
    set_tests_properties(cpp_graph_native_ram_memoization PROPERTIES TIMEOUT 300)
    add_test(NAME cpp_graph_native_ram_cache COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/NativeRamCacheChecks.py"
        --cxx "${CPPHDL_TEST_CXX}" --work "${CMAKE_CURRENT_BINARY_DIR}/native-ram-cache")
    set_tests_properties(cpp_graph_native_ram_cache PROPERTIES TIMEOUT 300)
    add_test(NAME cpp_graph_native_reset_events COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/NativeResetEventsChecks.py"
        --cxx "${CPPHDL_TEST_CXX}")
    set_tests_properties(cpp_graph_native_reset_events PROPERTIES TIMEOUT 120)
    add_test(NAME cpp_graph_register_array_reset COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/RegisterArrayResetChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/register-array-reset")
    set_tests_properties(cpp_graph_register_array_reset PROPERTIES TIMEOUT 300)
    add_test(NAME cpp_graph_word_helpers COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/WordHelpersChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/word-helpers")
    set_tests_properties(cpp_graph_word_helpers PROPERTIES TIMEOUT 300)
    add_test(NAME cpp_graph_native_scheduling COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/NativeSchedulingChecks.py"
        --cxx "${CPPHDL_TEST_CXX}")
    set_tests_properties(cpp_graph_native_scheduling PROPERTIES TIMEOUT 240)
    add_test(NAME cpp_graph_native_threads COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/NativeSchedulingChecks.py"
        --cxx "${CPPHDL_TEST_CXX}" --threaded)
    set_tests_properties(cpp_graph_native_threads PROPERTIES TIMEOUT 300)
    add_test(NAME cpp_graph_native_wait_policy COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/NativeWaitPolicyChecks.py"
        --cxx "${CPPHDL_TEST_CXX}")
    set_tests_properties(cpp_graph_native_wait_policy PROPERTIES TIMEOUT 120)
    add_test(NAME cpp_graph_native_compiler COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tools/cpphdl_native_compiler.py"
        --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/native-compiler-probe")
    set_tests_properties(cpp_graph_native_compiler PROPERTIES TIMEOUT 60)
    foreach(workload arithmetic ram)
        add_test(NAME cpp_graph_native_scaling_${workload} COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/NativeScalingChecks.py"
            --cxx "${CPPHDL_TEST_CXX}" --workload ${workload}
            --work "${CMAKE_CURRENT_BINARY_DIR}/native-scaling")
        set_tests_properties(cpp_graph_native_scaling_${workload} PROPERTIES
            TIMEOUT 600 RUN_SERIAL TRUE PROCESSORS 2 LABELS "native-graph;scaling")
    endforeach()
    add_test(NAME cpp_graph_native_thread_driver COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/NativeThreadsDriverChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}")
    set_tests_properties(cpp_graph_native_thread_driver PROPERTIES TIMEOUT 300)
    add_test(NAME cpp_graph_native_host_threads COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/NativeHostThreadsChecks.py"
        --cxx "${CPPHDL_TEST_CXX}" --work "${CMAKE_CURRENT_BINARY_DIR}/native-host-threads")
    set_tests_properties(cpp_graph_native_host_threads PROPERTIES TIMEOUT 300)
    add_test(NAME cpp_graph_native_ports COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/NativePortsChecks.py"
        --cxx "${CPPHDL_TEST_CXX}")
    set_tests_properties(cpp_graph_native_ports PROPERTIES TIMEOUT 120)
    foreach(case NativeAssertions NativeControlLocals NativeFloat NativeMemoryGetters NativeRecords PortCopy)
        add_test(NAME cpp_graph_${case} COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/NativeCases.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --case ${case} --work "${CMAKE_CURRENT_BINARY_DIR}/native-${case}")
        set_tests_properties(cpp_graph_${case} PROPERTIES TIMEOUT 300)
    endforeach()
    add_test(NAME cpp_graph_native_host_overlap COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/NativeHostOverlapChecks.py"
        --cxx "${CPPHDL_TEST_CXX}")
    set_tests_properties(cpp_graph_native_host_overlap PROPERTIES TIMEOUT 240)
    add_test(NAME cpp_graph_dead_state COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/DeadStateChecks.py"
        --cxx "${CPPHDL_TEST_CXX}")
    set_tests_properties(cpp_graph_dead_state PROPERTIES TIMEOUT 240)
    add_test(NAME cpp_graph_state_bit_pruning COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/StateBitPruningChecks.py"
        --cxx "${CPPHDL_TEST_CXX}")
    set_tests_properties(cpp_graph_state_bit_pruning PROPERTIES TIMEOUT 240)
    add_test(NAME cpp_graph_constant_memory COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/ConstantMemoryChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/constant-memory")
    set_tests_properties(cpp_graph_constant_memory PROPERTIES TIMEOUT 300)
    add_test(NAME cpp_graph_zero_concat COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/graph/ZeroConcatChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/zero-concat")
    set_tests_properties(cpp_graph_zero_concat PROPERTIES TIMEOUT 240)
    foreach(flow cpp fallback)
        add_test(NAME cast_${flow} COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/code/CastChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/casts" --flow ${flow})
        set_tests_properties(cast_${flow} PROPERTIES TIMEOUT 240)
    endforeach()
    foreach(flow cpp graph effects)
        # The host-effect oracle wraps libc random() using the ELF linker.
        if(flow STREQUAL "effects" AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
            continue()
        endif()
        add_test(NAME switch_control_${flow} COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/SwitchControlChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/switch-control" --flow ${flow})
        set_tests_properties(switch_control_${flow} PROPERTIES TIMEOUT 240)
    endforeach()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test(NAME graph_construction_memory COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/GraphConstructionChecks.py"
            --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/graph-construction")
        set_tests_properties(graph_construction_memory PROPERTIES TIMEOUT 300
            ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        add_test(NAME cpp_graph_memory_scaling COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/CppGraphMemoryChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            --work "${CMAKE_CURRENT_BINARY_DIR}/cpp-graph-memory")
        set_tests_properties(cpp_graph_memory_scaling PROPERTIES TIMEOUT 180
            ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        add_test(NAME cpp_graph_packed_proxy_read COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/PackedProxyReadChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/packed-proxy-read")
        set_tests_properties(cpp_graph_packed_proxy_read PROPERTIES TIMEOUT 300
            ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        add_test(NAME cpp_graph_final_pruning COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/FinalPruningChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/final-pruning")
        set_tests_properties(cpp_graph_final_pruning PROPERTIES TIMEOUT 300
            ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        add_test(NAME cpp_graph_split_compilation COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/NativeSplitChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/native-split")
        set_tests_properties(cpp_graph_split_compilation PROPERTIES TIMEOUT 900
            ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        add_test(NAME native_graph_phase_liveness COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/NativePhaseChecks.py"
            --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/native-phase")
        set_tests_properties(native_graph_phase_liveness PROPERTIES TIMEOUT 600
            ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        add_test(NAME native_graph_word_slice COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/NativeWordSliceChecks.py"
            --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/native-word-slice")
        set_tests_properties(native_graph_word_slice PROPERTIES TIMEOUT 300
            ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
    endif()
    if(CPPHDL_BUILD_HDLCPP)
        add_test(NAME hdlcpp_specialization_precedence COMMAND bash
            "${CMAKE_CURRENT_SOURCE_DIR}/hdlcpp/SpecializationPrecedenceTest.sh"
            "$<TARGET_FILE:hdlcpp>" "${CPPHDL_TEST_CXX}")
        set_tests_properties(hdlcpp_specialization_precedence PROPERTIES TIMEOUT 120
            LABELS "hdlcpp;templates")
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            add_test(NAME cva6_bash_scripts COMMAND bash
                "${CMAKE_CURRENT_SOURCE_DIR}/hdlcpp/Cva6ScriptsTest.sh" "${CPPHDL_TEST_CXX}")
            set_tests_properties(cva6_bash_scripts PROPERTIES TIMEOUT 180 LABELS "cva6;scripts")
        endif()
        add_test(NAME hdlcpp_wide_select_graph COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/hdlcpp/WideSelectChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --hdlcpp "$<TARGET_FILE:hdlcpp>"
            --cxx "${CPPHDL_TEST_CXX}" --work "${CMAKE_CURRENT_BINARY_DIR}/wide-select-graph")
        set_tests_properties(hdlcpp_wide_select_graph PROPERTIES TIMEOUT 300)
        add_test(NAME hdlcpp_wide_concat_slice COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/hdlcpp/WideConcatSliceChecks.py"
            --hdlcpp "$<TARGET_FILE:hdlcpp>" --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/wide-concat-slice")
        set_tests_properties(hdlcpp_wide_concat_slice PROPERTIES TIMEOUT 120 LABELS "hdlcpp")
        add_test(NAME hdlcpp_concat_predicate COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/hdlcpp/ConcatPredicateChecks.py"
            --hdlcpp "$<TARGET_FILE:hdlcpp>" --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/concat-predicate")
        set_tests_properties(hdlcpp_concat_predicate PROPERTIES TIMEOUT 120 LABELS "hdlcpp")
        add_test(NAME hdlcpp_byte_string_graph COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/hdlcpp/ByteStringChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --hdlcpp "$<TARGET_FILE:hdlcpp>"
            --cxx "${CPPHDL_TEST_CXX}" --work "${CMAKE_CURRENT_BINARY_DIR}/byte-string-graph")
        set_tests_properties(hdlcpp_byte_string_graph PROPERTIES TIMEOUT 240)
        add_test(NAME hdlcpp_array_write_bounds_graph COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/hdlcpp/ArrayWriteBoundsChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --hdlcpp "$<TARGET_FILE:hdlcpp>"
            --cxx "${CPPHDL_TEST_CXX}" --work "${CMAKE_CURRENT_BINARY_DIR}/array-write-bounds-graph")
        set_tests_properties(hdlcpp_array_write_bounds_graph PROPERTIES TIMEOUT 600)
        add_test(NAME hdlcpp_whole_array_graph COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/hdlcpp/WholeArrayChecks.py"
            --hdlcpp "$<TARGET_FILE:hdlcpp>" --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/whole-array-graph")
        set_tests_properties(hdlcpp_whole_array_graph PROPERTIES TIMEOUT 300)
        add_test(NAME hdlcpp_real_branches_graph COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/hdlcpp/RealBranchesChecks.py"
            --hdlcpp "$<TARGET_FILE:hdlcpp>" --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/real-branches-graph")
        set_tests_properties(hdlcpp_real_branches_graph PROPERTIES TIMEOUT 300)
        add_test(NAME hdlcpp_nested_packed_graph COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/hdlcpp/NestedPackedChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --hdlcpp "$<TARGET_FILE:hdlcpp>"
            --cxx "${CPPHDL_TEST_CXX}" --work "${CMAKE_CURRENT_BINARY_DIR}/nested-packed-graph")
        set_tests_properties(hdlcpp_nested_packed_graph PROPERTIES TIMEOUT 600)
        add_test(NAME hdlcpp_declared_ranges_graph COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/hdlcpp/DeclaredRangesChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --hdlcpp "$<TARGET_FILE:hdlcpp>"
            --cxx "${CPPHDL_TEST_CXX}" --work "${CMAKE_CURRENT_BINARY_DIR}/declared-ranges-graph")
        set_tests_properties(hdlcpp_declared_ranges_graph PROPERTIES TIMEOUT 240)
        add_test(NAME hdlcpp_xperm_graph COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/hdlcpp/XpermChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --hdlcpp "$<TARGET_FILE:hdlcpp>"
            --cxx "${CPPHDL_TEST_CXX}" --work "${CMAKE_CURRENT_BINARY_DIR}/xperm-graph")
        set_tests_properties(hdlcpp_xperm_graph PROPERTIES TIMEOUT 240)
        add_test(NAME native_graph_pipeline COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/NativeGraphChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --hdlcpp "$<TARGET_FILE:hdlcpp>"
            --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/native-graph")
        set_tests_properties(native_graph_pipeline PROPERTIES TIMEOUT 300
            ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        add_test(NAME cpp_graph_pipeline COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/CppGraphChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --hdlcpp "$<TARGET_FILE:hdlcpp>"
            --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/cpp-graph")
        # This pipeline compiles dozens of sanitized graph runners. Allow the
        # complete matrix to finish on the same low-parallelism test machines.
        set_tests_properties(cpp_graph_pipeline PROPERTIES TIMEOUT 900
            ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        add_test(NAME cpp_graph_chunked_host COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/ChunkedHostChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/chunked-host")
        set_tests_properties(cpp_graph_chunked_host PROPERTIES TIMEOUT 900
            ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
    endif()
    add_test(NAME netlist_driver COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/netlist/test_driver.py")
    set_tests_properties(netlist_driver PROPERTIES ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
    find_program(CPPHDL_NETLIST_VERILATOR verilator)
    if(CPPHDL_NETLIST_VERILATOR)
        # The hdlcpp subdirectory is added after tests/. Its target exists at
        # generation time, but not yet while this list is being configured.
        if(CPPHDL_BUILD_HDLCPP)
            add_test(NAME graph_guarded_feedback COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/graph/GuardedFeedbackChecks.py"
                --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --hdlcpp "$<TARGET_FILE:hdlcpp>"
                --cxx "${CPPHDL_TEST_CXX}" --verilator "${CPPHDL_NETLIST_VERILATOR}"
                --work "${CMAKE_CURRENT_BINARY_DIR}/guarded-feedback")
            set_tests_properties(graph_guarded_feedback PROPERTIES TIMEOUT 480
                ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
            add_test(NAME graph_undriven_variable COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/graph/UndrivenVariableChecks.py"
                --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --hdlcpp "$<TARGET_FILE:hdlcpp>"
                --cxx "${CPPHDL_TEST_CXX}" --verilator "${CPPHDL_NETLIST_VERILATOR}"
                --work "${CMAKE_CURRENT_BINARY_DIR}/undriven-variable")
            set_tests_properties(graph_undriven_variable PROPERTIES TIMEOUT 480
                ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
            foreach(fixture SymbolicArithmetic ProjectionCarrier ConstPackedRom BlockingHold ExhaustiveSwitch DynamicStructIndex NarrowArithmeticCast TypedefRam IndexedWord)
                set(cases all)
                if(fixture STREQUAL "TypedefRam")
                    set(cases local package full odd)
                elseif(fixture STREQUAL "IndexedWord")
                    set(cases 9 32 64 65 128 256)
                endif()
                foreach(case IN LISTS cases)
                    set(test_name hdlcpp_${fixture})
                    set(test_work "${CMAKE_CURRENT_BINARY_DIR}/${fixture}")
                    set(case_args)
                    if(NOT case STREQUAL "all")
                        string(APPEND test_name _${case})
                        set(test_work "${CMAKE_CURRENT_BINARY_DIR}/${test_name}")
                        if(fixture STREQUAL "IndexedWord")
                            set(case_args --width ${case})
                        else()
                            set(case_args --case ${case})
                        endif()
                    endif()
                    add_test(NAME ${test_name} COMMAND "${Python3_EXECUTABLE}"
                        "${CMAKE_CURRENT_SOURCE_DIR}/hdlcpp/${fixture}Checks.py"
                        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --hdlcpp "$<TARGET_FILE:hdlcpp>"
                        --cxx "${CPPHDL_TEST_CXX}" --verilator "${CPPHDL_NETLIST_VERILATOR}"
                        --work "${test_work}" ${case_args})
                    set_tests_properties(${test_name} PROPERTIES TIMEOUT 480
                        ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
                endforeach()
            endforeach()
        endif()
        add_test(NAME wide_slice_matrix_verilator COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/WideSliceMatrixChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CPPHDL_NETLIST_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/wideslicematrix")
        set_tests_properties(wide_slice_matrix_verilator PROPERTIES TIMEOUT 480)
        add_test(NAME switch_control_legacy_verilator COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/SwitchControlLegacyChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CPPHDL_NETLIST_VERILATOR}" --flow verilator
            --work "${CMAKE_CURRENT_BINARY_DIR}/switch-control-legacy")
        set_tests_properties(switch_control_legacy_verilator PROPERTIES TIMEOUT 240)
        if(CPPHDL_BUILD_HDLCPP)
            add_test(NAME zero_repeat_widths_roundtrip COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/graph/ZeroConcatCasesChecks.py"
                --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --hdlcpp "$<TARGET_FILE:hdlcpp>"
                --cxx "${CPPHDL_TEST_CXX}" --verilator "${CPPHDL_NETLIST_VERILATOR}"
                --work "${CMAKE_CURRENT_BINARY_DIR}/zeroconcatcases")
            set_tests_properties(zero_repeat_widths_roundtrip PROPERTIES TIMEOUT 480)
        endif()
        add_test(NAME unary_cat_verilator COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/UnaryCatNegationChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CPPHDL_NETLIST_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/unary-cat")
        set_tests_properties(unary_cat_verilator PROPERTIES TIMEOUT 240)
        add_test(NAME switch_complete_verilator COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/SwitchCompleteChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CPPHDL_NETLIST_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/switch-complete")
        set_tests_properties(switch_complete_verilator PROPERTIES TIMEOUT 240)
        add_test(NAME wide_write_verilator COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/WideWriteChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CPPHDL_NETLIST_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/wide-write")
        set_tests_properties(wide_write_verilator PROPERTIES TIMEOUT 300)
        add_test(NAME local_reg_copy_verilator COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/LocalRegCopyChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CPPHDL_NETLIST_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/local-reg-copy")
        set_tests_properties(local_reg_copy_verilator PROPERTIES TIMEOUT 240)
        add_test(NAME empty_repeat_cast_verilator COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/EmptyRepeatCastChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CPPHDL_NETLIST_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/empty-repeat-cast")
        set_tests_properties(empty_repeat_cast_verilator PROPERTIES TIMEOUT 240)
        add_test(NAME wide_slice_verilator COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/WideSliceChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CPPHDL_NETLIST_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/wide-slice")
        set_tests_properties(wide_slice_verilator PROPERTIES TIMEOUT 480)
        add_test(NAME code_slice_widths_verilator COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/code/SliceWidthsChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CPPHDL_NETLIST_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/slice-widths")
        set_tests_properties(code_slice_widths_verilator PROPERTIES TIMEOUT 240)
        add_test(NAME port_binding_verilator COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/PortBindingChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CPPHDL_NETLIST_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/port-binding")
        set_tests_properties(port_binding_verilator PROPERTIES TIMEOUT 240)
        add_test(NAME code_slice_casts_verilator COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/code/SliceCastsChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CPPHDL_NETLIST_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/slice-casts")
        set_tests_properties(code_slice_casts_verilator PROPERTIES TIMEOUT 240)
        add_test(NAME structs_sizeof_imports_verilator COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/structs/SizeofImportsChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CPPHDL_NETLIST_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/sizeof-imports")
        set_tests_properties(structs_sizeof_imports_verilator PROPERTIES TIMEOUT 240)
        add_test(NAME structs_empty_init_verilator COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/structs/EmptyInitChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CPPHDL_NETLIST_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/empty-init")
        set_tests_properties(structs_empty_init_verilator PROPERTIES TIMEOUT 240)
        add_test(NAME code_buffer_casts_verilator COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/code/BufferCastsChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CPPHDL_NETLIST_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/buffer-casts")
        set_tests_properties(code_buffer_casts_verilator PROPERTIES TIMEOUT 240)
        add_test(NAME code_lazy_comb_verilator COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/code/LazyCombChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CPPHDL_NETLIST_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/lazy-comb")
        set_tests_properties(code_lazy_comb_verilator PROPERTIES TIMEOUT 240)
        add_test(NAME interface_hierarchy_imports_verilator COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/interface/HierarchyImportsChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CPPHDL_NETLIST_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/hierarchy-imports")
        set_tests_properties(interface_hierarchy_imports_verilator PROPERTIES TIMEOUT 240)
        if(CPPHDL_BUILD_HDLCPP)
            add_test(NAME hdlcpp_wide_concat_slice_verilator COMMAND "${Python3_EXECUTABLE}" -B
                "${CMAKE_CURRENT_SOURCE_DIR}/hdlcpp/WideConcatSliceChecks.py"
                --verilator "${CPPHDL_NETLIST_VERILATOR}" --cxx "${CPPHDL_TEST_CXX}"
                --work "${CMAKE_CURRENT_BINARY_DIR}/wide-concat-slice")
            set_tests_properties(hdlcpp_wide_concat_slice_verilator PROPERTIES TIMEOUT 120 LABELS "hdlcpp")
            add_test(NAME cpp_graph_zero_repeat_verilator COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/graph/ZeroConcatChecks.py"
                --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --hdlcpp "$<TARGET_FILE:hdlcpp>"
                --cxx "${CPPHDL_TEST_CXX}" --verilator "${CPPHDL_NETLIST_VERILATOR}"
                --work "${CMAKE_CURRENT_BINARY_DIR}/zero-repeat")
            set_tests_properties(cpp_graph_zero_repeat_verilator PROPERTIES TIMEOUT 240)
        endif()
        add_test(NAME cast_parameter_widths COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/code/CastChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/casts" --flow widths
            --verilator "${CPPHDL_NETLIST_VERILATOR}")
        set_tests_properties(cast_parameter_widths PROPERTIES TIMEOUT 240)
        add_test(NAME cast_verilator COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/code/CastChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/casts" --flow verilator
            --verilator "${CPPHDL_NETLIST_VERILATOR}")
        set_tests_properties(cast_verilator PROPERTIES TIMEOUT 240)
        add_test(NAME switch_control_verilator COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/graph/SwitchControlChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/switch-control" --flow verilator
            --verilator "${CPPHDL_NETLIST_VERILATOR}")
        set_tests_properties(switch_control_verilator PROPERTIES TIMEOUT 240)
        add_test(NAME netlist_converter COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/netlist/ConverterChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --source-root "${CMAKE_SOURCE_DIR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/netlist-converter"
            --verilator "${CPPHDL_NETLIST_VERILATOR}")
    endif()
    find_program(CPPHDL_NETLIST_YOSYS yosys)
    find_program(CPPHDL_NETLIST_SV2V sv2v)
    find_path(CPPHDL_CXXRTL_RUNTIME cxxrtl/cxxrtl.h
        PATHS /usr/share/yosys/include/backends/cxxrtl/runtime
              /usr/local/share/yosys/include/backends/cxxrtl/runtime)
    if(CPPHDL_NETLIST_YOSYS AND CPPHDL_NETLIST_SV2V AND CPPHDL_CXXRTL_RUNTIME)
        if(CPPHDL_BUILD_HDLCPP)
            add_test(NAME word_pipeline COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/netlist/WordChecks.py"
                --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --hdlcpp "$<TARGET_FILE:hdlcpp>"
                --sv2v "${CPPHDL_NETLIST_SV2V}" --yosys "${CPPHDL_NETLIST_YOSYS}"
                --runtime "${CPPHDL_CXXRTL_RUNTIME}" --cxx "${CPPHDL_TEST_CXX}"
                --work "${CMAKE_CURRENT_BINARY_DIR}/word-pipeline")
            set_tests_properties(word_pipeline PROPERTIES TIMEOUT 300
                ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        endif()
        add_test(NAME netlist_word_graph COMMAND "${CMAKE_COMMAND}"
            "-DPYTHON=${Python3_EXECUTABLE}" "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            "-DSV2V=${CPPHDL_NETLIST_SV2V}" "-DYOSYS=${CPPHDL_NETLIST_YOSYS}"
            "-DCXXRTL_RUNTIME=${CPPHDL_CXXRTL_RUNTIME}" "-DCXX=${CPPHDL_TEST_CXX}"
            "-DSOURCE_ROOT=${CMAKE_SOURCE_DIR}" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/netlist"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/netlist/Smoke.cmake")
        set_tests_properties(netlist_word_graph PROPERTIES TIMEOUT 180)
    endif()
endif()
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED OFF)

file(GLOB_RECURSE TEST_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
)
# The example adapter needs a selected header supplied by its owning target.
list(REMOVE_ITEM TEST_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/ExampleMain.cpp")

# Unsupported closures must fail conversion, not emit malformed RTL.
foreach(lambda_case reference value captureless immediate explicit reference_alias)
    add_test(NAME code_unsupported_lambda_${lambda_case}
        COMMAND ${CMAKE_COMMAND}
            -DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>
            -DCXX=${CPPHDL_TEST_CXX}
            -DSOURCE_ROOT=${CMAKE_SOURCE_DIR}
            -DCASE=${lambda_case}
            -DWORK=${CMAKE_CURRENT_BINARY_DIR}/unsupported_lambda
            -P ${CMAKE_CURRENT_SOURCE_DIR}/code/CheckUnsupportedLambda.cmake)
    set_tests_properties(code_unsupported_lambda_${lambda_case} PROPERTIES TIMEOUT 60)
endforeach()

# These tests select concrete template types/widths in their native testbench.
# Parse that testbench too, so conversion sees the same implicit instances.
set(template_hierarchy_tests
    code/TypeTemplateModule.cpp
    structs/UnionParamAccess.cpp
    templates/TemplateArrayDimension.cpp
    templates/TemplateBaseAliasPackage.cpp
    templates/TemplateMember.cpp
    templates/TemplateTypeWidth.cpp
    templates/TemplateInheritedBaseArray.cpp)

list(FILTER TEST_SOURCES EXCLUDE REGEX "/[.#][^/]*\\.cpp$")
list(FILTER TEST_SOURCES EXCLUDE REGEX "~$")
# Verilator can leave specialization work directories below a test source
# directory. They contain generated .cpp files, not independent C++HDL tests.
list(FILTER TEST_SOURCES EXCLUDE REGEX "/obj_dir/")
# These model-only CDC fixtures have separate native/RTL testbench drivers
# registered above as child_clock_sources, child_reset_expressions and child_local_clocks.
list(REMOVE_ITEM TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/cdc/ChildClock.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/cdc/ChildReset.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/cdc/LocalClocks.cpp")
# These fixtures are built by SwitchControlChecks.py with a separate runner
# and flow-specific definitions, not as standalone inline-test executables.
list(REMOVE_ITEM TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/graph/SwitchControl.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/graph/SwitchControlRun.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/graph/SwitchEffects.cpp")
# This source is an integration driver for two optimizer-generated trees.
# Its custom target is declared below instead of using the converter loop.
list(FILTER TEST_SOURCES EXCLUDE REGEX "/combs/OptimizeL1\\.cpp$")
list(FILTER TEST_SOURCES EXCLUDE REGEX "/combs/OptimizeMath\\.cpp$")
list(FILTER TEST_SOURCES EXCLUDE REGEX "/combs/OptimizeThreads\\.cpp$")

foreach(src ${TEST_SOURCES})
    get_filename_component(name ${src} NAME_WE)
    file(RELATIVE_PATH rel_path ${CMAKE_CURRENT_SOURCE_DIR} ${src})
    string(REPLACE "/" "_" target_name ${rel_path})
    string(REPLACE ".cpp" "" target_name ${target_name})

    add_executable(${target_name} ${src})

    include(CheckCXXCompilerFlag)
    foreach(flag -std=c++26 -std=c++2c)
        check_cxx_compiler_flag("${flag}" HAS_FLAG)
        if(HAS_FLAG)
            target_compile_options(${target_name} PRIVATE "${flag}")
            message(STATUS "Using ${flag}")
            break()
        endif()
    endforeach()

    # Public header APIs must remain usable by C++17 projects even though converter
    # regressions normally compile in the newest supported language mode.
    if(rel_path STREQUAL "datatypes/ConstexprHelpers.cpp" OR
       rel_path STREQUAL "datatypes/PackedWriteback.cpp" OR
       rel_path STREQUAL "datatypes/ArrayUnpacked.cpp" OR
       rel_path STREQUAL "datatypes/PointerPorts.cpp" OR
       rel_path STREQUAL "datatypes/LogicConversions.cpp" OR
       rel_path STREQUAL "datatypes/NoStdFormatCpp17.cpp")
        target_compile_options(${target_name} PRIVATE "-std=c++17")
    endif()

    cpphdl_link_stdcxxexp_if_available(${target_name})

    set_target_properties(${target_name} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tests
        RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_BINARY_DIR}/tests
        RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/tests
    )

    include_directories("../include")

    set(cpphdl_json_args "")
    set(cpphdl_clock_args "")
    if(rel_path STREQUAL "cdc/TwoClocksCdc.cpp" OR
       rel_path STREQUAL "cdc/LifecycleDelegation.cpp")
        set(cpphdl_clock_args
            "--primary_clock fast_clk 100000000 --secondary_clock slow_clk 40000000")
    endif()
    if(rel_path STREQUAL "reset/AsyncReset.cpp")
        set(cpphdl_clock_args
            "--primary_clock fast_clk 100000000 --secondary_clock slow_clk 40000000")
    endif()
    if(rel_path MATCHES "^json/")
        set(cpphdl_json_args "--json-output generated/${name}")
    endif()
    # Include guarded definitions/instances in tests that require them.
    if(rel_path STREQUAL "json/JsonNoSynthesisFlag.cpp" OR rel_path IN_LIST template_hierarchy_tests)
        string(APPEND cpphdl_json_args " --no-synthesis-flag")
    endif()

    add_custom_command(
        TARGET ${target_name}
        POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E env bash -c "'$<TARGET_FILE:${CPPHDL_TEST_TARGET}>' ${cpphdl_json_args} ${cpphdl_clock_args} ${CMAKE_CURRENT_SOURCE_DIR}/${rel_path} -I${CMAKE_SOURCE_DIR}/include ${CPPHDL_TOOLCHAIN_ARGS}"
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/tests
    )

    cpphdl_add_host_opt_flags(${target_name})
    target_compile_options(${target_name} PRIVATE "-fno-strict-aliasing")
    cpphdl_strip_gnu_property_after_build(${target_name})

    cpphdl_add_converter_dependency(${target_name})

    if(rel_path IN_LIST template_hierarchy_tests)
        set(template_top ${name})
        if(rel_path STREQUAL "code/TypeTemplateModule.cpp")
            set(template_top TypeTemplateModuleParent)
        elseif(rel_path STREQUAL "templates/TemplateMember.cpp")
            set(template_top TemplateMemberTop)
        elseif(rel_path STREQUAL "structs/UnionParamAccess.cpp")
            set(template_top UnionParamAccessUnionParamBF16E8)
        endif()
        add_test(NAME ${target_name}
            COMMAND ${CMAKE_COMMAND}
                -DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>
                -DSOURCE=${src}
                -DSOURCE_ROOT=${CMAKE_SOURCE_DIR}
                -DTEST_EXE=$<TARGET_FILE:${target_name}>
                -DTOP=${template_top}
                -DWORK=${CMAKE_CURRENT_BINARY_DIR}/template_hierarchy/${target_name}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/templates/TemplateHierarchy.cmake)
    else()
        add_test(
            NAME ${target_name}
            COMMAND "$<TARGET_FILE:${target_name}>"
            WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/tests
        )
    endif()
    set_tests_properties(${target_name} PROPERTIES
        TIMEOUT 600
    )
    # Several converter regressions deliberately launch Verilator from the
    # generated C++ test executable.  CMake finds LLVM and Verilator in the
    # repository-local Conda prefix, but CTest does not implicitly activate
    # that environment.  Give subprocesses the same tools used by the build so
    # a plain `ctest` is reproducible without requiring the caller to modify
    # PATH or run `conda activate` first.
    if(CPPHDL_LOCAL_CONDA_PREFIX AND
       EXISTS "${CPPHDL_LOCAL_CONDA_PREFIX}/bin/verilator")
        set_tests_properties(${target_name} PROPERTIES
            ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:${CPPHDL_LOCAL_CONDA_PREFIX}/bin;CONDA_PREFIX=set:${CPPHDL_LOCAL_CONDA_PREFIX}"
        )
    endif()

endforeach()

# Exercise the constraint overloads as well as the existing C++17 fallback test.
add_executable(datatypes_LogicConversionsCpp23 datatypes/LogicConversions.cpp)
set_target_properties(datatypes_LogicConversionsCpp23 PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
target_include_directories(datatypes_LogicConversionsCpp23 PRIVATE "${CMAKE_SOURCE_DIR}/include")
cpphdl_link_stdcxxexp_if_available(datatypes_LogicConversionsCpp23)
add_test(NAME datatypes_LogicConversionsCpp23 COMMAND datatypes_LogicConversionsCpp23)

# Exercise the byte-oriented fallback even on little-endian development hosts.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_executable(datatypes_PointerPortsAlignment datatypes/PointerPorts.cpp)
    set_target_properties(datatypes_PointerPortsAlignment PROPERTIES CXX_STANDARD 17)
    target_include_directories(datatypes_PointerPortsAlignment PRIVATE "${CMAKE_SOURCE_DIR}/include")
    target_compile_options(datatypes_PointerPortsAlignment PRIVATE -O1 -fsanitize=alignment -fno-sanitize-recover=alignment)
    target_link_options(datatypes_PointerPortsAlignment PRIVATE -fsanitize=alignment)
    add_test(NAME datatypes_PointerPortsAlignment COMMAND datatypes_PointerPortsAlignment)
    add_executable(datatypes_LogicLayoutAlignment datatypes/LogicLayout.cpp)
    set_target_properties(datatypes_LogicLayoutAlignment PROPERTIES CXX_STANDARD 17)
    target_include_directories(datatypes_LogicLayoutAlignment PRIVATE "${CMAKE_SOURCE_DIR}/include")
    target_compile_options(datatypes_LogicLayoutAlignment PRIVATE -fsanitize=alignment -fno-sanitize-recover=alignment)
    target_link_options(datatypes_LogicLayoutAlignment PRIVATE -fsanitize=alignment)
    add_test(NAME datatypes_LogicLayoutAlignment COMMAND datatypes_LogicLayoutAlignment)
    add_executable(datatypes_PackedWritebackPortable datatypes/PackedWriteback.cpp)
    set_target_properties(datatypes_PackedWritebackPortable PROPERTIES CXX_STANDARD 17)
    target_include_directories(datatypes_PackedWritebackPortable PRIVATE "${CMAKE_SOURCE_DIR}/include")
    target_compile_options(datatypes_PackedWritebackPortable PRIVATE -U__BYTE_ORDER__)
    cpphdl_link_stdcxxexp_if_available(datatypes_PackedWritebackPortable)
    add_test(NAME datatypes_PackedWritebackPortable COMMAND datatypes_PackedWritebackPortable)
endif()

find_program(CPPHDL_TEMPLATE_VERILATOR NAMES verilator HINTS "${CPPHDL_LOCAL_CONDA_PREFIX}/bin")
find_program(CPPHDL_REPLACEMENT_MAKE NAMES gmake make)
if(Python3_Interpreter_FOUND)
    foreach(alias_flow cpp verilator)
        if(alias_flow STREQUAL "verilator" AND NOT CPPHDL_TEMPLATE_VERILATOR)
            continue()
        endif()
        add_test(NAME templates_ResolvedTypeAliases_${alias_flow}
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/templates/ResolvedTypeAliasesChecks.py"
                --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
                --verilator "${CPPHDL_TEMPLATE_VERILATOR}" --flow "${alias_flow}"
                --work "${CMAKE_CURRENT_BINARY_DIR}/resolved_type_aliases")
        set_tests_properties(templates_ResolvedTypeAliases_${alias_flow} PROPERTIES
            TIMEOUT 300 ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
        if(CPPHDL_LOCAL_CONDA_PREFIX)
            set_tests_properties(templates_ResolvedTypeAliases_${alias_flow} PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${CPPHDL_LOCAL_CONDA_PREFIX}/bin")
        endif()
    endforeach()
endif()
add_test(NAME code_NativeLambdaHarness
    COMMAND ${CMAKE_COMMAND}
        -DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>
        -DCXX=${CPPHDL_TEST_CXX}
        -DSOURCE_ROOT=${CMAKE_SOURCE_DIR}
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/native_lambda_harness
        -DVERILATOR=${CPPHDL_TEMPLATE_VERILATOR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/code/NativeLambdaHarness.cmake)
set_tests_properties(code_NativeLambdaHarness PROPERTIES TIMEOUT 60)

add_test(NAME templates_DependentBitVectorAliases
    COMMAND ${CMAKE_COMMAND}
        -DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>
        -DCXX=${CPPHDL_TEST_CXX}
        -DSOURCE_ROOT=${CMAKE_SOURCE_DIR}
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/dependent_bit_vector_aliases
        -DVERILATOR=${CPPHDL_TEMPLATE_VERILATOR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/templates/DependentBitVectorAliases.cmake)
set_tests_properties(templates_DependentBitVectorAliases PROPERTIES TIMEOUT 120)
if(CPPHDL_LOCAL_CONDA_PREFIX)
    set_tests_properties(templates_DependentBitVectorAliases PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${CPPHDL_LOCAL_CONDA_PREFIX}/bin;CONDA_PREFIX=set:${CPPHDL_LOCAL_CONDA_PREFIX}")
endif()

if(Python3_Interpreter_FOUND AND CPPHDL_TEMPLATE_VERILATOR)
    foreach(kind inline file script)
        add_test(NAME format_unused_replacement_${kind} COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/format/UnusedReplacementChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${CPPHDL_TEMPLATE_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/unused-replacement" --kind ${kind})
        set_tests_properties(format_unused_replacement_${kind} PROPERTIES TIMEOUT 180 LABELS "rtl;templates")
    endforeach()
endif()

foreach(replacement_case standalone concrete partial expressions named parent)
    add_test(NAME format_replacement_defaults_${replacement_case}
        COMMAND ${CMAKE_COMMAND}
            -DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>
            -DCASE=${replacement_case}
            -DSOURCE_ROOT=${CMAKE_SOURCE_DIR}
            -DGENERATED_DIR=${CMAKE_CURRENT_BINARY_DIR}/generated_replacement_defaults
            -DVERILATOR=${CPPHDL_TEMPLATE_VERILATOR}
            -DCXX=${CPPHDL_TEST_CXX}
            -DMAKE=${CPPHDL_REPLACEMENT_MAKE}
            -DCONDA_PREFIX=${CPPHDL_LOCAL_CONDA_PREFIX}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/format/ReplacementDefaults.cmake)
    set_tests_properties(format_replacement_defaults_${replacement_case} PROPERTIES TIMEOUT 120)
endforeach()

foreach(standalone_case numeric numeric_instantiated fp_sqrt)
    set(fp_sqrt_test_arg)
    if(standalone_case STREQUAL "fp_sqrt" AND TARGET math_FpSqrt AND CPPHDL_TEMPLATE_VERILATOR)
        set(fp_sqrt_test_arg -DFP_SQRT_TEST=$<TARGET_FILE:math_FpSqrt>)
    endif()
    add_test(NAME templates_standalone_${standalone_case}
        COMMAND ${CMAKE_COMMAND}
            -DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>
            -DCASE=${standalone_case}
            -DSOURCE_ROOT=${CMAKE_SOURCE_DIR}
            -DGENERATED_DIR=${CMAKE_CURRENT_BINARY_DIR}/generated_standalone
            -DVERILATOR=${CPPHDL_TEMPLATE_VERILATOR}
            ${fp_sqrt_test_arg}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/templates/StandaloneNumeric.cmake)
    set_tests_properties(templates_standalone_${standalone_case} PROPERTIES TIMEOUT 300)
    if(CPPHDL_LOCAL_CONDA_PREFIX)
        set_tests_properties(templates_standalone_${standalone_case} PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${CPPHDL_LOCAL_CONDA_PREFIX}/bin;CONDA_PREFIX=set:${CPPHDL_LOCAL_CONDA_PREFIX}")
    endif()
endforeach()

foreach(cli_case help forwarding)
    add_test(NAME cli_${cli_case}
        COMMAND ${CMAKE_COMMAND}
            -DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>
            -DCASE=${cli_case}
            -DTEST_DIR=${CMAKE_CURRENT_SOURCE_DIR}/cli
            -DGENERATED_DIR=${CMAKE_CURRENT_BINARY_DIR}/generated_cli
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cli/CommandLine.cmake)
    set_tests_properties(cli_${cli_case} PROPERTIES TIMEOUT 60)
endforeach()

foreach(lifecycle_case valid register memory child_work child_strobe work_method strobe_method wrong_phase dead_helper inheritance hidden_base named missing_named missing_legacy empty missing_effectful deferred_template deferred_struct empty_delegated missing_effectful_delegated derived composed_base assign_ports constexpr_ports tuple_pipeline)
    add_test(NAME lint_lifecycle_${lifecycle_case}
        COMMAND ${CMAKE_COMMAND}
            -DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>
            -DCASE=${lifecycle_case}
            -DTEST_DIR=${CMAKE_CURRENT_SOURCE_DIR}/lint
            -DINCLUDE_DIR=${CMAKE_SOURCE_DIR}/include
            -DGENERATED_DIR=${CMAKE_CURRENT_BINARY_DIR}/generated_lifecycle
            -P ${CMAKE_CURRENT_SOURCE_DIR}/lint/CheckMissedCalls.cmake)
    set_tests_properties(lint_lifecycle_${lifecycle_case} PROPERTIES TIMEOUT 60)
endforeach()

foreach(cdc_failure_case secondary_without_primary secondary_above_primary missing_methods invalid_reset_signature)
    if(cdc_failure_case STREQUAL "invalid_reset_signature")
        set(cdc_failure_source ${CMAKE_CURRENT_SOURCE_DIR}/cdc/InvalidResetSignature.h)
    else()
        set(cdc_failure_source ${CMAKE_CURRENT_SOURCE_DIR}/cdc/MissingClockMethods.h)
    endif()
    add_test(NAME cdc_${cdc_failure_case}
        COMMAND ${CMAKE_COMMAND}
            -DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>
            -DSOURCE=${cdc_failure_source}
            -DINCLUDE_DIR=${CMAKE_SOURCE_DIR}/include
            -DGENERATED_DIR=${CMAKE_CURRENT_BINARY_DIR}/generated_cdc_missing_methods
            -DCASE=${cdc_failure_case}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cdc/ExpectFailure.cmake)
endforeach()

foreach(async_reset_failure_case invalid_signature missing_negative_process wrong_owner)
    add_test(NAME reset_async_${async_reset_failure_case}
        COMMAND ${CMAKE_COMMAND}
            -DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>
            -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/reset/InvalidAsyncReset.h
            -DINCLUDE_DIR=${CMAKE_SOURCE_DIR}/include
            -DGENERATED_DIR=${CMAKE_CURRENT_BINARY_DIR}/generated_async_reset_failure
            -DCASE=${async_reset_failure_case}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/reset/ExpectFailure.cmake)
endforeach()

foreach(unsupported_std_formatting_case format print)
    add_test(NAME datatypes_std_${unsupported_std_formatting_case}_unavailable_cxx17
        COMMAND ${CMAKE_COMMAND}
            -DCXX=${CPPHDL_TEST_CXX}
            -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/datatypes/UnsupportedStdFormatting.h
            -DINCLUDE_DIR=${CMAKE_SOURCE_DIR}/include
            -DCASE=${unsupported_std_formatting_case}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/datatypes/ExpectUnsupportedStdFormatting.cmake)
endforeach()

set(CPPHDL_NBA_TEST_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated_optimizer_nonblocking_memory")
set(CPPHDL_NBA_GENERATED
    "${CPPHDL_NBA_TEST_DIR}/NonblockingMemory_optimized_combs.cpp"
    "${CPPHDL_NBA_TEST_DIR}/NonblockingMemory_optimized_combs.h"
    "${CPPHDL_NBA_TEST_DIR}/NonblockingMemory_optimized_combs_internal.h"
    "${CPPHDL_NBA_TEST_DIR}/NonblockingMemory_optimized_combs_work_0.cpp"
    "${CPPHDL_NBA_TEST_DIR}/NonblockingMemory_optimized_combs_memory_0.cpp"
    "${CPPHDL_NBA_TEST_DIR}/NonblockingMemory_optimized_combs_strobe_0.cpp")
add_custom_command(
    OUTPUT ${CPPHDL_NBA_GENERATED}
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CPPHDL_NBA_TEST_DIR}"
    COMMAND "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            --optimize-combs NonblockingMemory
            --generated-dir "${CPPHDL_NBA_TEST_DIR}"
            "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/NonblockingMemory.h"
            -I"${CMAKE_SOURCE_DIR}/include"
    DEPENDS ${CPPHDL_TEST_TARGET} "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/NonblockingMemory.h"
    VERBATIM)

add_executable(optimizer_nonblocking_memory
    "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/NonblockingMemoryMain.cc"
    "${CPPHDL_NBA_TEST_DIR}/NonblockingMemory_optimized_combs.cpp"
    "${CPPHDL_NBA_TEST_DIR}/NonblockingMemory_optimized_combs_work_0.cpp"
    "${CPPHDL_NBA_TEST_DIR}/NonblockingMemory_optimized_combs_memory_0.cpp"
    "${CPPHDL_NBA_TEST_DIR}/NonblockingMemory_optimized_combs_strobe_0.cpp")
target_include_directories(optimizer_nonblocking_memory PRIVATE
    "${CMAKE_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/optimizer"
    "${CPPHDL_NBA_TEST_DIR}")
set_target_properties(optimizer_nonblocking_memory PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/bin")
add_test(NAME optimizer_nonblocking_memory
         COMMAND "$<TARGET_FILE:optimizer_nonblocking_memory>")

set(CPPHDL_PROCEDURAL_TEST_DIR
    "${CMAKE_CURRENT_BINARY_DIR}/generated_optimizer_procedural_comb")
set(CPPHDL_PROCEDURAL_GENERATED
    "${CPPHDL_PROCEDURAL_TEST_DIR}/ProceduralComb_optimized_combs.cpp"
    "${CPPHDL_PROCEDURAL_TEST_DIR}/ProceduralComb_optimized_combs.h"
    "${CPPHDL_PROCEDURAL_TEST_DIR}/ProceduralComb_optimized_combs_internal.h"
    "${CPPHDL_PROCEDURAL_TEST_DIR}/ProceduralComb_optimized_combs_0.cpp"
    "${CPPHDL_PROCEDURAL_TEST_DIR}/ProceduralComb_optimized_combs_work_0.cpp"
    "${CPPHDL_PROCEDURAL_TEST_DIR}/ProceduralComb_optimized_combs_strobe_0.cpp")
add_custom_command(
    OUTPUT ${CPPHDL_PROCEDURAL_GENERATED}
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CPPHDL_PROCEDURAL_TEST_DIR}"
    COMMAND "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            --optimize-combs-l1 ProceduralComb
            --generated-dir "${CPPHDL_PROCEDURAL_TEST_DIR}"
            "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/ProceduralComb.h"
            -I"${CMAKE_SOURCE_DIR}/include"
    DEPENDS ${CPPHDL_TEST_TARGET} "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/ProceduralComb.h"
    VERBATIM)

add_executable(optimizer_procedural_comb
    "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/ProceduralCombMain.cc"
    "${CPPHDL_PROCEDURAL_TEST_DIR}/ProceduralComb_optimized_combs.cpp"
    "${CPPHDL_PROCEDURAL_TEST_DIR}/ProceduralComb_optimized_combs_0.cpp"
    "${CPPHDL_PROCEDURAL_TEST_DIR}/ProceduralComb_optimized_combs_work_0.cpp"
    "${CPPHDL_PROCEDURAL_TEST_DIR}/ProceduralComb_optimized_combs_strobe_0.cpp")
target_include_directories(optimizer_procedural_comb PRIVATE
    "${CMAKE_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/optimizer"
    "${CPPHDL_PROCEDURAL_TEST_DIR}")
set_target_properties(optimizer_procedural_comb PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/bin")
add_test(NAME optimizer_procedural_comb
         COMMAND "$<TARGET_FILE:optimizer_procedural_comb>")

# A discarded generate branch may contain deliberately invalid widths. The
# comb optimizer must retain the _assign() constexpr guard instead of eagerly
# scheduling that branch, so exercise generation, compilation, and execution.
add_test(
    NAME optimizer_constexpr_binding
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/ConstexprBindingTest.sh"
            "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            "${CMAKE_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/optimizer"
            "${CPPHDL_STDCXXEXP}"
            "${CPPHDL_TEST_CXX}"
)
set_tests_properties(optimizer_constexpr_binding PROPERTIES TIMEOUT 120)

# A lazy comb cycle retains storage at the edge reached recursively from the
# first _work demand. Verify static scheduling preserves that demand order
# instead of selecting a different edge through graph node creation order.
add_test(
    NAME optimizer_lazy_cycle_order
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/LazyCycleOrderTest.sh"
            "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            "${CMAKE_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/optimizer"
            "${CPPHDL_STDCXXEXP}"
            "${CPPHDL_TEST_CXX}"
)
set_tests_properties(optimizer_lazy_cycle_order PROPERTIES TIMEOUT 120)

# Dynamic ordinary comb methods repeat, while _LAZY_COMB and ports cache.
# Exercise all three through conditionally retained graph dependencies.
# The optimized model must preserve their distinct same-clock behavior.
add_test(
    NAME optimizer_dynamic_comb_repeat
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/DynamicCombRepeatTest.sh"
            "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            "${CMAKE_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/optimizer"
            "${CPPHDL_STDCXXEXP}"
            "${CPPHDL_TEST_CXX}"
)
set_tests_properties(optimizer_dynamic_comb_repeat PROPERTIES TIMEOUT 120)

add_test(
    NAME optimizer_replay_context
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/ReplayContextTest.sh"
            "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            "${CMAKE_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/optimizer"
            "${CPPHDL_STDCXXEXP}"
            "${CPPHDL_TEST_CXX}"
)
set_tests_properties(optimizer_replay_context PROPERTIES TIMEOUT 120)

add_test(
    NAME optimizer_native_bit_store
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/NativeBitStoreTest.sh"
            "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            "${CMAKE_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/optimizer"
            "${CPPHDL_STDCXXEXP}"
            "${CPPHDL_TEST_CXX}"
)
set_tests_properties(optimizer_native_bit_store PROPERTIES TIMEOUT 120)

add_test(
    NAME optimizer_specialized_comb
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/SpecializedCombTest.sh"
            "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            "${CMAKE_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/optimizer"
            "${CPPHDL_STDCXXEXP}"
            "${CPPHDL_TEST_CXX}"
)
set_tests_properties(optimizer_specialized_comb PROPERTIES TIMEOUT 120)

# Preserve converter field dependencies while sharing actual common producers.
add_test(
    NAME optimizer_projected_comb
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/ProjectedCombTest.sh"
            "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            "${CMAKE_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/optimizer"
            "${CPPHDL_STDCXXEXP}"
            "${CPPHDL_TEST_CXX}"
)
set_tests_properties(optimizer_projected_comb PROPERTIES TIMEOUT 120)

add_test(
    NAME optimizer_projected_handshake
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/ProjectedHandshakeTest.sh"
            "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            "${CMAKE_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/optimizer"
            "${CPPHDL_STDCXXEXP}"
            "${CPPHDL_TEST_CXX}"
)
set_tests_properties(optimizer_projected_handshake PROPERTIES TIMEOUT 120)

add_test(
    NAME optimizer_external_binding_state
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/ExternalBindingStateTest.sh"
            "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            "${CMAKE_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/optimizer"
            ""
            "${CPPHDL_TEST_CXX}"
)
set_tests_properties(optimizer_external_binding_state PROPERTIES TIMEOUT 120)

# A helper called from _work may mutate module storage by non-const reference.
# Readers of that storage must remain lazy until their original demand point
# instead of being evaluated before the side-effecting work call.
add_test(
    NAME optimizer_work_mutation
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/WorkMutationTest.sh"
            "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            "${CMAKE_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/optimizer"
            "${CPPHDL_STDCXXEXP}"
            "${CPPHDL_TEST_CXX}"
)
set_tests_properties(optimizer_work_mutation PROPERTIES TIMEOUT 120)

# A large work conditional can cross the generated translation-unit limit.
# Keep continuation clauses attached to their owning statement so chunking
# cannot emit a standalone `else` and both runtime branches remain intact.
add_test(
    NAME optimizer_work_split
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/WorkSplitTest.sh"
            "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            "${CMAKE_SOURCE_DIR}/include"
            "${CPPHDL_STDCXXEXP}"
            "${CPPHDL_TEST_CXX}"
)
set_tests_properties(optimizer_work_split PROPERTIES TIMEOUT 120)

# Calls through a dynamically indexed child-module array cannot be replaced
# by one statically elaborated graph edge. Keep their consumers on demand so
# the original function_ref chain is entered at the source demand point.
add_test(
    NAME optimizer_module_array_call
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/ModuleArrayCallTest.sh"
            "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            "${CMAKE_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/optimizer"
            "${CPPHDL_STDCXXEXP}"
            "${CPPHDL_TEST_CXX}"
)
set_tests_properties(optimizer_module_array_call PROPERTIES TIMEOUT 120)

# Very large concrete classes may remain ordinary C++HDL subtrees while the
# surrounding hierarchy is flattened. Preserve their lifecycle calls, and
# never move structural _assign() setup into generated runtime functions.
add_test(
    NAME optimizer_opaque_subtree
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/OpaqueSubtreeTest.sh"
            "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            "${CMAKE_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/optimizer"
            "${CPPHDL_STDCXXEXP}"
            "${CPPHDL_TEST_CXX}"
)
set_tests_properties(optimizer_opaque_subtree PROPERTIES TIMEOUT 120)

# A hierarchy can be entirely combinational while generated lifecycle methods
# still recurse through children. An empty flattened _work body is valid when
# all concrete child bodies were collected and are themselves empty.
add_test(
    NAME optimizer_pure_comb_root
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/PureCombTest.sh"
            "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            "${CMAKE_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/optimizer"
            "${CPPHDL_STDCXXEXP}"
            "${CPPHDL_TEST_CXX}"
)
set_tests_properties(optimizer_pure_comb_root PROPERTIES TIMEOUT 120)

# Concrete specialization aliases are the stable public names emitted by the
# hdlcpp optimizer. Accept one as the comb root while collecting behavior from
# its underlying class-template specialization.
add_test(
    NAME optimizer_alias_root
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/AliasRootTest.sh"
            "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            "${CMAKE_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/optimizer"
            "${CPPHDL_STDCXXEXP}"
            "${CPPHDL_TEST_CXX}"
)
set_tests_properties(optimizer_alias_root PROPERTIES TIMEOUT 120)

# Structural non-type template arguments can have no valid semantic source
# spelling. Deduce them from the concrete module specialization when moving a
# dependent comb body out of class scope instead of serializing the value.
add_test(
    NAME optimizer_structural_nttp
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/optimizer/StructuralNttpTest.sh"
            "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            "${CMAKE_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/optimizer"
            "${CPPHDL_STDCXXEXP}"
            "${CPPHDL_TEST_CXX}"
)
set_tests_properties(optimizer_structural_nttp PROPERTIES TIMEOUT 120)

set(CPPHDL_OPTIMIZE_L1_NORMAL_DIR
    "${CMAKE_CURRENT_BINARY_DIR}/generated_combs_optimize_l1_normal")
set(CPPHDL_OPTIMIZE_L1_L1_DIR
    "${CMAKE_CURRENT_BINARY_DIR}/generated_combs_optimize_l1_l1")
set(CPPHDL_OPTIMIZE_L1_MODEL
    "${CMAKE_CURRENT_SOURCE_DIR}/combs/OptimizeL1.h")

function(cpphdl_generate_optimize_l1_fixture mode directory output_var)
    set(generated
        "${directory}/OptimizeL1_optimized_combs.cpp"
        "${directory}/OptimizeL1_optimized_combs.h"
        "${directory}/OptimizeL1_optimized_combs_internal.h"
        "${directory}/OptimizeL1_optimized_combs_0.cpp"
        "${directory}/OptimizeL1_optimized_combs_work_0.cpp"
        "${directory}/OptimizeL1_optimized_combs_strobe_0.cpp")
    add_custom_command(
        OUTPUT ${generated}
        COMMAND ${CMAKE_COMMAND} -E make_directory "${directory}"
        COMMAND "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
                "${mode}" OptimizeL1
                --generated-dir "${directory}"
                "${CPPHDL_OPTIMIZE_L1_MODEL}"
                -I"${CMAKE_SOURCE_DIR}/include"
        DEPENDS ${CPPHDL_TEST_TARGET} "${CPPHDL_OPTIMIZE_L1_MODEL}"
        VERBATIM)
    set(${output_var} ${generated} PARENT_SCOPE)
endfunction()

cpphdl_generate_optimize_l1_fixture(
    --optimize-combs "${CPPHDL_OPTIMIZE_L1_NORMAL_DIR}"
    CPPHDL_OPTIMIZE_L1_NORMAL_GENERATED)
cpphdl_generate_optimize_l1_fixture(
    --optimize-combs-l1 "${CPPHDL_OPTIMIZE_L1_L1_DIR}"
    CPPHDL_OPTIMIZE_L1_L1_GENERATED)

add_custom_target(combs_optimize_l1_generated
    DEPENDS ${CPPHDL_OPTIMIZE_L1_NORMAL_GENERATED}
            ${CPPHDL_OPTIMIZE_L1_L1_GENERATED})
add_executable(combs_optimize_l1
    "${CMAKE_CURRENT_SOURCE_DIR}/combs/OptimizeL1.cpp"
    "${CPPHDL_OPTIMIZE_L1_L1_DIR}/OptimizeL1_optimized_combs.cpp"
    "${CPPHDL_OPTIMIZE_L1_L1_DIR}/OptimizeL1_optimized_combs_0.cpp"
    "${CPPHDL_OPTIMIZE_L1_L1_DIR}/OptimizeL1_optimized_combs_work_0.cpp"
    "${CPPHDL_OPTIMIZE_L1_L1_DIR}/OptimizeL1_optimized_combs_strobe_0.cpp")
add_dependencies(combs_optimize_l1 combs_optimize_l1_generated)
target_include_directories(combs_optimize_l1 PRIVATE
    "${CMAKE_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/combs"
    "${CPPHDL_OPTIMIZE_L1_L1_DIR}")
cpphdl_link_stdcxxexp_if_available(combs_optimize_l1)
cpphdl_add_host_opt_flags(combs_optimize_l1)
target_compile_options(combs_optimize_l1 PRIVATE "-fno-strict-aliasing")
target_compile_definitions(combs_optimize_l1 PRIVATE
    CPPHDL_OPTIMIZE_L1_NORMAL_DIR="${CPPHDL_OPTIMIZE_L1_NORMAL_DIR}"
    CPPHDL_OPTIMIZE_L1_L1_DIR="${CPPHDL_OPTIMIZE_L1_L1_DIR}")
set_target_properties(combs_optimize_l1 PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/bin")
add_test(NAME combs_optimize_l1 COMMAND "$<TARGET_FILE:combs_optimize_l1>")

set(CPPHDL_OPTIMIZE_THREADS_DIR
    "${CMAKE_CURRENT_BINARY_DIR}/generated_combs_optimize_threads")
set(CPPHDL_OPTIMIZE_THREADS_MODEL
    "${CMAKE_CURRENT_SOURCE_DIR}/combs/OptimizeThreads.h")
set(CPPHDL_OPTIMIZE_THREADS_GENERATED
    "${CPPHDL_OPTIMIZE_THREADS_DIR}/OptimizeThreads_optimized_combs.cpp"
    "${CPPHDL_OPTIMIZE_THREADS_DIR}/OptimizeThreads_optimized_combs.h"
    "${CPPHDL_OPTIMIZE_THREADS_DIR}/OptimizeThreads_optimized_combs_internal.h"
    "${CPPHDL_OPTIMIZE_THREADS_DIR}/OptimizeThreads_optimized_combs_thread_0_0_0.cpp"
    "${CPPHDL_OPTIMIZE_THREADS_DIR}/OptimizeThreads_optimized_combs_thread_0_1_0.cpp"
    "${CPPHDL_OPTIMIZE_THREADS_DIR}/OptimizeThreads_optimized_combs_thread_0_2_0.cpp"
    "${CPPHDL_OPTIMIZE_THREADS_DIR}/OptimizeThreads_optimized_combs_thread_0_3_0.cpp"
    "${CPPHDL_OPTIMIZE_THREADS_DIR}/OptimizeThreads_optimized_combs_work_0.cpp"
    "${CPPHDL_OPTIMIZE_THREADS_DIR}/OptimizeThreads_optimized_combs_strobe_0.cpp")
add_custom_command(
    OUTPUT ${CPPHDL_OPTIMIZE_THREADS_GENERATED}
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CPPHDL_OPTIMIZE_THREADS_DIR}"
    COMMAND "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            --optimize-combs-l1 OptimizeThreads
            --optimize-threads 4
            --generated-dir "${CPPHDL_OPTIMIZE_THREADS_DIR}"
            "${CPPHDL_OPTIMIZE_THREADS_MODEL}"
            -I"${CMAKE_SOURCE_DIR}/include"
    DEPENDS ${CPPHDL_TEST_TARGET} "${CPPHDL_OPTIMIZE_THREADS_MODEL}"
    VERBATIM)

add_executable(combs_optimize_threads
    "${CMAKE_CURRENT_SOURCE_DIR}/combs/OptimizeThreads.cpp"
    "${CPPHDL_OPTIMIZE_THREADS_DIR}/OptimizeThreads_optimized_combs.cpp"
    "${CPPHDL_OPTIMIZE_THREADS_DIR}/OptimizeThreads_optimized_combs_thread_0_0_0.cpp"
    "${CPPHDL_OPTIMIZE_THREADS_DIR}/OptimizeThreads_optimized_combs_thread_0_1_0.cpp"
    "${CPPHDL_OPTIMIZE_THREADS_DIR}/OptimizeThreads_optimized_combs_thread_0_2_0.cpp"
    "${CPPHDL_OPTIMIZE_THREADS_DIR}/OptimizeThreads_optimized_combs_thread_0_3_0.cpp"
    "${CPPHDL_OPTIMIZE_THREADS_DIR}/OptimizeThreads_optimized_combs_work_0.cpp"
    "${CPPHDL_OPTIMIZE_THREADS_DIR}/OptimizeThreads_optimized_combs_strobe_0.cpp")
target_include_directories(combs_optimize_threads PRIVATE
    "${CMAKE_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/combs"
    "${CPPHDL_OPTIMIZE_THREADS_DIR}")
target_link_libraries(combs_optimize_threads PRIVATE Threads::Threads)
cpphdl_link_stdcxxexp_if_available(combs_optimize_threads)
target_compile_options(combs_optimize_threads PRIVATE "-fno-strict-aliasing")
target_compile_definitions(combs_optimize_threads PRIVATE
    CPPHDL_OPTIMIZE_THREADS_DIR="${CPPHDL_OPTIMIZE_THREADS_DIR}")
set_target_properties(combs_optimize_threads PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/bin")
add_test(NAME combs_optimize_threads
    COMMAND "$<TARGET_FILE:combs_optimize_threads>")
add_test(NAME combs_optimize_threads_cli
    COMMAND ${CMAKE_COMMAND}
            -DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>
            -DSOURCE=${CPPHDL_OPTIMIZE_THREADS_MODEL}
            -DINCLUDE_DIR=${CMAKE_SOURCE_DIR}/include
            -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/generated_combs_optimize_threads_cli
            -P ${CMAKE_CURRENT_SOURCE_DIR}/combs/ExpectOptimizeThreadsFailure.cmake)
add_test(NAME combs_optimize_threads_imbalance
    COMMAND ${CMAKE_COMMAND}
            -DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>
            -DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/combs/OptimizeThreadsImbalanced.h
            -DINCLUDE_DIR=${CMAKE_SOURCE_DIR}/include
            -DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/generated_combs_optimize_threads_imbalance
            -P ${CMAKE_CURRENT_SOURCE_DIR}/combs/CheckOptimizeThreadsImbalance.cmake)

set(CPPHDL_OPTIMIZE_MATH_MODEL
    "${CMAKE_CURRENT_SOURCE_DIR}/combs/OptimizeMath.h")
set(CPPHDL_OPTIMIZE_MATH_BASELINE_DIR
    "${CMAKE_CURRENT_BINARY_DIR}/generated_combs_optimize_math_baseline")
set(CPPHDL_OPTIMIZE_MATH_COMBS_DIR
    "${CMAKE_CURRENT_BINARY_DIR}/generated_combs_optimize_math_combs")
set(CPPHDL_OPTIMIZE_MATH_L1_DIR
    "${CMAKE_CURRENT_BINARY_DIR}/generated_combs_optimize_math_l1")

function(cpphdl_generate_optimize_math_fixture directory output_var mode)
    set(generated
        "${directory}/OptimizeMath_optimized_combs.cpp"
        "${directory}/OptimizeMath_optimized_combs.h"
        "${directory}/OptimizeMath_optimized_combs_internal.h"
        "${directory}/OptimizeMath_optimized_combs_0.cpp"
        "${directory}/OptimizeMath_optimized_combs_work_0.cpp"
        "${directory}/OptimizeMath_optimized_combs_strobe_0.cpp")
    add_custom_command(
        OUTPUT ${generated}
        COMMAND ${CMAKE_COMMAND} -E make_directory "${directory}"
        COMMAND "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "${mode}" OptimizeMath ${ARGN}
                --generated-dir "${directory}"
                "${CPPHDL_OPTIMIZE_MATH_MODEL}"
                -I"${CMAKE_SOURCE_DIR}/include"
        DEPENDS ${CPPHDL_TEST_TARGET} "${CPPHDL_OPTIMIZE_MATH_MODEL}"
        VERBATIM)
    set(${output_var} ${generated} PARENT_SCOPE)
endfunction()

cpphdl_generate_optimize_math_fixture(
    "${CPPHDL_OPTIMIZE_MATH_BASELINE_DIR}"
    CPPHDL_OPTIMIZE_MATH_BASELINE_GENERATED
    --optimize-combs-l1)
cpphdl_generate_optimize_math_fixture(
    "${CPPHDL_OPTIMIZE_MATH_COMBS_DIR}"
    CPPHDL_OPTIMIZE_MATH_COMBS_GENERATED
    --optimize-combs --optimize-math)
cpphdl_generate_optimize_math_fixture(
    "${CPPHDL_OPTIMIZE_MATH_L1_DIR}"
    CPPHDL_OPTIMIZE_MATH_L1_GENERATED
    --optimize-combs-l1 --optimize-math)

add_custom_target(combs_optimize_math_generated
    DEPENDS ${CPPHDL_OPTIMIZE_MATH_BASELINE_GENERATED}
            ${CPPHDL_OPTIMIZE_MATH_COMBS_GENERATED}
            ${CPPHDL_OPTIMIZE_MATH_L1_GENERATED})
add_executable(combs_optimize_math
    "${CMAKE_CURRENT_SOURCE_DIR}/combs/OptimizeMath.cpp"
    "${CPPHDL_OPTIMIZE_MATH_L1_DIR}/OptimizeMath_optimized_combs.cpp"
    "${CPPHDL_OPTIMIZE_MATH_L1_DIR}/OptimizeMath_optimized_combs_0.cpp"
    "${CPPHDL_OPTIMIZE_MATH_L1_DIR}/OptimizeMath_optimized_combs_work_0.cpp"
    "${CPPHDL_OPTIMIZE_MATH_L1_DIR}/OptimizeMath_optimized_combs_strobe_0.cpp")
add_dependencies(combs_optimize_math combs_optimize_math_generated)
target_include_directories(combs_optimize_math PRIVATE
    "${CMAKE_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/combs"
    "${CPPHDL_OPTIMIZE_MATH_L1_DIR}")
cpphdl_link_stdcxxexp_if_available(combs_optimize_math)
cpphdl_add_host_opt_flags(combs_optimize_math)
target_compile_options(combs_optimize_math PRIVATE "-fno-strict-aliasing")
target_compile_definitions(combs_optimize_math PRIVATE
    CPPHDL_OPTIMIZE_MATH_BASELINE_DIR="${CPPHDL_OPTIMIZE_MATH_BASELINE_DIR}"
    CPPHDL_OPTIMIZE_MATH_COMBS_DIR="${CPPHDL_OPTIMIZE_MATH_COMBS_DIR}"
    CPPHDL_OPTIMIZE_MATH_L1_DIR="${CPPHDL_OPTIMIZE_MATH_L1_DIR}")
set_target_properties(combs_optimize_math PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/bin")
add_test(NAME combs_optimize_math COMMAND "$<TARGET_FILE:combs_optimize_math>")

add_executable(combs_optimize_math_combs
    "${CMAKE_CURRENT_SOURCE_DIR}/combs/OptimizeMath.cpp"
    "${CPPHDL_OPTIMIZE_MATH_COMBS_DIR}/OptimizeMath_optimized_combs.cpp"
    "${CPPHDL_OPTIMIZE_MATH_COMBS_DIR}/OptimizeMath_optimized_combs_0.cpp"
    "${CPPHDL_OPTIMIZE_MATH_COMBS_DIR}/OptimizeMath_optimized_combs_work_0.cpp"
    "${CPPHDL_OPTIMIZE_MATH_COMBS_DIR}/OptimizeMath_optimized_combs_strobe_0.cpp")
add_dependencies(combs_optimize_math_combs combs_optimize_math_generated)
target_include_directories(combs_optimize_math_combs PRIVATE
    "${CMAKE_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/combs"
    "${CPPHDL_OPTIMIZE_MATH_COMBS_DIR}")
cpphdl_link_stdcxxexp_if_available(combs_optimize_math_combs)
cpphdl_add_host_opt_flags(combs_optimize_math_combs)
target_compile_options(combs_optimize_math_combs PRIVATE "-fno-strict-aliasing")
target_compile_definitions(combs_optimize_math_combs PRIVATE
    CPPHDL_OPTIMIZE_MATH_BASELINE_DIR="${CPPHDL_OPTIMIZE_MATH_BASELINE_DIR}"
    CPPHDL_OPTIMIZE_MATH_COMBS_DIR="${CPPHDL_OPTIMIZE_MATH_COMBS_DIR}"
    CPPHDL_OPTIMIZE_MATH_L1_DIR="${CPPHDL_OPTIMIZE_MATH_L1_DIR}")
set_target_properties(combs_optimize_math_combs PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/bin")
add_test(NAME combs_optimize_math_combs
    COMMAND "$<TARGET_FILE:combs_optimize_math_combs>")

add_test(NAME combs_optimize_math_requires_combs
    COMMAND ${CMAKE_COMMAND}
            -DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>
            -DSOURCE=${CPPHDL_OPTIMIZE_MATH_MODEL}
            -DINCLUDE_DIR=${CMAKE_SOURCE_DIR}/include
            -P ${CMAKE_CURRENT_SOURCE_DIR}/combs/ExpectOptimizeMathFailure.cmake)
