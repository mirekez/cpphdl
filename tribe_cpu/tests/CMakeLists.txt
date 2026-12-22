find_package(Python3 REQUIRED COMPONENTS Interpreter)
get_filename_component(TRIBE_PYTHON_BIN_DIR "${Python3_EXECUTABLE}" DIRECTORY)

add_test(
    NAME scripts_RiscvArchConfig
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_riscv_arch_config.py"
)

add_test(NAME scripts_RiscvDependencies
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_riscv_dependencies.py")
set_tests_properties(scripts_RiscvDependencies PROPERTIES TIMEOUT 60)

add_test(NAME scripts_RiscvToolchain
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_riscv_toolchain.py"
        --cxx "${CPPHDL_TEST_CXX}" --work "${CMAKE_CURRENT_BINARY_DIR}/toolchain-checks")
set_tests_properties(scripts_RiscvToolchain PROPERTIES TIMEOUT 120)

add_test(NAME L1Cache_test_lifecycle
    COMMAND "${CMAKE_COMMAND}"
        -DCPPHDL=$<TARGET_FILE:${CPPHDL_TEST_TARGET}>
        -DSOURCE_ROOT=${CMAKE_SOURCE_DIR}
        -DWORK=${CMAKE_CURRENT_BINARY_DIR}/ctest/L1Cache_test_lifecycle
        -P ${CMAKE_CURRENT_SOURCE_DIR}/scripts/check_l1_lifecycle.cmake)
set_tests_properties(L1Cache_test_lifecycle PROPERTIES TIMEOUT 60)

set(TRIBE_CTEST_ENVIRONMENT
    "CPPHDL_TOOLCHAIN_ARGS=${CPPHDL_TOOLCHAIN_ARGS};TRIBE_KEEP_WORKDIR=1;CPPHDL_BUILD_DIR=${CMAKE_BINARY_DIR}"
)

set(TRIBE_TEST_ALL_SCRIPT "${CMAKE_BINARY_DIR}/tribe_cpu/.test_all.sh")
file(WRITE "${TRIBE_TEST_ALL_SCRIPT}" [=[
#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$ROOT"

ARGS=()
for ARG in "$@"; do
    case "$ARG" in
        --noveril)
            ARGS+=("$ARG")
            ;;
        -h|--help)
            echo "usage: $0 [--noveril]"
            exit 0
            ;;
        *)
            echo "Unknown option: $ARG" >&2
            echo "usage: $0 [--noveril]" >&2
            exit 2
            ;;
    esac
done

DIR="tests"
if [[ ! -d "$DIR" ]]; then
    echo "Missing tests directory: $ROOT/$DIR" >&2
    exit 1
fi

BUILD_DIR="$(cd "$ROOT/.." && pwd)"
while IFS= read -r -d '' EXE; do
    TARGET_NAME="$(basename "$EXE")"
    make -C "$BUILD_DIR" "$TARGET_NAME"
done < <(find "$DIR" -maxdepth 1 -type f -perm -111 ! -name '*.elf' ! -name 'Linux_test' -print0 | sort -z)

while IFS= read -r -d '' EXE; do
    echo "==> ${EXE}"
    EXE_DIR="$(dirname "$EXE")"
    EXE_NAME="$(basename "$EXE")"
    (cd "$EXE_DIR" && "./$EXE_NAME" "${ARGS[@]}")
done < <(find "$DIR" -maxdepth 1 -type f -perm -111 ! -name '*.elf' ! -name 'Linux_test' -print0 | sort -z)
]=])
file(CHMOD "${TRIBE_TEST_ALL_SCRIPT}"
    PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)

set(TRIBE_RISCV_TOOLCHAIN_RUNNER "${CMAKE_CURRENT_BINARY_DIR}/run_if_riscv_toolchain.sh")
get_filename_component(TRIBE_HOST_TOOLS_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)
file(WRITE "${TRIBE_RISCV_TOOLCHAIN_RUNNER}"
    "#!/usr/bin/env bash\nset -euo pipefail\n\n"
    "# CTest test-specific ENVIRONMENT properties intentionally replace one another.\n"
    "# Always expose the configured host-tool directory so the conda Verilator\n"
    "# used to build C++HDL remains available to every native/RTL regression.\n"
    "export PATH=\"${TRIBE_HOST_TOOLS_DIR}:\${PATH}\"\n\n")
