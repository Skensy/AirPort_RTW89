"""Run the station's production PM callbacks against a host PCI/radio fixture."""
from pathlib import Path
import subprocess
import sys
import tempfile

kext = Path(sys.argv[1]).resolve() / 'Feixiao/src/kext'
source = (kext / 'AirportRTW88.cpp').read_text()
header = (kext / 'AirportRTW88.hpp').read_text()


def method(name):
    start = source.index(' AirportRTW88::' + name + '(')
    start = source.rfind('\n', 0, start) + 1
    end = source.index('\n}\n', start) + 3
    return source[start:end]


fixture = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>

using SInt32 = int;
using UInt16 = uint16_t;
using UInt32 = uint32_t;
using IOReturn = int;
using resource_size_t = uintptr_t;
constexpr int kIOReturnSuccess=0, kIOReturnBadArgument=1, kIOReturnNotReady=2,
              kIOReturnBusy=3, kIOReturnError=4, kIOReturnUnsupported=5;
constexpr unsigned kRTW88PowerStateOff=0, kRTW88PowerStateOn=1, kRTW88PowerStateCount=2;
constexpr int IOPMNoSuchState=-1, IOPMAckImplied=0, kIOPCIConfigCommand=4;
constexpr int kIONetworkLinkValid=1, kIONetworkLinkNoNetworkChange=2;
constexpr bool kOSBooleanTrue=true, kOSBooleanFalse=false;
constexpr unsigned APPLE80211_VERSION=1, APPLE80211_MAX_RADIO=4, APPLE80211_POWER_ON=1,
                   APPLE80211_POWER_OFF=0, APPLE80211_M_POWER_CHANGED=7;
constexpr int gRTW88PowerStates[] = {0, 1};
static bool preemption_enabled() { return true; }
static void IOLog(const char *, ...) {}

struct apple80211_power_data { unsigned version, num_radios, power_state[4]; };
struct RTW88StateResult { bool powered; };
struct OSObject {};
struct IOWorkLoop {
    bool gated=false;
    bool inGate() const { return gated; }
    template<class Action> int runAction(Action fn, OSObject *owner, void *arg) {
        assert(!gated);
        gated=true;
        const int ret=fn(owner, arg, nullptr, nullptr, nullptr);
        gated=false;
        return ret;
    }
};
struct IOService : OSObject {
    unsigned votes=0, policyState=kRTW88PowerStateOn;
    unsigned getPowerState() const { return policyState; }
    int changePowerStateTo(unsigned long state) {
        assert(state==kRTW88PowerStateOn);
        ++votes; return 0; // acknowledgement is delivered asynchronously by the test
    }

