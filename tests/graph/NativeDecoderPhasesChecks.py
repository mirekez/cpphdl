"""Check decoder priority, cross-phase reuse and mutable read dependencies."""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from TestToolchain import TestToolchain

generator = r'''
#include <cpphdl_graph_native.h>
#include <cassert>
using namespace cpphdl::graph;
int main(int argc, char** argv) {
    Graph g;
    auto input = [&](const char* name, unsigned width) {
        auto v = g.wire(width, name, "input");
        g.ports.push_back({name, v, true});
        return v;
    };
    auto clk = input("clk",1), data = input("data",32), addr = input("addr",4);
    auto key = input("key",12), bad = input("bad",1);
    auto history = g.add("state",1,{0},{},{},"event history");
    auto rise = g.binary("and",clk,g.unary("not",history),1);
    g.states.push_back({history,clk,{1}});
    g.memories.push_back({"store",32,8});
    auto read = [&](Value row) {
        return g.add("memory_read",32,row,constant(0,64),constant(0,64));
    };
    auto fixed = read(constant(3,4)), indexed = read(addr);
    g.ports.push_back({"fixed",fixed,false});
    g.ports.push_back({"indexed",indexed,false});
    g.memoryWrites.push_back({0,addr,data,rise});
    g.memoryAccesses.push_back({0,addr,g.binary("and",rise,bad,1),true});
    // Noncontiguous selector, non-power-of-two data width, holes, repeated
    // label and a nonconstant default. A second chain uses a sparse key.
    Value selector{key[8],key[1],key[6]};
    auto match = [&](const Value& bits, unsigned literal) {
        auto diff = g.binary("xor",bits,constant(literal,bits.size()),bits.size());
        return g.unary("not",g.unary("any",diff));
    };
    auto dense = slice(indexed,0,7);
    for (unsigned i : {1,2,3,4,5})
        dense = g.mux(match(selector,i),constant(i*7,7),dense);
    dense = g.mux(match(selector,3),slice(fixed,0,7),dense);
    auto sparse = data;
    for (unsigned i : {0,1,2,3,4,5})
        sparse = g.mux(match(key,i*713),constant(i%2,32),sparse);
    for (unsigned i : {94,95,96})
        sparse = g.mux(match(key,i),constant(13,32),sparse);
    sparse = g.mux(match(key,713),constant(42,32),sparse);
    Value member{0};
    for (unsigned i : {0,21,64,133,201,255})
        member = g.mux(match(slice(key,0,8),i),{1},member);
    g.ports.push_back({"member",member,false});
    auto hit = slice(key, 11, 1);
    for (unsigned i : {0,3,4,5,6,7,1001})
        hit = g.binary("or", hit, match(key,i), 1);
    g.ports.push_back({"hit",hit,false});
    g.ports.push_back({"dense",dense,false});
    g.ports.push_back({"sparse",sparse,false});
    // The guard has a settled dependency and a work-only dependency.
    // Exercise both arms, including a nonzero constant decode.
    auto gate = g.binary("xor", member, slice(key,9,1), 1);
    auto gated = g.mux(gate,constant(37,12),key);
    Value hits;
    for (unsigned i=0;i<24;++i)
        hits.push_back(match(gated,i*37)[0]);
    auto decoded = g.add("state",24,constant(0,24));
    g.states.push_back({decoded,hits,rise});
    g.ports.push_back({"decoded",decoded,false});
    Value bank = constant(0xcafe,32);
    for (unsigned i=0;i<8;++i) {
        auto state = g.add("state",32,constant(i,32),{},{},"q"+std::to_string(i));
        if (i<7) bank.insert(bank.end(),state.begin(),state.end());
        auto v = g.binary("add",state,resize(dense,32),32);
        for(unsigned j=0;j<20;++j)
            v = g.binary("xor",g.binary("add",v,constant(1+i+j,32),32),sparse,32);
        g.states.push_back({state,v,rise});
        g.ports.push_back({"out"+std::to_string(i),state,false});
    }
    auto lookup = [&](const char* name, Value index) {
        Value offset(5,0);
        offset.insert(offset.end(),index.begin(),index.end());
        g.ports.push_back({name,g.add("word_slice",32,bank,offset),false});
    };
    lookup("port_a",slice(addr,0,3));
    lookup("port_b",selector);
    // This wider address can go out of range and must keep its bounds check.
    lookup("bounded",slice(key,0,4));
    if (std::stoul(argv[2]) == 1) g.attributes.push_back({"","native.checkpoints","1"});
    g.emitNative(argv[1],64,std::stoul(argv[2]),true,4);
}
'''

