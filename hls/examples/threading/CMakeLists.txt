add_hls_native(hls_threading_llm ThreadedLlm.cpp)
add_test(NAME hls_threading_llm_native COMMAND "${HLS_NATIVE_BINARY}")
set_tests_properties(hls_threading_llm_native PROPERTIES LABELS "hls;llm;threading")
if(HLS_VERILATOR)
    add_test(NAME hls_threading_llm_rtl
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/Run.py"
            --cpphdl "$<TARGET_FILE:${CPPHDL_TEST_TARGET}>" --cxx "${CPPHDL_TEST_CXX}"
            --verilator "${HLS_VERILATOR}" --work "${CMAKE_CURRENT_BINARY_DIR}/rtl-test"
            -- ${HLS_PARSE_FLAGS})
    set_tests_properties(hls_threading_llm_rtl PROPERTIES TIMEOUT 600 LABELS "hls;llm;threading;rtl")
endif()
