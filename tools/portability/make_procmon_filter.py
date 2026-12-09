"""Writes tools/portability/procmon_filter.pmc, the Process Monitor configuration of ULANA's
portability check. Developer tool only; needs `procmon-parser` (pip).

Filter: process ULANA.exe AND the operations that write (files, registry). "Drop filtered events"
is on, so the capture keeps only those rows. Which of them really write, and where, is decided by
check_procmon.py from the CSV export.

Usage: python -I make_procmon_filter.py [--out tools/portability/procmon_filter.pmc]
"""
import argparse
from pathlib import Path

from procmon_parser import Rule, dump_configuration

PROCESSES = ["ULANA.exe"]
OPERATIONS = ["CreateFile", "WriteFile", "SetRenameInformationFile", "SetDispositionInformationFile",
              "SetDispositionInformationEx", "SetEndOfFileInformationFile", "SetAllocationInformationFile",
              "SetBasicInformationFile", "CreateFileMapping",
              "RegCreateKey", "RegSetValue", "RegDeleteKey", "RegDeleteValue", "RegSetInfoKey"]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=str(Path(__file__).with_name("procmon_filter.pmc")))
    a = ap.parse_args()
    rules = [Rule("PROCESS_NAME", "IS", exe, "INCLUDE") for exe in PROCESSES]
    rules += [Rule("OPERATION", "IS", op, "INCLUDE") for op in OPERATIONS]
    with open(a.out, "wb") as f:
        dump_configuration({"FilterRules": rules, "DestructiveFilter": 1}, f)
    print(f"{a.out}: {len(rules)} rules ({len(PROCESSES)} process, {len(OPERATIONS)} operations), drop filtered events")


if __name__ == "__main__":
    main()
