"""Run d27 station scan admission, BSS cache, and narrow-retry paths on the host."""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(sys.argv[1]).resolve() / 'Feixiao'
source = (root / 'src/kext/RTW88IEEE80211.cpp').read_text()

def method(signature):
    start = source.index(signature)
    return source[start:source.index('\n}\n', start) + 3]

with tempfile.TemporaryDirectory(prefix='rtw88-d27-scan-') as tmp:
    out = Path(tmp)
    methods = ('UInt32 RTW88IEEE80211::outputPacket(', 'bool RTW88IEEE80211::pauseStationTxForScan(',
               'void RTW88IEEE80211::resumeStationTxAfterScan(', 'void RTW88IEEE80211::cacheBSS(',
               'bool RTW88IEEE80211::exchangeNarrowRetry(')
    (out / 'scan.inc').write_text('\n'.join(method(s) for s in methods))
    sdk = subprocess.check_output(['xcrun', '--show-sdk-path'], text=True).strip()
    subprocess.run(['xcrun', 'clang++', '-std=c++17', '-fsanitize=address,undefined', '-isysroot', sdk,
                    '-isystem', sdk + '/usr/include/c++/v1', '-I', str(out),
                    str(Path(__file__).with_suffix('.cpp')), '-o', str(out / 'test')], check=True)
    subprocess.run([str(out / 'test')], check=True)

# The worker must hold admission until it has physically returned to the AP.
worker = method('void RTW88IEEE80211::runManualScan(')
assert worker.index('pauseStationTxForScan()') < worker.index('rtw88_sw_scan_switch_channel(')
back = worker.index('rtw88_sw_scan_switch_channel(')
assert back < worker.index('restoreConnectedChannel()', back) < worker.index('resumeStationTxAfterScan()', back)
done = method('void RTW88IEEE80211::scanDone(')
assert done.index('restoreConnectedChannel()') < done.index('resumeStationTxAfterScan()') < done.index('kRTW88EventScanDone')
assert 'evictSSIDElsewhere' not in source
join = method('IOReturn RTW88IEEE80211::cmdConnect(')
assert join.index('return kIOReturnUnsupported;') < join.index('exchangeNarrowRetry(false)') < join.index('thread_call_enter(_connectTC)')
assert 'exchangeNarrowRetry(true)' in method('void RTW88IEEE80211::onTimer(')
print('PASS d27 station scan TX ownership, in-flight drain, resume, timeout, per-BSSID cache and bounded 20 MHz retry')
