#!/usr/bin/env python3
"""Adapt the pinned OpenTitan simulation top and its boot memories."""
import json
import re
import sys
from collections import defaultdict
from pathlib import Path


def replace_once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"expected exactly one occurrence of {old!r}")
    return text.replace(old, new)


def source_list(source):
    core = list(Path.cwd().glob("lowrisc_systems_chip_earlgrey_verilator_*.vc"))
    if len(core) != 1:
        raise ValueError("expected one FuseSoC chip manifest")
    flags = []
    for line in core[0].read_text().splitlines():
        line = line.strip()
        if line.startswith(("+incdir+", "+define+", "-D")) or (
            not line.startswith("-") and line.endswith((".sv", ".v"))
        ):
            flags.append(line)
    pinmux = source / "hw/top_earlgrey/ip/pinmux/rtl/autogen"
    package = next(i for i, flag in enumerate(flags) if flag.endswith("/pinmux_pkg.sv"))
    flags[package:package] = [str(pinmux / f"pinmux_reg_{part}.sv") for part in ("pkg", "top")]

    # The upstream C++ simulation harness binds a sink to the CPU simulation
    # window. Make the same RTL connection and observe firmware status writes.
    def cpu(text):
        anchor = "  tlul_err_resp u_sim_win_rsp ("
        start = text.index(anchor)
        finish = text.index("\n  );", start)
        sink = text[start:finish].replace("tlul_err_resp", "tlul_sink").replace(".tl_h_i(", ".tl_i(").replace(".tl_h_o(", ".tl_o(")
        text = text[:start] + sink + text[finish:]
        declaration = "  import tlul_pkg::tl_h2d_t;"
        text = replace_once(text, declaration, """  always_ff @(posedge clk_i or negedge rst_ni) begin
    if (!rst_ni) bench_status_o <= 0;
    else if (tl_win_h2d.a_valid && tl_win_d2h.a_ready &&
             tl_win_h2d.a_mask == '1 && tl_win_h2d.a_opcode == tlul_pkg::PutFullData &&
             tl_win_h2d.a_address == 32'h411f0080)
      bench_status_o <= tl_win_h2d.a_data[15:0];
  end
""" + declaration)
        index = text.index("  input logic", text.index("module rv_core_ibex"))
        return text[:index] + "  output logic [15:0] bench_status_o,\n" + text[index:]

    def top(text):
        text = replace_once(text, "  // Multiplexed I/O", "  output logic [15:0] bench_status_o,\n  // Multiplexed I/O")
        port = "      .corei_tl_h_o(main_tl_rv_core_ibex__corei_req),"
        return replace_once(text, port, "      .bench_status_o(bench_status_o),\n" + port)

    def chip(text):
        text = replace_once(text, "  input rst_ni,", "  input rst_ni,\n  output logic [15:0] bench_status_o,")
        port = "    .por_n_i                      (por_n             ),"
        return replace_once(text, port, "    .bench_status_o                (bench_status_o),\n" + port)

    flags.insert(0, str(source / "hw/dv/sv/sim_sram/tlul_sink.sv"))
    for filename, transform in (("rv_core_ibex.sv", cpu), ("top_earlgrey.sv", top),
                                ("chip_earlgrey_verilator.sv", chip)):
        index, flag = next((i, f) for i, f in enumerate(flags) if f.endswith("/" + filename))
        path = Path("bench_" + filename)
        path.write_text(transform(Path(flag).read_text()))
        flags[index] = str(path)
    Path("chip-boot.f").write_text("\n".join(flags) + "\n")


def read_vmem(path, size, default):
    values = [default] * size
    if path:
        text = re.sub(r"/\*.*?\*/|//[^\n]*", " ", path.read_text(), flags=re.S)
        address = 0
        for token in text.split():
            if token.startswith("@"):
                address = int(token[1:], 16)
            else:
                values[address] = int(token, 16)
                address += 1
    return values


def save_json(data, destination):
    with destination.open("w") as stream:
        json.dump(data, stream, separators=(",", ":"))


def seed(source, destination, folder):
    data = json.loads(source.read_bytes())
    seen = set()
    for name, module in data["modules"].items():
        for cell in module["cells"].values():
            if cell["type"] != "$mem_v2":
                continue
            params = cell["parameters"]
            memory = params["MEMID"]
            default = 0
            if "u_rom_ctrl" in memory and "u_prim_rom" in memory:
                image = "rom"
            elif "prim_generic_otp" in name and "u_prim_ram_1p_adv.u_mem" in memory:
                image = "otp"
            elif "u_prim_flash_bank.u_mem" in memory:
                image = "flash0" if "gen_prim_flash_banks[0]" in memory else "flash1"
                default = (1 << 64) - 1
            else:
                continue
            if image in seen:
                raise ValueError(f"duplicate boot image {image} for {memory}")
            seen.add(image)
            width, size = (int(params[k], 2) for k in ("WIDTH", "SIZE"))
            path = folder / (image + ".vmem") if image != "flash1" else None
            values = read_vmem(path, size, default)
            params["INIT"] = "".join(f"{value & ((1 << width) - 1):0{width}b}" for value in reversed(values))
            print(image, width, size, memory)
    if seen != {"rom", "otp", "flash0", "flash1"}:
        raise ValueError(f"unexpected boot images {seen}")
    save_json(data, destination)


