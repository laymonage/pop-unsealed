"""Diff one title-update function against its disc twin (registers kept, addresses normalised).
python tools/research/x360fdiff.py TU_ADDR [DISC_ADDR]   (disc twin from out/x360/fdiff.json when omitted)"""
import difflib, json, os, re, subprocess, sys
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FD = json.load(open(os.path.join(ROOT, "out/x360/fdiff.json")))
D2T = {f["disc"]: f["tu"] for f in FD if f.get("disc")}


def lines(img, addr, disc):
    out = subprocess.run([sys.executable, os.path.join(ROOT, "tools/research/x360dis.py"), os.path.join(ROOT, "out/x360", img), addr],
                         capture_output=True, text=True).stdout.splitlines()
    res = []
    for l in out[1:]:
        a, t = l[:8], l[10:]
        t = re.sub(r"\s*;.*", "", t)
        m = re.match(r"(b\w*)\s+(.*?)(0x8[0-9a-f]{7})", t)
        if m:
            tgt = m.group(3)
            if disc and tgt in D2T: tgt = D2T[tgt]
            t = m.group(1) + " " + m.group(2) + (tgt if m.group(1) == "bl" else "L")
        res.append((a, re.sub(r"\s+", " ", t)))
    return res


tu = sys.argv[1].replace("0x", "")
disc = sys.argv[2] if len(sys.argv) > 2 else next(f["disc"] for f in FD if f["tu"] == "0x" + tu)
A, B = lines("disc.pe", disc.replace("0x", ""), True), lines("tu.pe", tu, False)
sm = difflib.SequenceMatcher(None, [x[1] for x in A], [x[1] for x in B], False)
print("disc %s (%d) -> tu %s (%d) ratio %.2f" % (disc, len(A), tu, len(B), sm.ratio()))
for op, i, j, k, l in sm.get_opcodes():
    if op == "equal": continue
    print("@@ disc %s tu %s" % (A[min(i, len(A) - 1)][0], B[min(k, len(B) - 1)][0]))
    for x in A[i:j]: print("-  %s %s" % x)
    for x in B[k:l]: print("+  %s %s" % x)
