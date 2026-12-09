"""Portability check of a ULANA run from a Process Monitor CSV export. Developer tool only.

A row is a write when the operation changes something (WriteFile, rename, delete, set-info,
registry create/set/delete) or when CreateFile asks for write/delete access or a creating
disposition. Writes under the ULANA root (and any --extra-root, e.g. a user folder set in
portable.ini) are fine. Outside, rows are sorted into:
  - explained: done by Windows or the GPU driver inside our process, not by our code (listed with
    the reason: never silently ignored);
  - DEFECT: anything else, registry writes included (a portability bug to fix).

Outputs:
  - <results>/<label>_procmon.csv: every write row with a "where" column (root / explained / DEFECT);
  - <results>/portability_report.md (or --report): summary, explained paths, defects, and the
    IFileSystem "refused write" lines found in client.log (--log).
Exit code: 0 when there is no DEFECT, 1 otherwise.

Usage: python -I check_procmon.py --csv capture.csv --root <folder of ULANA.exe> [--extra-root <dir>]
           [--process ULANA.exe] [--label ULANA] [--log <user/logs/client.log>]
           [--results <results folder>] [--report <file.md>]
"""
import argparse
import csv
import datetime
import os
import re
import sys

WRITE_OPS = {"WriteFile", "SetRenameInformationFile", "SetDispositionInformationFile",
             "SetDispositionInformationEx", "SetEndOfFileInformationFile", "SetAllocationInformationFile",
             "SetBasicInformationFile", "RegCreateKey", "RegSetValue", "RegDeleteKey", "RegDeleteValue",
             "RegSetInfoKey"}
CREATING = ("Disposition: Create", "Disposition: Supersede", "Disposition: Overwrite", "Disposition: OverwriteIf")