def bank_memories(source, destination):
    # Keep bits that share a write mask together. Give each bit of a
    # multiport RAM its own bank so sampling cannot split its write guard.
    data = json.loads(source.read_bytes())
    count = 0
    for module in data["modules"].values():
        for name, cell in list(module["cells"].items()):
            if cell["type"] != "$mem_v2":
                continue
            p = cell["parameters"]
            w, rp, wp, size = (int(p[k], 2) for k in ("WIDTH", "RD_PORTS", "WR_PORTS", "SIZE"))
            original = cell["connections"]
            groups = defaultdict(list)
            for bit in range(w):
                groups[(bit,) if wp > 1 else tuple(original["WR_EN"][i * w + bit] for i in range(wp))].append(bit)
            if wp > 1:
                cell["attributes"]["bench_sampled"] = "1"
            if len(groups) <= 1:
                continue
            if any("1" in p[k] for k in ("RD_WIDE_CONTINUATION", "WR_WIDE_CONTINUATION")):
                raise ValueError(f"unexpected wide port on {p['MEMID']}")
            print(f"{p['MEMID']} width {w} depth {size} banks {[len(g) for g in groups.values()]}", flush=True)
            def lanes(words, ports, selected):
                return [words[port * w + bit] for port in range(ports) for bit in selected]
            del module["cells"][name]
            for idx, bits in enumerate(groups.values()):
                bank = {"type": cell["type"], "parameters": dict(p),
                        "attributes": dict(cell["attributes"]), "connections": dict(original),
                        "port_directions": dict(cell["port_directions"]), "hide_name": 0}
                bp = bank["parameters"]
                bp["WIDTH"] = format(len(bits), "032b")
                bp["MEMID"] = p["MEMID"] + "__bank_" + "_".join(map(str, bits))
                if rp:
                    for field in ("RD_ARST_VALUE", "RD_SRST_VALUE", "RD_INIT_VALUE"):
                        bp[field] = "".join(reversed(lanes(p[field][::-1], rp, bits)))
                init = p["INIT"]
                if init.count("x") == len(init):
                    bp["INIT"] = "x" * (size * len(bits))
                else:
                    bp["INIT"] = "".join(reversed(lanes(init[::-1], size, bits)))
                for field, ports in (("WR_EN", wp), ("WR_DATA", wp), ("RD_DATA", rp)):
                    bank["connections"][field] = lanes(original[field], ports, bits)
                module["cells"][name + f"__bank_{idx}"] = bank
            count += 1
    print(f"Partitioned {count} masked RAMs", flush=True)
    save_json(data, destination)


def sample(source, destination):
    # clk2fflogic produces free-running state and clockless RAM writes for
    # the selected cells. Update them on a pulse after each host clock edge.
    data = json.loads(source.read_bytes())
    if len(data["modules"]) > 1:
        raise ValueError("expected a flat circuit")
    module = next(iter(data["modules"].values()))
    clock = 1 + max(bit for net in module["netnames"].values() for bit in net["bits"] if isinstance(bit, int))
    port = "bench_sample"
    module["ports"][port] = {"direction": "input", "bits": [clock]}
    module["netnames"][port] = {"hide_name": 0, "bits": [clock], "attributes": {}}
    for cell in module["cells"].values():
        if cell["type"] == "$ff":
            cell["type"] = "$dff"
            cell["parameters"]["CLK_POLARITY"] = "1"
            cell["connections"]["CLK"] = [clock]
            cell["port_directions"]["CLK"] = "input"
        if cell["type"] == "$mem_v2" and "bench_sampled" in cell["attributes"]:
            n = int(cell["parameters"]["WR_PORTS"], 2)
            assert cell["parameters"]["WR_CLK_ENABLE"] == "0" * n
            cell["parameters"]["WR_CLK_ENABLE"] = "1" * n
            cell["parameters"]["WR_CLK_POLARITY"] = "1" * n
            cell["connections"]["WR_CLK"] = [clock] * n
    module["cells"] = {f"bench_cell_{i}": cell for i,cell in enumerate(module["cells"].values())}
    module["netnames"] = {
        name if name in module["ports"] else f"bench_net_{i}": net
        for i,(name,net) in enumerate(module["netnames"].items())
    }
    for cell in module["cells"].values():
        cell["hide_name"] = 0
    for net in module["netnames"].values():
        net["hide_name"] = 0
    save_json(data, destination)