    int registrations=0, registrationResult=0;
    int registerPowerDriver(void *, const int *, unsigned n) {
        assert(n == kRTW88PowerStateCount);
        ++registrations;
        return registrationResult;
    }
};
struct IOOutputQueue {
    int services=0;
    void service(int) { ++services; }
};
struct IOBasicOutputQueue { enum { kServiceAsync = 1 }; };
struct IONetworkInterface {
    unsigned messages=0;
    void postMessage(unsigned m) { assert(m == APPLE80211_M_POWER_CHANGED); ++messages; }
};
struct Map { unsigned getLength() const { return 64; } };
struct CompatPCI { uintptr_t resource[3]{}, resource_len[3]{}; };
struct PCI {
    bool memory=true, busMaster=true, readbackOK=true, absent=false;
    void setMemoryEnable(bool b) { memory=b; }
    void setBusMasterEnable(bool b) { busMaster=b; }
    uint16_t configRead16(unsigned r) const {
        assert(r == kIOPCIConfigCommand);
        if (absent) return 0xffff;
        return (readbackOK && memory ? 2 : 0) | (busMaster ? 4 : 0);
    }
};
struct Radio {
    PCI *pci;
    IOWorkLoop *loop;
    bool powered=false;
    void (*duringSleep)(void *) = nullptr;
    void *sleepContext = nullptr;
    int onCalls=0, offCalls=0, sleeps=0;
    bool isPowered() const { return powered; }
    int cmdPowerOn() { assert(loop->inGate()); assert(pci->configRead16(4)==6); ++onCalls; powered=true; return 0; }
    int powerOn() { return cmdPowerOn(); }
    int cmdPowerOff() { assert(loop->inGate()); assert(pci->configRead16(4)==6); ++offCalls; powered=false; return 0; }
    void powerOff() { (void)cmdPowerOff(); }
    int suspendForSystemSleep() {
        assert(!loop->inGate() && pci->configRead16(4)==6);
        if (duringSleep) duringSleep(sleepContext);
        ++sleeps; powered=false; return 0;
    }
    int cmdGetState(RTW88StateResult *state) { state->powered=powered; return 0; }
};
struct IRQ {
    bool enabled=true;
    void enable() { enabled=true; }
    void disable() { enabled=false; }
};
struct AWDL {
    bool sync=true;
    unsigned suspends=0, resumes=0, discoveries=0;
    bool syncEnabled() const { return sync; }
    void suspendForPowerTransition() { ++suspends; }
    void resumeAfterPowerTransition() { ++resumes; }
    void scheduleDiscovery() { ++discoveries; }
};
struct Parent : IOService {
    int enable(IONetworkInterface *) { return 0; }
    int disable(IONetworkInterface *) { return 0; }
};
#define super Parent
struct AirportRTW88 : Parent {
    IOOutputQueue queue;
    IONetworkInterface netif;
    CompatPCI compat;
    Map bar;
    PCI pci;
    IOWorkLoop loop;
    IOWorkLoop *_workLoop=&loop;
    Radio radio{&pci,&loop};
    AWDL awdl;
    IRQ irq;
    PCI *_pciDev=&pci;
    Radio *_ieee80211=&radio;
    AWDL *_awdlManager=&awdl;
    Map *_mmioMap=&bar;
    void *_mmioBase=&bar;
    CompatPCI *_compatPciDev=&compat;
    IONetworkInterface *_netif=&netif;
    IRQ *_intrSrc=&irq;
    bool _pmWakeRetry=false, _pmTransition=false, _shutdown=false, _dmaStopped=false,
         _txStalled=false, _scanCacheBootstrapAttempted=false;
    bool _pmAWDLSyncWasEnabled=false, _pmRadioWasPowered=false;
    unsigned long _pmPowerState=kRTW88PowerStateOn;
    unsigned _pmSleepCount=0, _pmWakeCount=0;
    int _pmLastSleepResult=0, _pmLastWakeResult=0;
    template<class... T> void setProperty(T...) {}
    void drainPendingFree() {}
    IOOutputQueue *getOutputQueue() { return &queue; }
    bool setLinkStatus(int) { return true; }
    IOReturn registerWithPolicyMaker(IOService *);
    IOReturn setPowerState(unsigned long, IOService *);
    IOReturn quiesceForSystemSleep();
    IOReturn restoreAfterSystemWake();
    IOReturn finishStationWake();
    SInt32 stopDMA();
    IOReturn enable(IONetworkInterface *);
    IOReturn disable(IONetworkInterface *);
    IOReturn handlePOWER(bool, apple80211_power_data *);
    IOReturn requestStationPower(bool);
'''


def run_test(code):
    with tempfile.TemporaryDirectory(prefix='rtw88-d29-power-') as tmp:
        tmp = Path(tmp)
        script = tmp / 'test.cpp'
        script.write_text(code)
        sdk = subprocess.check_output(['xcrun', '--show-sdk-path'], text=True).strip()
        subprocess.run(['xcrun', 'clang++', '-std=c++17', '-fsanitize=address,undefined',
                        '-isysroot', sdk, '-isystem', sdk + '/usr/include/c++/v1',
                        str(script), '-o', str(tmp / 'test')], check=True)
        subprocess.run([str(tmp / 'test')], check=True)

cases = r'''
static IOReturn power(AirportRTW88 &c, bool on) {
    apple80211_power_data data{APPLE80211_VERSION, 1, {on ? APPLE80211_POWER_ON : APPLE80211_POWER_OFF}};
    return c.handlePOWER(true, &data);
}
static void sleepRadio(AirportRTW88 &c) {
    c.policyState=kRTW88PowerStateOff;
    assert(c.setPowerState(kRTW88PowerStateOff, &c) == IOPMAckImplied);
    assert(!c.pci.memory && !c.pci.busMaster && !c.irq.enabled && !c.radio.powered);
}
static void wakeRadio(AirportRTW88 &c) {
    c.policyState=kRTW88PowerStateOn;
    assert(c.setPowerState(kRTW88PowerStateOn, &c) == IOPMAckImplied);
}
int main() {
    AirportRTW88 failed;
    failed.registrationResult=kIOReturnError;
    assert(failed.registerWithPolicyMaker(&failed) == kIOReturnError && failed.votes == 0);
    AirportRTW88 c;
    assert(c.registerWithPolicyMaker(&c) == kIOReturnSuccess);
    assert(c.registrations == 1 && c.votes > 0);
    sleepRadio(c);
    // A user POWER ON while the PCI domain is gated must defer MMIO.
    unsigned votes = c.votes;
    assert(power(c, true) == kIOReturnNotReady);
    assert(c.votes > votes && !c.radio.onCalls && !c.radio.powered);
    wakeRadio(c);
    assert(c.radio.powered && c.radio.onCalls == 1 && c.irq.enabled);
    assert(c.netif.messages > 0);

    // Normal system sleep remembers the radio, and programs PCI before Wi-Fi.
    sleepRadio(c);
    assert(c.radio.sleeps == 1);
    c.disable(c._netif);  // Family quiesce does not replace the user’s ON preference.
    wakeRadio(c);
    assert(c.radio.powered && c.radio.onCalls == 2 && c.pci.configRead16(4) == 6);

    // The latest explicit POWER OFF wins over both the deferred request and the snapshot.
    sleepRadio(c);
    assert(c.enable(c._netif) == kIOReturnNotReady);
    assert(power(c, false) == kIOReturnSuccess);
    assert(!c.radio.powered && c.radio.onCalls == 2 && c.radio.offCalls == 0);
    wakeRadio(c);
    assert(!c.radio.powered && c.radio.onCalls == 2);

    // A bad PCI command readback must leave both the IRQ and DMA fenced.
    sleepRadio(c); power(c, true);
    c.pci.readbackOK=false;
    wakeRadio(c);
    assert(c._pmLastWakeResult != kIOReturnSuccess && !c.radio.powered && c.radio.onCalls == 2);
    assert(c._dmaStopped && !c.pci.busMaster && !c.irq.enabled);
    c.pci.readbackOK=true; c.pci.absent=true;
    assert(power(c, true) == kIOReturnNotReady);
    assert(c._pmLastWakeResult != kIOReturnSuccess && !c.radio.powered && !c.irq.enabled);
    c.pci.absent=false;
    // The failed wake was already acknowledged to IOKit. No second wake callback follows.
    c.policyState=kRTW88PowerStateOff;
    assert(power(c, true) == kIOReturnNotReady && !c.radio.powered);
    c.policyState=kRTW88PowerStateOn;
    assert(power(c, true) == kIOReturnSuccess);
    assert(c.radio.powered && c.radio.onCalls == 3 && c.irq.enabled);
    // A user POWER OFF can arrive while PM waits for station scan teardown.
    c.radio.duringSleep=[](void *ctx) {
        auto &driver=*static_cast<AirportRTW88 *>(ctx);
        assert(driver._pmTransition && !driver.loop.inGate());
        const int before=driver.radio.offCalls;
        assert(power(driver, false) == kIOReturnSuccess);
        assert(driver.radio.offCalls == before);
    };
    c.radio.sleepContext=&c;
    sleepRadio(c);
    wakeRadio(c);
    assert(!c.radio.powered && c.radio.onCalls == 3);
    // An awake domain still needs usable PCI config on normal POWER requests.
    AirportRTW88 awake;
    awake.pci.absent=true;
    assert(power(awake, true) == kIOReturnNotReady && !awake.radio.onCalls);
    awake.pci.absent=false;
    assert(power(awake, true) == kIOReturnSuccess && awake.radio.powered);
    awake.pci.memory=false;
    assert(power(awake, false) == kIOReturnNotReady && !awake.radio.offCalls);
    awake.pci.memory=true;
    assert(power(awake, false) == kIOReturnSuccess && !awake.radio.powered);
    puts("PASS deferred station requests and cancellation, system sleep/wake and PCI readback fence");
}
'''

if __name__ == '__main__':
    methods = ('registerWithPolicyMaker', 'setPowerState', 'quiesceForSystemSleep',
               'restoreAfterSystemWake', 'finishStationWake', 'requestStationPower', 'enable', 'disable',
               'handlePOWER', 'stopDMA')
    enum = header.index('enum class RadioRequest')
    end = header.index(';', header.index('_pmPendingRadio', enum)) + 1
    gate = source.index('template <class Action>\nstatic IOReturn stationGated')
    gate_end = source.index('\n}\n', gate) + 3
    run_test(fixture + header[enum:end] + '\n};\n' + source[gate:gate_end] +
             '\n'.join(method(name) for name in methods) + cases)
