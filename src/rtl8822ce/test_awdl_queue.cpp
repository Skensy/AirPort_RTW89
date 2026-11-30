// SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause
#include "stubs.hpp"
#include <cstdio>
#include <thread>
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
#if HAS_TX_BATCH
            assert(!radio.queuedDescriptors);
#endif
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
#if HAS_AGG
    {
        // Same deep backlog with and without an accepted Block Ack agreement.
        auto run = [](bool aggregate, unsigned &kicks, unsigned &batch) {
            Link link;
            link.radio.aggregate = aggregate;
            constexpr unsigned target = 8192;
            const uint64_t start = testNow;
            while (transmitted.size() < target && testNow - start < 30000000) {
                unsigned room = 256 - link.manager._queueCount;
                unsigned remaining = target - link.offered;
                link.offer(room < remaining ? room : remaining);
                link.advance();
            }
            link.verifyDelivery();
            assert(link.radio.data == target);
            kicks = link.radio.txKicks; batch = link.radio.maxBatch;
            if (aggregate) assert(link.manager._dataTxAggregated > target / 2);
            else assert(!link.manager._dataTxAggregated);
            return testNow - start;
        };
        unsigned singleKicks, singleBatch, aggKicks, aggBatch;
        const uint64_t single = run(false, singleKicks, singleBatch);
        const uint64_t aggregated = run(true, aggKicks, aggBatch);
        assert(singleBatch == 4 && aggBatch > 4 && aggBatch <= 32);
        assert(aggKicks < singleKicks && aggregated < single);
        printf("ampdu single_ms=%llu aggregated_ms=%llu kicks=%u/%u largest_batch=%u/%u\n",
               (unsigned long long)(single/1000), (unsigned long long)(aggregated/1000),
               singleKicks, aggKicks, singleBatch, aggBatch);
    }
#endif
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
    {
        Link link;
        constexpr unsigned target = 8192;
        unsigned rejects = 0, consecutive = 0;
        auto &manager = link.manager;
#if HAS_SPACE_WAKE
        manager.setFilterAttached(true);
        waitStep = [&]{ link.advance(); };
#endif
        manager.tick();
        const uint64_t start = testNow;
        while (link.admitted.size() < target && testNow - start < 30000000) {
            const unsigned id = unsigned(link.admitted.size()) + 1;
            mbuf_t m = packet(id);
#if HAS_SPACE_WAKE
            int error = manager.enqueueFilterData(m);
#else
            int error = manager.tryEnqueueData(m);
#endif
            if (!error) {
                link.admitted.push_back(id);
                consecutive = 0;
            } else {
                assert(error == ENOBUFS);
                mbuf_freem(m);
                ++rejects;
                if (++consecutive == 32) {
                    link.advance();
                    consecutive = 0;
                }
            }
        }
        while (transmitted.size() < target && testNow - start < 30000000) link.advance();
        link.verifyDelivery();
        assert(link.radio.data == target);
#if HAS_TX_BATCH
        assert(link.radio.txKicks == manager._dataTxKicks && link.radio.txKicks < target);
        assert(link.radio.maxBatch == 4);
        printf("batch frames=%u pci_kicks=%u largest_batch=%u\n", target,
               link.radio.txKicks, link.radio.maxBatch);
#endif
        printf("eager submitted=%u rejects=%u simulated_ms=%llu",target,rejects,
               (unsigned long long)((testNow-start)/1000));
#if HAS_SPACE_WAKE
        // d17 submits the same saturated workload in 6133 simulated ms.
        // Allow one 4 ms radio timer quantum across toolchains.
        assert(testNow-start <= 6137000);
        assert(!rejects && manager._waits && manager._wakeBatches && !manager._waitTimeouts);
        assert(link.vif.signals == manager._nativeWakes && link.vif.signals);
        assert(!manager._outstanding && !manager._incomingCount);
        printf(" sleeps=%u wake_batches=%u native_wakes=%u",manager._waits,
               manager._wakeBatches,manager._nativeWakes);
        waitStep = {};
#endif
        printf("\n");
    }
#if HAS_SPACE_WAKE
    {
        Link link;
        auto &m = link.manager;
        m.setFilterAttached(true);
        m.tick();
        for (unsigned id = 1; id <= 192; ++id) {
            auto *frame = packet(id);
            const int error = (id % 5 == 0) ? m.tryEnqueueData(frame) : m.enqueueFilterData(frame);
            assert(!error);
            link.admitted.push_back(id);
        }
        for (unsigned ms = 0; m._outstanding && ms < 2000; ++ms) link.advance();
        link.verifyDelivery();
        assert(!m._outstanding);
    }
    {
        Link link;
        auto &m=link.manager;
        m.setFilterAttached(true);
        m.tick();
        link.offer(512);
        auto *extra=packet(513);
        link.loop.gated=true;
        assert(m.enqueueFilterData(extra)==ENOBUFS && !m._waits);
        link.loop.gated=false;
        link.loop.worker=true;
        assert(m.enqueueFilterData(extra)==ENOBUFS && !m._waits);
        link.loop.worker=false;
        waitStep=[&]{testNow+=1000;};
        assert(m.enqueueFilterData(extra)==ENOBUFS && m._waitTimeouts==1 && !m._waiters);
        waitStep=[&]{m.setFilterAttached(false);m.setFilterAttached(true);};
        assert(m.enqueueFilterData(extra)==ENETDOWN && !m._waiters);
        // Real OS threads wait on the condition while teardown owns the radio gate.
        waitStep={};
        auto *other=packet(514);
        int a=0,b=0;
        std::thread t1([&]{a=m.enqueueFilterData(extra);});
        std::thread t2([&]{b=m.enqueueFilterData(other);});
        const auto limit=std::chrono::steady_clock::now()+std::chrono::milliseconds(150);
        bool waiting=false;
        do {
            IOLockLock(m._inputLock);waiting=m._waiters==2;IOLockUnlock(m._inputLock);
            std::this_thread::yield();
        } while(!waiting && std::chrono::steady_clock::now()<limit);
        assert(waiting);
        m.suspendForPowerTransition();
        t1.join();t2.join();
        assert(a==ENETDOWN && b==ENETDOWN && !m._outstanding && !m._waiters);
        mbuf_freem(extra);mbuf_freem(other);
        printf("PASS timeout, reentrant producer, detach/reattach and concurrent suspend wakeups\n");
    }
#endif
    assert(!allocations && !mbufs);
}
