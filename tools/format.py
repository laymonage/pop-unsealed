"""Formats the C++ code with clang-format (settings: .clang-format). Generated files stay as they are (.clang-format-ignore).

Usage: python tools/format.py            format everything
       python tools/format.py --check    only list files that would change (exit code 1 if there are any)
       python tools/format.py --staged   what tools/hooks/pre-commit runs: format the staged files and stage them again
"""
import glob, os, shutil, subprocess, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FOLDERS = ("src/", "research/recomp/src/")
VERSION = "22"  # another major version may format differently


def git(*a): return subprocess.run(["git", *a], cwd=ROOT, capture_output=True, text=True, check=True).stdout.split("\0")[:-1]


def clang_format():
    found = [shutil.which("clang-format")] + sorted(glob.glob(os.path.join(
        os.environ.get("ProgramFiles", ""), "Microsoft Visual Studio", "*", "*", "VC", "Tools", "Llvm", "x64", "bin", "clang-format.exe")), reverse=True)
    seen = []
    for exe in filter(None, found):
        v = subprocess.run([exe, "--version"], capture_output=True, text=True).stdout.split("version ")[-1].split(" ")[0].strip()
        if v.split(".")[0] == VERSION: return exe
        seen.append(v)
    print("clang-format %s not found%s; code left as it is" % (VERSION, " (only %s)" % ", ".join(seen) if seen else ""), file=sys.stderr)


def ours(files): return [f for f in files if f.startswith(FOLDERS) and f.endswith((".cpp", ".h"))]


if __name__ == "__main__":
    mode = sys.argv[1] if len(sys.argv) > 1 else ""
    exe = clang_format()
    if not exe: sys.exit(0 if mode == "--staged" else 2)
    if mode == "--staged":
        files = ours(git("diff", "--cached", "--name-only", "--diff-filter=ACMR", "-z"))
        partly = set(git("diff", "--name-only", "-z"))
        for f in partly & set(files): print("not formatted, only a part of it is staged:", f, file=sys.stderr)
        files = [f for f in files if f not in partly]
    else:
        files = ours(git("ls-files", "-z"))
    if not files: sys.exit(0)
    if mode == "--check":
        r = subprocess.run([exe, "--dry-run", "-Werror", *files], cwd=ROOT, capture_output=True, text=True)
        bad = sorted({l.split(":")[0] for l in r.stderr.splitlines() if "clang-format-violations" in l})
        print("\n".join(bad) or "all %d files are formatted" % len(files)); sys.exit(bool(r.returncode))
    for _ in range(2):  # moving a comment can take clang-format a second pass
        subprocess.run([exe, "-i", *files], cwd=ROOT, check=True)
    if mode == "--staged": subprocess.run(["git", "add", "--", *files], cwd=ROOT, check=True)
