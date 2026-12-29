"""Starts the files on a simulated ESP32 and says how each start ended. check.py <folder with done/*.bin, *.elf>"""
import collections, pathlib, re, subprocess, sys, time

D = pathlib.Path(sys.argv[1])


def flash(name, mark=None):
    f = bytearray(b"\xff" * 0x400000)
    image = (D / f"{name}.bin").read_bytes()
    f[0x1000:0x1000 + len(image)] = image
    if mark:
        f[0x8F00:0x8F10] = mark
    p = pathlib.Path(f"{name}.flash")
    p.write_bytes(f)
    return p


def run(p, seconds, say=()):
    q = subprocess.Popen(["qemu-system-xtensa", "-machine", "esp32", "-nographic", "-no-reboot", "-drive", f"file={p},if=mtd,format=raw",
                          "-serial", "mon:stdio"], stdin=subprocess.PIPE, stdout=open("heard.txt", "wb"), stderr=subprocess.STDOUT)
    begun = time.time()
    for at, text in say:
        time.sleep(max(0, at - (time.time() - begun)))
        q.stdin.write(text.encode() + b"\n"); q.stdin.flush()
    time.sleep(max(0, seconds - (time.time() - begun)))
    q.kill(); q.wait()
    return pathlib.Path("heard.txt").read_bytes().replace(b"\0", b"").decode("utf-8", "replace")


def kind(text):
    out = []
    for line in text.splitlines():
        if "assert failed" in line: out.append("assert: " + line.split("assert failed: ")[1][:44])
        elif "Guru Meditation" in line or "Cache disabled" in line or "abort()" in line: out.append(line.strip()[:70])
        elif line.startswith("probe") or "gp starting" in line: out.append(line.strip())
    return collections.Counter(out)


def where(name, text):
    """Function names of the first crash."""
    m = re.search(r"Backtrace: ?([^\n]*)", text)
    pcs = re.findall(r"(0x4[0-9a-f]{7}):", m[1]) if m else []
    if pcs:
        r = subprocess.run(["xtensa-esp32-elf-addr2line", "-pfC", "-e", str(D / f"{name}.elf"), *pcs], capture_output=True, text=True).stdout
        print("      first backtrace:", " < ".join(x.split(" at ")[0] for x in r.splitlines())[:600])


for name in ("before", "now", "probe"):
    for i in range(5 if name != "probe" else 3):
        text = run(flash(name), 14)
        print(f"{name} {i + 1}:", dict(kind(text)))
        if "Backtrace" in text: where(name, text)
    sys.stdout.flush()

print("\nwithout Wi-Fi, the rest of the starter")
p = flash("nowifi", bytes(range(16)))
A = "https://gadgetpush.app/u/gp_simulated"
for title, say in (("first start", [(5, "gp hello"), (7, f"gp address {A}"), (9, "gp hello")]), ("started again", [(5, "gp hello")])):
    text = run(p, 12, say)
    print(title, [x.strip() for x in text.splitlines() if x.startswith("gp ")], dict(kind(text)) if "Guru" in text or "assert" in text else "")
    if "Backtrace" in text: where("nowifi", text)
f = bytearray(p.read_bytes()); f[0x8F00:0x8F10] = bytes(range(16, 32)); p.write_bytes(f)
text = run(p, 12, [(5, "gp hello")])
print("written again (another mark)", [x.strip() for x in text.splitlines() if x.startswith("gp ")])
