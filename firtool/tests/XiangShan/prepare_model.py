#!/usr/bin/env python3
"""Adapt XiangShan's simulator black boxes to the direct C++HDL runtime."""

import argparse
import json
from pathlib import Path
import re

EXTERNAL_NAME = re.compile(r'cpphdl_external_name = "([^"]+)";')


def inert_external(name, declaration):
    return (name in {"SimJTAG", "SDCardHelper", "imsic_csr_top", "LogPerfHelper"}
            or (name.startswith("Difftest") and name != "DifftestTrapEvent"
                and "// output" not in declaration))


def replace_once(text, before, after):
    if text.count(before) != 1:
        raise ValueError(f"expected one generated declaration matching {before!r}")
    return text.replace(before, after)


def prepare_model(directory):
    for header in sorted(directory.glob("*.h")):
        declaration = header.read_text()
        match = EXTERNAL_NAME.search(declaration)
        if not match:
            continue
        name = match[1]
        implementation = header.with_suffix(".cpp")
        if name in {"MemRWHelper", "FlashHelper"}:
            header.write_text(replace_once(declaration, "void _strobe() {}",
                                           "void _strobe();"))
            with implementation.open("a") as output:
                output.write(f"\nvoid {header.stem}::_strobe() {{\n"
                             "  firtool_cpphdl_external::strobe(*this);\n}\n")
        elif name == "ClockGate":
            # Work evaluates the pre-edge enable once per simulated rising
            # edge, equivalent to the RTL's low-phase enable latch.
            ports = re.findall(r"^  _PORT[^\n]+; // (?:input|output)$", declaration, re.M)
            if {port.split(";")[0].split()[-1] for port in ports} != {"CK", "E", "TE", "Q"}:
                raise ValueError("unexpected XiangShan ClockGate ports")
            header.write_text(
                f'#pragma once\n#include "cpphdl_support.h"\n\n'
                f'class {header.stem} : public cpphdl::Module {{\npublic:\n'
                + "\n".join(ports)
                + "\n  void _assign();\n  void _work(bool) {}\n  void _strobe() {}\n};\n"
            )
            implementation.write_text(
                f'#include "{header.name}"\n\n'
                f"void {header.stem}::_assign() {{\n"
                "  Q = _ASSIGN(CK() & (E() | TE()));\n}\n"
            )
        elif inert_external(name, declaration):
            continue
        elif name != "DifftestTrapEvent" or "// output" in declaration:
            raise ValueError(f"no XiangShan simulation model for external module {name}")


def graph_hosts(graph, generated):
    hosts = json.loads((graph / "hosts.json").read_text())
    idle_types = set()
    for name in {host["type"] for host in hosts}:
        declaration = (generated / (name + '.h')).read_text()
        match = EXTERNAL_NAME.search(declaration)
        if match and inert_external(match[1], declaration):
            idle_types.add(name)
    active = [host for host in hosts if host["type"] not in idle_types]
    idle_outputs = [f'    model.h{host["index"]}_{port["name"]}.fill(0);'
                    for host in hosts if host["type"] in idle_types
                    for port in host["ports"] if port["direction"] == "output"]
    lines = ['#pragma once', '#include "model.h"', '#include "runtime.h"',
             '#include <cpphdl_graph_ports.h>']
    types = sorted({host["type"] for host in active})
    lines.extend(f'#include "{name}.h"' for name in types)
    (graph / "host-sources.txt").write_text(
        "".join(f"{generated / (name + '.cpp')}\n" for name in types)
    )
    lines.extend([
        '',
        'class GraphSimulation {',
        '  cpphdl_native::Model model{};',
    ])
    for host in active:
        ident = f'h{host["index"]}'
        lines.append(f'  {host["type"]} {ident};')
        for port in host["ports"]:
            if port["direction"] == "input":
                lines.append(f'  cpphdl::logic<{port["width"]}> {ident}_{port["name"]} = 0;')
    lines.extend(['', 'public:', f'  static constexpr unsigned active_host_count = {len(active)};',
                  '  const auto& graph() const { return model; }',
                  '  GraphSimulation() {', *idle_outputs])
    for host in active:
        ident = f'h{host["index"]}'
        for port in host["ports"]:
            if port["direction"] == "input":
                signal = port["name"]
                lines.append(f'    {ident}.{signal} = [this] {{ return &{ident}_{signal}; }};')
        lines.append(f'    {ident}._assign();')
    lines.extend([
        '  }',
        '',
        '  void step(bool resetting) {',
        '    using cpphdl::graph_runtime::pack;',
        '    using cpphdl::graph_runtime::unpack;',
        '    model.r_clock[0] = 1;',
        '    model.r_reset[0] = resetting;',
    ])
    for host in active:
        ident = f'h{host["index"]}'
        for port in host["ports"]:
            signal = port["name"]
            if port["direction"] == "output":
                lines.append(f'    pack(model.{ident}_{signal}, {ident}.{signal}());')
    lines.extend([
        '    model.evaluate_with_host([&] {',
        '      if (!resetting && model.r_difftest_uart_out_valid[0])',
        '        xiangshan::uart_byte(model.r_difftest_uart_out_ch[0]);',
    ])
    for host in active:
        ident = f'h{host["index"]}'
        for port in host["ports"]:
            if port["direction"] == "input":
                signal = port["name"]
                lines.append(f'      unpack({ident}_{signal}, model.{ident}_{signal});')
    for host in active:
        index = host["index"]
        lines.append(f'      if (model.host_control_{index}_enable[0])')
        lines.append(f'        h{index}._work(model.host_control_{index}_work_reset[0]);')
    for host in active:
        lines.append(f'      h{host["index"]}._strobe();')
    lines.extend(['    });', '  }', '};', ''])
    (graph / "graph_hosts.h").write_text("\n".join(lines))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=("externals", "graph-hosts"))
    parser.add_argument("directory", type=Path)
    parser.add_argument("--generated", type=Path)
    options = parser.parse_args()
    if options.mode == "externals":
        prepare_model(options.directory)
    else:
        if options.generated is None:
            parser.error("graph-hosts requires --generated")
        graph_hosts(options.directory, options.generated)
