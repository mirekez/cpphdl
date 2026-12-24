#!/usr/bin/env bash
set -euo pipefail

script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
source "$script_dir/../benchmark-sv.sh"

project=opentitan-earlgrey
url=https://github.com/lowRISC/opentitan.git
revision=943f2b8a4fff787980709b5bb7d19163372c45e5
chip=chip_earlgrey_verilator

boot_images() (
    # The parent holds both locks. Bazel's server can outlive the run.
    exec 8<&- 9>&-
    cd "$source" || return
    local -a bazel=("$source/bazelisk.sh" "--output_user_root=$work/bazel")
    local -a build=(build "--jobs=$threads" "--symlink_prefix=$work/bazel-links/"
                    --action_env=PATH --action_env=LD_LIBRARY_PATH)
    if [[ "$action" == compare ]]; then
        "${bazel[@]}" clean || return
        build+=(--noremote_accept_cached --noremote_upload_local_results --disk_cache=)
    fi
    # Export only the firmware from the actual upstream test rule. This avoids
    # compiling the host-side OpenTitan tool and a second Verilator binary.
    local rule=rules/opentitan/cc.bzl backup=$run/upstream-cc.bzl
    local output=sw/device/tests/aes_smoketest_sim_verilator.64.vmem
    mkdir -p "$run/images" || return
    cp -- "$rule" "$backup" || return
    trap 'cp -- "$backup" "$rule"' EXIT
    trap 'exit 130' INT
    trap 'exit 143' TERM
    python3 "$prepare" firmware "$rule" || return
    "${bazel[@]}" "${build[@]}" --define DISABLE_VERILATOR_BUILD=true --output_groups=hdlcpp_firmware \
        //sw/device/tests:aes_smoketest_sim_verilator || return
    cp -- "$work/bazel-links/bin/$output" "$run/images/flash0.vmem" || return
    cp -- "$backup" "$rule" || return
    "${bazel[@]}" "${build[@]}" --output_groups=sim_verilator_vmem //sw/device/lib/testing/test_rom:test_rom || return
    cp -- "$work/bazel-links/bin/sw/device/lib/testing/test_rom/test_rom_sim_verilator.39.scr.vmem" "$run/images/rom.vmem" || return

    # Use the Earl Grey 1.0.0 simulation OTP from the upstream development bundle.
    local otp=$work/otp-rma.vmem bundle=$run/devbundle.tar.xz
    if [[ ! -f "$otp" ]]; then
        curl -fsSL --retry 3 'https://github.com/lowRISC/opentitan/releases/download/devbundle-2026-06-02-1/devbundle.tar.xz' \
            -o "$bundle" || return
        tar -xOf "$bundle" earlgrey/otp/img_rma.24.vmem > "$run/otp-rma.vmem" || return
        printf '%s  %s\n' d296d08495125b61f7d3778bad7c20e22992a16277e7a46a23684a1738b62502 \
            "$run/otp-rma.vmem" | sha256sum -c - || return
        mv -- "$run/otp-rma.vmem" "$otp" || return
        rm -- "$bundle"
    fi
    cp -- "$otp" "$run/images/otp.vmem"
)

chip_manifest() (
    cd "$source" || return
    export PATH="$(dirname -- "$fusesoc"):$PATH"
    "$fusesoc" --cores-root=. run --target=lint --setup --build-root="$run/rtl" \
        lowrisc:systems:chip_earlgrey_verilator:0.1 || return
    cd "$run/rtl/lint-verilator" || return
    python3 "$prepare" manifest "$source"
)

normalize_chip() (
    cd "$run/rtl/lint-verilator" || return
    "$yosys" -Q -m slang -p "
        read_slang --top $chip --single-unit --relax-enum-conversions --ignore-initial \
            --ignore-assertions --no-proc -DSYNTHESIS -f chip-boot.f
        proc -norom
        opt_expr
        opt_merge
        opt_clean
        memory_collect
        write_json unseeded.json" || return
    python3 "$prepare" seed unseeded.json seeded.json "$run/images" || return
    rm -- unseeded.json
    "$yosys" -Q -p 'read_json seeded.json; opt; memory_share -nowiden; opt_expr; opt_merge; opt_clean; write_json optimized.json' || return
    rm -- seeded.json
    python3 "$prepare" banks optimized.json banks.json || return
    rm -- optimized.json
    "$yosys" -Q -p 'read_json banks.json; setattr -mod -unset keep_hierarchy; setattr -unset keep_hierarchy;
        flatten; opt_clean; clk2fflogic t:$dlatch a:bench_sampled; write_json before-sample.json' || return
    rm -- banks.json
    python3 "$prepare" sample before-sample.json sampled.json || return
    rm -- before-sample.json
    "$yosys" -Q -p 'read_json sampled.json; bwmuxmap; pmuxtree; techmap t:$shiftx; opt_expr; opt_clean;
        setundef -undriven -zero; rename -hide; rename -enumerate; write_verilog -noattr -nodec -simple-lhs sampled.v' || return
    rm -- sampled.json
    cd "$run" || return
    python3 "$prepare" models "$run/rtl/lint-verilator/sampled.v"
)

