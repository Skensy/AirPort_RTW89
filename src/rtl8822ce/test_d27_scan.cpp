#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <thread>

using UInt32 = uint32_t;
using mbuf_t = unsigned *;
constexpr UInt32 kIOReturnOutputStall = 3;
void IOSleep(unsigned ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
bool rtw88_be_ring_idle(std::atomic<bool> *ring) { return ring->load(); }
void IOLockLock(std::mutex *m) { m->lock(); }
void IOLockUnlock(std::mutex *m) { m->unlock(); }

struct RTW88BSS {
    uint8_t bssid[6]{}, ssid[33]{}, ssid_len{}, channel{};
    bool retryAt20MHz{};
    uint32_t last_seen_scan{};
    RTW88BSS *next{};
};
void IOFree(RTW88BSS *b, size_t) { delete b; }
struct RTW88IEEE80211;
struct Queue {
    RTW88IEEE80211 *driver{};
    unsigned attempts{}, packet{};
    void serviceStationOutput();
};
struct RTW88IEEE80211 {
    uint32_t _scanTxState{};
    static constexpr uint32_t scanTxPaused = 1U << 31;
    std::atomic<bool> _manualScanAbort{false}, holdSubmit{false}, inSubmit{false};
    std::atomic<bool> ring{true};
    std::atomic<bool> *_rtwdev = &ring;
    Queue *_parent{};
    std::mutex lock;
    std::mutex *_bssLock = &lock;
    uint32_t _scanGeneration{2}, _bssCount{};
    uint16_t _requestedScanChannel{};
    uint8_t _requestedSSIDLen{}, _requestedSSID[32]{};
    RTW88BSS _targetBSS{}, *_bssList{};
    bool pauseStationTxForScan();
    void resumeStationTxAfterScan();
    UInt32 outputPacket(mbuf_t);
    UInt32 sendStationPacket(mbuf_t packet) {
        inSubmit = true;
        while (holdSubmit.load()) std::this_thread::yield();
        ++*packet;
        return 0;
    }
    void cacheBSS(RTW88BSS *);
    bool exchangeNarrowRetry(bool);
    ~RTW88IEEE80211() {
        while (_bssList) {
            RTW88BSS *next = _bssList->next;
            delete _bssList;
            _bssList = next;
        }
    }
};
#include "scan.inc"

void Queue::serviceStationOutput() {
    ++attempts;
    assert(driver->outputPacket(&packet) == 0);
}
RTW88BSS *beacon(unsigned id, uint8_t channel, bool hidden = false) {
    auto *b = new RTW88BSS;
    b->bssid[5] = id;
    b->channel = channel;
    if (!hidden) { b->ssid_len = 3; std::memcpy(b->ssid, "ap1", 3); }
    return b;
}

int main() {
    RTW88IEEE80211 d;
    Queue q{&d}; d._parent = &q;
    unsigned first = 0, held = 0;
    d.holdSubmit = true;
    std::thread tx([&] { assert(d.outputPacket(&first) == 0); });
    while (!d.inSubmit.load()) std::this_thread::yield();
    d.ring = false;
    bool paused = false;
    std::thread scan([&] { paused = d.pauseStationTxForScan(); });
    while (!(__atomic_load_n(&d._scanTxState, __ATOMIC_ACQUIRE) & d.scanTxPaused))
        std::this_thread::yield();
    assert(d.outputPacket(&held) == kIOReturnOutputStall && held == 0);
    d.holdSubmit = false; tx.join(); assert(first == 1);
    d.ring = true; scan.join(); assert(paused);
    assert(d.outputPacket(&held) == kIOReturnOutputStall && held == 0);
    d.resumeStationTxAfterScan();
    d.resumeStationTxAfterScan();
    assert(q.attempts == 1 && q.packet == 1);
    assert(d.outputPacket(&held) == 0 && held == 1);
    d.ring = false;
    assert(!d.pauseStationTxForScan()); // bounded drain timeout
    assert(d.outputPacket(&held) == kIOReturnOutputStall && held == 1);
    d.resumeStationTxAfterScan();
    d._manualScanAbort = true;
    assert(!d.pauseStationTxForScan());
    d.resumeStationTxAfterScan();
    assert(q.attempts == 3);

    d.cacheBSS(beacon(1, 44));
    d.cacheBSS(beacon(2, 149));
    d._targetBSS = *d._bssList->next;
    assert(!d.exchangeNarrowRetry(true));
    d._requestedSSIDLen = 3; std::memcpy(d._requestedSSID, "ap1", 3); d._requestedScanChannel = 44;
    d.cacheBSS(beacon(1, 44, true)); // retained SSID and one retry, positive on-channel observation
    assert(d._bssCount == 2 && d._bssList->bssid[5] == 1 && d._bssList->ssid_len == 3);
    d._targetBSS = *d._bssList->next;
    assert(!d.exchangeNarrowRetry(false)); // same name, different AP
    d._targetBSS = *d._bssList;
    assert(d.exchangeNarrowRetry(false));
    assert(!d.exchangeNarrowRetry(false)); // exactly one narrow attempt
    assert(!d.exchangeNarrowRetry(true));
    d.cacheBSS(beacon(1, 36)); // same AP confirmed on another channel
    d._targetBSS.channel = 36;
    assert(!d.exchangeNarrowRetry(false));
    assert(d._bssCount == 2);
}
