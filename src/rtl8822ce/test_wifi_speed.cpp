// SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause
// Exercise the production RX reorder release and AWDL home-channel discovery.
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

struct sk_buff { uint16_t sn; };
static void IOLockLock(void *) {}
static void IOLockUnlock(void *) {}
static int freed;
static void kfree_skb(sk_buff *p) { ++freed; delete p; }

struct RTW88IEEE80211 {
    static constexpr unsigned kRxBaNumTid = 8, kRxBaMaxBuf = 64;
    struct RxReorder {
        bool active; uint16_t headSn, bufSize; uint32_t stored; sk_buff *buf[kRxBaMaxBuf];
    };
    void *_rxBaLock = nullptr;
    RxReorder *_rxBa[kRxBaNumTid] = {};
    std::vector<int> out;
    unsigned armed = 0;
    void deliverDataFrame(sk_buff *p) { out.push_back(p->sn); delete p; }
    void rxReorderArmTimer() { ++armed; }
    void rxReorderInput(uint8_t tid, struct sk_buff *skb, uint16_t sn);
    void rxReorderBar(uint8_t tid, uint16_t ssn);
    void rxReorderFlushStale();
    bool ch149 = true;
    bool supportsAWDLChannel(int c) const { return c == 6 || c == 44 || (c == 149 && ch149); }
};
namespace RTW88AWDL { struct Sequence { uint8_t count = 0, stride = 0, channel[16] = {}; }; }
struct RTW88AWDLManager {
    RTW88IEEE80211 *_backend;
    uint32_t _homeSweepPhase = 0;
    uint8_t chooseSocialChannel(uint8_t) const { return 6; }
    void buildLocalDiscoverySequence(RTW88AWDL::Sequence &, uint8_t) const;
    void buildHomeDiscoverySequence(RTW88AWDL::Sequence &, uint8_t, bool);
};
#include "wifi_speed.inc"

using V = std::vector<int>;
int main()
{
    RTW88IEEE80211 d;
    RTW88IEEE80211::RxReorder r = {};
    auto reset = [&](uint16_t head) {
        for (auto *&b : r.buf) { delete b; b = nullptr; }
        r.active = true; r.headSn = head; r.bufSize = 64; r.stored = 0; d.out.clear(); d._rxBa[0] = &r;
    };
    auto in = [&](uint16_t sn) { d.rxReorderInput(0, new sk_buff{sn}, sn); };

    // A BAR fills the hole at once, across the 12-bit wrap, in order.
    reset(4094); in(4094); in(0); in(1); in(3);
    assert((d.out == V{4094}) && r.stored == 3 && d.armed);
    d.rxReorderBar(0, 2);
    assert((d.out == V{4094, 0, 1}) && r.headSn == 2 && r.stored == 1);
    d.rxReorderBar(0, 2);                       // SSN at head: nothing to do
    assert(d.out.size() == 3 && r.stored == 1);
    in(2);
    assert((d.out == V{4094, 0, 1, 2, 3}) && r.headSn == 4 && !r.stored);

    // The run that starts at SSN is released too; stale and far SSNs are inert.
    reset(10); in(12); in(13);
    d.rxReorderBar(0, 12);
    assert((d.out == V{12, 13}) && r.headSn == 14);
    d.rxReorderBar(0, 9);
    assert(r.headSn == 14);
    d.rxReorderBar(0, 1500);                    // forward, empty window
    assert(r.headSn == 1500);
    d.rxReorderBar(0, (1500 + 2048) & 0xfff);   // ambiguous: ignored
    assert(r.headSn == 1500);
    d.rxReorderBar(8, 1); d.rxReorderBar(1, 1); // bad TID, no agreement

    // Full buffer and a jump beyond the window cannot overrun the release list.
    reset(0);
    for (uint16_t sn = 1; sn < 64; ++sn) in(sn);
    assert(d.out.empty() && r.stored == 63);
    d.rxReorderBar(0, 2000);
    assert(d.out.size() == 63 && r.headSn == 2000 && !r.stored);
    reset(0); freed = 0; in(1); in(1);          // duplicate is freed once
    assert(freed == 1 && r.stored == 1);
    d.rxReorderFlushStale();
    assert((d.out == V{1}) && !r.stored);
    r.active = false; in(77);                   // torn down: straight through
    assert(d.out.back() == 77);

    // Home discovery: no slot but 8 ever leaves the AP channel.
    RTW88AWDLManager m{&d};
    for (int busy = 0; busy < 2; ++busy)
        for (uint8_t home : {44, 149}) {
            m._homeSweepPhase = 0;
            unsigned six = 0, other = 0;
            for (int i = 0; i < 8; ++i) {
                RTW88AWDL::Sequence s;
                m.buildHomeDiscoverySequence(s, home, busy);
                assert(s.count == 16 && s.stride == 4);
                for (int k = 0; k < 16; ++k) {
                    const bool slot = k == 0 || k == 8 || k == 9 || k == 10;
                    if (k != 8) assert(s.channel[k] == (slot ? home : 0));
                }
                six += s.channel[8] == 6;
                other += s.channel[8] == (home == 44 ? 149 : 44);
                assert(s.channel[8] == 6 || s.channel[8] == 44 || s.channel[8] == 149);
            }
            assert(six == (busy ? 1u : 2u) && other == (busy ? 0u : 1u));
        }
    d.ch149 = false; m._homeSweepPhase = 2;
    RTW88AWDL::Sequence s; m.buildHomeDiscoverySequence(s, 44, false);
    assert(s.channel[8] == 44);
    reset(0);
}