def merge_writes(source):
    source = source.read_text()
    # Yosys's memory writer uses a block for each write port. A common sampling
    # clock permits those blocks to be combined without changing the assignments.
    pattern = re.compile(r'  always @\(posedge bench_sample\) begin\n(.*?)^  end\n', re.M | re.S)
    writes = {}
    def merge(match):
        body = match[1]
        targets = set(re.findall(r'^      (\\\S+) \[.*?\] <= ', body, re.M))
        if len(targets) == 1:
            writes.setdefault(targets.pop(), []).append(body)
            return ''
        return match[0]
    out = pattern.sub(merge, source)
    closing = out.rfind("\nendmodule")
    if closing < 0:
        raise ValueError("missing endmodule")
    out = out[:closing] + "\n" + "".join(
        f"  always @(posedge bench_sample) begin\n{''.join(bodies)}  end\n"
        for bodies in writes.values()) + out[closing:]
    # The native runtime starts registers at zero. Move positive reset
    # initialization to complemented scalar storage so it starts at zero as well.
    out = re.sub(r"^(  reg\b[^;=]*?) = \d+'[hbd]0+;$", r"\1;", out, flags=re.M)
    for reg in re.findall(r"^  reg (_\d+_) = 1'h1;$", out, re.M):
        out = out.replace(f"  reg {reg} = 1'h1;", f"  reg inv_{reg};\n  wire {reg} = ~inv_{reg};")
        out, changed = re.subn(rf"^(\s*){reg}\s*<=\s*(.*?);", rf"\1inv_{reg} <= ~(\2);", out, flags=re.M)
        if changed != 1:
            raise ValueError((reg, changed))
    return out


def write_models(source):
    text = merge_writes(source)
    values = defaultdict(list)
    block = re.compile(r"  initial begin\n((?:    \\[^\n]*\n)+)  end\n")
    entry = re.compile(r"    \\(\S+) \[(\d+)\] = \d+'h([0-9a-fA-F]+);$")

    def take(match):
        for line in match[1].splitlines():
            row = entry.fullmatch(line)
            if row is None:
                raise ValueError(f"unexpected memory initializer {line}")
            name, address, value = row.groups()
            values[name].append((address, value))
        return ""

    text = block.sub(take, text)
    ending = text.rfind("\nendmodule")
    reference, native = [], []
    roms = 0
    with Path("memory-images.tsv").open("w") as manifest:
        for number, (name, rows) in enumerate(values.items()):
            base = Path(f"boot-image-{number}")
            with base.with_suffix(".tsv").open("w") as stream:
                stream.writelines(f"{address}\t{value}\n" for address, value in rows)
            vmem = base.resolve().with_suffix(".vmem")
            with vmem.open("w") as stream:
                stream.writelines(f"@{int(address):x} {value}\n" for address, value in rows)
            reference.append(f"  initial $readmemh({json.dumps(str(vmem))}, \\{name} );\n")
            if "u_rom_ctrl" in name and "u_prim_rom" in name:
                # HDLCPP recognizes a RAM by its procedural write. A disabled
                # write makes its ROM storage available for external loading.
                roms += 1
                native.append(f"  always @(posedge bench_sample) if (1'b0) \\{name} [0] <= '0;\n")
            print(name, base.with_suffix(".tsv"), len(rows), sep="\t", file=manifest)
    if roms != 1:
        raise ValueError(f"expected one boot ROM, found {roms}")
    for name, extra in (("reference", reference), ("native", native)):
        Path(f"{name}.v").write_text(text[:ending + 1] + "".join(extra) + text[ending + 1:])


def write_loader(manifest, model, output):
    memories = {}
    for line in model.read_text().splitlines():
        index, _, depth, name = line.split("\t")
        short = name.split(".\\", 1)[-1].removeprefix("\\").strip()
        memories[short] = (index, int(depth))
    calls = []
    for line in manifest.read_text().splitlines():
        name, path, rows = line.split("\t")
        if name not in memories:
            raise ValueError(f"memory {name!r} is missing from the native graph")
        index, depth = memories[name]
        if int(rows) > depth:
            raise ValueError(f"initial contents exceed depth of memory {name!r}")
        calls.append(f"    load(m.memory{index}, {json.dumps(path)});")
    output.write_text("inline void load_images(Model& m) {\n" + "\n".join(calls) + "\n}\n")


def expose_firmware(path):
    text = path.read_text()
    old = "    return DefaultInfo(\n        executable = executable,\n"
    middle = "        runfiles = ctx.runfiles(files = runfiles).merge_all([harness_runfiles, coverage_runfiles]),\n"
    new = '    ), OutputGroupInfo(hdlcpp_firmware = depset([provides["vmem"]] if p and provides.get("vmem") else []))'
    text = replace_once(text, old + middle + "    )", old + middle + new)
    path.write_text(text)


if __name__ == "__main__":
    commands = {
        "manifest": source_list, "seed": seed, "banks": bank_memories,
        "sample": sample, "models": write_models, "loader": write_loader,
        "firmware": expose_firmware,
    }
    commands[sys.argv[1]](*map(Path, sys.argv[2:]))
