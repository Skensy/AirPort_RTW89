"""Run the production AWDL BACK parser and action handler with host lock stubs."""
from pathlib import Path
import subprocess
import sys
import tempfile

kext = Path(sys.argv[1]).resolve() / 'Feixiao/src/kext'
source = (kext / 'RTW88IEEE80211.cpp').read_text()
start = source.index('bool RTW88IEEE80211::handleAwdlBackAction(')
with tempfile.TemporaryDirectory(prefix='rtw88-d27-back-') as tmp:
    out = Path(tmp)
    (out / 'handler.inc').write_text(source[start:source.index('\n}\n', start) + 3])
    sdk = subprocess.check_output(['xcrun', '--show-sdk-path'], text=True).strip()
    subprocess.run(['xcrun', 'clang++', '-std=c++17', '-fsanitize=address,undefined',
                    '-isysroot', sdk, '-isystem', sdk + '/usr/include/c++/v1',
                    '-I', str(kext), '-I', str(out), str(Path(__file__).with_suffix('.cpp')),
                    '-o', str(out / 'test')], check=True)
    subprocess.run([str(out / 'test')], check=True)
