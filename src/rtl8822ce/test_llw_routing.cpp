/* Exercise production methods without modifying interfaces, routes or sockets. */
#include "RTW88LLWTraffic.hpp"
#include <arpa/inet.h>
#include <net/if_dl.h>
#include <net/if_types.h>
#include <net/route.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <array>
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace RTW88LLW;
using Bytes = std::vector<uint8_t>;
using mbuf_t = Bytes *;
struct IfAddr { sockaddr_in6 addr; };
struct Ifnet { std::vector<IfAddr *> addresses{nullptr}; int error = 0; };
using ifaddr_t = IfAddr *;
using ifnet_t = Ifnet *;
using errno_t = int;
static uint64_t now = 1;
static uint64_t rtw88LLWNowMs() { return now; }
static void IOLockLock(int *) {}
static void IOLockUnlock(int *) {}
static unsigned ifnet_index(ifnet_t) { return 11; }
static Ifnet globalAddresses;
static int ifnet_get_address_list_family(ifnet_t ifp, ifaddr_t **list, int family) {
    assert(family == AF_INET6);
    if (!ifp) ifp = &globalAddresses;
    *list = ifp->addresses.data();
    return ifp->error;
}
static void ifnet_free_address_list(ifaddr_t *) {}
static int ifaddr_address(ifaddr_t a, sockaddr *out, size_t n) {
    assert(n == sizeof(a->addr));
    memcpy(out, &a->addr, n);
    return 0;
}
static int mbuf_copydata(mbuf_t m, size_t off, size_t n, void *out) {
    if (off > m->size() || n > m->size() - off) return EINVAL;
    memcpy(out, m->data() + off, n);
    return 0;
}
static int mbuf_copyback(mbuf_t m, size_t off, size_t n, const void *buf, int) {
    assert(off + n <= m->size());
    memcpy(m->data() + off, buf, n);
    return 0;
}
static void mbuf_pkthdr_setlen(mbuf_t m, size_t n) { assert(m->size() == n); }
static void mbuf_freem(mbuf_t m) { delete m; }
static Bytes advertisement;
static int rtw88InputAWDLEthernet(ifnet_t, mbuf_t m) {
    advertisement = *m;
    mbuf_freem(m);
    return 0;
}
static constexpr unsigned kLLWEthLen = 14, kLLWIPv6Len = 40, kLLWProtoICMPv6 = 58, MBUF_DONTWAIT = 0;
using socket_t = void *;
static int sock_socket(int family, int type, int protocol, void *, void *, socket_t *so) {
    assert(family == PF_ROUTE && type == SOCK_RAW && protocol == AF_INET6);
    *so = &advertisement;
    return 0;
}
static Bytes routeRequest;
static int sock_send(socket_t, msghdr *mh, int, size_t *sent) {
    assert(mh->msg_iovlen == 1);
    auto *data = static_cast<uint8_t *>(mh->msg_iov[0].iov_base);
    *sent = mh->msg_iov[0].iov_len;
    routeRequest.assign(data, data + *sent);
    return 0;
}
static void sock_close(socket_t) {}
static size_t mbuf_pkthdr_len(mbuf_t m) { return m->size(); }
struct Manager {
    int error = 0;
    Bytes wire;
    int enqueueFilterData(mbuf_t m) {
        if (error) return error;
        wire = *m;
        mbuf_freem(m);
        return 0;
    }
};
struct AirportRTW88 {
    bool _shutdown = false;
    Manager manager;
    Manager *_awdlManager = &manager;
    uint32_t _llwTxDropped = 0, _llwTxNDHandled = 0, _llwTxPackets = 0;
    errno_t handleLLWOutput(ifnet_t, mbuf_t);
    uint32_t prepareLLWSolicitation(ifnet_t, const Packet &, uint32_t);
    int lock = 0;
    int *_llwTrafficLock = &lock;
    Traffic _llwTraffic{};
    bool _llwUp = true;
    uint32_t _llwTrafficEpoch = 0, _llwNASynthesized = 0;
    uint8_t _awdlLocalAddress[6] = {2, 0, 0, 0, 0, 1};
    Packet readLLWPacket(mbuf_t, size_t) const;
    void resetLLWTraffic();
    void recordLLWEgress(const Packet &, bool, uint32_t);
    bool llwShouldReceive(const Packet &, ifnet_t, ifnet_t, uint32_t);
    void synthesizeLLWNeighborAdvert(ifnet_t, const Address &, const Address &, const uint8_t *);
    void addLLWULARoute(ifnet_t);
    mbuf_t allocatePacket(size_t n) { return new Bytes(n); }
    void setProperty(const char *, uint64_t error, int) { assert(error == 0); }
};
#include "routing-methods.inc"

