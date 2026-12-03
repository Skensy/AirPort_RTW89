"""Exercise the d27 companion lifecycle with the real controller methods and a host stack."""
from pathlib import Path
import subprocess
import sys
import tempfile

src = Path(sys.argv[1]) / 'Feixiao/src/kext'
radio = (src / 'AirportRTW88.cpp').read_text()
awdl = (src / 'AirportRTW88AWDL.cpp').read_text()

def function(source, signature):
    start = source.index(signature)
    return source[start:source.index('\n}', start) + 2]

# Timer recovers both filter and companion after a delayed BSD publication.
timer = function(awdl, 'void AirportRTW88::awdlTimerFired(')
assert timer.index('mach_absolute_time() >= self->_awdlFilterStatsDeadline') < timer.index('self->restoreAWDLDataPath(')
remove = function(radio, 'IOReturn AirportRTW88::handleVIRTUAL_IF_DELETE(')
assert remove.index('setLLWInterfaceUp(false)') < remove.index('detachVirtualInterface(target, true)')
assert remove.index('detachVirtualInterface(target, true)') < remove.index('restoreAWDLDataPath(target)')

code = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
using SInt32 = int;
using UInt = unsigned;
constexpr auto kIOReturnBadArgument = 1, kIOReturnSuccess = 0;
constexpr auto APPLE80211_VIF_AWDL = 6, kIO80211NetworkLinkDown = 0, APPLE80211_M_LINK_CHANGED = 1;
constexpr auto kIOServiceRequired = 1, kIOServiceSynchronous = 2;
struct Ifnet { int refs = 0; };
using ifnet_t = Ifnet *;
static ifnet_t named = nullptr;
static int created = 0;
void IOLockLock(int *) {}
void IOLockUnlock(int *) {}
void rtw88_serial_call_enter(int *call) { ++*call; }
int ifnet_reference(ifnet_t i) { ++i->refs; return 0; }
int ifnet_release(ifnet_t i) { assert(i && i->refs > 0); --i->refs; return 0; }
int ifnet_find_by_name(const char *name, ifnet_t *out) {
    assert(!strcmp(name, "llw0")); *out = named; return named ? ifnet_reference(named) : 1;
}
struct RTW88LLWController {
    RTW88LLWController() { ++created; }
    Ifnet interface;
    bool active = false;
    bool owns(ifnet_t i) { return i == &interface; }
    bool initWithAddress(const uint8_t *) { return true; }
    bool attach(void *) { return true; }
    bool start(void *) { return true; }
    void detach(void *) {}
    void release() { assert(interface.refs == 0); delete this; }
    bool terminate(unsigned) { if (named == &interface) named = nullptr; return true; }
    void setRadioLink(bool up) { active = up; }
};
namespace RTW88AWDL { bool unicast(const uint8_t *a) { return !(a[0] & 1U) && a[0] != 0; } }
struct IO80211VirtualInterface {
    unsigned getInterfaceRole() { return APPLE80211_VIF_AWDL; }
    const char *getBSDName() { return "awdl0"; }
    void setLinkState(unsigned, unsigned) {}
    void postMessage(unsigned) {}
};
struct RadioBackend { void setAWDLReceiveMode(bool) {} };
struct Manager {
    IO80211VirtualInterface vif;
    IO80211VirtualInterface *current = &vif;
    auto awdlInterface() { return current; }
    void clearVirtualInterface(IO80211VirtualInterface *) { current = nullptr; }
};
struct Base {
    int disableResult = 0;
    int disableVirtualInterface(IO80211VirtualInterface *) { return disableResult; }
};
#define super Base
#define IOLog(...) (void)0
struct AirportRTW88 : Base {
    RTW88LLWController *_llwController = nullptr;
    Ifnet *_llwIfnet = nullptr;
    int lock = 0, calls = 0;
    int *_llwLock = &lock, *_llwIPv6Call = &calls;
    bool _llwWanted = false, _llwUp = false, _shutdown = false;
    uint8_t _awdlLocalAddress[6] = {2,3,4,5,6,7}, _llwPublishedAddress[6] = {};
    uint32_t _llwGeneration = 0;
    Manager m; Manager *_awdlManager = &m;
    RadioBackend backend; RadioBackend *_ieee80211 = &backend;
    bool _awdlOutputFilterAttached = false, canAttach = true, addressReady = true;
    template<typename T> void setProperty(const char *, T) {}
    void resetLLWTraffic() {}
    bool attachAWDLOutputFilter(IO80211VirtualInterface *) { return _awdlOutputFilterAttached = canAttach; }
    void detachAWDLOutputFilter() { _awdlOutputFilterAttached = false; }
    bool configureLLWIPv6(ifnet_t i, bool up) { assert(_llwController->owns(i)); return up && addressReady; }
    void startLLWIPv6(); void ensureLLWInterface(); void setLLWInterfaceUp(bool);
    bool retireLLWController(); ifnet_t retainLLWIfnet();
    void restoreAWDLDataPath(IO80211VirtualInterface *);
    SInt32 disableVirtualInterface(IO80211VirtualInterface *);
};
'''
for signature in ('void AirportRTW88::ensureLLWInterface(', 'void AirportRTW88::setLLWInterfaceUp(',
                  'ifnet_t AirportRTW88::retainLLWIfnet(', 'void AirportRTW88::startLLWIPv6(',
                  'bool AirportRTW88::retireLLWController('):
    code += '\n' + function(radio, signature) + '\n'
for signature in ('void AirportRTW88::restoreAWDLDataPath(', 'SInt32 AirportRTW88::disableVirtualInterface('):
    code += '\n' + function(awdl, signature) + '\n'
code += r'''
int main() {
    AirportRTW88 radio;
    auto vif = radio.m.current;
    Ifnet foreign;
    named = &foreign;
    radio.restoreAWDLDataPath(vif); radio.startLLWIPv6();
    assert(created == 0 && !radio._llwUp && foreign.refs == 0);
    named = nullptr;
    radio.startLLWIPv6(); radio.startLLWIPv6();
    assert(created == 1 && radio._llwController && !radio._llwUp);
    named = &foreign;
    radio.startLLWIPv6(); assert(!radio._llwUp && foreign.refs == 0);
    named = &radio._llwController->interface;
    radio.addressReady = false;
    radio.startLLWIPv6(); assert(!radio.retainLLWIfnet() && named->refs == 1);
    radio.addressReady = true; radio.startLLWIPv6();
    auto held = radio.retainLLWIfnet(); assert(held == named && held->refs == 2); ifnet_release(held);
    radio.disableResult = 7; assert(radio.disableVirtualInterface(vif) == 7);
    assert(radio._awdlOutputFilterAttached && radio._llwWanted && !radio._llwUp);
    radio.startLLWIPv6(); assert(radio._llwUp && created == 1);
    radio.canAttach = false; assert(radio.disableVirtualInterface(vif) == 7 && !radio._llwUp);
    radio.restoreAWDLDataPath(vif); assert(!radio._llwWanted);
    radio.canAttach = true; radio.restoreAWDLDataPath(vif); radio.startLLWIPv6();
    assert(radio._llwUp && created == 1);
    radio._awdlLocalAddress[5] ^= 1; ++radio._llwGeneration; radio._llwUp = false;
    radio.startLLWIPv6(); assert(created == 2 && !radio._llwUp && !radio._llwIfnet);
    named = &radio._llwController->interface; radio.startLLWIPv6(); assert(radio._llwUp);
    radio.disableResult = 0; assert(radio.disableVirtualInterface(vif) == 0);
    assert(!radio._llwWanted && !radio._llwUp && !radio.m.current);
    radio.startLLWIPv6(); assert(!radio._llwController->active && !radio.retainLLWIfnet());
    assert(radio.retireLLWController() && !named && !radio._llwController);
    puts("PASS: delayed attachment, exclusive ownership, IPv6, matching rollback, rebind, disable, teardown");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    cpp = Path(tmp) / 'companion.cpp'
    executable = Path(tmp) / 'companion'
    cpp.write_text(code)
    subprocess.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    str(cpp), '-o', str(executable)], check=True)
    subprocess.run([str(executable)], check=True)
