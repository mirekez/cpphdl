#pragma once

#include "Clocked.h"

namespace cpphdl::hls {

// Each object is elaborated as its own worker instance with its own state
// and memory interface. A common C++ type shares code, never physical ports.
template<class Worker>
class
#ifdef __clang__
[[clang::annotate("CPPHDL_HLS_THREAD")]]
#endif
Thread : public Worker {};

// A bounded single-producer, single-consumer channel. Admission is based on
// registered occupancy, so backpressure never crosses the FIFO in one cycle.
template<unsigned Bits, unsigned Capacity>
class ThreadFifo : public cpphdl::Module {
    static_assert(Capacity >= 2 && !(Capacity & (Capacity - 1)));
    using Packet = cpphdl::u<Bits>;
    using Index = cpphdl::u<cpphdl::clog2(Capacity)>;
    using Count = cpphdl::u<cpphdl::clog2(Capacity + 1)>;
    cpphdl::reg<cpphdl::array<Capacity, Packet>> slots;
    cpphdl::reg<Index> reader, writer;
    cpphdl::reg<Count> occupied;

public:
    _PORT(bool) write_valid_in;
    _PORT(bool) write_ready_out;
    _PORT(Packet) write_data_in;
    _PORT(bool) read_valid_out;
    _PORT(bool) read_ready_in;
    _PORT(Packet) read_data_out;

    void _assign() {
        write_ready_out = _ASSIGN(unsigned(occupied) != unsigned(Capacity));
        read_valid_out = _ASSIGN(unsigned(occupied) != 0u);
        read_data_out = _ASSIGN(Packet(slots[unsigned(reader)]));
    }

    void _work(bool reset) {
        bool push, pop;
        if (reset) {
            reader.clr(); writer.clr(); occupied.clr();
        } else {
            push = write_valid_in() && write_ready_out();
            pop = read_valid_out() && read_ready_in();
            if (push) {
                slots._next[unsigned(writer)] = write_data_in();
                writer._next = Index(unsigned(writer) + 1);
            }
            if (pop) reader._next = Index(unsigned(reader) + 1);
            if (push != pop) occupied._next = Count(push ? unsigned(occupied) + 1 : unsigned(occupied) - 1);
        }
    }

    void _strobe() {
        slots.strobe(); reader.strobe(); writer.strobe(); occupied.strobe();
    }
};

}