file(APPEND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" [=[

# Normalize the toolchain location for nested Python/shell harnesses.  Merely
# finding $HOME/riscv here is insufficient: run_spike_fragments.py and the
# architectural-test makefiles perform their own PATH lookups after this
# wrapper has exec'd them.
if [[ -n "${RISCV_HOME:-}" && -d "${RISCV_HOME}/bin" ]]; then
    export PATH="${RISCV_HOME}/bin:${PATH}"
elif [[ -n "${RISCV:-}" && -d "${RISCV}/bin" ]]; then
    export RISCV_HOME="${RISCV}"
    export PATH="${RISCV}/bin:${PATH}"
elif [[ -d "${HOME}/riscv/bin" ]]; then
    export RISCV_HOME="${HOME}/riscv"
    export RISCV="${HOME}/riscv"
    export PATH="${HOME}/riscv/bin:${PATH}"
fi

have_tool()
{
    local name="$1"

    if [[ -n "${RISCV_HOME:-}" && -x "${RISCV_HOME}/bin/${name}" ]]; then
        return 0
    fi
    if command -v "${name}" >/dev/null 2>&1; then
        return 0
    fi
    if [[ -n "${RISCV:-}" && -x "${RISCV}/bin/${name}" ]]; then
        return 0
    fi
    # Match tribe_build_baremetal.sh's final lookup.  CTest deliberately uses a
    # small per-test environment, so a toolchain installed by
    # .load_sail_riscv_sim.sh/.load_spike.sh under $HOME/riscv may not be on
    # PATH and must not make every Tribe regression silently report "Skipped".
    [[ -x "${HOME}/riscv/bin/${name}" ]]
}

if ! have_tool riscv32-unknown-elf-gcc || ! have_tool riscv32-unknown-elf-g++; then
    echo "SKIP: no RISC-V toolchain found in RISCV_HOME, PATH, RISCV, or $HOME/riscv"
    exit 77
fi

exec "$@"
]=])
file(CHMOD "${TRIBE_RISCV_TOOLCHAIN_RUNNER}"
    PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)

file(GLOB TRIBE_TEST_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
)

list(APPEND TRIBE_TEST_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/Linux_test.cpp"
)
list(REMOVE_DUPLICATES TRIBE_TEST_SOURCES)
list(FILTER TRIBE_TEST_SOURCES EXCLUDE REGEX "/spec_decode_tests\\.cpp$")
list(FILTER TRIBE_TEST_SOURCES EXCLUDE REGEX "/[.#][^/]*\\.cpp$")
list(FILTER TRIBE_TEST_SOURCES EXCLUDE REGEX "~$")

