// SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause
#include "stubs.hpp"
#include <cstdio>
#define private public
#include "RTW88AWDLManager.hpp"
#undef private

std::vector<uint32_t> transmitted;
static constexpr uint8_t phone[] = {2,0,0,0,0,2};
static constexpr size_t packetLength = 1500;

static mbuf_t packet(uint32_t serial)
{
    auto *m = new Packet;
    ++mbufs;
    m->bytes.resize(packetLength);
    memcpy(m->bytes.data(), phone, sizeof(phone));
    memcpy(m->bytes.data()+14, &serial, sizeof(serial));
    return m;
}

struct Link {
    RTW88IEEE80211 radio;
    IOWorkLoop loop;
    IOService owner;
    IO80211VirtualInterface vif;
    RTW88AWDLManager manager;
    unsigned offered = 0, peak = 0;
    std::vector<uint32_t> admitted;

    Link()
    {
        transmitted.clear();
        assert(manager.init(&radio, &loop, &owner, [](OSObject *, IOTimerEventSource *){}));
        manager.resumeAfterPowerTransition();
        uint8_t local[] = {2,0,0,0,0,1};
        manager.setLocalAddress(local);
        manager.setVirtualInterface(APPLE80211_VIF_AWDL, &vif);
        RTW88AWDL::Action action;
        action.awPeriod = 16;
        action.afPeriod = 110;
        action.presence = action.sequence.stride = 4;
        action.commonLength = 16;
        action.sequence.count = 16;
        for (unsigned i = 0; i < 16; ++i)
            action.sequence.channel[i] = (i % 4 == 3) ? 0 : 44;
        memcpy(action.master, local, 6);
        memcpy(action.syncAddress, local, 6);
        uint8_t frame[RTW88AWDL::NativeFrameSize];
        size_t length = RTW88AWDL::buildNativeAction(frame, sizeof(frame), local, action, 3);
        assert(length && manager.setSyncFrameTemplate(frame, length, true) == 0);
        auto &peer = manager._peers[0];
        memcpy(peer.mac, phone, 6);
        peer.valid = true;
        peer.clock = manager._clock;
        peer.sequence = manager._action.sequence;
        peer.lastChannel = 44;
        radio.home = 44;
    }

    void offer(unsigned n)
    {
        for (unsigned i = 0; i < n; ++i) {
            ++offered;
            if (manager.enqueueData(packet(offered))) admitted.push_back(offered);
        }
        if (manager._queueCount > peak) peak = manager._queueCount;
    }

    void advance()
    {
        testNow += 1000;
        auto &peer = manager._peers[0];
        peer.seenUS = testNow;
        auto &signal = peer.signals[RTW88AWDL::rateChannelSlot(44)];
        signal.channel = 44;
        signal.rssi = -45;
        signal.observedUS = testNow;
        if (manager._timerDeadlineUS && testNow >= manager._timerDeadlineUS) {
            manager.timerDidFire();
            manager.tick();
        }
    }

    void verifyDelivery()
    {
        assert(transmitted == admitted);
        assert(!manager._dataDropExpired && !manager._dataTxHwFailed && !mbufs);
    }
};

int main(int argc, char **argv)
{
    const bool baseline = argc == 2 && !strcmp(argv[1], "--baseline");
    {
        Link link;
        // Same router coexistence schedule, packets, offers and mock ACKs
        // for both binaries, including one unavailable slot in every four.
        for (unsigned ms = 0; ms < 6000; ++ms) {
            if (ms % 250 == 0) link.offer(192);
            link.advance();
        }
        for (unsigned ms = 0; link.manager._queueCount && ms < 2000; ++ms) link.advance();
        link.verifyDelivery();
        assert(link.offered == link.radio.data + link.manager._dataDropQueueFull);
        if (!baseline) assert(link.radio.data == link.offered);
        printf("burst offered=%u submitted=%u full=%u expired=%u peak=%u\n",
               link.offered, link.radio.data, link.manager._dataDropQueueFull,
               link.manager._dataDropExpired, link.peak);
    }
    {
        Link link;
        constexpr unsigned target = 8192;
        const uint64_t start = testNow;
        while (transmitted.size() < target && testNow - start < 30000000) {
            // Cap backlog below both versions' capacity to isolate service rate.
            unsigned room = 64 - link.manager._queueCount;
            unsigned remaining = target - link.offered;
            link.offer(room < remaining ? room : remaining);
            link.advance();
        }
        link.verifyDelivery();
        assert(link.radio.data == target && !link.manager._dataDropQueueFull);
        printf("paced submitted=%u bytes=%zu simulated_ms=%llu\n", target,
               target * packetLength, (unsigned long long)((testNow - start)/1000));
    }
    {
        Link link;
        const unsigned capacity = unsigned(sizeof(link.manager._pending) /
                                           sizeof(link.manager._pending[0]));
        link.offer(capacity + 1);
        assert(link.manager._queueCount == capacity && link.manager._dataDropQueueFull == 1);
        link.radio.busy = true;
        for (unsigned ms = 0; ms < 1300; ++ms) link.advance();
        assert(link.manager._dataDropExpired == capacity && !mbufs);
        link.offer(3);
        link.manager.suspendForPowerTransition();
        assert(!link.manager._queueCount && !mbufs);
    }
    assert(!allocations && !mbufs);
}
