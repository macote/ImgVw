#!/usr/bin/env python3
"""Verify PE import tables for ImgVw Windows release executables.

For x86 builds, ensures Windows XP SP3 compatibility (msvcrt.dll, XP system DLLs
only, PE subsystem <= 5.01, and no Vista+ kernel/shell/user imports).
For x64 builds, ensures the binary is standalone without third-party or compiler
runtime DLLs (such as libstdc++, libgcc, libwinpthread, or VCRUNTIME).
"""

import argparse
import re
import shutil
import subprocess
import sys
from pathlib import Path

XP_ALLOWED_DLLS = {
    "advapi32.dll",
    "comctl32.dll",
    "comdlg32.dll",
    "gdi32.dll",
    "gdiplus.dll",
    "kernel32.dll",
    "msimg32.dll",
    "msvcrt.dll",
    "ole32.dll",
    "oleaut32.dll",
    "shell32.dll",
    "shlwapi.dll",
    "user32.dll",
    "uxtheme.dll",
}

FORBIDDEN_RUNTIME_DLL_PREFIXES = (
    "libgcc",
    "libstdc++",
    "libwinpthread",
    "libjpeg",
    "liblcms",
    "libheif",
    "libde265",
    "vcruntime",
    "msvcp",
    "msvcr1",
    "concrt",
)

VISTA_PLUS_SYMBOLS = {
    "AcquireSRWLockExclusive",
    "AcquireSRWLockShared",
    "CompareStringEx",
    "CreateEventExA",
    "CreateEventExW",
    "CreateSemaphoreExA",
    "CreateSemaphoreExW",
    "CreateSymbolicLinkA",
    "CreateSymbolicLinkW",
    "CreateWaitableTimerExW",
    "GetDpiForMonitor",
    "GetDpiForSystem",
    "GetDpiForWindow",
    "GetFileInformationByHandleEx",
    "GetFinalPathNameByHandleA",
    "GetFinalPathNameByHandleW",
    "GetLocaleInfoEx",
    "GetSystemTimePreciseAsFileTime",
    "GetTickCount64",
    "InitOnceBeginInitialize",
    "InitOnceComplete",
    "InitOnceExecuteOnce",
    "InitializeConditionVariable",
    "InitializeCriticalSectionEx",
    "InitializeSRWLock",
    "LCMapStringEx",
    "PrefetchVirtualMemory",
    "ReleaseSRWLockExclusive",
    "ReleaseSRWLockShared",
    "SHCreateItemFromParsingName",
    "SHGetKnownFolderPath",
    "SetProcessDpiAwareness",
    "SetProcessDpiAwarenessContext",
    "SetThreadErrorMode",
    "SleepConditionVariableCS",
    "SleepConditionVariableSRW",
    "TryAcquireSRWLockExclusive",
    "TryAcquireSRWLockShared",
    "WakeAllConditionVariable",
    "WakeConditionVariable",
}

IMPORT_ROW_RE = re.compile(
    r"^\s*[0-9a-fA-F]+\s+(?:<none>\s+)?[0-9a-fA-F]+\s+([A-Za-z_?@][A-Za-z0-9_?@.$]*)(?:\s|$)"
)


def find_objdump() -> str:
    for candidate in ("objdump", "i686-w64-mingw32-objdump", "x86_64-w64-mingw32-objdump", "llvm-objdump"):
        found = shutil.which(candidate)
        if found:
            return found
    raise RuntimeError("No objdump tool found in PATH.")


def parse_pe_info(objdump_output: str):
    major_sub = None
    minor_sub = None
    imports: dict[str, list[str]] = {}
    current_dll = None

    for line in objdump_output.splitlines():
        m_maj = re.match(r"^\s*MajorSubsystemVersion\s+(\d+)", line)
        if m_maj:
            major_sub = int(m_maj.group(1))
            continue
        m_min = re.match(r"^\s*MinorSubsystemVersion\s+(\d+)", line)
        if m_min:
            minor_sub = int(m_min.group(1))
            continue

        m_dll = re.match(r"^\s*DLL Name:\s*(\S+)", line)
        if m_dll:
            current_dll = m_dll.group(1)
            imports.setdefault(current_dll, [])
            continue

        if current_dll is not None:
            if not line.strip():
                current_dll = None
                continue
            m_sym = IMPORT_ROW_RE.match(line)
            if m_sym:
                imports[current_dll].append(m_sym.group(1))

    return major_sub, minor_sub, imports


def verify_pe_info(major_sub, minor_sub, imports: dict[str, list[str]], arch: str) -> list[str]:
    if not imports:
        return ["Could not parse any imported DLLs from objdump output."]

    total_symbols = sum(len(symbols) for symbols in imports.values())
    if total_symbols == 0:
        return [
            f"Parsed {len(imports)} imported DLLs but 0 named imports; "
            "objdump import row layout may be unrecognized."
        ]

    errors: list[str] = []

    for dll in sorted(imports):
        dll_lower = dll.lower()
        if any(dll_lower.startswith(prefix) for prefix in FORBIDDEN_RUNTIME_DLL_PREFIXES):
            errors.append(f"Non-standalone runtime/library DLL imported: {dll}")

    if arch == "x86":
        if major_sub is None or minor_sub is None:
            errors.append("Could not read PE MajorSubsystemVersion/MinorSubsystemVersion.")
        elif (major_sub, minor_sub) > (5, 1):
            errors.append(f"PE subsystem version {major_sub}.{minor_sub:02d} exceeds Windows XP (5.01).")

        for dll, symbols in sorted(imports.items()):
            dll_lower = dll.lower()
            if dll_lower.startswith("api-ms-win-") or dll_lower == "ucrtbase.dll":
                errors.append(f"UCRT DLL imported by x86 XP build: {dll}")
            elif dll_lower not in XP_ALLOWED_DLLS:
                errors.append(f"Unexpected non-XP DLL imported by x86 build: {dll}")

            for sym in symbols:
                if sym in VISTA_PLUS_SYMBOLS:
                    errors.append(f"Vista+ symbol imported by x86 XP build: {dll}!{sym}")

    return errors


def main() -> int:
    parser = argparse.ArgumentParser(description="Verify Windows PE imports for ImgVw")
    parser.add_argument("binary", type=Path, help="Path to Windows PE executable")
    parser.add_argument("--arch", choices=("x86", "x64"), required=True, help="Target architecture")
    args = parser.parse_args()

    if not args.binary.is_file():
        print(f"ERROR: Binary not found: {args.binary}", file=sys.stderr)
        return 1

    objdump = find_objdump()
    result = subprocess.run([objdump, "-p", str(args.binary)], check=True, text=True, capture_output=True)
    major_sub, minor_sub, imports = parse_pe_info(result.stdout)
    errors = verify_pe_info(major_sub, minor_sub, imports, args.arch)

    if errors:
        print(f"PE import verification FAILED for {args.binary} ({args.arch}):", file=sys.stderr)
        for err in errors:
            print(f"  - {err}", file=sys.stderr)
        return 1

    total_symbols = sum(len(symbols) for symbols in imports.values())
    sub_str = f"{major_sub}.{minor_sub:02d}" if major_sub is not None and minor_sub is not None else "unknown"
    print(
        f"PE import verification passed for {args.binary} "
        f"({args.arch}, subsystem {sub_str}, {len(imports)} DLLs, {total_symbols} named imports)."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