foreach(src ${TRIBE_TEST_SOURCES})
    get_filename_component(target_name ${src} NAME_WE)

    add_executable(${target_name} ${src})

    set_target_properties(${target_name} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_CURRENT_BINARY_DIR}
        RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_CURRENT_BINARY_DIR}
    )

    target_include_directories(${target_name} PRIVATE
        "${CMAKE_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/.."
        "${CMAKE_CURRENT_SOURCE_DIR}/../common"
        "${CMAKE_CURRENT_SOURCE_DIR}/../cache"
        "${CMAKE_CURRENT_SOURCE_DIR}/../devices"
        "${CMAKE_CURRENT_SOURCE_DIR}/../verif"
        "${CMAKE_CURRENT_SOURCE_DIR}/../spec"
        "${CMAKE_SOURCE_DIR}/examples/axi"
    )

    cpphdl_add_host_opt_flags(${target_name})
    target_compile_options(${target_name} PRIVATE
        "-fno-strict-aliasing"
    )
    set(tribe_main_smoke_tests
        Accelerator_test
        CLINT_test
        CPU_test
        Checkpoint_test
        Cpp_test
        EthGigDMA_test
        EthGigCPU_test
        EthGigMac_test
        IOUART_test
        MMU_TLB_Test
        Multicore_test
        NS16550A_test
        Perf_test
    )
    set(test_ram_bytes ${TRIBE_RAM_BYTES_CONFIG})
    set(test_io_region_size ${TRIBE_IO_REGION_SIZE_CONFIG})
    set(test_l2_axi_width "")
    if(target_name STREQUAL "Linux_test")
        set(test_ram_bytes 33554432)
        set(test_io_region_size 1048576)
        set(test_l2_axi_width 64)
        set(test_args --noveril --prepare-only)
    else()
        if(target_name STREQUAL "Checkpoint_test")
            # Checkpoint_test drives UART RX through the PLIC. The UART sits at
            # the IO base, but the PLIC claim/complete register is over 2 MiB
            # into IO space, so the default 64 KiB test aperture is too small.
            set(test_io_region_size 4194304)
        endif()
        if(target_name IN_LIST tribe_main_smoke_tests)
            # Standalone Tribe ELF smoke tests use the 64-bit cache/memory path.
            # The generated SystemVerilog and the Verilator harness must agree.
            set(test_l2_axi_width 64)
        endif()
        set(test_args --noveril)
    endif()
    if(target_name STREQUAL "L2Cache_test")
        # Keep the legacy one-pair run independent from the configured multi-CPU run.
        list(APPEND test_args --cpu-ports=1)
    endif()

    if(test_l2_axi_width)
        target_compile_definitions(${target_name} PRIVATE
            L2_AXI_WIDTH=${test_l2_axi_width}
            TRIBE_RAM_BYTES_CONFIG=${test_ram_bytes}
            TRIBE_IO_REGION_SIZE_CONFIG=${test_io_region_size}
        )
        set(cpphdl_extra_defines
            -DL2_AXI_WIDTH=${test_l2_axi_width}
            -DTRIBE_RAM_BYTES_CONFIG=${test_ram_bytes}
            -DTRIBE_IO_REGION_SIZE_CONFIG=${test_io_region_size}
        )
    else()
        target_compile_definitions(${target_name} PRIVATE
            TRIBE_RAM_BYTES_CONFIG=${test_ram_bytes}
            TRIBE_IO_REGION_SIZE_CONFIG=${test_io_region_size}
        )
        set(cpphdl_extra_defines
            -DTRIBE_RAM_BYTES_CONFIG=${test_ram_bytes}
            -DTRIBE_IO_REGION_SIZE_CONFIG=${test_io_region_size}
        )
    endif()

    cpphdl_link_stdcxxexp_if_available(${target_name})

    cpphdl_add_converter_dependency(${target_name})
    if(target_name STREQUAL "Accelerator_test"
        OR target_name STREQUAL "Checkpoint_test"
        OR target_name STREQUAL "CLINT_test"
        OR target_name STREQUAL "CPU_test"
        OR target_name STREQUAL "Cpp_test"
        OR target_name STREQUAL "EthGigCPU_test"
        OR target_name STREQUAL "IOUART_test"
        OR target_name STREQUAL "Linux_test"
        OR target_name STREQUAL "MMU_TLB_Test"
        OR target_name STREQUAL "Multicore_test"
        OR target_name STREQUAL "NS16550A_test"
        OR target_name STREQUAL "Perf_test")
        add_dependencies(${target_name} tribe64)
    endif()

    # Keep each target's generated RTL beside its private Verilator CTest
    # workspace. Several test sources specialize the same modules with
    # different preprocessor settings (notably Perf_test's CLINT divider), so
    # a shared generated/ directory makes parallel builds nondeterministic.
    set(verilator_ctest_work_dir "${CMAKE_CURRENT_BINARY_DIR}/ctest/${target_name}_verilator")
    file(MAKE_DIRECTORY "${verilator_ctest_work_dir}")

    set(verilator_source "${src}")
    if(target_name STREQUAL "L2Cache_test")
        # Extract the parameterized RTL from the DUT and RAM directly. The
        # native harness instantiates the whole test matrix in one translation unit.
        set(verilator_source "${verilator_ctest_work_dir}/L2CacheRtl.cpp")
        file(CONFIGURE OUTPUT "${verilator_source}" CONTENT [=[
#include "l2/L2Cache.h"
#include "Axi4Ram.h"
L2Cache<16384, 64, 32, 1, 32, 32, 4, 1> l2_cache;
Axi4Ram<32, 4, 256, 65536> l2_test_ram;
]=])
        set_property(TARGET ${target_name} APPEND PROPERTY LINK_DEPENDS "${verilator_source}")
    endif()

    add_custom_command(
        TARGET ${target_name}
        POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory generated
        COMMAND $<TARGET_FILE:${CPPHDL_TEST_TARGET}> "${verilator_source}" ${CPPHDL_TOOLCHAIN_ARG_LIST}
                ${TRIBE_CPPHDL_CLOCK_ARGS}
                ${TRIBE_CPPHDL_FEATURE_ARGS}
                ${cpphdl_extra_defines}
                -I ${CMAKE_SOURCE_DIR}/include
                -I ${CMAKE_CURRENT_SOURCE_DIR}/..
                -I ${CMAKE_CURRENT_SOURCE_DIR}/../common
                -I ${CMAKE_CURRENT_SOURCE_DIR}/../cache
                -I ${CMAKE_CURRENT_SOURCE_DIR}/../devices
                -I ${CMAKE_CURRENT_SOURCE_DIR}/../verif
                -I ${CMAKE_CURRENT_SOURCE_DIR}/../spec
                -I ${CMAKE_SOURCE_DIR}/examples/axi
        WORKING_DIRECTORY "${verilator_ctest_work_dir}"
    )

    set(ctest_work_dir "${CMAKE_CURRENT_BINARY_DIR}/ctest/${target_name}")
    file(MAKE_DIRECTORY "${ctest_work_dir}")
    add_test(
        NAME ${target_name}
        COMMAND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" "$<TARGET_FILE:${target_name}>" ${test_args}
        WORKING_DIRECTORY "${ctest_work_dir}"
    )
    set_tests_properties(${target_name} PROPERTIES
        SKIP_RETURN_CODE 77
        ENVIRONMENT "${TRIBE_CTEST_ENVIRONMENT}"
    )
    if(target_name STREQUAL "L2Cache_test")
        set(l2_multi_ctest_work_dir "${CMAKE_CURRENT_BINARY_DIR}/ctest/L2CacheMulti_test")
        file(MAKE_DIRECTORY "${l2_multi_ctest_work_dir}")
        add_test(
            NAME L2CacheMulti_test
            COMMAND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" "$<TARGET_FILE:${target_name}>"
                --noveril --cpu-ports=configured
            WORKING_DIRECTORY "${l2_multi_ctest_work_dir}"
        )
        set_tests_properties(L2CacheMulti_test PROPERTIES
            SKIP_RETURN_CODE 77
            ENVIRONMENT "${TRIBE_CTEST_ENVIRONMENT}"
        )
    endif()
    if(target_name STREQUAL "Perf_test")
        # Keep the native wall-time benchmark comparable to its optimized
        # baseline when the rest of the tree is built with Debug flags.
        if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
            target_compile_options(${target_name} PRIVATE "$<$<CONFIG:Debug>:-O2>")
        endif()
        set_tests_properties(${target_name} PROPERTIES RUN_SERIAL TRUE)
    endif()

    set(tribe_verilator_ctest_targets
        Accelerator_test
        BranchPredictor_test
        CLINT_test
        CPU_test
        Checkpoint_test
        Cpp_test
        EthGigCPU_test
        EthGigMac_test
        IOUART_test
        L1Cache_test
        L2Cache_test
        Linux_test
        MMU_TLB_Test
        Multicore_test
        NS16550A_test
        Perf_test
        PLIC_test
        SD_test
    )
    if(target_name IN_LIST tribe_verilator_ctest_targets)
        set(verilator_test_args)
        set(verilator_test_timeout 600)
        if(target_name STREQUAL "L2Cache_test")
            set(verilator_test_args --cpu-ports=1)
            set(verilator_test_timeout 1800)
        endif()
        if(target_name STREQUAL "Linux_test")
            # Keep the default CTest Linux Verilator pass as a build smoke.
            # Long BusyBox/interactive Linux runs are driven by run_linux_probe.sh.
            set(verilator_test_args --prepare-only --verilator-build-only)
            set(verilator_test_timeout 900)
        endif()
        if(target_name STREQUAL "MMU_TLB_Test")
            set(verilator_test_args --direct-verilator-only)
        endif()
        if(target_name STREQUAL "Multicore_test")
            set(verilator_test_timeout 1200)
        endif()
        add_test(
            NAME ${target_name}_verilator
            COMMAND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" "$<TARGET_FILE:${target_name}>" ${verilator_test_args}
            WORKING_DIRECTORY "${verilator_ctest_work_dir}"
        )
        set_tests_properties(${target_name}_verilator PROPERTIES
            SKIP_RETURN_CODE 77
            TIMEOUT ${verilator_test_timeout}
            ENVIRONMENT "${TRIBE_CTEST_ENVIRONMENT}"
        )
        if(target_name STREQUAL "CLINT_test")
            # The bare-metal check uses the same model as the Tribe64 ISA suites.
            set_tests_properties(CLINT_test_verilator PROPERTIES RESOURCE_LOCK Tribe64_verilator_model)
        endif()
        if(target_name STREQUAL "L2Cache_test")
            set(l2_multi_verilator_ctest_work_dir
                "${CMAKE_CURRENT_BINARY_DIR}/ctest/L2CacheMulti_test_verilator")
            file(MAKE_DIRECTORY "${l2_multi_verilator_ctest_work_dir}")
            add_test(
                NAME L2CacheMulti_test_verilator
                COMMAND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" "$<TARGET_FILE:${target_name}>"
                    --cpu-ports=configured
                WORKING_DIRECTORY "${l2_multi_verilator_ctest_work_dir}"
            )
            set_tests_properties(L2CacheMulti_test_verilator PROPERTIES
                SKIP_RETURN_CODE 77
                # The configured-port sweep builds twelve separate RTL models.
                PROCESSORS 4
                TIMEOUT 2400
                ENVIRONMENT "${TRIBE_CTEST_ENVIRONMENT}"
            )
        endif()
        if(target_name STREQUAL "Perf_test")
            set_tests_properties(${target_name}_verilator PROPERTIES RUN_SERIAL TRUE)
        endif()
    endif()
