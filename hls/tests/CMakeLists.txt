find_program(HLS_VERILATOR NAMES verilator HINTS "${CMAKE_SOURCE_DIR}/.conda/bin")
find_program(HLS_MAKE NAMES gmake make REQUIRED)
add_custom_target(hls_tests DEPENDS ${CPPHDL_TEST_TARGET})
find_package(Python3 COMPONENTS Interpreter REQUIRED)
find_program(HLS_YOSYS NAMES yosys)
find_program(HLS_JQ NAMES jq)
if(HLS_YOSYS AND HLS_JQ)
    add_test(NAME hls_enabled_delay_storage
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/EnabledDelayStorage.sh"
            "${HLS_YOSYS}" "${CMAKE_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/enabled-delay-storage" "${Python3_EXECUTABLE}")
    set_tests_properties(hls_enabled_delay_storage PROPERTIES TIMEOUT 60 LABELS "hls;memory;replacement")
endif()
add_test(NAME hls_fp32_mac_direct_native_graph
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/Fp32MacDirectChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/fp32-mac-direct")
set_tests_properties(hls_fp32_mac_direct_native_graph PROPERTIES TIMEOUT 1200 LABELS "hls;native;replacement")
find_program(HLS_HDLCPP NAMES hdlcpp HINTS "${CMAKE_BINARY_DIR}/hdlcpp" "${CMAKE_SOURCE_DIR}/build/hdlcpp")
if(HLS_HDLCPP)
    add_test(NAME hls_ram_storage_policy
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/RamStoragePolicy.sh"
            "${HLS_HDLCPP}" "${CPPHDL_TEST_CXX}" "${CMAKE_SOURCE_DIR}"
            "${CMAKE_CURRENT_BINARY_DIR}/ram-storage-policy")
    set_tests_properties(hls_ram_storage_policy PROPERTIES TIMEOUT 300 LABELS "hls;native;memory")
    add_test(NAME hls_openmp_type_aliases_native_graph
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/OpenMPTypeAliases.sh"
            "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "${HLS_HDLCPP}" "${CMAKE_SOURCE_DIR}"
            "${CPPHDL_TEST_CXX}" "${CMAKE_CURRENT_BINARY_DIR}/openmp-type-aliases")
    set_tests_properties(hls_openmp_type_aliases_native_graph PROPERTIES TIMEOUT 600 LABELS "hls;openmp;native")
    add_test(NAME hls_fp32_reduction_retimed_replacement
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/Fp32ReductionPipelineChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --hdlcpp "${HLS_HDLCPP}" --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/fp32-reduction-retimed")
    set_tests_properties(hls_fp32_reduction_retimed_replacement PROPERTIES TIMEOUT 1800 LABELS "hls;retiming;replacement")
    add_test(NAME hls_fp32_reduction_simulation_branches
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/Fp32ReductionBranchesChecks.py"
            --hdlcpp "${HLS_HDLCPP}" --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/fp32-reduction-branches")
    set_tests_properties(hls_fp32_reduction_simulation_branches PROPERTIES TIMEOUT 1800 LABELS "hls;native;replacement")
    add_test(NAME hls_fp32_mac_simulation_branches
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/Fp32MacBranchesChecks.py"
            --hdlcpp "${HLS_HDLCPP}" --cxx "${CPPHDL_TEST_CXX}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/fp32-mac-branches")
    set_tests_properties(hls_fp32_mac_simulation_branches PROPERTIES TIMEOUT 1200 LABELS "hls;native;replacement")
    add_test(NAME hls_fp32_mac_direct_rtl_equivalence
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/Fp32MacDirectChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}" --hdlcpp "${HLS_HDLCPP}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/fp32-mac-direct-rtl")
    set_tests_properties(hls_fp32_mac_direct_rtl_equivalence PROPERTIES TIMEOUT 1200 LABELS "hls;native;replacement")
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    add_test(NAME hls_pipeline_replacement_native_graph
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/PipelineReplacementChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --hdlcpp "${HLS_HDLCPP}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/pipeline-replacement"
            --cxx "${CPPHDL_TEST_CXX}")
    set_tests_properties(hls_pipeline_replacement_native_graph PROPERTIES TIMEOUT 600 LABELS "hls;retiming;replacement")
    add_test(NAME hls_fp32_mac_replacement_native_graph
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/PipelineReplacementChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --hdlcpp "${HLS_HDLCPP}" --fp32
            --work "${CMAKE_CURRENT_BINARY_DIR}/fp32-mac-replacement"
            --cxx "${CPPHDL_TEST_CXX}")
    set_tests_properties(hls_fp32_mac_replacement_native_graph PROPERTIES TIMEOUT 1200 LABELS "hls;retiming;replacement")
endif()
include(Libcxx.cmake)
add_executable(hls_pipeline_replacement_metadata PipelineReplacementMetadata.cpp)
target_include_directories(hls_pipeline_replacement_metadata PRIVATE "${CMAKE_SOURCE_DIR}/include")
target_compile_definitions(hls_pipeline_replacement_metadata PRIVATE CPPHDL_GRAPH_CORE_ONLY)
set_target_properties(hls_pipeline_replacement_metadata PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_dependencies(hls_tests hls_pipeline_replacement_metadata)
add_test(NAME hls_pipeline_replacement_metadata COMMAND hls_pipeline_replacement_metadata)
add_executable(hls_fp32_mac "${CMAKE_SOURCE_DIR}/tests/ExampleMain.cpp")
target_compile_definitions(hls_fp32_mac PRIVATE MAINFILE)
target_compile_options(hls_fp32_mac PRIVATE -include "${CMAKE_SOURCE_DIR}/lib/math/Fp32Mac.h")
target_include_directories(hls_fp32_mac PRIVATE "${CMAKE_SOURCE_DIR}/include")
set_target_properties(hls_fp32_mac PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_dependencies(hls_tests hls_fp32_mac)
add_test(NAME hls_fp32_mac COMMAND hls_fp32_mac)
add_executable(hls_fp_add_modes FpAddModes.cpp)
target_link_libraries(hls_fp_add_modes PRIVATE cpphdl::runtime)
target_compile_features(hls_fp_add_modes PRIVATE cxx_std_17)
add_dependencies(hls_tests hls_fp_add_modes)
add_test(NAME hls_fp_add_modes COMMAND hls_fp_add_modes)
add_executable(hls_fp32_math Fp32Math.cpp)
set_target_properties(hls_fp32_math PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_compile_options(hls_fp32_math PRIVATE -ffp-contract=off)
add_dependencies(hls_tests hls_fp32_math)
add_test(NAME hls_fp32_math COMMAND hls_fp32_math)
add_executable(hls_fp32_add_narrow Fp32AddNarrow.cpp)
target_include_directories(hls_fp32_add_narrow PRIVATE "${CMAKE_SOURCE_DIR}")
set_target_properties(hls_fp32_add_narrow PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_dependencies(hls_tests hls_fp32_add_narrow)
add_test(NAME hls_fp32_add_narrow COMMAND hls_fp32_add_narrow)
add_executable(hls_float_convert_narrow FloatConvertNarrow.cpp)
target_include_directories(hls_float_convert_narrow PRIVATE "${CMAKE_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/include")
set_target_properties(hls_float_convert_narrow PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_dependencies(hls_tests hls_float_convert_narrow)
add_test(NAME hls_float_convert_narrow COMMAND hls_float_convert_narrow)
add_hls_native(hls_narrow_math_pipeline NarrowMathPipeline.cpp PIPELINE_STAGES=3)
add_test(NAME hls_narrow_math_pipeline_native COMMAND "${HLS_NATIVE_BINARY}")
if(HLS_VERILATOR)
    foreach(flow rtl gates)
        set(narrow_synth OFF)
        if(flow STREQUAL "gates")
            set(narrow_synth ON)
        endif()
        add_test(NAME hls_narrow_math_pipeline_${flow} COMMAND "${CMAKE_COMMAND}"
            "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/narrow-math-${flow}" -DSTAGES=3
            "-DSYNTH=${narrow_synth}" -DSOURCE=NarrowMathPipeline.cpp
            "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DVERILATOR=${HLS_VERILATOR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/Pipeline.cmake")
        set_tests_properties(hls_narrow_math_pipeline_${flow} PROPERTIES TIMEOUT 300 LABELS "hls;math")
    endforeach()
endif()
foreach(top BankedRamTop RamPrimitiveTop MatrixTransferTop)
    set(ram_top ${top})
    if(top STREQUAL "RamPrimitiveTop")
        set(ram_top SynchronousRamExample)
    endif()
    if(top STREQUAL "BankedRamTop")
        set(ram_source hls/examples/dram/BankedRam.cpp)
    elseif(top STREQUAL "MatrixTransferTop")
        set(ram_source lib/memory/MatrixTransfer.h)
        set(ram_top cpphdl_examples_MatrixTransfer)
    else()
        set(ram_source lib/memory/SynchronousRam.h)
    endif()
    set(ram_flows native)
    if(HLS_VERILATOR)
        list(APPEND ram_flows rtl)
        if(NOT top STREQUAL "MatrixTransferTop")
            list(APPEND ram_flows gates)
        endif()
    endif()
    foreach(flow IN LISTS ram_flows)
        add_test(NAME hls_${top}_${flow} COMMAND "${CMAKE_COMMAND}"
            "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
            "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/${top}-${flow}"
            "-DVERILATOR=${HLS_VERILATOR}" "-DSOURCE=${ram_source}" "-DTOP=${ram_top}" "-DFLOW=${flow}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/Ram.cmake")
        set_tests_properties(hls_${top}_${flow} PROPERTIES TIMEOUT 300 LABELS "hls;memory")
    endforeach()
endforeach()
foreach(stages 1 3)
    add_hls_native(hls_pipeline_array_${stages} PipelineArray.cpp PIPELINE_STAGES=${stages})
    add_test(NAME hls_pipeline_array_${stages}_native COMMAND "${HLS_NATIVE_BINARY}")
    if(HLS_VERILATOR)
        add_test(NAME hls_pipeline_array_${stages}_verilator COMMAND "${CMAKE_COMMAND}"
            "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/pipeline-array-${stages}" "-DSTAGES=${stages}"
            -DSOURCE=PipelineArray.cpp "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DVERILATOR=${HLS_VERILATOR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/Pipeline.cmake")
        set_tests_properties(hls_pipeline_array_${stages}_verilator PROPERTIES TIMEOUT 180)
    endif()
endforeach()
add_test(NAME hls_pipeline_array_alias
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/PipelineArrayAliasChecks.py"
        --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
        --source "${CMAKE_CURRENT_SOURCE_DIR}/PipelineArrayAlias.cpp"
        --verilator "${HLS_VERILATOR}"
        --work "${CMAKE_CURRENT_BINARY_DIR}/pipeline-array-alias")
set_tests_properties(hls_pipeline_array_alias PROPERTIES TIMEOUT 600 LABELS "hls;pipeline;memory;retiming")
if(HLS_VERILATOR)
    add_test(NAME hls_nested_replacement
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/NestedReplacementChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${HLS_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/nested-replacement")
    set_tests_properties(hls_nested_replacement PROPERTIES TIMEOUT 1200 LABELS "hls;pipeline;memory;retiming;replacement")
    add_test(NAME hls_wide_external_memory
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/WideMemoryChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${HLS_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/wide-external-memory")
    set_tests_properties(hls_wide_external_memory PROPERTIES TIMEOUT 1200 LABELS "hls;memory;retiming;wide")
    add_test(NAME hls_concurrent_external_reads
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/ConcurrentReadsChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${HLS_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/concurrent-external-reads")
    set_tests_properties(hls_concurrent_external_reads PROPERTIES TIMEOUT 3600 LABELS "hls;memory;retiming;concurrent")
    add_test(NAME hls_concurrent_read_safety
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/ConcurrentReadsSafetyChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${HLS_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/concurrent-read-safety")
    set_tests_properties(hls_concurrent_read_safety PROPERTIES TIMEOUT 3600 LABELS "hls;memory;retiming;concurrent")
    add_test(NAME hls_concurrent_wide_reads
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/ConcurrentWideReadsChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${HLS_VERILATOR}"
            --work "${CMAKE_CURRENT_BINARY_DIR}/concurrent-wide-reads")
    set_tests_properties(hls_concurrent_wide_reads PROPERTIES TIMEOUT 3600 LABELS "hls;memory;retiming;wide;concurrent")
endif()
add_hls_native(hls_pipeline_predicate PipelinePredicate.cpp PIPELINE_STAGES=1)
add_test(NAME hls_pipeline_predicate_native COMMAND "${HLS_NATIVE_BINARY}")
if(HLS_VERILATOR)
    add_test(NAME hls_pipeline_predicate_verilator COMMAND "${CMAKE_COMMAND}"
        "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/pipeline-predicate" -DSTAGES=1
        -DSOURCE=PipelinePredicate.cpp "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DVERILATOR=${HLS_VERILATOR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/Pipeline.cmake")
    add_test(NAME hls_pipeline_predicate_synth_verilator COMMAND "${CMAKE_COMMAND}"
        "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/pipeline-predicate-synth" -DSTAGES=1 -DSYNTH=ON -DPERIOD_NS=4.0
        -DSOURCE=PipelinePredicate.cpp "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DVERILATOR=${HLS_VERILATOR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/Pipeline.cmake")
    set_tests_properties(hls_pipeline_predicate_verilator hls_pipeline_predicate_synth_verilator
        PROPERTIES TIMEOUT 600 LABELS "hls;pipeline;retiming")
endif()
if(HLS_VERILATOR)
    add_test(NAME hls_pipeline_array_synth_verilator COMMAND "${CMAKE_COMMAND}"
        "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/pipeline-array-synth" -DSTAGES=3 -DSYNTH=ON -DPERIOD_NS=2.0
        -DSOURCE=PipelineArray.cpp "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DVERILATOR=${HLS_VERILATOR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/Pipeline.cmake")
    set_tests_properties(hls_pipeline_array_synth_verilator PROPERTIES TIMEOUT 300)
endif()
foreach(stages 1 3 7)
    add_hls_native(hls_pipeline_${stages} Pipeline.cpp PIPELINE_STAGES=${stages})
    add_test(NAME hls_pipeline_${stages}_native COMMAND "${HLS_NATIVE_BINARY}")
    if(HLS_VERILATOR)
        add_test(NAME hls_pipeline_${stages}_verilator COMMAND "${CMAKE_COMMAND}"
            "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/pipeline-${stages}" "-DSTAGES=${stages}"
            "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DVERILATOR=${HLS_VERILATOR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/Pipeline.cmake")
        set_tests_properties(hls_pipeline_${stages}_verilator PROPERTIES TIMEOUT 180)
    endif()
endforeach()
foreach(stages 1 3 7)
    add_hls_native(hls_pipeline_feedback_${stages} PipelineFeedback.cpp PIPELINE_STAGES=${stages})
    add_test(NAME hls_pipeline_feedback_${stages}_native COMMAND "${HLS_NATIVE_BINARY}")
    if(HLS_VERILATOR)
        add_test(NAME hls_pipeline_feedback_${stages}_verilator COMMAND "${CMAKE_COMMAND}"
            "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/pipeline-feedback-${stages}" "-DSTAGES=${stages}"
            -DSOURCE=PipelineFeedback.cpp "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DVERILATOR=${HLS_VERILATOR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/Pipeline.cmake")
        set_tests_properties(hls_pipeline_feedback_${stages}_verilator PROPERTIES TIMEOUT 180)
    endif()
endforeach()
if(HLS_VERILATOR)
    # Tighten the period below the existing three-stage schedule so this
    # fixture exercises added latency as well as II=1 and gate behavior.
    add_test(NAME hls_pipeline_synth_verilator COMMAND "${CMAKE_COMMAND}"
        "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/pipeline-synth" -DSTAGES=3 -DSYNTH=ON -DPERIOD_NS=1.4
        -DSOURCE=PipelineFeedback.cpp "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DVERILATOR=${HLS_VERILATOR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/Pipeline.cmake")
    set_tests_properties(hls_pipeline_synth_verilator PROPERTIES TIMEOUT 300)
    add_test(NAME hls_pipeline_feedback_graph_verilator COMMAND "${CMAKE_COMMAND}"
        "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/pipeline-feedback-graph" -DSTAGES=3 -DGRAPH=ON
        -DSOURCE=PipelineFeedback.cpp "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DVERILATOR=${HLS_VERILATOR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/Pipeline.cmake")
    set_tests_properties(hls_pipeline_feedback_graph_verilator PROPERTIES TIMEOUT 240)
    add_test(NAME hls_pipeline_graph_verilator COMMAND "${CMAKE_COMMAND}"
        "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/pipeline-graph" -DSTAGES=3 -DGRAPH=ON
        "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DVERILATOR=${HLS_VERILATOR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/Pipeline.cmake")
    set_tests_properties(hls_pipeline_graph_verilator PROPERTIES TIMEOUT 240)
endif()
add_test(NAME hls_libcxx_runtime COMMAND "${CMAKE_CURRENT_BINARY_DIR}/libcxx-check")
add_test(NAME code_libcxx_headers COMMAND "${CMAKE_COMMAND}"
    "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
    "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/libcxx-headers"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/LibcxxHeaders.cmake")

function(add_delayed_test container)
    set(name hls_delayed_${container})
    set(shared_memory 0)
    set(block_ram 0)
    if(ARGC GREATER 1 AND ARGV1)
        set(shared_memory 1)
        string(APPEND name _shared_memory)
    endif()
    if(ARGC GREATER 2 AND ARGV2)
        set(block_ram 1)
        string(APPEND name _bram)
    endif()
    add_hls_native(${name} Delayed${container}.cpp HLS_SHARED_MEMORY=${shared_memory} HLS_BLOCK_RAM=${block_ram})
    add_test(NAME ${name}_native COMMAND "${HLS_NATIVE_BINARY}")
    if(HLS_VERILATOR)
        add_test(NAME ${name}_verilator COMMAND "${CMAKE_COMMAND}"
            "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
            "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/Delayed${container}.cpp"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/${name}-rtl"
            "-DSHARED_MEMORY=${shared_memory}"
            "-DBLOCK_RAM=${block_ram}"
            "-DTOOLCHAIN=${HLS_TOOLCHAIN}"
            "-DVERILATOR=${HLS_VERILATOR}" "-DMAKE=${HLS_MAKE}"
            "-DCXX=${CPPHDL_TEST_CXX}" -P "${CMAKE_SOURCE_DIR}/hls/tests/Delayed.cmake")
        if(container STREQUAL "Recursion" AND NOT shared_memory)
            # The unshared recursive bodies generate a much larger RTL model.
            set_tests_properties(${name}_verilator PROPERTIES TIMEOUT 600)
        else()
            set_tests_properties(${name}_verilator PROPERTIES TIMEOUT 240)
        endif()
    endif()
endfunction()
add_delayed_test(Recursion)
add_delayed_test(Recursion TRUE)
add_delayed_test(Recursion TRUE TRUE)
add_delayed_test(Reuse)
add_delayed_test(Reuse TRUE)
add_delayed_test(Reuse TRUE TRUE)
add_delayed_test(Sharing)
add_delayed_test(Sharing TRUE)
add_delayed_test(Sharing TRUE TRUE)
add_delayed_test(MemoryEffects)
add_delayed_test(MemoryEffects TRUE)
add_delayed_test(MemoryEffects TRUE TRUE)
add_delayed_test(Bindings)
add_delayed_test(Address)
add_delayed_test(Address TRUE)
add_delayed_test(Address TRUE TRUE)
add_delayed_test(Aggregates)
add_delayed_test(Overrides TRUE)
foreach(case RANGE 0 8)
    add_test(NAME hls_overrides_reject_${case} COMMAND "${CMAKE_COMMAND}"
        "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}" "-DCASE=${case}"
        "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/overrides-reject-${case}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/OverridesReject.cmake")
    set_tests_properties(hls_overrides_reject_${case} PROPERTIES TIMEOUT 60 LABELS "hls;expected-rejection")
endforeach()
foreach(case RANGE 0 22)
    if(case EQUAL 6)
        add_test(NAME hls_delayed_without_flag COMMAND "${CMAKE_COMMAND}"
            "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}" -DCASE=6
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/delayed-without-flag" "-DTOOLCHAIN=${HLS_TOOLCHAIN}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/DelayedReject.cmake")
        continue()
    endif()
    add_test(NAME hls_delayed_reject_${case} COMMAND "${CMAKE_COMMAND}"
        "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}" "-DCASE=${case}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/delayed-reject-${case}" "-DTOOLCHAIN=${HLS_TOOLCHAIN}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/DelayedReject.cmake")
    set_tests_properties(hls_delayed_reject_${case} PROPERTIES TIMEOUT 60 LABELS "hls;expected-rejection")
endforeach()

foreach(case RANGE 0 26)
    add_test(NAME hls_pipeline_reject_${case} COMMAND "${CMAKE_COMMAND}"
        "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}" "-DCASE=${case}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/pipeline-reject-${case}" "-DTOOLCHAIN=${HLS_TOOLCHAIN}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/PipelineReject.cmake")
    set_tests_properties(hls_pipeline_reject_${case} PROPERTIES TIMEOUT 60 LABELS "hls;expected-rejection")
endforeach()

add_subdirectory(std)
add_subdirectory(../examples/map "${CMAKE_BINARY_DIR}/hls/examples/map")
add_subdirectory(../examples/hft "${CMAKE_BINARY_DIR}/hls/examples/hft")
add_subdirectory(../examples/llm "${CMAKE_BINARY_DIR}/hls/examples/llm")
add_subdirectory(../examples/threading "${CMAKE_BINARY_DIR}/hls/examples/threading")
add_subdirectory(../examples/dram "${CMAKE_BINARY_DIR}/hls/examples/dram")
add_subdirectory(../examples/openmp "${CMAKE_BINARY_DIR}/hls/examples/openmp")
if(HLS_VERILATOR)
    foreach(tier raw mapped)
        set(nested_synth OFF)
        if(tier STREQUAL "mapped")
            set(nested_synth ON)
        endif()
        add_test(NAME hls_openmp_nested_packet_${tier} COMMAND "${CMAKE_COMMAND}"
            "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/openmp-nested-packet-${tier}"
            -DSTAGES=1 -DOPENMP=ON "-DSYNTH=${nested_synth}" -DPERIOD_NS=2.0
            -DSOURCE=OpenMPNestedPacket.cpp "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DVERILATOR=${HLS_VERILATOR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/Pipeline.cmake")
        set_tests_properties(hls_openmp_nested_packet_${tier} PROPERTIES TIMEOUT 600 LABELS "hls;openmp;retiming")
    endforeach()
endif()
foreach(case RANGE 0 43)
    add_test(NAME hls_openmp_reject_${case} COMMAND "${CMAKE_COMMAND}"
        "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}" "-DCASE=${case}"
        "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/openmp-reject-${case}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/OpenMPReject.cmake")
    set_tests_properties(hls_openmp_reject_${case} PROPERTIES TIMEOUT 60 LABELS "hls;openmp;expected-rejection")
endforeach()

add_test(NAME hls_openmp_atomic_nested COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/OpenMPAtomicChecks.py"
    --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
    --root "${CMAKE_SOURCE_DIR}" --work "${CMAKE_CURRENT_BINARY_DIR}/openmp-atomic-nested")
set_tests_properties(hls_openmp_atomic_nested PROPERTIES TIMEOUT 1200 LABELS "hls;openmp;replacement;retiming")

add_executable(hls_shared_blocks SharedBlocks_test.cpp ../SharedBlocks.cpp ../Combinational.cpp)
set_target_properties(hls_shared_blocks PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_dependencies(hls_tests hls_shared_blocks)
add_test(NAME hls_shared_blocks COMMAND hls_shared_blocks)
add_executable(hls_memory_effects MemoryEffects_test.cpp ../MemoryEffects.cpp)
set_target_properties(hls_memory_effects PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_dependencies(hls_tests hls_memory_effects)
add_test(NAME hls_memory_effects COMMAND hls_memory_effects)
add_hls_native(hls_memory_port MemoryPort.cpp)
add_test(NAME hls_memory_port_native COMMAND "${HLS_NATIVE_BINARY}")
add_hls_native(hls_external_pointer ExternalPointer.cpp)
add_test(NAME hls_external_pointer_native COMMAND "${HLS_NATIVE_BINARY}")
foreach(block 0 1)
    add_hls_native(hls_external_local_${block}_native_build ExternalLocalRam.cpp LOCAL_RAM_BLOCK=${block})
    add_test(NAME hls_external_local_${block}_native COMMAND "${HLS_NATIVE_BINARY}")
endforeach()
if(HLS_VERILATOR)
    foreach(flow rtl gates)
        foreach(block 0 1)
            set(synth OFF)
            if(flow STREQUAL "gates")
                set(synth ON)
            endif()
            add_test(NAME hls_external_local_${block}_${flow} COMMAND "${CMAKE_COMMAND}"
                "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
                "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/external-local-${block}-${flow}"
                "-DVERILATOR=${HLS_VERILATOR}" "-DCXX=${CPPHDL_TEST_CXX}" "-DSYNTH=${synth}"
                -DLOCAL_RAM=ON "-DLOCAL_BLOCK=${block}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/ExternalPointer.cmake")
            set_tests_properties(hls_external_local_${block}_${flow} PROPERTIES TIMEOUT 300)
        endforeach()
    endforeach()
    add_test(NAME hls_external_local_large_rtl COMMAND "${CMAKE_COMMAND}"
        "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
        "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/external-local-large"
        "-DVERILATOR=${HLS_VERILATOR}" -DLOCAL_RAM=ON -DLOCAL_BLOCK=1 -DLOCAL_BYTES=2049
        -P "${CMAKE_CURRENT_SOURCE_DIR}/ExternalPointer.cmake")
    set_tests_properties(hls_external_local_large_rtl PROPERTIES TIMEOUT 300)
    foreach(bytes 255 256 257 264)
        add_test(NAME hls_external_local_boundary_${bytes}_rtl COMMAND "${CMAKE_COMMAND}"
            "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
            "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/external-local-boundary-${bytes}"
            "-DVERILATOR=${HLS_VERILATOR}" -DLOCAL_RAM=ON -DLOCAL_BLOCK=1 "-DLOCAL_BYTES=${bytes}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/ExternalPointer.cmake")
        set_tests_properties(hls_external_local_boundary_${bytes}_rtl PROPERTIES TIMEOUT 300)
    endforeach()
    foreach(flow rtl gates)
        set(synth OFF)
        if(flow STREQUAL "gates")
            set(synth ON)
        endif()
        add_test(NAME hls_external_pointer_${flow} COMMAND "${CMAKE_COMMAND}"
            "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
            "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/external-pointer-${flow}"
            "-DVERILATOR=${HLS_VERILATOR}" "-DCXX=${CPPHDL_TEST_CXX}" "-DSYNTH=${synth}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/ExternalPointer.cmake")
        set_tests_properties(hls_external_pointer_${flow} PROPERTIES TIMEOUT 300)
    endforeach()
    add_test(NAME hls_override_policy_verilator COMMAND "${CMAKE_COMMAND}"
        "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
        "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/override-policy"
        "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/OverridePolicy.cpp"
        "-DBENCH=${CMAKE_CURRENT_SOURCE_DIR}/OverridePolicy.sv" -DTOP=OverridePolicyChecks
        "-DVERILATOR=${HLS_VERILATOR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/MemoryPort.cmake")
    set_tests_properties(hls_override_policy_verilator PROPERTIES TIMEOUT 120)
    add_test(NAME hls_memory_port_verilator COMMAND "${CMAKE_COMMAND}"
        "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
        "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/memory-port"
        "-DVERILATOR=${HLS_VERILATOR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/MemoryPort.cmake")
    set_tests_properties(hls_memory_port_verilator PROPERTIES TIMEOUT 120)
    add_test(NAME hls_memory_port_bram_verilator COMMAND "${CMAKE_COMMAND}"
        "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}"
        "-DTOOLCHAIN=${HLS_TOOLCHAIN}" "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/memory-port-bram"
        -DBLOCK_RAM=ON
        "-DVERILATOR=${HLS_VERILATOR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/MemoryPort.cmake")
    set_tests_properties(hls_memory_port_bram_verilator PROPERTIES TIMEOUT 120)
endif()
function(add_hls_test name source top)
    add_hls_native(${name} ${source} ${ARGN})
    add_test(NAME ${name} COMMAND "${HLS_NATIVE_BINARY}")
    string(REPLACE ";" " " definitions "${ARGN}")
    if(HLS_VERILATOR)
        add_test(NAME ${name}_verilator COMMAND "${CMAKE_COMMAND}"
            "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>"
            "-DROOT=${CMAKE_SOURCE_DIR}"
            "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/${source}"
            "-DTOP=${top}" "-DDEFINITIONS=${definitions}" "-DTOOLCHAIN=${HLS_TOOLCHAIN}"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/${name}-rtl"
            "-DVERILATOR=${HLS_VERILATOR}" "-DMAKE=${HLS_MAKE}"
            "-DCXX=${CPPHDL_TEST_CXX}" -P "${CMAKE_CURRENT_SOURCE_DIR}/Run.cmake")
        set_tests_properties(${name}_verilator PROPERTIES TIMEOUT 180)
    else()
        message(WARNING "Verilator unavailable: ${name}_verilator is not registered")
    endif()
endfunction()

add_hls_test(hls_thread_delayer Thread.cpp ThreadTop)
add_hls_test(hls_thread_pipeline Thread.cpp ThreadTop THREAD_PIPELINE=1)
foreach(depth IN ITEMS 2 8)
    add_hls_test(hls_thread_fifo_${depth} ThreadFifo.cpp ThreadFifoTop FIFO_DEPTH=${depth})
endforeach()
set(thread_tests hls_thread_delayer hls_thread_pipeline hls_thread_fifo_2 hls_thread_fifo_8)
foreach(name IN LISTS thread_tests)
    set_tests_properties(${name} PROPERTIES LABELS "hls;threading;native")
    if(HLS_VERILATOR)
        set_tests_properties(${name}_verilator PROPERTIES LABELS "hls;threading;rtl")
    endif()
endforeach()
add_custom_target(hls_threading_checks DEPENDS ${CPPHDL_TEST_TARGET} hls_threading_llm ${thread_tests})

add_hls_test(hls_recursion Recursion.cpp Recursion)
add_hls_test(hls_static_helper StaticHelper.cpp StaticHelper)
add_hls_test(hls_sram Sram.cpp SramTop)
foreach(case RANGE 0 5)
    set(test_name hls_recursion_reject_${case})
    if(case EQUAL 5)
        set(test_name hls_recursion_default_auto)
    endif()
    add_test(NAME ${test_name} COMMAND "${CMAKE_COMMAND}"
        "-DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" "-DROOT=${CMAKE_SOURCE_DIR}" "-DCASE=${case}"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/reject-${case}" "-DTOOLCHAIN=${HLS_TOOLCHAIN}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/Reject.cmake")
endforeach()

if(HLS_VERILATOR)
    add_test(NAME hls_source_call_pipeline
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/SourceCallChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${HLS_VERILATOR}" --replace-output --work "${CMAKE_CURRENT_BINARY_DIR}/source-call-pipeline")
    set_tests_properties(hls_source_call_pipeline PROPERTIES TIMEOUT 2400 LABELS "hls;openmp;retiming;memory")
    add_test(NAME hls_source_read_pipeline
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/SourceReadChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${HLS_VERILATOR}" --replace-output --work "${CMAKE_CURRENT_BINARY_DIR}/source-read-pipeline")
    set_tests_properties(hls_source_read_pipeline PROPERTIES TIMEOUT 2400 LABELS "hls;openmp;retiming;memory")
    add_test(NAME hls_source_write_pipeline
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/SourceWriteChecks.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${HLS_VERILATOR}" --replace-output --work "${CMAKE_CURRENT_BINARY_DIR}/source-write-pipeline")
    set_tests_properties(hls_source_write_pipeline PROPERTIES TIMEOUT 2400 LABELS "hls;retiming;memory")
    # Every case builds native, raw RTL, and mapped RTL models independently.
    foreach(first RANGE 0 18 6)
        math(EXPR last "${first} + 5")
        set(name hls_source_loop_pipeline)
        if(first GREATER 0)
            string(APPEND name "_${first}_${last}")
        endif()
        set(cases)
        foreach(case RANGE ${first} ${last})
            list(APPEND cases ${case})
        endforeach()
        add_test(NAME ${name}
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/SourceLoopChecks.py"
                --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
                --verilator "${HLS_VERILATOR}" --cases ${cases} --replace-output
                --work "${CMAKE_CURRENT_BINARY_DIR}/source-loop-pipeline-${first}-${last}")
        set_tests_properties(${name} PROPERTIES TIMEOUT 2400 PROCESSORS 2
            LABELS "hls;openmp;retiming;memory")
    endforeach()
endif()

cpphdl_strip_test_executable_properties()