static Address ip(const char *text) {
    Address out;
    assert(inet_pton(AF_INET6, text, out.bytes) == 1);
    return out;
}
static IfAddr ifaceAddr(Address addr, unsigned zone = 0) {
    IfAddr out{};
    out.addr.sin6_len = sizeof(out.addr);
    out.addr.sin6_family = AF_INET6;
    if (addr.linkLocal()) addr.bytes[3] = uint8_t(zone);
    memcpy(&out.addr.sin6_addr, addr.bytes, 16);
    return out;
}
static Bytes frame(const Address &src, const Address &dst, uint16_t sport, uint16_t dport,
                   const std::vector<uint8_t> &ext = {}) {
    Bytes out(54 + ext.size() * 8 + 8);
    out[0] = 2; out[5] = 1; out[6] = 2; out[11] = 2;
    out[12] = 0x86; out[13] = 0xdd; out[14] = 0x60;
    out[19] = uint8_t(out.size() - 54); out[20] = ext.empty() ? 17 : ext.front();
    out[21] = 255;
    memcpy(&out[22], src.bytes, 16);
    memcpy(&out[38], dst.bytes, 16);
    size_t off = 54;
    for (size_t i = 0; i < ext.size(); ++i, off += 8)
        out[off] = i + 1 == ext.size() ? 17 : ext[i + 1];
    out[off] = uint8_t(sport >> 8); out[off + 1] = uint8_t(sport);
    out[off + 2] = uint8_t(dport >> 8); out[off + 3] = uint8_t(dport);
    out[off + 5] = 8;
    return out;
}

// A solicited-node query and a unicast answer, with the IPv6 checksum on wire.
static Bytes nd(bool ns, Address source, Address local, Address target, uint8_t peer = 2) {
    auto dst = local;
    if (ns) {
        dst = ip("ff02::1:ff00:0");
        memcpy(dst.bytes + 13, target.bytes + 13, 3);
    }
    Bytes b = frame(source, dst, 1, 2);
    b.resize(86);
    if (ns) {
        const uint8_t mac[6] = {0x33, 0x33, 0xff, target.bytes[13], target.bytes[14], target.bytes[15]};
        memcpy(b.data(), mac, 6);
    }
    b[11] = ns ? 1 : peer;
    b[19] = 32; b[20] = 58;
    b[54] = ns ? 135 : 136; b[55] = 0;
    b[56] = b[57] = b[59] = b[60] = b[61] = 0;
    b[58] = ns ? 0 : 0x60;
    memcpy(&b[62], target.bytes, 16);
    b[78] = ns ? 1 : 2; b[79] = 1;
    memcpy(&b[80], &b[6], 6);
    const uint16_t sum = rtw88ICMPv6Checksum(&b[22], &b[38], &b[54], 32);
    b[56] = uint8_t(sum >> 8); b[57] = uint8_t(sum);
    return b;
}

