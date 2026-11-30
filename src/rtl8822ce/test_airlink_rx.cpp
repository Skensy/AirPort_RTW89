// SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause
// Run the production receive entry point with an in-memory BSD delivery sink.
#include "RTW88AWDLProtocol.hpp"
#include <cassert>
#include <vector>

using Bytes = std::vector<uint8_t>;
using u16 = uint16_t;
using __le16 = uint16_t;
constexpr unsigned IEEE80211_FCTL_TODS = 0x100, IEEE80211_FCTL_FROMDS = 0x200;
constexpr unsigned IEEE80211_FTYPE_DATA = 8, IEEE80211_FCTL_ORDER = 0x8000;
static inline u16 le16_to_cpu(u16 x) { return x; }
struct ieee80211_hdr {
    uint16_t frame_control, duration;
    uint8_t addr1[6], addr2[6], addr3[6];
    uint16_t seq_ctrl;
};
static_assert(sizeof(ieee80211_hdr) == 24, "three-address header");
struct sk_buff { uint8_t *data; uint32_t len; bool freed = false; };
static void kfree_skb(sk_buff *skb) { assert(!skb->freed); skb->freed = true; }
#include "qos_header.inc"

struct RTW88IEEE80211 {
    bool _awdlReceiveMode = true, duplicate = false;
    uint8_t _awdlAddress[6] = {2,1,2,3,4,5};
    std::vector<Bytes> delivered;
    unsigned duplicateChecks = 0;
    bool awdlDuplicate(sk_buff *) { ++duplicateChecks; return duplicate; }
    bool tryDeliverAWDLDataFrame(sk_buff *);
    void deliverAWDLEthernet(const uint8_t *, const uint8_t *, uint16_t type,
                             const uint8_t *p, uint32_t n) {
        assert(type == 0x86dd);
        delivered.emplace_back(p, p + n);
    }
};
#include "airlink_rx.inc"

static Bytes msdu(const Bytes &ip, bool wrapped, uint8_t mode) {
    Bytes body{0xaa,0xaa,3,0,0x17,0xf2,8,0,3,mode,0,0,0,0,0x86,0xdd};
    body.insert(body.end(),ip.begin(),ip.end());
    if (wrapped) {
        body.push_back(0); // Legal end padding, within the inner length.
        Bytes header{0xaa,0xaa,3,0,0,0,uint8_t(body.size()>>8),uint8_t(body.size())};
        body.insert(body.begin(),header.begin(),header.end());
    }
    return body;
}
static void appendSubframe(Bytes &batch, const uint8_t *da, const Bytes &body) {
    while (batch.size() % 4) batch.push_back(0);
    batch.insert(batch.end(),da,da+6);
    batch.insert(batch.end(),{2,0,0,0,0,9,uint8_t(body.size()>>8),uint8_t(body.size())});
    batch.insert(batch.end(),body.begin(),body.end());
}
int main() {
    RTW88IEEE80211 radio;
    Bytes ip(1200,0x57);
    ip[0]=0x60; ip[4]=uint8_t((ip.size()-40)>>8); ip[5]=uint8_t(ip.size()-40);
    const auto bare=msdu(ip,false,4), wrapped=msdu(ip,true,4), alternate=msdu(ip,false,0);
    auto run = [&](const Bytes &payload, bool qos, bool ht, bool aggregate,
                   const std::vector<Bytes> &expected) {
        Bytes frame(24 + (qos ? 2 : 0) + (ht ? 4 : 0));
        frame[0]=qos ? 0x88 : 8; frame[1]=ht ? 0x80 : 0;
        memcpy(frame.data()+4,radio._awdlAddress,6);
        memcpy(frame.data()+16,RTW88AWDL::BSSID,6);
        if (qos) frame[24]=aggregate ? 0x80 : 0;
        if (ht) frame[frame.size()-2]=aggregate ? 0 : 0x80;
        frame.insert(frame.end(),payload.begin(),payload.end());
        sk_buff skb{frame.data(),uint32_t(frame.size())};
        radio.delivered.clear();
        bool consumed=radio.tryDeliverAWDLDataFrame(&skb);
        assert(consumed == skb.freed && radio.delivered == expected);
        if (!expected.empty()) assert(consumed);
    };
    run(bare,false,false,false,{ip});
    run(bare,true,true,false,{ip});
    run(wrapped,true,false,false,{ip});
    run(wrapped,true,true,false,{ip});
    run(alternate,true,false,false,{ip});
    run(msdu(ip,true,0),true,false,false,{ip});
    run(wrapped,false,false,false,{});
    auto wrong=wrapped;
    --wrong[7]; run(wrong,true,false,false,{});
    wrong=wrapped; wrong.back()=9; run(wrong,true,false,false,{});
    wrong=wrapped; wrong[24]=0x40; run(wrong,true,false,false,{});
    auto truncated=wrapped; truncated.pop_back(); run(truncated,true,false,false,{});
    Bytes batch;
    appendSubframe(batch,radio._awdlAddress,bare);
    appendSubframe(batch,radio._awdlAddress,wrapped);
    appendSubframe(batch,radio._awdlAddress,alternate);
    unsigned before=radio.duplicateChecks;
    run(batch,true,true,true,{ip,ip,ip});
    assert(radio.duplicateChecks==before+1);
    radio.duplicate=true; run(batch,true,false,true,{}); radio.duplicate=false;
    batch.pop_back(); run(batch,true,true,true,{});
}
