"""Compare cached XiangShan simulators and native runtime settings without rebuilding."""
import argparse
import fcntl
import math
import os
from pathlib import Path
import re
import resource
import shutil
from statistics import median
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent
BUILD = ROOT / 'build'


def core_mask(threads):
    """Choose one allowed logical CPU per physical core, preferring one socket."""
    allowed = os.sched_getaffinity(0)
    cores = {}
    try:
        for cpu in sorted(allowed):
            topology = Path(f'/sys/devices/system/cpu/cpu{cpu}/topology')
            socket = int((topology / 'physical_package_id').read_text())
            siblings = (topology / 'thread_siblings_list').read_text().strip()
            cores.setdefault((socket, siblings), cpu)
    except (OSError, ValueError):
        return None
    if len(cores) < threads:
        return None
    selected = [cores[key] for key in sorted(cores)[:threads]]
    if set(selected) != allowed:
        return ','.join(map(str, selected))
    return None


def lane_estimate(directory, threads):
    # Linker weights include sink assembly as well as replicated logic.
    # Match the build directory, not just the thread count (legacy/profile).
    logs = (BUILD / 'logs').glob(f'compare.*/native-graph.{threads}.build.log')
    for log in sorted(logs, key=lambda path: path.stat().st_mtime, reverse=True):
        weights = None
        with log.open(errors='replace') as stream:
            for line in stream:
                if line.startswith('native graph cones: base weight '):
                    weights = line.strip()
                if weights and line.rstrip().endswith(f'Build files have been written to: {directory}'):
                    base, lanes = weights.split('; lane weights ')
                    loads = list(map(int, lanes.split()))
                    weight = int(base.split()[-1])
                    if weight and len(loads) == threads and sum(loads):
                        return (f'Linker estimates from {log}:\n{weights}\n'
                                f'Peak/mean lane load: {max(loads) * threads / sum(loads):.2f}x; '
                                f'total/base (includes sinks): {sum(loads) / weight:.2f}x')
    return 'No matching linker estimates in comparison logs.'


