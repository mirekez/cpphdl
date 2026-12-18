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
    cpphdl::reg<cpphdl::array<Capacity, Packet>> slots;
    cpphdl::reg<cpphdl::u<cpphdl::clog2(Capacity)>> reader, writer;
    cpphdl::reg<cpphdl::u<cpphdl::clog2(Capacity + 1)>> occupied;

public:
    _PORT(bool) write_valid_in;
    _PORT(bool) write_ready_out;
    _PORT(Packet) write_data_in;
    _PORT(bool) read_valid_out;
    _PORT(bool) read_ready_in;
    _PORT(Packet) read_data_out;

    void _assign() {
        write_ready_out = _ASSIGN(occupied != Capacity);
        read_valid_out = _ASSIGN(occupied != 0);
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
                writer._next = unsigned(writer) + 1;
            }
            if (pop) reader._next = unsigned(reader) + 1;
            if (push != pop) occupied._next = push ? unsigned(occupied) + 1 : unsigned(occupied) - 1;
        }
    }

    void _strobe() {
        slots.strobe(); reader.strobe(); writer.strobe(); occupied.strobe();
    }
};

}
