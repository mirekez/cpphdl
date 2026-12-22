// SPDX-License-Identifier: Apache-2.0
#include "Workers.h"

class ThreadedLlm : public cpphdl::Module {
    using C = threaded_llm::C;
    template<class T> using Worker = cpphdl::hls::Thread<cpphdl::hls::ClockedMemory<T,32,true>>;
    Worker<threaded_llm::Attention> attention;
    Worker<threaded_llm::FeedForward> ffn;
    cpphdl::hls::ThreadFifo<64, 4> link;
    cpphdl::reg<cpphdl::u32> produced, consumed;
    bool first() { return unsigned(produced) % C::dim == 0; }
    bool room() { return unsigned(produced) < unsigned(C::context * C::dim); }
public:
    cpphdl::hls::ExternalMemoryIf<> bank0_out, bank1_out;
    _PORT(bool) valid_in, ready_out, ready_in, valid_out;
    _PORT(uint32_t) token_in, token_out;
    _PORT(bool) fault_out, push_out, pop_out;

    void _assign() {
        attention.command_valid_in = _ASSIGN(room() && (!first() || (valid_in() && token_in() < C::vocab)));
        attention.operation_in = _ASSIGN(token_in());
        attention.index_in = _ASSIGN(unsigned(produced) / C::dim);
        attention.value_in = _ASSIGN(unsigned(produced) % C::dim);
        attention.response_ready_in = _ASSIGN(link.write_ready_out());
        assignIf(*this, attention, bank0_out, attention.memory_out);
        ready_out = _ASSIGN(room() && first() && attention.command_ready_out() &&
                            (!valid_in() || token_in() < C::vocab));

        link.write_valid_in = _ASSIGN(attention.response_valid_out());
        link.write_data_in = _ASSIGN(cpphdl::u64(attention.result_out()));
        link.read_ready_in = _ASSIGN(ffn.command_ready_out());
        link._assign();

        ffn.command_valid_in = _ASSIGN(link.read_valid_out());
        ffn.operation_in = _ASSIGN(uint32_t(link.read_data_out()));
        ffn.index_in = _ASSIGN(uint32_t(uint64_t(link.read_data_out()) >> 32));
        ffn.value_in = _ASSIGN(unsigned(consumed));
        ffn.response_ready_in = _ASSIGN(ffn.result_out() == 0 || ready_in());
        assignIf(*this, ffn, bank1_out, ffn.memory_out);
        valid_out = _ASSIGN(ffn.response_valid_out() && ffn.result_out() != 0);
        token_out = _ASSIGN(uint32_t(ffn.result_out()) - 1);
        fault_out = _ASSIGN(attention.fault_out() != 0 || ffn.fault_out() != 0);
        push_out = _ASSIGN(link.write_valid_in() && link.write_ready_out());
        pop_out = _ASSIGN(link.read_valid_out() && link.read_ready_in());
    }

    void _work(bool reset) {
        attention._work(reset);
        link._work(reset);
        ffn._work(reset);
        if (reset) { produced.clr(); consumed.clr(); }
        else {
            if (attention.command_valid_in() && attention.command_ready_out())
                produced._next = unsigned(produced) + 1;
            if (pop_out()) consumed._next = unsigned(consumed) + 1;
        }
    }
    void _strobe() {
        attention._strobe();
        link._strobe();
        ffn._strobe();
        produced.strobe();
        consumed.strobe();
    }
};

#ifndef SYNTHESIS
#include "Test.h"
#endif
