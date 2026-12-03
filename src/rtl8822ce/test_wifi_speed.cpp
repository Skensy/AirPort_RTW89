// SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause
// Exercise the production RX reorder release and AWDL home-channel discovery.
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

// These ordinary three-address AP data frames carry a two-byte QoS header.
struct ieee80211_hdr {
    uint16_t frame_control, duration;
    uint8_t addr1[6], addr2[6], addr3[6];
    uint16_t seq_ctrl;
};
static_assert(sizeof(ieee80211_hdr) == 24);
struct sk_buff { uint16_t sn; uint8_t data[40] = {}; unsigned len = 40; };
static constexpr uint16_t IEEE80211_FCTL_FROMDS = 0x0200;
static constexpr int RTW88_STATE_CONNECTED = 1, RTW88_STATE_HANDSHAKING = 2, RTW88_STATE_SCANNING = 3;
static uint16_t le16_to_cpu(uint16_t x) { return x; }
static bool ieee80211_is_data_qos(uint16_t fc) { return (fc & 0x8c) == 0x88; }
static unsigned ieee80211_get_hdrlen_from_skb(const sk_buff *) { return 26; }
static unsigned ieee80211_qos_offset(uint16_t) { return 24; }
static bool is_multicast_ether_addr(const uint8_t *addr) { return (addr[0] & 1) != 0; }
static bool is_broadcast_ether_addr(const uint8_t *addr) {
    const uint8_t broadcast[6] = {255,255,255,255,255,255};
    return memcmp(addr, broadcast, 6) == 0;
}
static uint64_t nowUS;
static uint64_t rtw88MonotonicUS() { return nowUS; }
struct TestTimer {
    uint64_t dueUS = 0;
    void setTimeoutMS(uint32_t ms) { dueUS = nowUS + ms * 1000ULL; }
};
static void IOLockLock(void *) {}
static void IOLockUnlock(void *) {}
static int freed;
static void kfree_skb(sk_buff *p) { ++freed; delete p; }

struct RTW88IEEE80211 {
    static constexpr unsigned kRxBaNumTid = 8, kRxBaMaxBuf = 64;
    struct RxReorder {
        bool active; uint16_t headSn, bufSize; uint32_t stored; sk_buff *buf[kRxBaMaxBuf];
        uint64_t expiresUS[kRxBaMaxBuf];
    };
    void *_rxBaLock = nullptr;
    RxReorder *_rxBa[kRxBaNumTid] = {};
    std::vector<int> out;
    static constexpr uint32_t kReorderTimeoutMs = 60;
    TestTimer timer;
    TestTimer *_reorderTimer = &timer;
    bool _reorderTimerArmed = false;
    int _state = RTW88_STATE_CONNECTED, _scanReturnState = 0;
    uint8_t _macAddr[6] = {2,0,0,0,0,1};
    struct { uint8_t bssid[6] = {2,0,0,0,0,2}; } _targetBSS;
    struct { unsigned dropDS = 0, dropAddr = 0; } _hsRx;
    void processRxData(sk_buff *);
    void deliverDataFrame(sk_buff *p) { out.push_back(p->sn); delete p; }
    void rxReorderArmTimer(uint64_t deadlineUS);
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
void testStationDispatch()
{
    RTW88IEEE80211 d;
    RTW88IEEE80211::RxReorder r = {};
    r.active = true; r.headSn = 100; r.bufSize = 64;
    d._rxBa[0] = &r;
    auto receive = [&](uint16_t sn, uint8_t firstOctet, uint8_t qos, uint16_t fc) {
        auto *frame = new sk_buff{sn};
        ieee80211_hdr hdr = {};
        hdr.frame_control = fc | IEEE80211_FCTL_FROMDS;
        hdr.seq_ctrl = sn << 4;
        memcpy(hdr.addr1, d._macAddr, sizeof(hdr.addr1));
        memcpy(hdr.addr2, d._targetBSS.bssid, sizeof(hdr.addr2));
        if (firstOctet == 255) memset(hdr.addr1, 255, sizeof(hdr.addr1));
        else hdr.addr1[0] = firstOctet;
        memcpy(frame->data, &hdr, sizeof(hdr));
        frame->data[24] = qos;
        d.processRxData(frame);
    };
    receive(100, 2, 0, 0x88);
    receive(90, 1, 0, 0x88);          // Multicast, behind the unicast window.
    receive(900, 255, 0, 0x88);       // Broadcast, far ahead of it.
    receive(901, 2, 0x20, 0x88);      // Unicast with No-Ack policy.
    receive(902, 2, 0, 0xc8);         // QoS Null has no payload to deliver.
    assert((d.out == V{100, 90, 900, 901}) && r.headSn == 101 && r.stored == 0);
    receive(102, 2, 0x60, 0x88);      // Explicit Block Ack still reorders.
    receive(101, 2, 0, 0x88);
    assert((d.out == V{100, 90, 900, 901, 101, 102}));
}

void testReorderDeadlines()
{
    RTW88IEEE80211 d;
    RTW88IEEE80211::RxReorder one = {}, two = {};
    one.active = two.active = true;
    one.bufSize = two.bufSize = 64;
    one.headSn = 100; two.headSn = 200;
    d._rxBa[0] = &one; d._rxBa[1] = &two;
    auto in = [&](uint8_t tid, uint16_t sn) { d.rxReorderInput(tid, new sk_buff{sn}, sn); };
    auto fire = [&] {
        assert(d._reorderTimerArmed && d.timer.dueUS == nowUS);
        d._reorderTimerArmed = false;
        d.rxReorderFlushStale();
    };
    nowUS = 1000;
    in(0, 101);                        // Gap before 101 expires at 61 ms.
    nowUS = 51000;
    in(1, 201); in(0, 104);            // Fresh gaps on both TIDs expire at 111 ms.
    nowUS = 61000;
    fire();
    assert((d.out == V{101}) && one.headSn == 102 && two.headSn == 200);
    assert(d.timer.dueUS == 111000);
    nowUS = 62000;
    in(1, 200); in(0, 103);            // Reordered predecessor, later than 104.
    assert((d.out == V{101, 200, 201}));
    nowUS = 111000;
    fire();
    assert((d.out == V{101, 200, 201, 103, 104}) && !d._reorderTimerArmed);
    assert(!one.stored && !two.stored);
}

int main()
{
    testStationDispatch();
    testReorderDeadlines();
    RTW88IEEE80211 d;
    RTW88IEEE80211::RxReorder r = {};
    auto reset = [&](uint16_t head) {
        for (auto *&b : r.buf) { delete b; b = nullptr; }
        d._reorderTimerArmed = false;
        r.active = true; r.headSn = head; r.bufSize = 64; r.stored = 0; d.out.clear(); d._rxBa[0] = &r;
    };
    auto in = [&](uint16_t sn) { d.rxReorderInput(0, new sk_buff{sn}, sn); };

    // A BAR fills the hole at once, across the 12-bit wrap, in order.
    reset(4094); in(4094); in(0); in(1); in(3);
    assert((d.out == V{4094}) && r.stored == 3 && d._reorderTimerArmed);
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
    nowUS = d.timer.dueUS;
    d._reorderTimerArmed = false;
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
