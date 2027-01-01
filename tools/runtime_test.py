#!/usr/bin/env python3
"""Runs every GWToolbox scan inside the latest Gw.exe and reports the ones that fail.

The client is started suspended, so its own code never runs: no window, login or Gw.dat.
Exit code 0: all scans resolved. 1: some failed. 2: assertion. 3: crash. 5: download failed.
Others: the test could not run.
"""

import argparse
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT / "scripts"))

import gw_client
from common import COMPILER, EXE, LLVM_MINGW_DIR

STUBBED_DLLS = ("steam_api.dll", "libEGL.dll", "libGLESv2.dll", "OpenAL32.dll")


def imports(exe):
    data = exe.read_bytes()
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    sections = struct.unpack_from("<H", data, pe + 6)[0]
    optional = pe + 24
    table = optional + struct.unpack_from("<H", data, pe + 20)[0]
    ranges = [struct.unpack_from("<IIII", data, table + 40 * i + 8) for i in range(sections)]

    def offset(rva):
        for virtual_size, address, raw_size, raw in ranges:
            if address <= rva < address + max(virtual_size, raw_size):
                return rva - address + raw
        raise ValueError("address outside every section")

    def text(rva):
        start = offset(rva)
        return data[start:data.index(b"\0", start)].decode()

    result = {}
    descriptor = offset(struct.unpack_from("<I", data, optional + 104)[0])
    while True:
        lookup, _, _, name, first = struct.unpack_from("<IIIII", data, descriptor)
        if not name:
            return result
        entry = offset(lookup or first)
        names = result.setdefault(text(name), [])
        while value := struct.unpack_from("<I", data, entry)[0]:
            names.append(value & 0xFFFF if value >> 31 else text(value + 2))
            entry += 4
        descriptor += 20


def build_stubs(exe):
    compiler = Path(LLVM_MINGW_DIR) / "bin" / ("i686-w64-mingw32-clang" + EXE)
    wanted = {name.lower(): name for name in STUBBED_DLLS}
    for dll, names in imports(exe).items():
        if dll.lower() not in wanted:
            continue
        source = exe.parent / (dll + ".c")
        definition = exe.parent / (dll + ".def")
        source.write_text("".join("int stub%d(void) { return 0; }\n" % i for i in range(len(names))))
        definition.write_text("EXPORTS\n" + "".join(
            "ordinal%d=stub%d @%d NONAME\n" % (name, i, name) if isinstance(name, int) else '"%s"=stub%d\n' % (name, i)
            for i, name in enumerate(names)))
        subprocess.run([str(compiler), "-shared", "-o", str(exe.parent / dll), str(source), str(definition)], check=True)
        source.unlink()
        definition.unlink()


def build_harness(output):
    output.mkdir(parents=True, exist_ok=True)
    sources = ROOT / "tools" / "runtime_test"
    static = ["-static", "-static-libgcc", "-static-libstdc++"]
    dll, injector = output / "runtime_test.dll", output / "runtime_test_inject.exe"
    subprocess.run([COMPILER, "-shared", *static, "-o", str(dll), str(sources / "RuntimeTest.cpp")], check=True)
    subprocess.run([COMPILER, "-municode", *static, "-o", str(injector), str(sources / "Inject.cpp")], check=True)
    return dll, injector


def main():
    args = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    args.add_argument("--no-build", action="store_true", help="test the bin/Debug DLL as it is")
    args.add_argument("--exe", type=Path, help="test this Gw.exe instead of downloading the latest")
    args.add_argument("--work-dir", type=Path, default=Path.home() / ".cache" / "gwtoolbox-runtime-test")
    args.add_argument("--timeout", type=int, default=120)
    options = args.parse_args()
    sys.stdout.reconfigure(line_buffering=True)

    if not options.no_build:
        subprocess.run([sys.executable, str(ROOT / "scripts" / "build.py"), "--preset", "debug", "--target", "GWToolbox_DLL"],
                       check=True)
    work = options.work_dir.resolve()
    work.mkdir(parents=True, exist_ok=True)
    harness, injector = build_harness(work / "harness")
    if options.exe:
        exe = work / "local" / "Gw.exe"
        exe.parent.mkdir(exist_ok=True)
        shutil.copyfile(options.exe, exe)
        print("Gw.exe: %s" % options.exe)
    else:
        try:
            exe, file_id, digest = gw_client.latest_exe(work)
        except (OSError, RuntimeError, struct.error) as error:
            print("runtime_test: could not download Gw.exe: %s" % error)
            return 5
        print("Gw.exe: file id %d, sha256 %s, checksum verified" % (file_id, digest))
    build_stubs(exe)

    environment = dict(os.environ)
    command = []
    windows_path = str
    if os.name != "nt":
        environment.update(WINEPREFIX=str(work / "wineprefix"), WINEDEBUG="-all", WINEDLLOVERRIDES="mscoree,mshtml=")
        environment.pop("DISPLAY", None)
        environment.pop("WAYLAND_DISPLAY", None)
        command = [shutil.which("wine") or sys.exit("runtime_test: wine is not installed")]

        def windows_path(path):
            return "Z:" + str(path).replace("/", "\\")

    report = work / "report.txt"
    report.unlink(missing_ok=True)
    environment.update(
        GWTOOLBOX_HOOK_TEST="1",
        GWTOOLBOX_TEST_DLL=windows_path(ROOT / "bin" / "Debug" / "GWToolboxdll.dll"),
        GWTOOLBOX_TEST_GWCA=windows_path(ROOT / "Dependencies" / "GWCA" / "bin" / "gwca.dll"),
        GWTOOLBOX_TEST_REPORT=windows_path(report))
    command += [str(injector), windows_path(exe), windows_path(harness), str(options.timeout)]
    try:
        code = subprocess.run(command, env=environment, timeout=options.timeout + 300).returncode
    finally:
        if os.name != "nt":
            wineserver = shutil.which("wineserver") or shutil.which("wineserver", path="/usr/lib/wine")
            if wineserver:
                subprocess.run([wineserver, "-k"], env=environment)

    if report.is_file():
        print(report.read_text(errors="replace").rstrip())
    print("runtime_test: exit code %d" % code)
    return code


if __name__ == "__main__":
    sys.exit(main())