# (regex on the path, reason). Matched case-insensitively. Keep this list short and justified.
EXPLAINED = [
    (r"^\\Device\\|^\\\\\.\\|\\pipe\\|^\\\\\?\\Volume", "device / named pipe, not a file"),
    (r"\\AppData\\Local\\NVIDIA\\(DXCache|GLCache|VkCache)", "NVIDIA driver shader cache (driver code in our process)"),
    (r"\\AppData\\Local\\(AMD|Intel)\\", "GPU driver shader cache (driver code in our process)"),
    (r"\\AppData\\Local\\D3DSCache\\", "Direct3D shader cache (Windows)"),
    (r"\\ProgramData\\NVIDIA Corporation\\", "NVIDIA driver data (driver code in our process)"),
    (r"^HKCU\\Software\\Microsoft\\Direct3D|^HKCU\\Software\\Microsoft\\DirectX", "Direct3D per-app settings (Windows)"),
    (r"^HKLM\\System\\CurrentControlSet\\Services\\bam\\", "Background Activity Moderator (Windows)"),
    (r"^HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\", "Explorer MRU / shell state (Windows)"),
    (r"^HKCU\\Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\Shell\\", "shell window state (Windows)"),
    (r"^HKCU\\Software\\Khronos\\Vulkan|^HKLM\\Software\\Khronos\\Vulkan", "Vulkan loader registry (driver)"),
    (r"^[A-Z]:\\\$(LogFile|Mft|MftMirr|Bitmap|Extend)", "NTFS metadata (file system journal / MFT, any file change)"),
    (r"^HKLM\\System\\CurrentControlSet\\Services\\EventLog\\Application\\NVIDIA",
     "NVIDIA driver registering its event-log source (driver code; succeeds only when elevated)"),
]
DONE_RESULTS = {"SUCCESS", "FAST IO DISALLOWED"}


def is_write(op, detail):
    if op == "RegSetInfoKey" and "KeySetHandleTagsInformation" in detail:
        return False
    # RegCreateKey that opened an existing key for reading changes nothing (Windows' TCP/IP and
    # Schannel code opens its HKLM keys that way); a created key or write access stays a write.
    if op == "RegCreateKey" and "REG_OPENED_EXISTING_KEY" in detail:
        access = re.search(r"Desired Access: (.*?)(?:, Disposition|$)", detail)
        if access and not re.search(r"Write|Set|Create|Delete|All Access|Maximum Allowed", access.group(1)):
            return False
    if op in WRITE_OPS:
        return True
    if op == "CreateFile":
        access = re.search(r"Desired Access: ([^,]+(?:, [^:]+?)*)(?:, Disposition|$)", detail)
        acc = access.group(1) if access else detail
        if re.search(r"Write|Delete|Append|Generic All", acc):
            return True
        return any(d in detail for d in CREATING)
    if op == "CreateFileMapping":
        return "PAGE_READWRITE" in detail and "SyncType" not in detail
    return False


def norm(p):
    p = p.replace("/", "\\").rstrip("\\").lower()
    return p[4:] if p.startswith("\\\\?\\") else p


def under(path, roots):
    n = norm(path)
    return any(n == r or n.startswith(r + "\\") for r in roots)


def refused_lines(log_path):
    if not log_path or not os.path.exists(log_path):
        return None
    with open(log_path, encoding="utf-8", errors="replace") as f:
        return [line.rstrip("\n") for line in f if "[fs] refused write" in line]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--csv", required=True)
    ap.add_argument("--root", required=True)
    ap.add_argument("--extra-root", action="append", default=[])
    ap.add_argument("--process", default="ULANA.exe")
    ap.add_argument("--label", default="ULANA")
    ap.add_argument("--log", default="")
    here = os.path.dirname(os.path.abspath(__file__))
    ap.add_argument("--results", default=os.path.join(here, "..", "..", "build", "portability", "results"))
    ap.add_argument("--report", default="")
    a = ap.parse_args()

    roots = [norm(os.path.abspath(r)) for r in [a.root] + a.extra_root]
    rows_out, defects, explained, under_root, failed = [], [], {}, 0, 0
    with open(a.csv, newline="", encoding="utf-8-sig") as f:
        for r in csv.DictReader(f):
            if a.process and r.get("Process Name", "").lower() != a.process.lower():
                continue
            op, path, detail, result = r.get("Operation", ""), r.get("Path", ""), r.get("Detail", ""), r.get("Result", "")
            if not is_write(op, detail):
                continue
            if result not in DONE_RESULTS:
                failed += 1
                where = "failed (" + result + ")"
            elif under(path, roots):
                under_root += 1
                where = "root"
            else:
                reason = next((why for rx, why in EXPLAINED if re.search(rx, path, re.I)), None)
                if reason:
                    explained.setdefault(reason, set()).add(path)
                    where = "explained: " + reason
                else:
                    defects.append((op, path))
                    where = "DEFECT"
            rows_out.append([r.get("Time of Day", ""), r.get("Process Name", ""), op, path, result, detail, where])

    os.makedirs(a.results, exist_ok=True)
    out = os.path.join(a.results, f"{a.label}_procmon.csv")
    with open(out, "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["time", "process", "operation", "path", "result", "detail", "where"])
        w.writerows(rows_out)

    uniq = sorted(set(defects))
    refused = refused_lines(a.log)
    summary = (f"{a.label}: {len(rows_out)} write rows; {under_root} under the root; {failed} failed attempts; "
               f"{sum(len(v) for v in explained.values())} explained paths; {len(uniq)} DEFECT paths")
    print(summary)
    for reason, paths in explained.items():
        print(f"  explained ({reason}): {len(paths)} path(s), e.g. {sorted(paths)[0]}")
    for op, path in uniq:
        print(f"  DEFECT {op}: {path}")

    report = a.report or os.path.join(a.results, "portability_report.md")
    with open(report, "w", encoding="utf-8", newline="\n") as f:
        f.write(f"# Portability report: {a.label}\n\n")
        f.write(f"Date: {datetime.datetime.now().isoformat(timespec='seconds')}  \n")
        f.write(f"Roots: {', '.join('`' + r + '`' for r in roots)}  \n")
        f.write(f"Capture: `{os.path.abspath(a.csv)}`  \nRows: `{os.path.abspath(out)}`\n\n")
        f.write(f"**Result: {'PASS' if not uniq else 'FAIL'}** ({len(uniq)} defect path(s))\n\n")
        f.write("| Writes | Count |\n|---|---|\n")
        f.write(f"| under the root | {under_root} |\n| failed attempts (nothing written) | {failed} |\n")
        f.write(f"| explained paths outside the root | {sum(len(v) for v in explained.values())} |\n")
        f.write(f"| **defect paths** | **{len(uniq)}** |\n\n")
        f.write("## Explained writes outside the root\n\n")
        if not explained:
            f.write("None.\n\n")
        for reason, paths in explained.items():
            f.write(f"- {reason}: {len(paths)} path(s)\n")
            for p in sorted(paths)[:10]:
                f.write(f"  - `{p}`\n")
        f.write("\n## Defects\n\n")
        f.write("None.\n" if not uniq else "".join(f"- {op}: `{path}`\n" for op, path in uniq))
        f.write("\n## IFileSystem refused writes (client.log)\n\n")
        if refused is None:
            f.write("Log not given or not found.\n")
        elif not refused:
            f.write("None.\n")
        else:
            f.write("".join(f"- `{line}`\n" for line in refused))
    print(f"rows: {out}\nreport: {report}")
    return 0 if not uniq else 1


if __name__ == "__main__":
    sys.exit(main())
