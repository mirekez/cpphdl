"""Compile and execute concatenation fixtures using HDLCPP or Verilator."""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from TestToolchain import TestToolchain


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('fixture', choices=['WideConcatSlice', 'ConcatPredicate'])
    backend = parser.add_mutually_exclusive_group(required=True)
    backend.add_argument('--hdlcpp')
    backend.add_argument('--verilator')
    parser.add_argument('--cxx', required=True)
    parser.add_argument('--work', required=True, type=Path)
    args = parser.parse_args()
    fixtures = Path(__file__).resolve().parent
    source = fixtures / (args.fixture + '.sv')
    runner = fixtures / (args.fixture + 'Run.cc')
    args.work.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.work) as directory:
        work = Path(directory)
        toolchain = TestToolchain(args.cxx, args.verilator, work)

        def run(command):
            subprocess.run(toolchain.command(command), cwd=work, env=toolchain.env, check=True)

        if args.verilator:
            run([args.verilator, '--cc', '--exe', '--build', '--top-module', args.fixture,
                 '-CFLAGS', '-std=c++23 -DCONCAT_RTL', source, runner])
            run([work / 'obj_dir' / ('V' + args.fixture)])
        else:
            run([args.hdlcpp, source])
            run([args.cxx, '-std=c++23', '-I' + str(fixtures.parents[1] / 'include'),
                 '-I' + str(work), '-fsanitize=address,undefined', runner, '-o', work / 'run'])
            run([work / 'run'])


if __name__ == '__main__':
    main()
