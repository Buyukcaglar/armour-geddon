// AdLib emulation: a thin C wrapper around ymfm's YM3812 (BSD-3-Clause, Aaron Giles).
#include "opl.h"

#include <vector>

#include "ymfm_opl.h"

namespace {

const uint64_t PIT_CLOCK = 1193182;
const uint32_t OPL_CLOCK = 3579545;

// ymfm reports timer starts in chip clocks; the timers expire on the virtual clock.
class Interface : public ymfm::ymfm_interface {
public:
    uint64_t now = 0;
    uint64_t deadline[2] = {~0ull, ~0ull};

    void ymfm_set_timer(uint32_t tnum, int32_t duration_in_clocks) override
    {
        if (tnum > 1) return;
        deadline[tnum] = duration_in_clocks < 0 ? ~0ull
                                                : now + (uint64_t)duration_in_clocks * PIT_CLOCK / OPL_CLOCK;
    }

    void expire(uint64_t vt)
    {
        for (uint32_t t = 0; t < 2; t++)
            if (vt >= deadline[t]) {
                deadline[t] = ~0ull;
                now = vt;
                m_engine->engine_timer_expired(t);
            }
    }
};

struct Opl {
    Interface intf;
    ymfm::ym3812 chip{intf};
    uint8_t address = 0;
    uint64_t generated = 0;             // samples generated since reset
    uint64_t base_vt = 0;
    std::vector<int16_t> pending;
};

Opl banks[2];                           // the card in use and a parked one (opl_swap)
Opl *o = &banks[0];

void render(uint64_t vt)
{
    uint64_t due = (vt - o->base_vt) * OPL_RATE / PIT_CLOCK;
    while (o->generated < due) {
        ymfm::ym3812::output_data out;
        o->chip.generate(&out, 1);
        int32_t s = out.data[0];
        o->pending.push_back((int16_t)(s < -32768 ? -32768 : s > 32767 ? 32767 : s));
        o->generated++;
    }
    if (o->pending.size() > OPL_RATE)  // nobody is listening: keep one second
        o->pending.erase(o->pending.begin(), o->pending.end() - OPL_RATE);
}

} // namespace

extern "C" void opl_reset(void)
{
    o->chip.reset();
    o->pending.clear();
    o->generated = 0;
    o->base_vt = 0;
}

extern "C" void opl_write(uint16_t port, uint8_t v, uint64_t vt)
{
    render(vt);
    o->intf.now = vt;
    o->intf.expire(vt);
    if (port & 1) {
        o->chip.write_address(o->address);
        o->chip.write_data(v);
    } else {
        o->address = v;
    }
}

extern "C" uint8_t opl_read(uint16_t port, uint64_t vt)
{
    (void)port;
    o->intf.now = vt;
    o->intf.expire(vt);
    return o->chip.read_status();
}

extern "C" size_t opl_take(uint64_t vt, int16_t *out, size_t max, uint64_t *first)
{
    render(vt);
    if (first) *first = o->generated - o->pending.size();
    size_t n = o->pending.size() < max ? o->pending.size() : max;
    std::copy(o->pending.begin(), o->pending.begin() + (long)n, out);
    o->pending.erase(o->pending.begin(), o->pending.begin() + (long)n);
    return n;
}

extern "C" void opl_swap(void)
{
    o = o == &banks[0] ? &banks[1] : &banks[0];
}