def run(results, env, name, backend, mask, iteration):
    log = results / f'{name}.{iteration}.log'
    timing = log.with_suffix('.seconds')
    command = [str(ROOT / '.run_XiangShan.sh'), backend]
    if mask:
        command = ['taskset', '-c', mask, *command]
    before = resource.getrusage(resource.RUSAGE_CHILDREN)
    result = subprocess.run(command, env=dict(env, XIANGSHAN_TEST_LOG=str(log),
                            XIANGSHAN_TIMING_FILE=str(timing)), text=True,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    after = resource.getrusage(resource.RUSAGE_CHILDREN)
    if result.returncode:
        raise SystemExit(result.stdout)
    # The runner already checks the workload signature and good trap.
    match = re.search(r'XiangShan target cycles: (\d+)|cycleCnt = (\d+)', log.read_text())
    if not match:
        raise SystemExit(f'Missing core cycle count in {log}')
    seconds = float(timing.read_text())
    if not math.isfinite(seconds) or seconds <= 0:
        raise SystemExit(f'Invalid runtime in {timing}; use the full workload')
    cpu = after.ru_utime + after.ru_stime - before.ru_utime - before.ru_stime
    return int(match[match.lastindex]), seconds, cpu / seconds


def compare(args, results):
    env = dict(os.environ, XIANGSHAN_THREADS=str(args.threads), XIANGSHAN_WORKLOAD='full')
    for key in ('CPPHDL_NATIVE_DISPATCH', 'CPPHDL_NATIVE_SPIN', 'CPPHDL_NATIVE_SPIN_LIMIT'):
        env.pop(key, None)
    paths = subprocess.check_output(
        ['bash', '-ec', 'source "$1"; backend_directory native-graph; backend_directory verilator',
         'tune', ROOT / '.XiangShan-common.sh'], env=env, text=True)
    directory, verilator = map(Path, paths.splitlines())
    print(f'Native build: {directory}', flush=True)
    model = directory / 'partitions/model.h'
    if not model.is_file():
        raise SystemExit(f'Missing cached model: {model}')
    driver = verilator / 'obj/VSimTop.cpp'
    if not driver.is_file() or not re.search(
            rf'::threads\(\) const\s*\{{\s*return {args.threads};', driver.read_text()):
        raise SystemExit(f'Cannot verify {args.threads}-thread Verilator build: {driver}')
    with model.open() as header:
        if not any('__cpphdl_dispatch_policy' in line for line in header):
            raise SystemExit('This cached graph does not support adaptive dispatch')
    info = subprocess.check_output([directory / 'cpphdl-XiangShan-sim', '--build-info'],
                                   env=env, text=True)
    if not info.startswith(f'XiangShan native graph: threads={args.threads} '):
        raise SystemExit(f'Wrong cached native simulator: {info}')
    print(info.strip())
    estimate = lane_estimate(directory, args.threads)
    print(estimate)
    cases = {
        'verilator': ('verilator', {}, None),
        'default': ('native-graph', {}, None),
        'parallel': ('native-graph', {'CPPHDL_NATIVE_DISPATCH': 'parallel'}, None),
        'park': ('native-graph', {'CPPHDL_NATIVE_SPIN': '0'}, None),
    }
    if args.threads <= int(subprocess.check_output(['nproc'], text=True)):
        cases['long-spin'] = ('native-graph', {'CPPHDL_NATIVE_SPIN': '16384'}, None)
    mask = core_mask(args.threads)
    if mask and shutil.which('taskset'):
        print(f'Physical core test: taskset -c {mask}')
        cases['cores'] = ('native-graph', {}, mask)
        cases['verilator-cores'] = ('verilator', {}, mask)
    samples = {name: [] for name in cases}
    reference = None
    for iteration in range(1, args.runs + 1):
        # Reverse alternating rounds to reduce order bias.
        for name in (cases if iteration % 2 else reversed(cases)):
            backend, overrides, cpus = cases[name]
            print(f'Run {iteration}/{args.runs} {name}: ', end='', flush=True)
            cycles, elapsed, cpu = run(results, {**env, **overrides}, name, backend, cpus, iteration)
            if reference is None:
                reference = cycles
            if cycles != reference:
                raise SystemExit(f'cycle mismatch: {cycles} vs {reference}')
            print(f'{elapsed:.2f} s, {cycles} cycles', flush=True)
            samples[name].append((elapsed, cpu))
    times = {name: median(t for t, _ in runs) for name, runs in samples.items()}
    rows = ['Setting           Median s   CPU/wall   vs Verilator   vs native default']
    for name, (backend, _, cpus) in cases.items():
        cpu = median(c for _, c in samples[name])
        baseline = times['verilator-cores' if cpus else 'verilator']
        speedup = f"{times['default'] / times[name]:.3f}x" if backend == 'native-graph' else '-'
        rows.append(f'{name:16} {times[name]:9.2f} {cpu:10.2f} {baseline / times[name]:13.3f}x {speedup:>19}')
    summary = '\n'.join(rows)
    (results / 'summary.txt').write_text(f'{directory}\n{info.strip()}\n{estimate}\n'
                                         f'Cycles: {reference}, runs: {args.runs}\n{summary}\n')
    print(summary)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--threads', type=int, default=8)
    parser.add_argument('--runs', type=int, default=3)
    args = parser.parse_args()
    if not 2 <= args.threads <= 256 or args.runs < 1:
        parser.error('expected 2..256 threads and at least one run')
    logs = BUILD / 'logs'
    if not (BUILD / 'workload/rocket64-mmul.bin').is_file():
        parser.error('missing full workload; run ./.compare.sh first')
    logs.mkdir(parents=True, exist_ok=True)
    with (logs / 'compare.lock').open('a') as bench, (BUILD / 'build.lock').open('a') as build, \
            (BUILD / 'workload/build.lock').open('a') as workload:
        fcntl.flock(bench, fcntl.LOCK_EX)
        fcntl.flock(build, fcntl.LOCK_SH)
        fcntl.flock(workload, fcntl.LOCK_SH)
        results = Path(tempfile.mkdtemp(prefix='tune.', dir=logs))
        print(f'Logs and timings: {results}', flush=True)
        compare(args, results)
