"""Exercise the companion's BSD identity and actual pull callbacks with a host ifnet queue."""
from pathlib import Path
import subprocess
import sys
import tempfile

header = Path(sys.argv[1]) / 'Feixiao/src/kext/RTW88LLWController.hpp'
text = header.read_text()
assert 'configureOutputPullModel(0) == kIOReturnSuccess' in text
def body(signature):
    start = text.index('    ' + signature)
    return text[start:text.index('\n    }', start) + len('\n    }')].replace(' override', '')

code = r'''
#include <cassert>
#include <cstdio>
#include <cstring>
using IOReturn = int;
using IOOptionBits = unsigned;
constexpr int kIOReturnBadArgument = 1, kIOReturnSuccess = 0, kIOReturnOffline = 2,
              kIOReturnNoFrames = 3, kIOReturnTimeout = 4;
struct IOEthernetAddress { unsigned char bytes[6]; };
struct ifnet_init_params {
    const void *uniqueid = nullptr;
    unsigned uniqueid_len = 0;
    const char *name = nullptr;
    unsigned unit = 0, family = 0;
    void (*output)() = nullptr;
};
void ethernetOutput() {}
const IOEthernetAddress radioMAC{{2, 1, 2, 3, 4, 5}};
struct IOEthernetInterface {
    unsigned unit = 0;
    bool baseReady = true;
    bool initIfnetParams(ifnet_init_params *params) {
        if (!baseReady) return false;
        params->uniqueid = radioMAC.bytes;  // Base uses kIOMACAddress as its DLIL key.
        params->uniqueid_len = sizeof(radioMAC.bytes);
        params->name = "llw";
        params->unit = unit;
        params->family = 1;
        params->output = ethernetOutput;
        return true;
    }
};
struct Companion : IOEthernetInterface {
''' + body('bool initIfnetParams(') + r'''
};
struct Ifnet { int refs = 0; };
using ifnet_t = Ifnet *;
struct Packet { int consumed = 0; };
using mbuf_t = Packet *;
void mbuf_freem(mbuf_t m) { assert(++m->consumed == 1); }
void ifnet_release(ifnet_t i) { assert(i->refs-- == 1); }
struct IONetworkInterface {
    Ifnet ifnet;
    int started = 0, stopped = 0, flushed = 0, dequeued = 0, startStatus = 0, stopStatus = 0;
    bool inactive = false;
    mbuf_t pending = nullptr;
    bool isInactive() { return inactive; }
    Ifnet *getIfnet() { return &ifnet; }
    int startOutputThread() { ++started; return startStatus; }
    int stopOutputThread() { ++stopped; return stopStatus; }
    void flushOutputQueue() { ++flushed; if (pending) { mbuf_freem(pending); pending=nullptr; } }
    int dequeueOutputPackets(int n, mbuf_t *result) {
        assert(n == 1); ++dequeued;
        if (!pending) return kIOReturnNoFrames;
        *result=pending; pending=nullptr; return kIOReturnSuccess;
    }
};
struct AirportRTW88 {
    Ifnet *owned = nullptr;
    unsigned submitted=0;
    Ifnet *retainLLWIfnet() { if (owned) ++owned->refs; return owned; }
    void handleLLWOutput(Ifnet *ifp, mbuf_t m) {
        assert(ifp && ifp == owned && ifp->refs == 1);
        ++submitted; mbuf_freem(m);
    }
};
#define OSDynamicCast(type,value) (value)
struct Controller {
    IOEthernetAddress _address = radioMAC;
    bool _pullEnabled=false;
    AirportRTW88 *provider=nullptr;
    IONetworkInterface *_interface=nullptr;
    AirportRTW88 *getProvider() { return provider; }
''' + '\n'.join(body(s) for s in (
    'IOReturn getHardwareAddress(IOEthernetAddress', 'bool owns(ifnet_t', 'IOReturn enable(IONetworkInterface', 'IOReturn disable(IONetworkInterface',
    'IOReturn outputStart(IONetworkInterface')) + r'''
};
int main() {
    Controller c; IONetworkInterface iface, other; AirportRTW88 radio;
    Companion llw;
    ifnet_init_params base{}, params{};
    assert(llw.IOEthernetInterface::initIfnetParams(&base));
    assert(base.uniqueid_len == 6 && !memcmp(base.uniqueid, radioMAC.bytes, 6));
    assert(llw.initIfnetParams(&params));
    // XNU ifnet_allocate_extended substitutes "<name><unit>" when the key is null.
    if (params.uniqueid || params.uniqueid_len) {
        fputs("FAIL LLW reused the Ethernet MAC as its DLIL identity\n", stderr);
        return 1;
    }
    assert(!strcmp(params.name, "llw") && params.unit == 0 && params.family == base.family);
    assert(params.output == ethernetOutput);
    IOEthernetAddress actual{};
    assert(!c.getHardwareAddress(&actual) && !memcmp(actual.bytes, radioMAC.bytes, 6));
    llw.unit = 1;
    assert(!llw.initIfnetParams(&params));
    llw.baseReady = false;
    assert(!llw.initIfnetParams(nullptr));
    c._interface = &iface; c.provider = &radio; radio.owned = &iface.ifnet;
    Packet held, a, b, d, e;
    iface.pending=&held;
    assert(c.outputStart(&iface, 0) == kIOReturnOffline && !held.consumed);
    assert(c.enable(&other) == kIOReturnBadArgument && !other.started);
    iface.startStatus=kIOReturnTimeout;
    assert(c.enable(&iface) == kIOReturnTimeout && !c._pullEnabled);
    iface.startStatus=0;
    assert(!c.enable(&iface) && c._pullEnabled && iface.started == 2);
    assert(!c.outputStart(&iface, 0) && held.consumed == 1 && radio.submitted == 1);
    assert(c.outputStart(&iface, 0) == kIOReturnNoFrames && !iface.ifnet.refs);
    radio.owned=&other.ifnet; iface.pending=&a;
    assert(!c.outputStart(&iface, 0) && a.consumed && !other.ifnet.refs);
    radio.owned=&iface.ifnet; iface.inactive=true; iface.pending=&b;
    assert(!c.outputStart(&iface, 0) && b.consumed && !iface.ifnet.refs);
    iface.inactive=false; c.provider=nullptr; iface.pending=&d;
    assert(!c.outputStart(&iface, 0) && d.consumed && radio.submitted == 1);
    iface.pending=&e; iface.stopStatus=kIOReturnTimeout;
    assert(c.disable(&iface) == kIOReturnTimeout && !iface.flushed && !e.consumed && !c._pullEnabled);
    assert(c.outputStart(&iface, 0) == kIOReturnOffline && iface.pending == &e);
    iface.stopStatus=0;
    assert(!c.disable(&iface) && e.consumed && iface.flushed == 1);
    puts("PASS LLW BSD identity, shared radio MAC, pull start, dequeue, packet/ifnet ownership, stop, timeout and queue flush");
}
'''
with tempfile.TemporaryDirectory(prefix='rtw88-llw-pull-') as tmp:
    out = Path(tmp)
    (out / 'test.cpp').write_text(code)
    sdk = subprocess.check_output(['xcrun', '--show-sdk-path'], text=True).strip()
    subprocess.run(['xcrun', 'clang++', '-std=c++17', '-fsanitize=address,undefined',
                    '-isysroot', sdk, '-isystem', sdk + '/usr/include/c++/v1',
                    str(out / 'test.cpp'), '-o', str(out / 'test')], check=True)
    subprocess.run([str(out / 'test')], check=True)