int main() {
    AirportRTW88 c;
    Ifnet llw, awdl;
    auto local = ip("fd12::1"), peer = ip("fd12::2"), unrelated = ip("fd12::3");
    auto localAddr = ifaceAddr(local);
    llw.addresses.insert(llw.addresses.begin(), &localAddr);
    globalAddresses.addresses.insert(globalAddresses.addresses.begin(), &localAddr);
    auto parse = [&](Bytes &bytes) { return c.readLLWPacket(&bytes, bytes.size()); };
    auto rx = [&](Bytes bytes) { return c.llwShouldReceive(parse(bytes), &awdl, &llw, c._llwTrafficEpoch); };
    auto remote = frame(peer, local, 56000, 54000), tx = frame(local, peer, 54000, 56000);

    assert(rx(remote)); // first packet for an inbound-only, llw-specific listener
    awdl.addresses.insert(awdl.addresses.begin(), &localAddr);
    assert(!rx(remote)); // shared address and no observed LLW egress
    c.recordLLWEgress(parse(tx), true, 0);
    assert(rx(remote));
    assert(!rx(frame(peer, local, 56001, 54000)));
    assert(!rx(frame(unrelated, local, 56000, 54000)));
    assert(!rx(frame(peer, unrelated, 56000, 54000)));
    c.recordLLWEgress(parse(tx), false, 0);
    assert(!rx(remote)); // indistinguishable tuple observed on both
    c.resetLLWTraffic();
    c.recordLLWEgress(parse(tx), true, 0);
    assert(!rx(remote)); // stale generation
    c.recordLLWEgress(parse(tx), false, c._llwTrafficEpoch);
    assert(!rx(remote)); // independently-owned AWDL egress
    c.resetLLWTraffic();
    c.recordLLWEgress(parse(tx), true, c._llwTrafficEpoch);
    now += Traffic::ttl + 1;
    assert(!rx(remote)); // expired reverse flow

    awdl.addresses.erase(awdl.addresses.begin());
    for (auto headers : std::vector<std::vector<uint8_t>>{{0}, {43}, {60}, {44}, {0, 43, 60}}) {
        auto extended = frame(peer, local, 55555, 55000, headers);
        assert(parse(extended).mediaUDP() && rx(extended));
    }
    auto ah = frame(peer, local, 55555, 55000, {51});
    ah.insert(ah.begin() + 62, 4, 0); ah[55] = 1; ah[19] += 4;
    assert(rx(ah));
    auto fragment = frame(peer, local, 1, 2, {44});
    fragment[57] = 8;
    assert(!parse(fragment).udp && rx(fragment));
    awdl.addresses.insert(awdl.addresses.begin(), &localAddr);
    assert(!rx(fragment));
    awdl.addresses.erase(awdl.addresses.begin());
    auto mld = frame(peer, local, 1, 2, {0});
    mld[54] = 58; mld[62] = 143;
    assert(parse(mld).icmp && parse(mld).icmpType == 143 && !rx(mld));
    for (uint16_t port : {319, 320, 5353}) {
        assert(!rx(frame(peer, local, port, 55555)));
        assert(!rx(frame(peer, local, 55555, port)));
    }
    auto multicast = remote; multicast[0] = 0x33;
    assert(!rx(multicast));
    assert(!rx(frame(peer, ip("ff02::fb"), 56000, 54000)));
    assert(!rx(frame(ip("::"), local, 56000, 54000)));
    auto incomplete = remote; incomplete.resize(55);
    assert(!rx(incomplete));
    awdl.error = ENOMEM;
    assert(!rx(remote));
    awdl.error = ENXIO;
    assert(rx(remote));
    awdl.error = 0;

    auto scoped = ip("fe80::29");
    auto scopedAddr = ifaceAddr(scoped, 11);
    llw.addresses.insert(llw.addresses.begin(), &scopedAddr);
    assert(rx(frame(peer, scoped, 56000, 54000)));
    awdl.addresses.insert(awdl.addresses.begin(), &scopedAddr);
    assert(!rx(frame(peer, scoped, 56000, 54000)));

    c.resetLLWTraffic();
    assert(rx(remote));
    auto other = frame(unrelated, local, 61000, 52000);
    other[11] = 3;
    assert(rx(other));
    auto ns = [&](Address source, Address target) {
        advertisement.clear();
        c.manager.wire.clear();
        auto request = nd(true, source, local, target);
        assert(c.handleLLWOutput(&llw, new Bytes(request)) == 0);
    };
    auto fresh = ip("fd12::99");
    auto reply = nd(false, fresh, local, fresh, 9);
    assert(!rx(reply)); // no outstanding solicitation
    ns(local, fresh);
    assert(advertisement.empty() && c.manager.wire == nd(true, local, local, fresh));
    assert(!rx(nd(false, peer, local, peer)));
    assert(!rx(nd(false, fresh, unrelated, fresh)));
    auto wrong = reply; wrong[21] = 64;
    assert(!rx(wrong));
    wrong = reply; wrong[57] ^= 1;
    assert(!rx(wrong));
    wrong = reply; wrong[5] = 42;
    assert(!rx(wrong));
    assert(rx(reply) && !rx(reply)); // a matching response consumes the pending key once
    ns(local, fresh);
    assert(c.manager.wire.empty() && advertisement.size() == 86 && advertisement[11] == 9);
    ns(ip("::"), peer);
    assert(advertisement.empty() && c.manager.wire.empty());
    ns(local, peer);
    assert(c.manager.wire.empty() && advertisement.size() == 86 && advertisement[11] == 2);
    assert(memcmp(&advertisement[62], peer.bytes, 16) == 0);
    assert(advertisement[85] == 2 && advertisement[21] == 255);
    assert(rtw88ICMPv6Checksum(&advertisement[22], &advertisement[38], &advertisement[54], 32) == 0);
    auto conflict = remote;
    conflict[11] = 4;
    rx(conflict);
    ns(local, peer);
    assert(advertisement.empty() && !c.manager.wire.empty());
    ns(local, local);
    assert(advertisement.empty() && c.manager.wire.empty());
    ns(local, ip("fe80::0100:00ff:fe00:0002"));
    assert(advertisement.empty());
    ns(local, ip("fe80::ff:fe00:0002"));
    assert(advertisement.size() == 86 && advertisement[11] == 2);
    c.resetLLWTraffic();
    c.manager.error = ENOBUFS;
    ns(local, fresh);
    assert(c.manager.wire.empty() && !rx(reply));
    c.manager.error = 0;
    ns(local, fresh);
    now += 3001;
    assert(!rx(reply)); // timeout
    ns(local, fresh);
    c.resetLLWTraffic();
    assert(!rx(reply)); // teardown invalidates outstanding requests
    ns(local, fresh);
    auto badDAD = nd(true, ip("::"), local, fresh);
    assert(!parse(badDAD).solicitation);
    auto atomicNA = reply;
    atomicNA.insert(atomicNA.begin() + 54, 8, 0); atomicNA[20] = 44;
    atomicNA[19] += 8; atomicNA[54] = 58;
    assert(!rx(atomicNA));
    assert(rx(reply));

    c.addLLWULARoute(&llw);
    struct Route { rt_msghdr hdr; sockaddr_in6 dst; sockaddr_dl gw; sockaddr_in6 mask; } route;
    assert(routeRequest.size() == sizeof(route));
    memcpy(&route, routeRequest.data(), sizeof(route));
    assert(route.hdr.rtm_type == RTM_ADD && (route.hdr.rtm_flags & RTF_IFSCOPE));
    assert(route.hdr.rtm_index == 11 && route.gw.sdl_index == 11);
    assert(route.dst.sin6_addr.s6_addr[0] == 0xfd && route.mask.sin6_addr.s6_addr[0] == 0xff);
    puts("PASS: LLW UDP ownership, extension headers, address scopes, exact ND and scoped route");
}
