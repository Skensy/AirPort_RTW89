#include "RTW88AWDLProtocol.hpp"
#include <cassert>
#include <initializer_list>
#include <cstdio>

using IOInterruptState = unsigned;
static IOInterruptState IOSimpleLockLockDisableInterrupt(void *) { return 0; }
static void IOSimpleLockUnlockEnableInterrupt(void *, IOInterruptState) {}
static uint64_t rtw88MonotonicUS() { return 5000; }
static void IOLog(const char *, ...) {}

struct RTW88IEEE80211 {
    uint8_t _awdlAddress[6] = {2, 1, 2, 3, 4, 5};
    bool _awdlReceiveMode = true;
    void *_awdlRateLock = nullptr;
    RTW88AWDL::TxBlockAck _awdlBa;
    volatile uint32_t _awdlBackRx = 0, _awdlRxAddbaRequests = 0;
    volatile uint32_t _awdlRxDelbaFromOriginator = 0, _awdlRxDelbaFromRecipient = 0;
    bool handleAwdlBackAction(const uint8_t *, uint32_t);
};

#include "handler.inc"

int main() {
    using namespace RTW88AWDL;
    RTW88IEEE80211 driver;
    const uint8_t peer[6] = {2, 2, 3, 4, 5, 6};
    uint8_t frame[64]{};
    auto request = [&] {
        assert(buildAddbaRequest(frame, sizeof(frame), driver._awdlAddress, peer,
                                 31, 7, 0xabc) == 33);
    };
    auto receive = [&](unsigned len) { return driver.handleAwdlBackAction(frame, len); };
    request();
    for (unsigned len = 0; len < 33; ++len) assert(!receive(len));
    for (unsigned pos : {4U, 16U, 22U, 24U, 25U, 31U}) {
        request();
        frame[pos] ^= 0x01;
        if (pos == 25) frame[pos] = 3;  // Undefined BACK action.
        assert(!receive(33));
    }
    for (uint8_t flags : {1, 2, 4, 0x40}) {
        request();
        frame[1] = flags;
        assert(!receive(33));
    }
    request(); memset(frame + 10, 0, 6); assert(!receive(33));
    request(); frame[10] |= 1; assert(!receive(33));
    request(); memcpy(frame + 10, driver._awdlAddress, 6); assert(!receive(33));
    request(); driver._awdlReceiveMode = false; assert(!receive(33));
    driver._awdlReceiveMode = true;
    assert(driver._awdlBackRx == 0);

    BackAction parsed;
    put16(frame + 27, (48 << 6) | (5 << 2) | 2);
    assert(parseAwdlBack(frame, 33, driver._awdlAddress, parsed));
    assert(parsed.action == 0 && parsed.dialog == 7 && (parsed.param >> 6) == 48 &&
           ((parsed.param >> 2) & 15) == 5);
    assert(receive(33));
    frame[1] |= 8; assert(receive(33));  // Count on-air retry frames.
    memmove(frame + 28, frame + 24, 9);
    memset(frame + 24, 0, 4);
    frame[1] |= 0x80;
    for (unsigned len = 24; len < 37; ++len) assert(!receive(len));
    assert(receive(37));
    assert(driver._awdlRxAddbaRequests == 3 && driver._awdlBa.state == TxBlockAck::Idle);
    assert(buildDelba(frame, sizeof(frame), driver._awdlAddress, peer, 32) == 30);
    assert(!receive(29)); assert(receive(30));
    assert(driver._awdlRxDelbaFromOriginator == 1);

    driver._awdlRateLock = &driver;
    assert(driver._awdlBa.wantRequest(peer, 1000));
    backHeader(frame, driver._awdlAddress, peer, 33, 1);
    frame[26] = driver._awdlBa.dialog;
    put16(frame + 27, 0); put16(frame + 29, (16 << 6) | (TxBlockAck::tid << 2) | 2);
    assert(!receive(32)); assert(receive(33));
    assert(driver._awdlBa.active(peer) && driver._awdlBa.window == 16);
    request(); assert(receive(33)); assert(driver._awdlBa.active(peer));
    assert(buildDelba(frame, sizeof(frame), driver._awdlAddress, peer, 34) == 30);
    assert(receive(30)); assert(driver._awdlBa.active(peer));
    put16(frame + 26, TxBlockAck::tid << 12);
    assert(receive(30)); assert(!driver._awdlBa.active(peer));
    assert(driver._awdlBa.teardowns == 1);
    driver._awdlRateLock = nullptr; assert(receive(30));
    assert(driver._awdlBackRx == 9 && driver._awdlRxAddbaRequests == 4 &&
           driver._awdlRxDelbaFromOriginator == 2 && driver._awdlRxDelbaFromRecipient == 2);
    puts("PASS AWDL ADDBA/DELBA validation, direction counters and TX agreement lifecycle");
}
