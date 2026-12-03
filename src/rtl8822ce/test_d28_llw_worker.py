"""Audit the LLW worker calls emitted in the built x86_64 driver, without loading it."""
from pathlib import Path
import re
import subprocess
import sys


def disassembly(path):
    if not path.is_file():
        raise ValueError(f"{path} is missing; build the airport target before this check")
    dump = subprocess.check_output(["xcrun", "otool", "-arch", "x86_64", "-tvV", str(path)], text=True)
    by_function = {}
    function = None
    for line in dump.splitlines():
        label = re.fullmatch(r"(_\w+):", line)
        if label:
            function = label[1]
            by_function[function] = set()
        elif function:
            transfer = re.match(r"^[0-9a-f]+\s+(?:callq?|jmpq?)\s+(_\w+)(?:\s|$)", line)
            if transfer:
                by_function[function].add(transfer[1])
    return by_function


def method(name):
    return "__ZN12AirportRTW88" + str(len(name)) + name


def required_worker_call(graph, method_name, required):
    names = [name for name in graph if name.startswith(method(method_name))]
    if len(names) != 1 or required not in graph[names[0]]:
        raise ValueError(f"{method_name} must call {required} in the compiled driver")


def reachable(graph, start):
    if start not in graph:
        raise ValueError(f"missing compiled shim function {start}")
    seen, pending = set(), [start]
    while pending:
        symbol = pending.pop()
        if symbol not in seen:
            seen.add(symbol)
            pending.extend(graph.get(symbol, ()))
    return seen


def check(feixiao):
    build = feixiao / "build"
    controller = build / "airport/AirportRTW88.o"
    virtual = build / "airport/AirportRTW88AWDL.o"
    shim = build / "compat/rtw88_thread_call.o"
    linked = build / "out/AirPort_RTW88.kext/Contents/MacOS/AirPort_RTW88"
    worker = disassembly(controller)
    awdl = disassembly(virtual)
    # This was the d27 boot panic: two TUs handled the same native allocation
    # using different representations of thread_call_t.
    allocation = worker.get(method("start") + "EP9IOService", set())
    schedule = worker.get(method("setLLWInterfaceUp") + "Eb", set())
    if "_thread_call_allocate_with_options" in allocation and "_rtw88_thread_call_enter" in schedule:
        raise ValueError("d27 regression: native LLW allocation is passed to the generic RTW88 shim")

    for binary in (worker | awdl, disassembly(linked)):
        required_worker_call(binary, "start", "_rtw88_serial_call_allocate")
        required_worker_call(binary, "setLLWInterfaceUp", "_rtw88_serial_call_enter")
        required_worker_call(binary, "createVirtualInterface", "_rtw88_serial_call_enter")
        required_worker_call(binary, "destroyLLWInterface", "_rtw88_serial_call_free")

    adapters = disassembly(shim)
    for api, required in {
        "allocate": {"_thread_call_allocate_with_options"},
        "enter": {"_thread_call_enter"},
        "free": {"_thread_call_cancel", "_IOLockSleep", "_thread_call_free"},
    }.items():
        missing = required - reachable(adapters, "_rtw88_serial_call_" + api)
        if missing:
            raise ValueError(f"serial {api} does not reach {', '.join(sorted(missing))}")

    # Inspect the complete AirPort build. Preprocessor include order made a
    # source-level inventory insufficient for detecting the cross-TU mismatch.
    objects = sorted(path for directory in ("airport", "driver", "compat")
                     for path in (build / directory).glob("*.o") if path != shim)
    symbols = subprocess.check_output(["xcrun", "nm", "-u", "-o", *map(str, objects)], text=True)
    leaks = [line for line in symbols.splitlines() if re.search(r":\s+_thread_call_\w+$", line)]
    if leaks:
        raise ValueError("direct native thread-call imports outside the shim:\n" + "\n".join(leaks))
    print("PASS LLW worker allocation, both scheduling sites and synchronous disposal "
          f"in objects and linked kext; audited {len(objects)} other driver objects")


if __name__ == "__main__":
    try:
        check(Path(sys.argv[1]).resolve() / "Feixiao")
    except ValueError as exc:
        sys.exit(str(exc))
