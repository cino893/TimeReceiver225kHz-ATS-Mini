#!/bin/sh
# eczas-host board --realtime --pty must print a slave path, and a 3 s
# read of that pty must yield at least two $GPRMC sentences with a valid
# XOR checksum. Void sentences before lock count.
set -eu

if [ "$#" -lt 1 ]; then
    echo "usage: test_cli_pty.sh /path/to/eczas-host" >&2
    exit 1
fi

bin=$1
python3 - "$bin" <<'PY'
import os, select, subprocess, sys, time

bin = sys.argv[1]
cmd = [
    bin, "board",
    "--source", "synth:fs=8000,duration=12,cnr-db=40,slots=all",
    "--realtime", "--pty",
]
proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
path = proc.stdout.readline().decode("ascii", "replace").strip()
print(path)
if not path.startswith("/dev/"):
    err = proc.stderr.read().decode("ascii", "replace")
    sys.stderr.write(err)
    proc.kill()
    proc.wait()
    sys.exit(1)

fd = os.open(path, os.O_RDONLY | os.O_NONBLOCK)
buf = b""
end = time.monotonic() + 3.0
while time.monotonic() < end:
    ready, _, _ = select.select([fd], [], [], 0.2)
    if not ready:
        continue
    try:
        chunk = os.read(fd, 4096)
    except BlockingIOError:
        continue
    if chunk:
        buf += chunk
os.close(fd)
proc.kill()
proc.wait()

def checksum_ok(line):
    line = line.strip()
    if not line.startswith("$GPRMC") or "*" not in line:
        return False
    body, _, cs = line[1:].partition("*")
    cs = cs.strip()[:2]
    x = 0
    for ch in body:
        x ^= ord(ch)
    return ("%02X" % x) == cs.upper()

text = buf.decode("ascii", "replace")
n = 0
for line in text.splitlines():
    if checksum_ok(line):
        n += 1
print("gprmc %d" % n)
sys.exit(0 if n >= 2 else 1)
PY