write_runner() {
    cat > "$run/runner.cpp" <<'CPP'
#ifdef NATIVE
#include "model.h"
#else
#include "Vbenchmark.h"
#endif
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>
#ifdef NATIVE
using Model = cpphdl_native::Model;
#define P(name) m.name[0]
#define EVAL() m.step()
#else
using Model = Vbenchmark;
#define P(name) m.name
#define EVAL() m.eval()
#endif
template<class Memory>
void load(Memory& memory, const char* path) {
    std::ifstream input(path);
    if (!input) throw std::runtime_error(std::string("cannot open ") + path);
    std::size_t address;
    std::string word;
    while (input >> address >> word) {
        auto& row = memory.at(address);
        using Limb = typename Memory::value_type::value_type;
        constexpr auto hex_digits = 2 * sizeof(Limb);
        size_t j = 0;
        for (std::size_t end = word.size(); end != 0; ++j) {
            auto start = end > hex_digits ? end - hex_digits : 0;
            Limb value = 0;
            auto result = std::from_chars(word.data() + start, word.data() + end, value, 16);
            if (result.ec != std::errc() || result.ptr != word.data() + end || j >= row.size())
                throw std::runtime_error("invalid memory word");
            row[j] = value;
            end = start;
        }
    }
    if (input.bad() || !input.eof()) throw std::runtime_error("invalid memory file");
}
#ifdef NATIVE
#include "boot-load.h"
#endif

int main() {
    auto storage = std::make_unique<Model>();
    auto& m = *storage;
#ifdef NATIVE
    load_images(m);
    m.__cpphdl_invalidate_memories();
#endif
    P(cio_uart_rx_p2d_i) = 1;
    P(cio_spi_device_csb_p2d_i) = 1;
    P(rst_ni) = 1;
    auto phase = [&](bool high) {
        P(clk_i) = high;
        EVAL();
        P(bench_sample) = 1;
        EVAL();
        P(bench_sample) = 0;
        EVAL();
    };
    // Time the upstream firmware test itself. Record boot separately because
    // the two simulators can settle the simulation reset network differently.
    unsigned test_start = 0, previous = 0;
    std::chrono::steady_clock::time_point started;
    for (unsigned cycle = 0; cycle < 2000000; ++cycle) {
        if (cycle == 20000) P(rst_ni) = 0;
        if (cycle == 20010) P(rst_ni) = 1;
        phase(true);
        phase(false);
        const auto status = P(bench_status_o);
        if (status != previous || cycle % 10000 == 0) {
            fprintf(stderr, "cycle %u status %04x\n", cycle, status);
            previous = status;
        }
        if (status == 0x4354 && !test_start) {
            test_start = cycle + 1;
            started = std::chrono::steady_clock::now();
        }
        if (status == 0xbaad) return 1;
        if (status == 0x900d) {
            if (!test_start) return 1;
            const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
            printf("BENCH_BOOT cycles=%u total_cycles=%u\n", test_start, cycle + 1);
            printf("BENCH_RESULT cycles=%u aes_smoketest=PASS\nBENCH_SECONDS %.9f\nBENCH_PASS\n",
                   cycle + 1 - test_start, seconds);
            return 0;
        }
    }
    fprintf(stderr, "full-chip AES timed out\n");
    return 1;
}
CPP
}

