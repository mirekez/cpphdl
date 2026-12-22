"""Lower the C++ top and simulate both generated thread kernels together."""
import argparse
from pathlib import Path
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
for name in ("cpphdl", "cxx", "verilator", "work"):
    parser.add_argument("--" + name, required=True, type=Path)
parser.add_argument("flags", nargs=argparse.REMAINDER)
args = parser.parse_args()
source = Path(__file__).resolve().with_name("ThreadedLlm.cpp")
include = "-I" + str(source.parents[3] / "include")
work = args.work.resolve()
work.mkdir(parents=True, exist_ok=True)


def run(label, command):
    log = work / (label + ".log")
    with log.open("w") as out:
        result = subprocess.run(command, stdout=out, stderr=subprocess.STDOUT)
    text = log.read_text()
    if result.returncode:
        raise RuntimeError(f"{label} failed, see {log}\n{text[-2000:]}")
    return text


with tempfile.TemporaryDirectory(dir=work) as tmp:
    rtl = Path(tmp) / "rtl"
    obj = Path(tmp) / "obj"
    flags = args.flags[1:] if args.flags[:1] == ["--"] else args.flags
    run("convert", [args.cpphdl, "--generated-dir", rtl, source, "--", include,
                    "-std=c++17", *flags])
    top = (rtl / "ThreadedLlm.sv").read_text()
    for worker in ("Attention", "FeedForward"):
        if not any(worker in path.stem and path.stem in top
                   for path in rtl.glob("cpphdl_hls_Thread*ClockedMemory*.sv")):
            raise RuntimeError(f"Missing independent Thread kernel for {worker}")
    if "cpphdl_hls_ThreadFifo" not in top:
        raise RuntimeError("Missing activation FIFO")
    sources = sorted(rtl.glob("*.sv"), key=lambda path: (
        path.name != "Predef_pkg.sv", not path.name.endswith("_pkg.sv"), path.name))
    if any("DPI-C" in path.read_text() for path in sources):
        raise RuntimeError("The threaded model must run without C++ callbacks")
    atomic = Path(subprocess.check_output([args.cxx, "-print-file-name=libatomic.so"],
                                          text=True).strip()).parent
    build = run("verilate", [args.verilator, "--cc", "--exe", "--build", "-j", "4",
                            "-Wno-fatal", "--top-module", "ThreadedLlm", "--Mdir", obj,
                            "-MAKEFLAGS", f"CXX={args.cxx} LINK={args.cxx} AR=ar LDFLAGS=-L{atomic}",
                            "-CFLAGS", f"-std=c++17 -O2 -DVERILATOR {include}", *sources, source])
    for warning in ("LATCH", "MULTIDRIVEN", "UNOPTFLAT"):
        if "Warning-" + warning in build:
            raise RuntimeError(f"{warning} in generated RTL, see {work / 'verilate.log'}")
    print(run("simulation", [obj / "VThreadedLlm"]), end="")
