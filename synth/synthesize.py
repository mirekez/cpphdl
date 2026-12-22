#!/usr/bin/env python3
"""Synthesize ordinary C++HDL or a scheduled HLS design through the shared graph."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'tools'))
from graph_clocks import add_clock_arguments, clock_arguments


def emitter_environment(compiler, timeout):
    """Run the generated host executable with its compiler's runtime libraries."""
    env = os.environ.copy()
    directories = []
    for name in ('libstdc++.so', 'libgcc_s.so.1'):
        library = subprocess.check_output(
            [compiler, '-print-file-name=' + name], text=True, timeout=timeout).strip()
        if library and Path(library).is_file():
            directory = str(Path(library).resolve().parent)
            if directory not in directories:
                directories.append(directory)
    if directories:
        inherited = env.get('LD_LIBRARY_PATH', '')
        env['LD_LIBRARY_PATH'] = ':'.join(directories + ([inherited] if inherited else []))
    return env


def main():
    arguments = sys.argv[1:]
    flags = []
    if '--' in arguments:
        split = arguments.index('--')
        arguments, flags = arguments[:split], arguments[split + 1:]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cpphdl', required=True)
    parser.add_argument('--top', required=True, help='C++ root object variable or top module class')
    parser.add_argument('--module', default='SynthTop', help='output Verilog module')
    parser.add_argument('--output', required=True, type=Path, help='new or empty directory')
    mapping = parser.add_mutually_exclusive_group()
    mapping.add_argument('--operations-only', action='store_true',
                         help='emit timing and operation RTL for FPGA synthesis; skip generic gate/RAM expansion')
    mapping.add_argument('--preserve-ram', action='store_true',
                         help='emit generic gates for logic, retaining clocked RAM blocks')
    parser.add_argument('--cxx', default=os.environ.get('CXX', 'c++'))
    parser.add_argument('--tool-timeout', type=int, default=300,
                        help='maximum seconds for each external tool invocation (default: 300)')
    parser.add_argument('--retiming', choices=('keep_behaviour_retiming', 'floating_pipeline_retiming'))
    parser.add_argument('--pipeline-latency', type=int,
                        help='exact pipeline cycles for a combinational core; partition internal logic and balance paths')
    parser.add_argument('--pipeline-enable', default='', help='one-bit input; hold outputs on bubbles after delaying this launch enable')
    parser.add_argument('--clock-period-ns', type=float, help='estimated timing target for retiming')
    parser.add_argument('--retime-module', default='', help='C++ instance path; default is the whole design')
    parser.add_argument('--delay-scale', type=float, default=1.0, help='scale all built-in delay estimates')
    parser.add_argument('source', type=Path)
    add_clock_arguments(parser)
    args = parser.parse_args(arguments)
    if args.pipeline_latency is not None and (args.pipeline_latency <= 0 or args.retiming):
        parser.error('--pipeline-latency must be positive and cannot be combined with --retiming')
    if args.pipeline_enable and args.pipeline_latency is None:
        parser.error('--pipeline-enable requires --pipeline-latency')
    if args.tool_timeout <= 0:
        parser.error('--tool-timeout must be positive')
    clocks = clock_arguments(parser, args)
    import math
    if args.retiming and (args.clock_period_ns is None or not math.isfinite(args.clock_period_ns) or args.clock_period_ns <= 0):
        parser.error('--retiming requires positive --clock-period-ns')
    if not args.retiming and (args.clock_period_ns is not None or args.retime_module):
        parser.error('--clock-period-ns/--retime-module require --retiming')
    if not math.isfinite(args.delay_scale) or args.delay_scale <= 0:
        parser.error('--delay-scale must be positive')
    if not re.fullmatch(r'[A-Za-z_][A-Za-z_0-9]*', args.module):
        parser.error('invalid output module name')
    output = args.output.resolve()
    if output.exists() and (not output.is_dir() or any(output.iterdir())):
        parser.error('output must be a new or empty directory')
    root = Path(__file__).resolve().parent.parent
    manifest = {'backend': 'cpphdl-synth', 'status': 'building', 'commands': [],
                'clock_contract': 'named clock edges' if clocks else 'one rising clk edge per work/strobe transaction',
                'clocks': clocks,
                'mapping': 'generic gates, no physical timing guarantee'}
    try:
        source = args.source.resolve(strict=True)
        compiler = shutil.which(args.cxx)
        if not compiler:
            raise RuntimeError('C++ compiler must be available')
        compiler = str(Path(compiler).absolute())
        cpphdl = str(Path(args.cpphdl).resolve(strict=True))
        output.mkdir(parents=True, exist_ok=True)

        def save():
            (output / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')

        def run(command, label, cwd=output, env=None):
            command = list(map(str, command))
            manifest['commands'].append(command)
            save()
            with (output / (label + '.log')).open('w') as log:
                result = subprocess.run(command, cwd=cwd, stdout=log, stderr=log,
                                        timeout=args.tool_timeout, env=env)
            if result.returncode:
                path = output / (label + '.log')
                detail = path.read_text(errors='replace')[-8192:]
                raise RuntimeError(f'{label} failed: see {path}\n{detail}')

        manifest['graph_frontend'] = 'C++ RTL with automatic AST Clocked scheduling -> C++HDL graph'
        run([cpphdl, '--lower-synthesis-graph', source, output / 'graph.cc', args.top, *clocks,
             '--', '-std=c++17', '-DSYNTHESIS', '-I' + str(root / 'include'), *flags], 'lower', cwd=Path.cwd())
        run([compiler, '-std=c++17', '-O1', '-DCPPHDL_GRAPH_NO_MAIN', '-DCPPHDL_GRAPH_CORE_ONLY',
             '-I' + str(root / 'include'), output / 'graph.cc', root / 'synth/Main.cpp',
             root / 'synth/Verilog.cpp', root / 'synth/Mapping.cpp', root / 'synth/timing.cpp', root / 'synth/retiming.cpp', '-o', output / 'emit'], 'compile-emitter')
        run([output / 'emit', output / 'operations.v', args.module, output / 'timing.json',
             output / 'retimed_graph.cc', args.retiming or 'none', str(args.clock_period_ns or 0),
             args.retime_module, str(args.delay_scale), str(args.pipeline_latency or 0), args.pipeline_enable,
             *(['operations-only'] if args.operations_only else (['preserve-ram'] if args.preserve_ram else []))], 'emit',
            env=emitter_environment(compiler, args.tool_timeout))
        manifest['timing'] = json.loads((output / 'timing.json').read_text())
        if args.operations_only:
            manifest.update(status='complete', mapping='operation RTL for technology synthesis; RAM inference preserved')
            external = {box['module'] for box in manifest['timing']['external_blackboxes']}
            if external: manifest['external_implementations_required'] = sorted(external)
            save()
            print(output / 'operations.v')
            return 0
        boxes = {box['module'] for box in manifest['timing']['keep_boxes']}
        external = {box['module'] for box in manifest['timing']['external_blackboxes']}
        replacements = {box['module'] for box in manifest['timing'].get('pipeline_replacements', [])}
        design = json.loads((output / 'gates.json').read_text())
        cells = design['modules'][args.module].get('cells', {})
        counts = {}
        for cell in cells.values():
            kind = cell['type']
            if not kind.startswith('$_') and kind not in boxes and kind not in external and kind not in replacements:
                raise RuntimeError(f'unmapped cell remains: {kind}')
            counts[kind] = counts.get(kind, 0) + 1
        if boxes:
            manifest['mapping'] = 'generic gates with preserved operation-level modules for technology mapping'
        if replacements:
            manifest['mapping'] = 'generic gates with latency-parameterized pipeline replacements'
        if external:
            manifest['mapping'] = 'generic gates with external blackboxes; external implementations required'
            manifest['external_implementations_required'] = sorted(external)
        if args.preserve_ram:
            manifest['preserved_ram_blocks'] = len(design['modules'][args.module]['memories'])
            manifest['mapping'] += '; clocked RAM blocks retained'
        manifest.update(status='complete', cells=counts)
        save()
        print(output / 'gates.v')
        return 0
    except (OSError, RuntimeError, ValueError, KeyError, subprocess.SubprocessError) as error:
        manifest.update(status='failed', error=str(error))
        if output.is_dir():
            (output / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
        print(f'C++HDL synthesis: {error}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    sys.exit(main())
