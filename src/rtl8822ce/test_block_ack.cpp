// SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause
// Exercise the production ADDBA encoder, receiver and reorder-window allocation.
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>

static constexpr unsigned WLAN_CATEGORY_BACK = 3, WLAN_ACTION_ADDBA_REQ = 0,
    WLAN_ACTION_ADDBA_RESP = 1, WLAN_ACTION_DELBA = 2;
static constexpr unsigned IEEE80211_FTYPE_MGMT = 0, IEEE80211_STYPE_ACTION = 0xd0;
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "x86_64 host test");
#define cpu_to_le16(x) (x)
#define IOLog(...) ((void)0)
struct ieee80211_hdr_3addr {
    uint16_t frame_control, duration_id;
    uint8_t addr1[6], addr2[6], addr3[6];
    uint16_t seq_ctrl;
};
static_assert(sizeof(ieee80211_hdr_3addr) == 24, "management header");
static uint64_t nowUS = 100;
static uint64_t rtw88MonotonicUS() { return nowUS; }
static void IOLockLock(void *) {}
static void IOLockUnlock(void *) {}
static bool allocateWindow = true;
static void *IOMallocZero(size_t size) { return allocateWindow ? calloc(1, size) : nullptr; }
static void kfree_skb(void *p) { free(p); }

struct RTW88IEEE80211 {
    struct { uint8_t bssid[6] = {}; } _targetBSS;
    uint8_t _macAddr[6] = {}, _baTid = 0, _baDialog = 0, _txBaAttempts = 0;
    uint16_t _txSeq = 0, _dataSeq = 0, _baBufSize = 64;
    static constexpr unsigned maxTxBaAttempts = 3, kRxBaNumTid = 8, kRxBaMaxBuf = 64;
    bool _txBaActive = false, _txBaPending = false, _awdlOffChannel = false;
    uint64_t _txBaRetryUS = 0;
    struct RxReorder {
        bool active;
        uint16_t headSn, bufSize;
        uint32_t stored;
        void *buf[kRxBaMaxBuf];
    };
    void *_rxBaLock = nullptr;
    RxReorder *_rxBa[kRxBaNumTid] = {};
    uint8_t sent[33] = {};
    unsigned submissions = 0;
    bool submitOK = true;
    bool txMgmtFrame(const uint8_t *p, unsigned n) {
        assert(n == sizeof(sent));
        memcpy(sent, p, n);
        ++submissions;
        return submitOK;
    }
    void rxBaTeardown(uint8_t tid) {
        if (tid < kRxBaNumTid) { free(_rxBa[tid]); _rxBa[tid] = nullptr; }
    }
    uint16_t rxBaSetup(uint8_t, uint16_t, uint16_t);
    void sendAddbaRequest(uint8_t);
    void sendAddbaResponse(uint8_t, uint8_t, uint16_t, uint16_t, uint16_t);
    void handleBackAction(const uint8_t *, uint32_t);
};
#include "block_ack.inc"

int main() {
    RTW88IEEE80211 wifi;
    uint8_t response[] = {3,1,0,0,0,2,16,0,0};
    auto reply = [&] { wifi.handleBackAction(response, sizeof(response)); };
    wifi._awdlOffChannel = true;
    wifi.sendAddbaRequest(0);
    assert(!wifi.submissions && !wifi._txBaAttempts);
    wifi._awdlOffChannel = false;
    nowUS = wifi._txBaRetryUS;
    wifi._dataSeq = 4095;
    wifi.sendAddbaRequest(0);
    assert(wifi.sent[31] == 0xf0 && wifi.sent[32] == 0xff);
    assert(wifi._txBaPending && wifi._baDialog == 1);
    wifi.sendAddbaRequest(0);
    assert(wifi.submissions == 1);
    nowUS += 250000;
    wifi.sendAddbaRequest(0);
    response[2] = 1; reply();
    assert(!wifi._txBaActive && wifi._txBaPending);
    response[2] = 2; response[5] = 6; reply();
    assert(!wifi._txBaActive && wifi._txBaPending);
    response[5] = 2; reply();
    assert(wifi._txBaActive && !wifi._txBaPending && !wifi._txBaRetryUS);

    uint8_t del[] = {3,2,0,8,0,0}; // AP ends its downlink agreement
    wifi.handleBackAction(del, sizeof(del));
    assert(wifi._txBaActive);
    del[3] = 0; wifi.handleBackAction(del, sizeof(del));
    assert(!wifi._txBaActive && wifi._txBaRetryUS == nowUS + 5000000);
    wifi.sendAddbaRequest(0); assert(wifi.submissions == 2);
    nowUS = wifi._txBaRetryUS;
    wifi.sendAddbaRequest(0); assert(wifi.submissions == 3);
    response[2] = wifi._baDialog; response[3] = 37; reply();
    nowUS += 60000000; wifi.sendAddbaRequest(0);
    assert(!wifi._txBaActive && !wifi._txBaPending && wifi.submissions == 3);

    RTW88IEEE80211 silent;
    silent.submitOK = false;
    for (unsigned i = 0; i < 100; ++i) {
        silent.sendAddbaRequest(0);
        nowUS += 1000000;
    }
    assert(!silent._txBaPending && !silent._txBaActive && silent.submissions == 3);

    RTW88IEEE80211 rx;
    uint8_t request[] = {3,0,7,0,0,5,0,0x20,1};
    auto requestWindow = [&](uint8_t tid, uint16_t size, bool immediate) {
        const uint16_t param = (size << 6) | (tid << 2) | (immediate ? 2 : 0);
        request[3] = uint8_t(param); request[4] = uint8_t(param >> 8);
        rx.handleBackAction(request, sizeof(request));
        assert(rx.sent[26] == 7 && rx.sent[31] == 5);
        return (rx.sent[29] | (rx.sent[30] << 8)) >> 6;
    };
    assert(requestWindow(0, 8, true) == 8 && rx._rxBa[0]->bufSize == 8);
    assert(rx.sent[27] == 0 && rx._rxBa[0]->headSn == 18);
    assert(requestWindow(0, 0, true) == 64);
    assert(requestWindow(0, 128, true) == 64);
    assert(requestWindow(8, 16, true) == 0 && rx.sent[27] == 37);
    assert(requestWindow(1, 16, false) == 0 && rx.sent[27] == 37);
    allocateWindow = false;
    assert(requestWindow(1, 16, true) == 0 && rx.sent[27] == 37);
    rx.rxBaTeardown(0);
}