runner = r'''
#include "model.h"
#include <cpphdl_graph_temporal.h>
#include <cassert>
int main() {
    cpphdl_native::Model m;
    uint32_t ram[8]{}, q[8]{0,1,2,3,4,5,6,7};
    for (unsigned k=0; k<4096; ++k) {
#if WORKERS > 1
        using Policy = cpphdl::graph_runtime::DispatchPolicy;
        static_assert(decltype(m)::__cpphdl_thread_count == WORKERS);
        m.__cpphdl_dispatch_policy = (k%3==0 ? Policy::Parallel :
                                      k%3==1 ? Policy::Serial : Policy::Automatic);
#endif
        m.key[0] = k;
        m.data[0] = k*7919u;
        unsigned a = m.addr[0] = (k/11)%8;
        m.clk[0] = 0;
        m.step();
        auto& host = m.memory0[a][0];
        auto check = [&] {
            m.eval(false);
            unsigned s = ((k>>8)&1) | (k&2) | ((k>>4)&4);
            unsigned d = s==3 ? ram[3] : (s>=1 && s<=5 ? s*7 : ram[a]);
            unsigned v = k==713 ? 42 : (k%713==0 && k/713<=5 ? (k/713)%2 : k*7919u);
            if (k>=94 && k<=96) v=13;
            unsigned b=k&255;
            assert(m.member[0]==(b==0 || b==21 || b==64 || b==133 || b==201 || b==255));
            assert(m.hit[0]==(k>=2048 || !k || (k>=3 && k<=7) || k==1001));
            assert(m.dense[0]==(d&127) && m.sparse[0]==v);
            assert(m.fixed[0]==ram[3] && m.indexed[0]==ram[a]);
            auto row = [&](unsigned i) { return !i ? 0xcafeu : i<8 ? q[i-1] : 0u; };
            assert(m.port_a[0]==row(a) && m.port_b[0]==row(s) && m.bounded[0]==row(k%16));
        };
        check();
#if WORKERS == 1
        // Restore dirty registers, event history, RAM and ports into a
        // previously evaluated model, not just a freshly constructed one.
        auto checkpoint = cpphdl::graph_runtime::temporal::save(m);
        m.clk[0] = 1;
        m.step();
        cpphdl::graph_runtime::temporal::restore(m, checkpoint);
        check();
        assert(cpphdl::graph_runtime::temporal::save(m) == checkpoint);
        // Neither a repeated observation nor a write to an unread row
        // should re-run the output cone.
        const auto calls = m.settle_calls;
        unsigned other = (a+1)%8;
        if (other==3) other=4;
        m.memory0[other][0] = ram[other] = k+123;
        check();
        assert(m.settle_calls==calls);
#endif
        host = ram[a] = k*13;
        check();
        m.memory0[3][0] = ram[3] = k+97;
        check();
#if WORKERS == 1
        assert(m.settle_calls>calls);
#endif
        auto copy = m;
        copy.memory0[3][0] ^= 1;
        copy.eval(false);
        assert(copy.fixed[0]==(ram[3]^1));
        check();
        for (unsigned i=0;i<8;++i) {
            q[i] += m.dense[0];
            for (unsigned j=0;j<20;++j) q[i] = (q[i]+1+i+j)^m.sparse[0];
        }
        m.clk[0]=1;
        if (k%31==0) {
            m.bad[0]=1;
            m.addr[0]=9;
            try { m.step(); assert(false); } catch (const std::out_of_range&) {}
            m.addr[0]=a;
            m.bad[0]=0;
        }
        m.step();
        ram[a]=m.data[0];
        check();
        unsigned code = (m.member[0]^((k>>9)&1)) ? 37 : k;
        assert(m.decoded[0]==(code%37==0 && code/37<24 ? 1u<<(code/37) : 0u));
        assert(m.out0[0]==q[0] && m.out1[0]==q[1] && m.out2[0]==q[2] && m.out3[0]==q[3]);
        assert(m.out4[0]==q[4] && m.out5[0]==q[5] && m.out6[0]==q[6] && m.out7[0]==q[7]);
    }
}
'''

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--cxx', required=True)
args = parser.parse_args()
include = Path(__file__).resolve().parents[2] / 'include'
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    tools = TestToolchain(args.cxx, None, work)

    def run(*command):
        subprocess.run(tools.command(command), cwd=work, env=tools.env, check=True, timeout=120)

    flags = [args.cxx, '-O1', '-pthread', '-I' + str(include)]
    (work / 'emit.cpp').write_text(generator)
    (work / 'run.cpp').write_text(runner)
    run(*flags, '-std=c++17', 'emit.cpp', '-o', 'emit')
    for count in (1, 4, 8):
        header = work / 'model.h'
        for part in work.glob('model.part.*.cpp'):
            part.unlink()
        run('./emit', header, count)
        text = header.read_text()
        assert '__cpphdl_slice' in text
        code = text + ''.join(part.read_text() for part in work.glob('model.part.*.cpp'))
        assert 'static constexpr std::array<uint64_t,4> slice' in code
        assert '__cpphdl_fixed_reads' in text and '__cpphdl_indexed_reads' in text
        if count == 1:
            assert '__cpphdl_compute<true,true>' in text and '__cpphdl_bank_' in text
            assert '__cpphdl_settle_chunks = 1;' in text and '__cpphdl_cached_next_words = 0;' in text
            header.write_text(text.replace('struct Model {', 'struct Model { unsigned settle_calls = 0;'))
            part = work / 'model.part.0.cpp'
            start = 'void Model::__cpphdl_chunk_0() {'
            assert start in part.read_text()
            part.write_text(part.read_text().replace(start, start + ' ++settle_calls;'))
        run(*flags, '-std=c++23', '-DWORKERS=' + str(count), 'run.cpp', *work.glob('model.part.*.cpp'), '-o', 'run')
        run('./run')
        print(f'{count} workers, 4096 keys, RAM updates, clocks and failed commits PASS', flush=True)
