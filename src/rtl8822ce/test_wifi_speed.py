"""Run the 2.0.2d26 station fast path (TX ring, RX reorder, AWDL home sweep) in user space."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

root = Path(sys.argv[1]).resolve()
linux = root / 'rtw88-stable/drivers/net/wireless/realtek/rtw88'
feixiao = root / 'Feixiao'
tests = Path(__file__).resolve().parent


def body(source, signature):
    start = source.index(signature)
    return source[start:source.index('\n}\n', start) + 3]


with tempfile.TemporaryDirectory(prefix='rtw88-speed-') as temp:
    out = Path(temp)
    station = (feixiao / 'src/kext/RTW88IEEE80211.cpp').read_text()
    awdl = (feixiao / 'src/kext/RTW88AWDLManager.cpp').read_text()
    (out / 'wifi_speed.inc').write_text(
        ''.join(body(station, f'void RTW88IEEE80211::{n}(') for n in
                ('processRxData', 'rxReorderInput', 'rxReorderBar', 'rxReorderArmTimer', 'rxReorderFlushStale')) +
        ''.join(body(awdl, f'void RTW88AWDLManager::{n}(') for n in
                ('buildLocalDiscoverySequence', 'buildHomeDiscoverySequence')))
    subprocess.run(['xcrun', 'clang++', '-std=c++17', '-fsanitize=address,undefined', '-I', str(out),
                    str(tests / 'test_wifi_speed.cpp'), '-o', str(out / 'cpp')], check=True)
    subprocess.run([out / 'cpp'], check=True)
    print('PASS RX reorder BAR/release, wrap, duplicate, teardown, group/No-Ack separation, per-frame deadlines; AWDL home-channel sweep')

    sim = out / 'sim'
    sim.mkdir()
    (sim / 'stubs.hpp').write_text((feixiao / 'tests/fixtures/awdl_runtime_v16.hpp').read_text())
    for name in ('RTW88AWDLManager.cpp', 'RTW88AWDLManager.hpp'):
        code = re.sub(r'^#include <[^\n]+>\n', '', (feixiao / 'src/kext' / name).read_text(), flags=re.M)
        (sim / name).write_text('#include "stubs.hpp"\n' + code.replace('#include "RTW88IEEE80211.hpp"', ''))
    subprocess.run(['xcrun', 'clang++', '-std=c++17', '-fsanitize=address,undefined', '-I', str(sim),
                    '-I', str(feixiao / 'src/kext'), str(sim / 'RTW88AWDLManager.cpp'),
                    str(tests / 'test_awdl_home.cpp'), '-o', str(sim / 'home')], check=True)
    subprocess.run([sim / 'home'], check=True)
    print('PASS AWDL discovery airtime with the station associated on a social channel')

    pci = (linux / 'pci.c').read_text()
    (out / 'rtw88_pci_ring.h').symlink_to(linux / 'pci.h')
    (out / 'tx_ring.inc').write_text(''.join(body(pci, s) for s in (
        'static void rtw_pci_free_tx_ring_skbs(', 'static void rtw_pci_free_tx_ring(',
        'static int rtw_pci_init_tx_ring(', 'static void rtw_pci_release_rsvd_page(',
        'static int rtw_pci_tx_write_data(')))
    makefile = out / 'host.mk'
    makefile.write_text('include Makefile\nspeed-test:\n'
                        '\t$(CC) $(DRIVER_CFLAGS) -w -I$(T) -c $(SRC) -o $(T)/t.o\n'
                        '\t$(CC) -arch x86_64 $(T)/t.o -o $(T)/t\n')
    subprocess.run(['make', '-s', '-C', str(feixiao), '-f', str(makefile), 'speed-test',
                    f'T={out}', f'SRC={tests / "test_wifi_speed.c"}'], check=True)
    subprocess.run([out / 't'], check=True)
    print('PASS TX slots, oversize and no-memory fallback, full ring, failed map, beacon ring, locking')

    # The TX completion path has to honour the same flag.
    isr = body(pci, 'static void rtw_pci_tx_isr(')
    assert 'if (!skb->rtw_tx_dma_slot)\n\t\t\tdma_unmap_single(' in isr
    assert pci.count('dma_unmap_single(') == 3 and pci.count('rtw_tx_dma_slot)\n') >= 3
