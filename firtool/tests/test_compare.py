"""Exercise the Rocket and XiangShan comparison driver without building RTL."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest

from version_fixture import ROOT


DRIVER = r'''
set -euo pipefail
source "$1/.compare-common.sh"
comparison_root=$2
comparison_title=Test
comparison_signature=PASS
comparison_check_cycles=1
scenario=$3
shift 3
comparison_setup() { :; }
comparison_lock_builds() { :; }
comparison_has_build() { [[ $2 == 4 ]]; }
comparison_build() {
    echo "build $1" >&2
    [[ $scenario != failure || $1 != native-graph ]]
}
comparison_run() {
    local cycles=100
    if [[ $scenario == mismatch && $1 == native-graph ]]; then cycles=101; fi
    printf 'PASS\nXiangShan target cycles: %s\n' "$cycles" > "$3"
    if [[ $1 == verilator ]]; then
        echo $((48 / $2))
    else
        local times=(0 1 100 2)
        echo "${times[run]}"
    fi > "$4"
}
compare_backends "$@"
'''


class Compare(unittest.TestCase):
    def test_rocket_cache_selection(self):
        with tempfile.TemporaryDirectory() as tmp:
            product = Path(tmp)
            for script in ('.compare.sh', '.native-graph-common.sh'):
                shutil.copy2(ROOT / script, product)
            (product / '.compare-common.sh').write_text(r'''
compare_backends() {
  mkdir -p "$workload_dir"
  echo fixture > "$elf"
  local dir
  dir=$(comparison_directory native-graph 8)
  [[ $dir == "$build_root/threads-8/native-graph-branchless-scoped" ]]
  mkdir -p "$dir"
  ln -s /bin/true "$dir/cpphdl-rocket64-graph-sim"
  echo "$dir" > "$dir/latest-success"
  echo '__cpphdl_thread_count = 8;' > "$dir/model.h"
  comparison_has_build native-graph 8
  if ROCKET64_NATIVE_SCHEDULE=legacy comparison_has_build native-graph 8; then exit 1; fi
  if ROCKET64_NATIVE_PROFILE=1 comparison_has_build native-graph 8; then exit 1; fi
  if CPPHDL_BALANCE_LANES=1 comparison_has_build native-graph 8; then exit 1; fi
  echo '__cpphdl_thread_count = 4;' > "$dir/model.h"
  if comparison_has_build native-graph 8; then exit 1; fi
}
''')
            subprocess.run(['bash', product / '.compare.sh'], env=dict(PATH=os.environ['PATH']),
                           check=True, timeout=10)

    def test_xiangshan_native_schedule(self):
        common = ROOT / 'tests/XiangShan/.XiangShan-common.sh'

        def config(threads, **overrides):
            output = subprocess.check_output(
                ['bash', '-euc', 'source "$1"; backend_directory native-graph; '
                 'printf "%s\\n" "${native_schedule_options[*]}"', 'test', common],
                env=dict(PATH=os.environ['PATH'], XIANGSHAN_THREADS=str(threads), **overrides),
                text=True)
            directory, options = output.splitlines()
            return Path(directory).relative_to(common.parent / 'build/o2').as_posix(), options.split()

        branchless = ['--branchless-chunk-deltas']
        self.assertEqual(config(1), ('native-graph-branchless', branchless))
        self.assertEqual(config(4), ('threads-4/native-graph-branchless-compact',
                                     branchless + ['--compact-lanes', '--scope-tasks']))
        for threads in (8, 16):
            root = f'threads-{threads}/native-graph-'
            schedule = branchless + ['--scope-tasks', '--no-host-overlap']
            self.assertEqual(config(threads), (root + 'branchless-scoped', schedule))
            self.assertEqual(config(threads, XIANGSHAN_NATIVE_PROFILE='1'),
                             (root + 'branchless-scoped-profile', schedule))
            self.assertEqual(config(threads, CPPHDL_BALANCE_LANES='1'),
                             (root + 'branchless-scoped-balanced', schedule))
            self.assertEqual(config(threads, XIANGSHAN_NATIVE_SCHEDULE='legacy'),
                             (root + 'optimized', []))
            self.assertEqual(config(threads, XIANGSHAN_NATIVE_MEMOIZE_DELTAS='0')[1], [])
            self.assertEqual(config(threads, XIANGSHAN_NATIVE_CTRL_CHUNK_SIZE='128'),
                             (root + 'ctrl-128', []))

    def compare(self, scenario, *args):
        with tempfile.TemporaryDirectory() as tmp:
            result = subprocess.run(['bash', '-c', DRIVER, 'test', str(ROOT), tmp, scenario, *args],
                                    text=True, capture_output=True, timeout=10)
            self.assertEqual(result.returncode, int(scenario != 'ok'), result.stderr)
            summary = next(Path(tmp).glob('compare.*/summary.txt')).read_text()
            self.assertIn(summary, result.stdout)
            return [line.split() for line in summary.splitlines() if line.lstrip()[:1].isdigit()]

    def test_builds_and_medians(self):
        one, four, eight = self.compare('ok', '--runs', '3')
        for seconds in one[1:3]:
            self.assertGreaterEqual(float(seconds), 0)
        self.assertEqual(one[3:], ['48.00', '2.00', '24.00x', 'PASS'])
        self.assertEqual(four, ['4', 'cached', 'cached', '12.00', '2.00', '6.00x', 'PASS'])
        self.assertEqual(eight[0], '8')
        self.assertEqual(eight[3:], ['6.00', '2.00', '3.00x', 'PASS'])

    def test_optional_sixteen_threads(self):
        rows = self.compare('ok', '--16_threads', '--runs', '3', '--rebuild')
        self.assertEqual([row[0] for row in rows], ['1', '4', '8', '16'])
        self.assertEqual(rows[-1][3:], ['3.00', '2.00', '1.50x', 'PASS'])
        self.assertNotIn('cached', rows[-1])

    def test_rebuild(self):
        for row in self.compare('ok', '--rebuild'):
            self.assertNotIn('cached', row)

    def test_failed_build_keeps_other_runtime(self):
        one, four, eight = self.compare('failure')
        self.assertEqual(one[3:], ['48.00', '-', '-', 'Native', 'graph:', 'BUILD', 'FAILED'])
        self.assertEqual(four[-1], 'PASS')
        self.assertEqual(eight[3:], ['6.00', '-', '-', 'Native', 'graph:', 'BUILD', 'FAILED'])

    def test_cycle_mismatch_suppresses_speedup(self):
        for row in self.compare('mismatch'):
            self.assertEqual(row[3:6], ['-', '-', '-'])
            self.assertIn('MISMATCH', row)


if __name__ == '__main__':
    unittest.main()
