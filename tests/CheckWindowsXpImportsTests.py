#!/usr/bin/env python3
"""Unit tests for scripts/check-windows-xp-imports.py."""

import importlib.util
import sys
import unittest
from pathlib import Path

sys.dont_write_bytecode = True
SCRIPT_PATH = Path(__file__).resolve().parent.parent / "scripts" / "check-windows-xp-imports.py"
SPEC = importlib.util.spec_from_file_location("check_windows_xp_imports", SCRIPT_PATH)
assert SPEC is not None and SPEC.loader is not None
CHECKER = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(CHECKER)


class CheckWindowsXpImportsTests(unittest.TestCase):
    def test_four_column_layout_passes_xp_and_catches_gettickcount64(self):
        sample_ok = """
MajorSubsystemVersion   5
MinorSubsystemVersion   1
        DLL Name: KERNEL32.dll
        vma:     Ordinal  Hint  Member-Name  Bound-To
        0047c7cc  <none>  0092  CloseHandle
        0047c88c  <none>  032c  GetTickCount
"""
        major, minor, imports = CHECKER.parse_pe_info(sample_ok)
        self.assertEqual((major, minor), (5, 1))
        self.assertEqual(imports["KERNEL32.dll"], ["CloseHandle", "GetTickCount"])
        self.assertEqual(CHECKER.verify_pe_info(major, minor, imports, "x86"), [])

        sample_vista = """
MajorSubsystemVersion   5
MinorSubsystemVersion   1
        DLL Name: KERNEL32.dll
        vma:     Ordinal  Hint  Member-Name  Bound-To
        0047c88c  <none>  032c  GetTickCount64
"""
        major, minor, imports = CHECKER.parse_pe_info(sample_vista)
        self.assertEqual(imports["KERNEL32.dll"], ["GetTickCount64"])
        errors = CHECKER.verify_pe_info(major, minor, imports, "x86")
        self.assertTrue(any("GetTickCount64" in err for err in errors), errors)

    def test_three_column_layout_without_none_passes_and_catches_gettickcount64(self):
        sample_ok = """
MajorSubsystemVersion   4
MinorSubsystemVersion   0
        DLL Name: KERNEL32.dll
        vma:     Hint  Member-Name
        0047c7cc  0092  CloseHandle
        0047c88c  032c  GetTickCount
"""
        major, minor, imports = CHECKER.parse_pe_info(sample_ok)
        self.assertEqual((major, minor), (4, 0))
        self.assertEqual(imports["KERNEL32.dll"], ["CloseHandle", "GetTickCount"])
        self.assertEqual(CHECKER.verify_pe_info(major, minor, imports, "x86"), [])

        sample_vista = """
MajorSubsystemVersion   5
MinorSubsystemVersion   1
        DLL Name: KERNEL32.dll
        vma:     Hint  Member-Name
        0047c88c  032c  GetTickCount64
"""
        major, minor, imports = CHECKER.parse_pe_info(sample_vista)
        self.assertEqual(imports["KERNEL32.dll"], ["GetTickCount64"])
        errors = CHECKER.verify_pe_info(major, minor, imports, "x86")
        self.assertTrue(any("GetTickCount64" in err for err in errors), errors)

    def test_fails_when_dlls_detected_but_no_named_imports_parsed(self):
        sample_unparsed = """
MajorSubsystemVersion   5
MinorSubsystemVersion   1
        DLL Name: KERNEL32.dll
        unrecognized format line without columns
"""
        major, minor, imports = CHECKER.parse_pe_info(sample_unparsed)
        self.assertEqual(imports, {"KERNEL32.dll": []})
        for arch in ("x86", "x64"):
            errors = CHECKER.verify_pe_info(major, minor, imports, arch)
            self.assertTrue(any("0 named imports" in err for err in errors), errors)

    def test_only_system_dlls_allowed_on_both_architectures(self):
        for arch in ("x86", "x64"):
            self.assertEqual(CHECKER.verify_pe_info(5, 1, {"MSVCRT.dll": ["malloc"]}, arch), [])
            for dll in ("ucrtbase.dll", "api-ms-win-crt-runtime-l1-1-0.dll", "MSVCR90.dll",
                        "VCRUNTIME140.dll", "libwinpthread-1.dll", "libpng16.dll"):
                with self.subTest(arch=arch, dll=dll):
                    errors = CHECKER.verify_pe_info(5, 1, {dll: ["symbol"]}, arch)
                    self.assertTrue(any(dll in error for error in errors), errors)

    def test_rejects_non_standalone_and_ucrt_and_high_subsystem(self):
        sample_bad = """
MajorSubsystemVersion   6
MinorSubsystemVersion   0
        DLL Name: api-ms-win-crt-runtime-l1-1-0.dll
        00001000  0001  _initterm
        DLL Name: libstdc++-6.dll
        00001004  0002  _ZdlPv
"""
        major, minor, imports = CHECKER.parse_pe_info(sample_bad)
        x86_errors = CHECKER.verify_pe_info(major, minor, imports, "x86")
        self.assertTrue(any("exceeds Windows XP" in err for err in x86_errors), x86_errors)
        self.assertTrue(any("UCRT DLL" in err for err in x86_errors), x86_errors)
        self.assertTrue(any("libstdc++-6.dll" in err for err in x86_errors), x86_errors)

        x64_errors = CHECKER.verify_pe_info(major, minor, imports, "x64")
        self.assertTrue(any("libstdc++-6.dll" in err for err in x64_errors), x64_errors)


if __name__ == "__main__":
    unittest.main()