endforeach()

set(TRIBE_SPIKE_WORK_DIR "${CMAKE_CURRENT_BINARY_DIR}/spike-fragments")
set(TRIBE_RISCV_TESTS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/riscv-tests" CACHE PATH "Path to a local riscv-tests checkout")
set(TRIBE_RISCV_ARCH_TEST_DIR "${CMAKE_CURRENT_SOURCE_DIR}/riscv-arch-test" CACHE PATH "Path to a local riscv-arch-test checkout")
set(TRIBE_RISCV_DV_DIR "${CMAKE_CURRENT_SOURCE_DIR}/riscv-dv" CACHE PATH "Path to a local riscv-dv checkout")

function(add_tribe_width_tests width target_name)
    set(prefix "Tribe${width}")
    set(work_suffix "w${width}")
    set(verilator_bin "${CMAKE_BINARY_DIR}/tribe${width}/TribeTest_1/obj_dir/VTribeTest")

    add_test(
        NAME ${prefix}_rv32_spike_fragments
        COMMAND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/scripts/run_spike_fragments.py"
                "$<TARGET_FILE:${target_name}>"
                "${TRIBE_SPIKE_WORK_DIR}-${work_suffix}"
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(${prefix}_rv32_spike_fragments PROPERTIES
        SKIP_RETURN_CODE 77
        TIMEOUT 180
    )

    add_test(
        NAME ${prefix}_rv32_spike_fragments_verilator
        COMMAND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/scripts/run_spike_fragments.py"
                "$<TARGET_FILE:${target_name}>"
                "${CMAKE_CURRENT_BINARY_DIR}/spike-fragments-verilator-${work_suffix}"
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(${prefix}_rv32_spike_fragments_verilator PROPERTIES
        SKIP_RETURN_CODE 77
        PROCESSORS 4
        TIMEOUT 600
        ENVIRONMENT "TRIBE_SPIKE_FRAGMENTS_BACKEND=verilator;TRIBE_SPIKE_FRAGMENTS_VERILATOR_BIN=${verilator_bin};CPPHDL_TOOLCHAIN_ARGS=${CPPHDL_TOOLCHAIN_ARGS}"
        RESOURCE_LOCK "${prefix}_verilator_model"
    )

    add_test(
        NAME ${prefix}_riscv_tests_rv32
        COMMAND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/scripts/run_riscv_tests.py"
                "$<TARGET_FILE:${target_name}>"
                "${TRIBE_RISCV_TESTS_DIR}"
                "${CMAKE_CURRENT_BINARY_DIR}/riscv-tests-work-${work_suffix}"
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(${prefix}_riscv_tests_rv32 PROPERTIES
        SKIP_RETURN_CODE 77
        TIMEOUT 300
        ENVIRONMENT "TRIBE_RISCV_TESTS_PATTERN=rv32ui-p-* rv32ua-p-* rv32um-p-* rv32uc-p-rvc;TRIBE_RISCV_TESTS_EXCLUDE_PATTERN=rv32ui-p-ma_data"
    )

    add_test(
        NAME ${prefix}_riscv_tests_rv32_verilator
        COMMAND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/scripts/run_riscv_tests.py"
                "$<TARGET_FILE:${target_name}>"
                "${TRIBE_RISCV_TESTS_DIR}"
                "${CMAKE_CURRENT_BINARY_DIR}/riscv-tests-work-verilator-${work_suffix}"
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(${prefix}_riscv_tests_rv32_verilator PROPERTIES
        SKIP_RETURN_CODE 77
        PROCESSORS 4
        TIMEOUT 600
        ENVIRONMENT "TRIBE_RISCV_TESTS_BACKEND=verilator;TRIBE_RISCV_TESTS_VERILATOR_BIN=${verilator_bin};TRIBE_RISCV_TESTS_PATTERN=rv32ui-p-* rv32ua-p-* rv32um-p-* rv32uc-p-rvc;TRIBE_RISCV_TESTS_EXCLUDE_PATTERN=rv32ui-p-ma_data;CPPHDL_TOOLCHAIN_ARGS=${CPPHDL_TOOLCHAIN_ARGS}"
        RESOURCE_LOCK "${prefix}_verilator_model"
    )

    add_test(
        NAME ${prefix}_riscv_arch_test
        COMMAND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/scripts/run_riscv_arch_test.py"
                "$<TARGET_FILE:${target_name}>"
                "${TRIBE_RISCV_ARCH_TEST_DIR}"
                "${CMAKE_CURRENT_BINARY_DIR}/riscv-arch-test-work-${work_suffix}"
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(${prefix}_riscv_arch_test PROPERTIES
        SKIP_RETURN_CODE 77
        TIMEOUT 2400
        ENVIRONMENT "UV_PYTHON=3.10;MISE_DATA_DIR=${CMAKE_BINARY_DIR}/mise-data;MISE_CACHE_DIR=${CMAKE_BINARY_DIR}/mise-cache;MISE_CONFIG_DIR=${CMAKE_BINARY_DIR}/mise-config;MISE_STATE_DIR=${CMAKE_BINARY_DIR}/mise-state;XDG_DATA_HOME=${CMAKE_BINARY_DIR}/xdg-data;XDG_CACHE_HOME=${CMAKE_BINARY_DIR}/xdg-cache"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${CMAKE_BINARY_DIR}/pydeps/bin"
    )

    add_test(
        NAME ${prefix}_riscv_arch_test_verilator
        COMMAND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/scripts/run_riscv_arch_test.py"
                "$<TARGET_FILE:${target_name}>"
                "${TRIBE_RISCV_ARCH_TEST_DIR}"
                "${CMAKE_CURRENT_BINARY_DIR}/riscv-arch-test-work-verilator-${work_suffix}"
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(${prefix}_riscv_arch_test_verilator PROPERTIES
        SKIP_RETURN_CODE 77
        PROCESSORS 4
        TIMEOUT 2400
        ENVIRONMENT "UV_PYTHON=3.10;MISE_DATA_DIR=${CMAKE_BINARY_DIR}/mise-data;MISE_CACHE_DIR=${CMAKE_BINARY_DIR}/mise-cache;MISE_CONFIG_DIR=${CMAKE_BINARY_DIR}/mise-config;MISE_STATE_DIR=${CMAKE_BINARY_DIR}/mise-state;XDG_DATA_HOME=${CMAKE_BINARY_DIR}/xdg-data;XDG_CACHE_HOME=${CMAKE_BINARY_DIR}/xdg-cache;TRIBE_ARCH_TEST_BACKEND=verilator;TRIBE_ARCH_TEST_VERILATOR_BIN=${verilator_bin};CPPHDL_TOOLCHAIN_ARGS=${CPPHDL_TOOLCHAIN_ARGS}"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${CMAKE_BINARY_DIR}/pydeps/bin"
        RESOURCE_LOCK "${prefix}_verilator_model"
    )

    add_test(
        NAME ${prefix}_riscv_dv
        COMMAND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/scripts/run_riscv_dv.py"
                "$<TARGET_FILE:${target_name}>"
                "${TRIBE_RISCV_DV_DIR}"
                "${CMAKE_CURRENT_BINARY_DIR}/riscv-dv-work-${work_suffix}"
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(${prefix}_riscv_dv PROPERTIES
        SKIP_RETURN_CODE 77
        TIMEOUT 120
        ENVIRONMENT "TRIBE_RISCV_DV_PYTHON=${Python3_EXECUTABLE};TRIBE_RISCV_DV_ISA=rv32imac_zicsr_zifencei"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${TRIBE_PYTHON_BIN_DIR}"
    )

    add_test(
        NAME ${prefix}_riscv_dv_verilator
        COMMAND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/scripts/run_riscv_dv.py"
                "$<TARGET_FILE:${target_name}>"
                "${TRIBE_RISCV_DV_DIR}"
                "${CMAKE_CURRENT_BINARY_DIR}/riscv-dv-work-verilator-${work_suffix}"
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(${prefix}_riscv_dv_verilator PROPERTIES
        SKIP_RETURN_CODE 77
        # Allow time to build the RTL model before generating and running the programs.
        PROCESSORS 4
        TIMEOUT 600
        ENVIRONMENT "TRIBE_RISCV_DV_PYTHON=${Python3_EXECUTABLE};TRIBE_RISCV_DV_ISA=rv32imac_zicsr_zifencei;TRIBE_RISCV_DV_BACKEND=verilator;TRIBE_RISCV_DV_VERILATOR_BIN=${verilator_bin};CPPHDL_TOOLCHAIN_ARGS=${CPPHDL_TOOLCHAIN_ARGS};PYTHONUNBUFFERED=1"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${TRIBE_PYTHON_BIN_DIR}"
        RESOURCE_LOCK "${prefix}_verilator_model"
    )
endfunction()

add_tribe_width_tests(256 tribe256)
add_tribe_width_tests(128 tribe128)
add_tribe_width_tests(64 tribe64)

function(add_soc_width_tests width target_name)
    set(prefix "SoC${width}")
    set(work_suffix "soc-w${width}")
    set(verilator_bin "${CMAKE_BINARY_DIR}/SoC${width}/System/obj_dir/VSystem")

    add_test(
        NAME ${prefix}_rv32_spike_fragments
        COMMAND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/scripts/run_spike_fragments.py"
                "$<TARGET_FILE:${target_name}>"
                "${TRIBE_SPIKE_WORK_DIR}-${work_suffix}"
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(${prefix}_rv32_spike_fragments PROPERTIES
        SKIP_RETURN_CODE 77
        TIMEOUT 180
    )

    add_test(
        NAME ${prefix}_rv32_spike_fragments_verilator
        COMMAND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/scripts/run_spike_fragments.py"
                "$<TARGET_FILE:${target_name}>"
                "${CMAKE_CURRENT_BINARY_DIR}/spike-fragments-verilator-${work_suffix}"
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(${prefix}_rv32_spike_fragments_verilator PROPERTIES
        SKIP_RETURN_CODE 77
        PROCESSORS 4
        TIMEOUT 600
        ENVIRONMENT "TRIBE_SPIKE_FRAGMENTS_BACKEND=verilator;TRIBE_SPIKE_FRAGMENTS_VERILATOR_BIN=${verilator_bin};CPPHDL_TOOLCHAIN_ARGS=${CPPHDL_TOOLCHAIN_ARGS}"
        RESOURCE_LOCK "${prefix}_verilator_model"
    )

    add_test(
        NAME ${prefix}_riscv_tests_rv32
        COMMAND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/scripts/run_riscv_tests.py"
                "$<TARGET_FILE:${target_name}>"
                "${TRIBE_RISCV_TESTS_DIR}"
                "${CMAKE_CURRENT_BINARY_DIR}/riscv-tests-work-${work_suffix}"
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(${prefix}_riscv_tests_rv32 PROPERTIES
        SKIP_RETURN_CODE 77
        TIMEOUT 300
        ENVIRONMENT "TRIBE_RISCV_TESTS_PATTERN=rv32ui-p-* rv32ua-p-* rv32um-p-* rv32uc-p-rvc;TRIBE_RISCV_TESTS_EXCLUDE_PATTERN=rv32ui-p-ma_data"
    )

    add_test(
        NAME ${prefix}_riscv_tests_rv32_verilator
        COMMAND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/scripts/run_riscv_tests.py"
                "$<TARGET_FILE:${target_name}>"
                "${TRIBE_RISCV_TESTS_DIR}"
                "${CMAKE_CURRENT_BINARY_DIR}/riscv-tests-work-verilator-${work_suffix}"
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(${prefix}_riscv_tests_rv32_verilator PROPERTIES
        SKIP_RETURN_CODE 77
        PROCESSORS 4
        TIMEOUT 600
        ENVIRONMENT "TRIBE_RISCV_TESTS_BACKEND=verilator;TRIBE_RISCV_TESTS_VERILATOR_BIN=${verilator_bin};TRIBE_RISCV_TESTS_PATTERN=rv32ui-p-* rv32ua-p-* rv32um-p-* rv32uc-p-rvc;TRIBE_RISCV_TESTS_EXCLUDE_PATTERN=rv32ui-p-ma_data;CPPHDL_TOOLCHAIN_ARGS=${CPPHDL_TOOLCHAIN_ARGS}"
        RESOURCE_LOCK "${prefix}_verilator_model"
    )

    add_test(
        NAME ${prefix}_riscv_arch_test
        COMMAND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/scripts/run_riscv_arch_test.py"
                "$<TARGET_FILE:${target_name}>"
                "${TRIBE_RISCV_ARCH_TEST_DIR}"
                "${CMAKE_CURRENT_BINARY_DIR}/riscv-arch-test-work-${work_suffix}"
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(${prefix}_riscv_arch_test PROPERTIES
        SKIP_RETURN_CODE 77
        TIMEOUT 2400
        ENVIRONMENT "UV_PYTHON=3.10;MISE_DATA_DIR=${CMAKE_BINARY_DIR}/mise-data;MISE_CACHE_DIR=${CMAKE_BINARY_DIR}/mise-cache;MISE_CONFIG_DIR=${CMAKE_BINARY_DIR}/mise-config;MISE_STATE_DIR=${CMAKE_BINARY_DIR}/mise-state;XDG_DATA_HOME=${CMAKE_BINARY_DIR}/xdg-data;XDG_CACHE_HOME=${CMAKE_BINARY_DIR}/xdg-cache"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${CMAKE_BINARY_DIR}/pydeps/bin"
    )

    add_test(
        NAME ${prefix}_riscv_arch_test_verilator
        COMMAND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/scripts/run_riscv_arch_test.py"
                "$<TARGET_FILE:${target_name}>"
                "${TRIBE_RISCV_ARCH_TEST_DIR}"
                "${CMAKE_CURRENT_BINARY_DIR}/riscv-arch-test-work-verilator-${work_suffix}"
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(${prefix}_riscv_arch_test_verilator PROPERTIES
        SKIP_RETURN_CODE 77
        PROCESSORS 4
        TIMEOUT 2400
        ENVIRONMENT "UV_PYTHON=3.10;MISE_DATA_DIR=${CMAKE_BINARY_DIR}/mise-data;MISE_CACHE_DIR=${CMAKE_BINARY_DIR}/mise-cache;MISE_CONFIG_DIR=${CMAKE_BINARY_DIR}/mise-config;MISE_STATE_DIR=${CMAKE_BINARY_DIR}/mise-state;XDG_DATA_HOME=${CMAKE_BINARY_DIR}/xdg-data;XDG_CACHE_HOME=${CMAKE_BINARY_DIR}/xdg-cache;TRIBE_ARCH_TEST_BACKEND=verilator;TRIBE_ARCH_TEST_VERILATOR_BIN=${verilator_bin};CPPHDL_TOOLCHAIN_ARGS=${CPPHDL_TOOLCHAIN_ARGS}"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${CMAKE_BINARY_DIR}/pydeps/bin"
        RESOURCE_LOCK "${prefix}_verilator_model"
    )

    add_test(
        NAME ${prefix}_riscv_dv
        COMMAND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/scripts/run_riscv_dv.py"
                "$<TARGET_FILE:${target_name}>"
                "${TRIBE_RISCV_DV_DIR}"
                "${CMAKE_CURRENT_BINARY_DIR}/riscv-dv-work-${work_suffix}"
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(${prefix}_riscv_dv PROPERTIES
        SKIP_RETURN_CODE 77
        TIMEOUT 120
        ENVIRONMENT "TRIBE_RISCV_DV_PYTHON=${Python3_EXECUTABLE};TRIBE_RISCV_DV_ISA=rv32imac_zicsr_zifencei"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${TRIBE_PYTHON_BIN_DIR}"
    )

    add_test(
        NAME ${prefix}_riscv_dv_verilator
        COMMAND "${TRIBE_RISCV_TOOLCHAIN_RUNNER}" "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/scripts/run_riscv_dv.py"
                "$<TARGET_FILE:${target_name}>"
                "${TRIBE_RISCV_DV_DIR}"
                "${CMAKE_CURRENT_BINARY_DIR}/riscv-dv-work-verilator-${work_suffix}"
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(${prefix}_riscv_dv_verilator PROPERTIES
        SKIP_RETURN_CODE 77
        # Allow time to build the RTL model before generating and running the programs.
        PROCESSORS 4
        TIMEOUT 600
        ENVIRONMENT "TRIBE_RISCV_DV_PYTHON=${Python3_EXECUTABLE};TRIBE_RISCV_DV_ISA=rv32imac_zicsr_zifencei;TRIBE_RISCV_DV_BACKEND=verilator;TRIBE_RISCV_DV_VERILATOR_BIN=${verilator_bin};CPPHDL_TOOLCHAIN_ARGS=${CPPHDL_TOOLCHAIN_ARGS};PYTHONUNBUFFERED=1"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${TRIBE_PYTHON_BIN_DIR}"
        RESOURCE_LOCK "${prefix}_verilator_model"
    )
endfunction()

add_soc_width_tests(256 SoC256)
add_soc_width_tests(128 SoC128)
add_soc_width_tests(64 SoC64)

cpphdl_strip_test_executable_properties()
