#!/usr/bin/env python3
"""Exercise the prepared LLW demultiplexer and route request using local KPI fakes."""
import argparse
from pathlib import Path
import subprocess
import tempfile


def function(source, signature):
    start = source.index(signature)
    return source[start:source.index('\n}\n', start) + 3]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    args = parser.parse_args()
    kext = args.source.resolve() / 'Feixiao/src/kext'
    source = (kext / 'AirportRTW88.cpp').read_text()
    signatures = (
        'RTW88LLW::Packet AirportRTW88::readLLWPacket(',
        'void AirportRTW88::resetLLWTraffic(',
        'void AirportRTW88::recordLLWEgress(',
        'static RTW88LLW::Membership rtw88LLWAddressOn(',
        'bool AirportRTW88::llwShouldReceive(',
        'static uint16_t rtw88ICMPv6Checksum(',
        'void AirportRTW88::synthesizeLLWNeighborAdvert(',
        'uint32_t AirportRTW88::prepareLLWSolicitation(',
        'errno_t AirportRTW88::handleLLWOutput(',
        'void AirportRTW88::addLLWULARoute(',
    )
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        (tmp / 'routing-methods.inc').write_text('\n'.join(function(source, s) for s in signatures))
        exe = tmp / 'test-llw-routing'
        subprocess.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I', str(kext), '-I', str(tmp), str(Path(__file__).with_suffix('.cpp')),
                        '-o', str(exe)], check=True)
        subprocess.run([exe], check=True)


if __name__ == '__main__':
    main()
