"""Exercise the companion's actual pull callbacks with a host ifnet queue."""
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
using IOReturn = int;
using IOOptionBits = unsigned;
constexpr int kIOReturnBadArgument = 1, kIOReturnSuccess = 0, kIOReturnOffline = 2,
              kIOReturnNoFrames = 3, kIOReturnTimeout = 4;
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
    bool _pullEnabled=false;
    AirportRTW88 *provider=nullptr;
    IONetworkInterface *_interface=nullptr;
    AirportRTW88 *getProvider() { return provider; }
''' + '\n'.join(body(s) for s in (
    'bool owns(ifnet_t', 'IOReturn enable(IONetworkInterface', 'IOReturn disable(IONetworkInterface',
    'IOReturn outputStart(IONetworkInterface')) + r'''
};
int main() {
    Controller c; IONetworkInterface iface, other; AirportRTW88 radio;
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
    puts("PASS LLW pull start, dequeue, packet/ifnet ownership, stop, timeout and queue flush");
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
