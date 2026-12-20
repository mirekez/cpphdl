file(GLOB TRIBE_L2_CACHE_TEST_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*_test.cpp"
)

set(TRIBE_L2_CACHE_TEST_RUNTIME
    "${CMAKE_CURRENT_SOURCE_DIR}/L2CacheTestRuntime.cpp"
)

foreach(src ${TRIBE_L2_CACHE_TEST_SOURCES})
    get_filename_component(name ${src} NAME_WE)
    set(target_name "cache_l2_${name}")

    add_executable(${target_name} ${src} ${TRIBE_L2_CACHE_TEST_RUNTIME})

    set_target_properties(${target_name} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_CURRENT_BINARY_DIR}
        RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_CURRENT_BINARY_DIR}
    )

    target_include_directories(${target_name} PRIVATE
        "${CMAKE_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/.."
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../common"
        "${CMAKE_SOURCE_DIR}/examples/axi"
    )

    cpphdl_add_host_opt_flags(${target_name})
    target_compile_options(${target_name} PRIVATE "-fno-strict-aliasing")
    cpphdl_link_stdcxxexp_if_available(${target_name})

    add_test(
        NAME ${target_name}
        COMMAND "$<TARGET_FILE:${target_name}>"
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(${target_name} PROPERTIES TIMEOUT 60)
endforeach()

cpphdl_strip_test_executable_properties()
