#!/usr/bin/env python3
"""Check public build entry points without rebuilding Rocket."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from version_fixture import configure_product, commit

ROOT = Path(__file__).resolve().parents[1]
class Backends(unittest.TestCase):
    def test_verilator_entry_points(self):
        for name in ('.build_rocket64_verilator.sh', '.run_rocket64_verilator.sh'):
            with self.subTest(script=name):
                script = ROOT / name
                self.assertTrue(script.is_file())
                self.assertTrue(os.access(script, os.X_OK))
                result = subprocess.run(['bash', '-n', str(script)],
                                        text=True, capture_output=True, timeout=10)
                self.assertEqual(result.returncode, 0, result.stderr)

    def test_verilator_missing_simulator_names_build_script(self):
        with tempfile.TemporaryDirectory() as tmp:
            script = Path(tmp) / '.run_rocket64_verilator.sh'
            shutil.copy2(ROOT / script.name, script)
            result = subprocess.run([str(script)], text=True, capture_output=True, timeout=10)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('.build_rocket64_verilator.sh first', result.stderr)

    def test_verilator_preload_uses_the_same_elf_as_the_program(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            script = base / '.run_rocket64_verilator.sh'
            shutil.copy2(ROOT / script.name, script)
            chipyard = base / 'chipyard'
            chipyard.mkdir()
            (base / '.build_chipyard.sh').write_text(
                'ROOT=$CHIPYARD_ROOT\ncd "$ROOT"\n'
                'require_clean_enough_checkout() { :; }\nsource_chipyard_env() { :; }\n'
                'step() { :; }\nrun_host_simulator() { "$@"; }\n')
            sim = base / 'sim'
            sim.write_text('#!/usr/bin/env python3\nimport json,sys\n'
                           'print(json.dumps(sys.argv[1:]))\n'
                           'print("ROCKET RV64 MMUL TEST PASSED: fixture")\n')
            sim.chmod(0o755)
            elf = base / 'matrix workload.riscv'
            elf.write_text('fixture')
            env = {**os.environ, 'RV64_SIMULATOR': str(sim),
                   'RV64_TEST_LOG': str(base / 'sim.log'), 'RV64_TIMING_FILE': ''}
            for preload in ('0', '1'):
                with self.subTest(preload=preload):
                    result = subprocess.run([str(script), elf.name], cwd=base,
                                            env={**env, 'RV64_PRELOAD': preload},
                                            text=True, capture_output=True, timeout=10)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    args = json.loads((base / 'sim.log').read_text().splitlines()[0])
                    self.assertEqual(args[-2:], ['+permissive-off', str(elf)])
                    self.assertEqual(args[2:-2], [f'+loadmem={elf}'] if preload == '1' else [])

    def test_run_config_directory(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            shutil.copy2(ROOT / '.run_rocket64_cpphdl.sh', base / 'run.sh')
            shutil.copy2(ROOT / '.native-graph-common.sh', base)
            elf = base / 'matrix.elf'
            elf.write_text('fixture')
            checkout = base / 'chipyard'
            checkout.mkdir()
            subprocess.run(['git', '-C', str(checkout), 'init', '-q'], check=True)
            (checkout / 'build.sbt').write_text('fixture\n')
            configure_product(base, checkout)
            for backend, subdir, target in [
                ('plain', 'plain', 'cpphdl-rocket64-sim'),
                ('optimize-combs', '', 'cpphdl-rocket64-optimized-sim'),
                ('native-graph', 'native-graph', 'cpphdl-rocket64-graph-sim')]:
                with self.subTest(backend=backend):
                    mode = base / 'chipyard/cpphdl-build/OtherConfig' / subdir
                    (mode / 'runtime').mkdir(parents=True)
                    sim = mode / 'runtime' / target
                    sim.write_text('#!/bin/sh\necho "ROCKET RV64 MMUL TEST PASSED: fixture"\n')
                    sim.chmod(0o755)
                    if backend == 'optimize-combs':
                        (mode / 'generated').mkdir()
                        (mode / 'generated/TestHarness_optimized_combs.cpp').write_text('// fixture\n')
                    env = {k: v for k, v in os.environ.items() if not k.startswith('CPPHDL_')}
                    env['CPPHDL_CONFIG'] = 'OtherConfig'
                    timing = mode / 'seconds'
                    env['CPPHDL_TIMING_FILE'] = str(timing)
                    result = subprocess.run(['bash', str(base / 'run.sh'), backend, str(elf)],
                                            env=env, text=True, capture_output=True, timeout=10)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertTrue((mode / 'rocket64-mmul.log').is_file())
                    self.assertRegex(timing.read_text(), r'^\d+\.\d+\n$')

    def test_dispatch(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            product = base / 'firtool'
            product.mkdir()
            for path in ROOT.glob('.build_rocket64_cpphdl*.sh'):
                shutil.copy2(path, product / path.name)
            shutil.copy2(ROOT / '.native-graph-common.sh', product)
            (base / 'include').mkdir()
            (base / 'include/cpphdl.h').touch()
            checkout = base / 'existing chipyard'
            (checkout / 'scripts').mkdir(parents=True)
            subprocess.run(['git', '-C', str(checkout), 'init', '-q'], check=True)
            (product / 'chipyard').symlink_to(checkout)
            patch = product / '.chipyard_cpphdl_patch.sh'
            patch.write_text('#!/bin/sh\nexit 0\n')
            patch.chmod(0o755)
            build = checkout / 'scripts/build-cpphdl-rocket64.sh'
            build.write_text('#!/usr/bin/env python3\nimport json,os,sys\n'
                             'print(json.dumps([os.environ["CPPHDL_BACKEND"], '
                             'os.environ["CPPHDL_OPT_LEVEL"], sys.argv[1:]]))\n')
            build.chmod(0o755)
            configure_product(product, checkout)
            for suffix, backend in [('', 'plain'), ('-optimize-combs', 'optimize-combs'), ('-native-graph', 'native-graph')]:
                with self.subTest(backend=backend):
                    env = {**os.environ, 'CPPHDL_TOOL': '/missing' if backend == 'plain' else '/bin/true',
                           'CPPHDL_BACKEND': 'wrong', 'CPPHDL_OPTIMIZE_COMBS': '1'}
                    env.pop('CPPHDL_OPT_LEVEL', None)
                    result = subprocess.run([str(product / ('.build_rocket64_cpphdl' + suffix + '.sh')), 'test.elf'],
                                            env=env, text=True, capture_output=True)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(json.loads(result.stdout), [backend, '-O2', ['test.elf']])
            build.write_text('#!/bin/bash\nprintf "%s\\n" "$CPPHDL_GRAPH_OPTIONS" "$CPPHDL_EXTRA_DEFINITIONS"\n')
            for threads in (1, 4, 8, 16):
                options = ['--memoize-deltas', '--owned-memories', '--branchless-chunk-deltas']
                if threads > 1:
                    options.extend(['--scope-tasks', '--no-host-overlap'])
                env = dict(PATH=os.environ['PATH'], CPPHDL_TOOL='/bin/true',
                           CPPHDL_OPTIMIZE_THREADS=str(threads), CPPHDL_EXTRA_DEFINITIONS='KEEP_ME')
                for schedule, profile in [('auto', '0'), ('auto', '1'), ('legacy', '0')]:
                    lines = subprocess.check_output(
                        [product / '.build_rocket64_cpphdl-native-graph.sh'],
                        env=dict(env, ROCKET64_NATIVE_SCHEDULE=schedule, ROCKET64_NATIVE_PROFILE=profile),
                        text=True, timeout=10).splitlines()
                    self.assertEqual(lines[0].split(), options if schedule == 'auto' else [])
                    self.assertEqual(lines[1], 'KEEP_ME' + (' CPPHDL_NATIVE_DISPATCH_PROFILE'
                                                          if profile == '1' else ''))
            (checkout / 'drift').write_text('changed revision\n')
            commit(checkout)
            for suffix in ('', '-optimize-combs', '-native-graph'):
                result = subprocess.run([str(product / ('.build_rocket64_cpphdl' + suffix + '.sh'))],
                                        env={**os.environ, 'CPPHDL_TOOL': '/bin/true'},
                                        text=True, capture_output=True)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn('required', result.stderr)
                self.assertNotIn('["', result.stdout)

if __name__ == '__main__':
    unittest.main()
