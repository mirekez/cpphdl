"""Check native graph C++17 compatibility, asynchronous resets and quiet timestamps."""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from TestToolchain import TestToolchain

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--cxx', required=True)
args = parser.parse_args()
repo = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix='cpphdl-reset-events-') as directory:
    work = Path(directory)
    tools = TestToolchain(args.cxx, None, work)
    def run(command):
        result = subprocess.run(tools.command(command), env=tools.env,
                                text=True, capture_output=True, timeout=120)
        if result.returncode:
            raise RuntimeError(str(command) + '\n' + result.stdout + result.stderr)
    source = work / 'emit.cpp'
    source.write_text(r'''
#include <cpphdl_graph_native.h>
#include <cassert>
using namespace cpphdl::graph;
int main(int argc,char**argv) {
    // Scoped native options apply to the scope itself and its descendants.
    assert(nativeScopeContains("unit1", "unit1"));
    assert(nativeScopeContains("unit1", "unit1.child"));
    assert(nativeScopeContains("unit1", "unit1/child"));
    assert(!nativeScopeContains("unit1", "unit10"));
    assert(!nativeScopeContains("unit1", "unit"));
    Graph g; g.clockContract=ClockContract::ExplicitEvents;
    auto input=[&](const char*name){auto v=g.wire(1,name,"input");g.ports.push_back({name,v,true});return v;};
    auto clk=input("clk"),slow=input("slow"),reset=input("reset");
    auto edge=[&](Value v,bool falling,const char* name) {
        auto prev=g.add("state",1,constant(falling,1),{},{},name);
        g.states.push_back({prev,v,{1}});
        if(std::string_view(name)=="async reset history")
            g.ports.push_back({"__cpphdl_async_reset_"+std::to_string(g.states.size()),Value{v[0],prev[0]},false});
        return g.binary("and",falling?g.unary("not",v):v,falling?prev:g.unary("not",prev),1);
    };
    auto fastEdge=edge(clk,false,"event history"),slowEdge=edge(slow,false,"event history");
    auto clockAlias=g.wire(1,"clock_alias");
    auto duplicateFast=edge(clockAlias,false,"event history");
    g.connect(clockAlias,clk);
    auto fastFall=edge(clk,true,"event history");
    auto constantEdge=edge({0},false,"event history");
    auto fallingCount=g.wire(16,"falling_count","state");
    g.states.push_back({fallingCount,g.binary("add",fallingCount,constant(1,16),16),
                        g.binary("or",fastFall,constantEdge,1)});
    g.ports.push_back({"falling_count",fallingCount,false});
    auto reset_n=g.wire(1,"reset_n","state");
    g.states.push_back({reset_n,g.unary("not",reset),fastEdge});
    auto resetEdge=edge(reset_n,true,"async reset history");
    auto duplicateReset=edge(reset_n,true,"async reset history");
    auto state=g.wire(8,"value","state");
    auto enable=g.binary("or",slowEdge,g.binary("or",resetEdge,duplicateReset,1),1);
    g.states.push_back({state,g.mux(reset_n,g.binary("add",state,constant(1,8),8),constant(0,8)),enable});
    g.ports.push_back({"value",state,false});
    // Independent state cones force the parallel variants to keep all lanes.
    for(unsigned b=0;b<8;++b) {
        auto s=g.wire(32,"lane_state"+std::to_string(b),"state"),next=s;
        for(unsigned j=0;j<16;++j)
            next=g.binary("mul",g.binary("add",next,constant(j+b+1,32),32),constant(3,32),32);
        g.states.push_back({s,next,b%2?fastEdge:duplicateFast});
        g.ports.push_back({"out"+std::to_string(b),s,false});
    }
    auto original=g;
    g.emit(argv[1]);
    // Both initial values for clk must survive, along with slow and reset_n.
    assert(std::count_if(g.states.begin(),g.states.end(),[&](const State& s) {
        const auto& name=g.nodes[Graph::owner(s.bits.front())].name;
        return name=="event history" || name=="async reset history";
    })==4);
    assert(std::count_if(g.ports.begin(),g.ports.end(),[](const Port& p) {
        return p.name.rfind("__cpphdl_async_reset_",0)==0;
    })==1);
    auto quiet=original;quiet.attributes.push_back({"","native.quiet_events","1"});quiet.emit(argv[2],2);
    for(unsigned n:{2u,4u,6u}) {
        auto parallel=original;parallel.attributes.push_back({"","native.quiet_events","1"});
        parallel.emit(std::string(argv[2])+std::to_string(n),16,n,false,false,true,false,true);
    }
    // Turn the derived reset into an input for the automatic step path.
    auto direct=original;
    std::erase_if(direct.states,[&](const State& s){return s.bits==reset_n;});
    direct.nodes[Graph::owner(reset_n.front())].op="input";
    direct.ports.push_back({"reset_n_pin",reset_n,true});
    direct.ports.push_back({"sampled_clk",direct.states.front().bits,false});
    auto scalar=direct;
    scalar.emitNative(argv[3],16,1,true,0);
    auto parallel=direct;
    parallel.emitNative(std::string(argv[3])+"4",16,4,true,0);

    auto freeRunning=direct.wire(8,"free_running","state");
    direct.states.push_back({freeRunning,direct.binary("add",freeRunning,constant(1,8),8),{1}});
    direct.ports.push_back({"free_running",freeRunning,false});
    direct.emitNative(std::string(argv[3])+".fallback",16,1,true,0);
    // State-derived clocks are still rejected, unlike labeled reset events.
    Graph bad; bad.clockContract=ClockContract::ExplicitEvents;
    auto derived=bad.wire(1,"derived","state");
    auto history=bad.add("state",1,{},{},{},"event history");
    bad.states.push_back({derived,bad.unary("not",derived),{1}});
    bad.states.push_back({history,derived,{1}});
    bad.ports.push_back({"out",history,false});
    bool rejected=false;
    try { bad.emit(std::string(argv[2])+".bad"); } catch(const std::runtime_error&) { rejected=true; }
    assert(rejected);
}
''')
    flags = [args.cxx, '-std=c++17', '-O1', '-I' + str(repo / 'include')]
    run([args.cxx, '-std=c++23', *flags[2:], source, '-o', work / 'emit'])
    run([work / 'emit', work / 'plain.h', work / 'quiet.h', work / 'automatic.h'])
    automatic_step = '__cpphdl_sample_inactive_edges'
    for name in ('automatic.h', 'automatic.h4'):
        assert automatic_step in (work / name).read_text()
    for name in ('plain.h', 'automatic.h.fallback'):
        assert automatic_step not in (work / name).read_text()
    runner = work / 'run.cpp'
    runner.write_text(r'''
#define cpphdl_native plain
#include "plain.h"
#undef cpphdl_native
#include "quiet.h"
#include <cassert>
int main() {
    plain::Model a; cpphdl_native::Model b;
    unsigned expected=0,falls=0; bool oldFast=false,oldSlow=false,reset_n=false;
    unsigned quiet=0;
    for(unsigned i=0;i<4096;++i) {
        bool fast=(i/2)%2,slow=(i/13)%2,reset=i%89<11;
        a.clk[0]=b.clk[0]=fast; a.slow[0]=b.slow[0]=slow; a.reset[0]=b.reset[0]=reset;
        if(slow&&!oldSlow)expected=reset_n?(expected+1)&255:0;
        if(fast&&!oldFast) { if(reset&&reset_n)expected=0; reset_n=!reset; }
        if(!fast&&(i==0||oldFast))++falls;
        a.step(); b.eval(false);
        if(b.__cpphdl_advance_quiet_event()) { ++quiet; b.eval(false); } else b.step();
        assert(a.value[0]==expected && b.value[0]==expected);
        assert(a.falling_count[0]==falls && b.falling_count[0]==falls);
        oldFast=fast;oldSlow=slow;
    }
    assert(quiet>100);
}
''')
    run([*flags, runner, '-o', work / 'run'])
    run([work / 'run'])
    parallel = work / 'parallel.cpp'
    parallel.write_text(r'''
#define cpphdl_native plain
#include "plain.h"
#undef cpphdl_native
#define cpphdl_native quiet2
#include "quiet.h2"
#undef cpphdl_native
#define cpphdl_native quiet4
#include "quiet.h4"
#undef cpphdl_native
#define cpphdl_native quiet6
#include "quiet.h6"
#undef cpphdl_native
#define cpphdl_native automatic1
#include "automatic.h"
#undef cpphdl_native
#define cpphdl_native automatic4
#include "automatic.h4"
#undef cpphdl_native
#include <cassert>
template<class M> auto outputs(const M& m){return std::array{m.value,m.out0,m.out1,m.out2,m.out3,m.out4,m.out5,m.out6,m.out7,m.falling_count};}
template<class M> void check(){
    plain::Model reference;M model;std::array<uint32_t,8> expected{};
    bool previousFast=false;unsigned quiet=0,falls=0;
    for(unsigned i=0;i<8192;++i){
        // Extended stopped-clock intervals exercise cached bank transitions.
        bool fast=i%257<160?(i/2)%2:false,slow=(i/13)%2,reset=i%89<11;
        auto drive=[&](auto& m){m.clk[0]=fast;m.slow[0]=slow;m.reset[0]=reset;};
        drive(reference);drive(model);reference.step();model.eval(false);
        if(model.__cpphdl_advance_quiet_event()){++quiet;model.eval(false);}else model.step();
        if(fast&&!previousFast)for(unsigned b=0;b<8;++b)for(unsigned j=0;j<16;++j)expected[b]=(expected[b]+j+b+1)*3u;
        if(!fast&&(i==0||previousFast))++falls;
        auto actual=outputs(model);assert(actual==outputs(reference));
        for(unsigned b=0;b<8;++b)assert(actual[b+1][0]==expected[b]);
        assert(actual.back()[0]==falls);
        previousFast=fast;
    }
    assert(quiet>100);
}
template<class M> void checkAutomatic(){
    M reference, model;
    for(unsigned i=0;i<8192;++i) {
        // Stop each clock independently and switch reset between edges.
        const bool fast=i%257<160&&(i/2)%2, slow=i%307<190&&(i/13)%2;
        const bool reset_n=i%89>=11;
        auto drive=[&](auto& m){m.clk[0]=fast;m.slow[0]=slow;m.reset_n_pin[0]=reset_n;};
        drive(reference);drive(model);
        if(i%5==0) { reference.eval(false);model.eval(false); }
        reference.eval(true);reference.eval(false);
        model.step();
        assert(outputs(model)==outputs(reference));
        assert(model.sampled_clk[0]==fast && reference.sampled_clk[0]==fast);
    }
}
int main(){
    static_assert(quiet2::Model::__cpphdl_thread_count==2);
    static_assert(quiet4::Model::__cpphdl_thread_count==4);
    static_assert(quiet6::Model::__cpphdl_thread_count==6);
    check<quiet2::Model>();check<quiet4::Model>();check<quiet6::Model>();
    static_assert(automatic4::Model::__cpphdl_thread_count==4);
    checkAutomatic<automatic1::Model>();checkAutomatic<automatic4::Model>();
}
''')
    run([args.cxx, '-std=c++23', '-O1', '-pthread', '-fsanitize=undefined', '-fno-sanitize-recover=all',
         '-I' + str(repo / 'include'), parallel, '-o', work / 'parallel'])
    run([work / 'parallel'])
print('native reset events: stopped/independent clocks, quiet timestamps and state-clock rejection PASS')