write_clock_probes() {
    cat > "$run/clock-probes.cpp" <<'CPP'
#include "cpphdl_graph.h"
#include <fstream>
#include <iostream>

int main(int argc, const char** argv) {
    using namespace cpphdl::graph;
    if (argc != 3) return 2;
    try {
        Graph graph;
        std::ifstream input(argv[1]);
        if (!input) throw std::runtime_error("could not open input graph");
        graph.load(input);
        // HDLCPP emits a history register for each edge control. State-derived
        // clocks need the same pending-edge probe as an asynchronous reset.
        std::vector<uint8_t> classification(graph.nodes.size());
        auto derived = [&](auto&& visit, Bit pending) -> bool {
            Bit bit = graph.resolve(pending);
            if (bit < 2) return false;
            auto index = Graph::owner(bit);
            auto& kind = classification.at(index);
            if (kind) return kind == 2;
            kind = 1;
            const auto& node = graph.nodes.at(index);
            if (node.op == "state") { kind = 2; return true; }
            for (const auto* operand : {&node.left, &node.right, &node.select}) {
                for (auto raw : *operand) {
                    if (visit(visit, raw)) { kind = 2; return true; }
                }
            }
            return false;
        };
        size_t probes = 0;
        std::set<std::pair<Bit, Value>> clockSamples;
        for (const auto& state : graph.states) {
            auto& owner = graph.nodes.at(Graph::owner(state.bits.at(0)));
            if (owner.name != "event history") continue;
            if (state.bits.size() != 1 || state.next.size() != 1)
                throw std::runtime_error("invalid clock history");
            if (!derived(derived, state.next[0])) continue;
            owner.name = "delta-scheduled clock history";
            if (!clockSamples.emplace(graph.resolve(state.next[0]), owner.left).second) continue;
            graph.ports.push_back({"__cpphdl_async_reset_earlgrey_clock_" + std::to_string(probes++),
                                   {state.next[0], state.bits[0]}, false});
        }
        // The flash controller presents the same candidate address to the
        // data and info banks before selecting a partition. The unused info
        // bank can see an out-of-range address. Preserve the generated read
        // value (zero when out of range) without treating a speculative read
        // as a hardware fault. All write and clocked read checks stay active.
        std::erase_if(graph.memoryAccesses, [&](const MemoryAccess& access) {
            const auto& name = graph.memories.at(access.memory).name;
            return !access.transaction && name.find("u_prim_flash_bank.gen_info_types[") != std::string::npos;
        });
        std::cout << "Added " << probes << " derived clock delta probes\n";
        std::ofstream output(argv[2]);
        graph.save(output);
        if (!output) throw std::runtime_error("could not write graph");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
CPP
}

compile_reference() {
    "$verilator" --cc --exe --build --verilate-jobs 1 --build-jobs "$threads" --threads "$threads" \
        --top-module "$chip" --prefix Vbenchmark --Mdir "$run/verilator" \
        --preproc-token-limit 800000 -Wno-fatal -CFLAGS '-O2 -std=c++17' \
        -LDFLAGS '-static-libstdc++ -static-libgcc' "$run/reference.v" "$run/runner.cpp"
}

prepare_graph() (
    ulimit -s 65536
    stage hdlcpp "$hdlcpp" --native-graph --top "$chip" --output graph.cpp native.v
    python3 - <<'PY'
from pathlib import Path
text = Path("graph.cpp").read_bytes()
_, begin, rest = text.partition(b'graph.load(R"cpphdl_graph(\n')
graph, end, _ = rest.partition(b')cpphdl_graph"); return graph; }')
if not begin or not end or not graph:
    raise SystemExit("could not read the HDLCPP graph")
Path("model.graph").write_bytes(graph)
PY
    write_clock_probes
    stage build-clock-probes "$cxx" -std=c++23 -O1 "-I$repo/include" \
        clock-probes.cpp -static-libstdc++ -static-libgcc -o clock-probes
    stage add-clock-probes ./clock-probes model.graph scheduled.graph
)

compile_graph() (
    ulimit -s 65536
    local -a flags=(-std=c++23 -O2 -g0 -pthread -DNATIVE -DFIX_SYNCHRO_STALLING_LOCK "-I$repo/include")
    stage build-graph-emitter "$cxx" -std=c++23 -O1 "-I$repo/include" \
        "$repo/tools/cpphdl-graph-emit.cpp" -static-libstdc++ -static-libgcc -o lower
    stage emit-graph ./lower "$fixture/scheduled.graph" model.h 512 "$threads" memories.tsv 32 --owned-memories
    python3 "$prepare" loader "$fixture/memory-images.tsv" memories.tsv boot-load.h
    local -a files=("$run/runner.cpp" "$run/"model.part.*.cpp) objects=()
    local file workers
    workers=$(native_worker_count)
    printf 'Native graph workers and C++ compile jobs: %s (requested %s)\n' "$workers" "$threads"
    printf '%s\0' "${files[@]}" | xargs -0 -P "$workers" -I '{}' bash -euc '
        source_file=$1
        shift
        exec "$@" -c "$source_file" -o "$source_file.o"
    ' bash '{}' "$cxx" "${flags[@]}" > "$run/compile-native.log" 2>&1 ||
        { tail -40 "$run/compile-native.log" >&2; die 'native C++ compilation failed'; }
    for file in "${files[@]}"; do objects+=("$file.o"); done
    stage link-native "$cxx" "${objects[@]}" -pthread -static-libstdc++ -static-libgcc \
        -Wl,-l:libatomic.a -o "$run/native"
)

main() {
    local action=${1:-help} threads=${BENCH_THREADS:-1}
    if [[ " $* " == *' --help '* ]]; then action=help; fi
    case "$action" in
        help|--help)
            printf '%s\n' 'Usage earlgrey.sh {verilator|native|all|compare}' \
                'OpenTitan Earl Grey full chip with the upstream AES smoke test.' \
                "Source checkout $script_dir/opentitan (shared with Ibex)." \
                'Tools: FUSESOC (lowRISC ot-0.5.dev0 with Edalize 0.4.0), YOSYS (Slang), VERILATOR, HDLCPP, CPPHDL_CXX, srec_cat.' \
                'Comparisons use 1, 4 and 8 threads in order. Set BENCH_THREADS to select one count.' \
                'Use --16_threads to also compare at 16 threads, or --8threads for eight only.' \
                'Overrides: BENCH_WORK_ROOT, BENCH_THREADS, BENCH_CPUS.'
            return ;;
        verilator|native|all|compare) ;;
        *) die "unknown action $action" ;;
    esac
    local include_sixteen=0 argument selected=${BENCH_THREADS:-}
    shift
    for argument; do
        case "$action/$argument" in
            compare/--16_threads) include_sixteen=1 ;;
            compare/--8threads) selected=8; threads=8 ;;
            *) die "unexpected argument $argument" ;;
        esac
    done
    local -a counts=("$threads")
    if [[ "$action" == compare || "$action" == all ]]; then
        benchmark_select_threads "$selected" "$include_sixteen"
        counts=("${benchmark_threads[@]}")
    fi
    if [[ "$action" == compare ]]; then export CCACHE_DISABLE=1 OBJCACHE=; fi
    [[ "$threads" =~ ^[1-9][0-9]*$ ]] || die 'thread count must be a positive integer'
    local repo work source run prepare yosys fusesoc verilator hdlcpp cxx backend started
    repo=$(cd "$script_dir/../../.." && pwd)
    work=$(realpath -m "${BENCH_WORK_ROOT:-/tmp/hdlcpp-sv-$UID}/$project")
    [[ "$work" != *[[:space:]]* ]] || die 'benchmark work path must have no whitespace'
    mkdir -p "$work"
    source=$script_dir/opentitan
    exec 9>"$work/.lock"
    flock 9
    prepare=$script_dir/earlgrey-prepare.py
    fusesoc=$(find_tool "${FUSESOC:-}" fusesoc)
    yosys=$(find_tool "${YOSYS:-}" yosys)
    command -v srec_cat >/dev/null || die 'could not find srec_cat for the OpenTitan firmware build'
    if [[ "$action" != native ]]; then
        verilator=$(find_tool "${VERILATOR:-}" "$repo/.conda/bin/verilator" verilator)
    fi
    if [[ "$action" != verilator ]]; then
        hdlcpp=$(bash "$script_dir/../benchmark-hdlcpp.sh")
        cxx=$(find_tool "${CPPHDL_CXX:-}" "$repo/.conda/bin/clang++" clang++)
    fi
    checkout
    run=$(mktemp -d "$work/run.XXXXXXXX")
    cd "$run" || return
    printf '%s benchmark at %s\n' "$project" "$run"
    local -a run_args=() affinity=()
    if [[ -n ${BENCH_CPUS:-} ]]; then affinity=(taskset -c "$BENCH_CPUS"); fi
    stage chip-manifest chip_manifest
    # Firmware generation temporarily edits the shared Bazel rule.
    exec 8<"$source"
    flock 8
    stage boot-images boot_images
    exec 8<&-
    stage normalize-rtl normalize_chip
    local fixture=$run report reference=
    if [[ "$action" == compare ]]; then
        report=$(mktemp "$fixture/comparison.XXXXXXXX.tsv")
        printf 'BENCH_REPORT %s\n' "$report"
    fi
    if [[ "$action" != verilator ]]; then
        started=$EPOCHREALTIME
        prepare_graph
        record_build_time "$started" "$fixture/hdlcpp.build-seconds"
    fi
    for threads in "${counts[@]}"; do
        if ((${#counts[@]} > 1)); then
            run="$fixture/threads-$threads"
            mkdir -p "$run"
            cd "$run"
            ln -s "$fixture/reference.v" "$fixture"/boot-image-*.tsv .
        fi
        write_runner
        if [[ "$action" != native ]]; then
            started=$EPOCHREALTIME
            stage build-verilator compile_reference
            record_build_time "$started" "$run/verilator.build-seconds"
        fi
        if [[ "$action" != verilator ]]; then
            started=$EPOCHREALTIME
            compile_graph
            record_build_time "$started" "$run/native.build-seconds"
        fi
        if [[ "$action" == compare ]]; then
            run_benchmark_binary verilator "$run/verilator/Vbenchmark"
            run_benchmark_binary native "$run/native"
            record_comparison
            for backend in verilator native; do
                printf '%s %s\n' "$backend" "$(grep '^BENCH_BOOT ' "$run/run-$backend.log")"
            done
        fi
    done
    if [[ "$action" == compare ]]; then print_comparison_table "$report"; fi
}

main "$@"
