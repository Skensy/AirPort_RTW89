"""Run the patched functions with the port's real C headers and in-memory I/O stubs."""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(sys.argv[1]).resolve()
linux = root / 'rtw88-stable/drivers/net/wireless/realtek/rtw88'
feixiao = root / 'Feixiao'
tests = Path(__file__).resolve().parent
functions = {
    'tx.c': ['static int rtw_tx_submit(', 'int rtw_tx(', 'int rtw88_awdl_queue_skb(',
             'void rtw88_awdl_kick_tx(', 'void rtw_tx_report_expire(', 'static void rtw_tx_report_enable(',
             'void rtw_tx_report_purge_timer(', 'void rtw_tx_report_enqueue(',
             'void rtw_tx_report_handle(', 'u32 rtw88_tx_report_pending('],
    'pci.c': ['static void rtw_pci_free_rx_ring(', 'static void rtw_pci_arm_rx_slot(',
              'static int rtw_pci_init_rx_ring(', 'static bool rtw_pci_rx_span_valid(',
              'static u32 rtw_pci_rx_napi(', 'static int rtw_pci_write_data_rsvd_page(',
              'static int rtw_pci_write_data_h2c('],
    'sec.c': ['int rtw_sec_get_free_cam('],
    'mac80211.c': ['static int rtw_ops_set_key('],
    'fw.c': ['static void rtw_fw_scan_result(', 'void rtw_fw_c2h_cmd_rx_irqsafe('],
}
with tempfile.TemporaryDirectory(prefix='rtw88-tests-', dir='/tmp') as temp:
    out = Path(temp)
    # The compat Linux pci.h shadows the driver's private ring definitions.
    (out / 'rtw88_pci_ring.h').symlink_to(linux / 'pci.h')
    for group, output in ((['pci.c'], 'rx_ring.inc'),
                          ([name for name in functions if name != 'pci.c'], 'audited_functions.inc')):
        with (out / output).open('w') as include:
            for filename in group:
                source = (linux / filename).read_text()
                for signature in functions[filename]:
                    start = source.index(signature)
                    end = source.index('\n}\n', start) + 3
                    include.write(source[start:end] + '\n')
    awdl = (feixiao / 'src/kext/RTW88AWDLManager.cpp').read_text()
    start = awdl.index('        const bool invalid = !entry.packet || now < entry.queuedUS;')
    end = awdl.index('        bool ready = false;', start)
    (out / 'audited_awdl.inc').write_text(awdl[start:end])
    station = (feixiao / 'src/kext/RTW88IEEE80211.cpp').read_text()
    mac = (feixiao/'src/compat/net/mac80211.h').read_text()
    qos = mac.index('static inline u16 ieee80211_qos_offset(')
    hdr = mac.index('static inline u16 ieee80211_get_hdrlen_from_skb(', qos)
    (out/'qos_header.inc').write_text(mac[qos:mac.index('\n}\n', hdr) + 3])
    rx = station.index('bool RTW88IEEE80211::tryDeliverAWDLDataFrame(')
    (out/'airlink_rx.inc').write_text(station[rx:station.index('\n}\n', rx) + 3])
    sdk = subprocess.check_output(['xcrun', '--show-sdk-path'], text=True).strip()
    subprocess.run(['xcrun', 'clang++', '-std=c++17', '-fsanitize=address,undefined',
                    '-isysroot', sdk, '-isystem', sdk + '/usr/include/c++/v1',
                    '-I', str(out), '-I', str(feixiao/'src/kext'), str(tests/'test_airlink_rx.cpp'),
                    '-o', str(out/'airlink-rx')], check=True)
    subprocess.run([out/'airlink-rx'], check=True)
    print('PASS AWDL single and aggregated iOS QoS, length header, +HTC, duplicate and malformed input')
    with (out / 'block_ack.inc').open('w') as include:
        for name in ('rxBaSetup', 'sendAddbaRequest', 'sendAddbaResponse', 'handleBackAction'):
            method = station.index(f'RTW88IEEE80211::{name}(')
            start = station.rfind('\n', 0, method) + 1
            end = station.index('\n}\n', method) + 3
            include.write(station[start:end])
    subprocess.run(['xcrun', 'clang++', '-std=c++17', '-fsanitize=address,undefined',
                    '-I', str(out), str(tests / 'test_block_ack.cpp'),
                    '-o', str(out / 'block-ack')], check=True)
    subprocess.run([out / 'block-ack'], check=True)
    print('PASS Block Ack retry budget, dialog matching, teardown, refusal and RX window negotiation')
    makefile = out / 'host.mk'
    makefile.write_text(
        'include Makefile\n'
        'audit-test:\n'
        '\t$(CC) $(DRIVER_CFLAGS) -O1 -Wno-shorten-64-to-32 -I$(AUDIT_TEMP) '
        '-c $(AUDIT_TEST) -o $(AUDIT_TEMP)/test.o\n'
        '\t$(CC) -arch x86_64 $(AUDIT_TEMP)/test.o -o $(AUDIT_TEMP)/test\n'
    )
    subprocess.run(['make', '-s', '-C', str(feixiao), '-f', str(makefile), 'audit-test',
                    f'AUDIT_TEMP={out}', f'AUDIT_TEST={tests / "test_driver.c"}'], check=True)
    subprocess.run([out / 'test'], check=True)
    print('PASS CCX feedback expiry, bounded tags, rollover, PCI/C2H reordering and explicit ACK/no-ACK')
    print('PASS coherent RX ring rollback, rearm, wrap, data and C2H ownership, invalid frame and allocation failure')
    print('PASS RX DMA range, CAM slot selection/removal, scan notification order, AWDL drop reasons and ownership')
