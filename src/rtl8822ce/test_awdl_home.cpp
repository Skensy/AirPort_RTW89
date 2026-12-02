// SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause
// Run the production AWDL scheduler for a simulated minute with no peer around
// and measure how long the station radio is away from its access point.
#include "stubs.hpp"
#define private public
#include "RTW88AWDLManager.hpp"
#undef private
#include <cstdio>

struct Result { double away; uint64_t hole; unsigned sixes, others; };
static Result run(uint8_t home, bool busy)
{
    RTW88IEEE80211 hw; IOWorkLoop loop; IOService owner; IO80211VirtualInterface vif;
    RTW88AWDLManager m;
    assert(m.init(&hw, &loop, &owner, [](OSObject *, IOTimerEventSource *) {}));
    m.resumeAfterPowerTransition();
    hw.associated = true; hw.home = 44; hw.homeSocial = home;
    uint8_t local[] = {2, 0, 0, 0, 0, 1};
    m.setLocalAddress(local); m.setVirtualInterface(4, &vif);
    for (unsigned i = 0; i < 5000; ++i) { testNow += 1000; m.tick(); }
    assert(m._nativeSchedule && !m._syncPeerSequenceActive);
    uint64_t away = 0, hole = 0, longest = 0;
    unsigned sixes = 0, others = 0, last = 44;
    const unsigned total = 60000;
    for (unsigned i = 0; i < total; ++i) {
        testNow += 1000;
        if (busy) ++hw.staFrames;
        m.tick();
        const unsigned now = hw.off ? hw.channel : 44;
        if (now != last) { sixes += now == 6; others += now == 149; last = now; }
        if (hw.off) { ++away; if (++hole > longest) longest = hole; } else hole = 0;
    }
    m.reset();
    return {100.0 * away / total, longest, sixes, others};
}

int main()
{
    const Result old = run(0, false), idle = run(44, false), busy = run(44, true);
    printf("no peer, AP on 44: before %.1f%% away (longest %llu ms); idle %.1f%% (%llu ms); busy %.1f%% (%llu ms)\n",
           old.away, (unsigned long long)old.hole, idle.away, (unsigned long long)idle.hole,
           busy.away, (unsigned long long)busy.hole);
    assert(old.away > 12 && old.hole > 180);
    assert(idle.away < 3 && idle.hole <= 70 && idle.sixes >= 10 && idle.others >= 5);
    assert(busy.away < 1.2 && busy.hole <= 70 && busy.sixes >= 5 && busy.others <= 1); // one idle sweep may carry over
}
