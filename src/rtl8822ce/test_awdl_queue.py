"""Run the real AWDL timer, admission and drain paths with a deterministic radio."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

source = Path(sys.argv[1]).resolve() / 'Feixiao'
with tempfile.TemporaryDirectory(prefix='awdl-queue-') as tmp:
    testdir = Path(tmp)
    fixture = (source / 'tests/fixtures/awdl_runtime_v16.hpp').read_text()
    # Observe the sequence number at the mock radio boundary.
    marker = '  ++data;'
    assert fixture.count(marker) == 1
    fixture = fixture.replace(marker, marker + """
  uint32_t serial;
  memcpy(&serial, p->bytes.data()+14, sizeof(serial));
  extern std::vector<uint32_t> transmitted;
  transmitted.push_back(serial);
""")
    # Only the firmware-report cadence used on this radio can promote a tier.
    completion = '   rateFlow.complete(lastDst,true,mbps,ch,gen,testNow);'
    assert fixture.count(completion) == 1
    fixture = fixture.replace(' unsigned fastFrames=0, noAck=0;',
                              ' uint64_t lastReportUS=0; unsigned fastFrames=0, noAck=0;')
    fixture = fixture.replace(completion,
                              '   if (RTW88AWDL::requestRateReport(lastReportUS,testNow))\n' + completion)
    (testdir / 'stubs.hpp').write_text(fixture)
    for name in ('RTW88AWDLManager.cpp', 'RTW88AWDLManager.hpp'):
        code = (source / 'src/kext' / name).read_text()
        code = re.sub(r'^#include <[^\n]+>\n', '', code, flags=re.M)
        code = code.replace('#include "RTW88IEEE80211.hpp"', '')
        (testdir / name).write_text('#include "stubs.hpp"\n' + code)
    space_wake = 'enqueueFilterData(mbuf_t' in (source/'src/kext/RTW88AWDLManager.hpp').read_text()
    executable = testdir / 'queue-test'
    sdk = subprocess.check_output(['xcrun', '--show-sdk-path'], text=True).strip()
    subprocess.run(['xcrun', 'clang++', '-std=c++17', '-fsanitize=address,undefined',
                    '-isysroot', sdk, '-isystem', sdk + '/usr/include/c++/v1',
                    '-DHAS_TX_BATCH=' + str(int('kickAWDLData' in fixture)),
                    '-DHAS_AGG=' + str(int('awdlAggregation' in fixture)),
                    '-DHAS_SPACE_WAKE=' + str(int(space_wake)), '-I', str(testdir), '-I', str(source / 'src/kext'),
                    str(testdir / 'RTW88AWDLManager.cpp'),
                    str(Path(__file__).with_suffix('.cpp')), '-o', str(executable)], check=True)
    subprocess.run([str(executable), *sys.argv[2:]], check=True)
