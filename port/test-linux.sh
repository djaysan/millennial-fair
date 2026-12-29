#!/usr/bin/env bash
# Builds the game for Linux with the Switch's renderer (port/rr_gl.c, drawn by the processor) and runs it with no window.
# Run on the Mac: bash port/test-linux.sh UPDATES [INPUT_FILE]     pictures go to port/shots as .png
#   REFERENCE=1: the engine's own Vulkan renderer draws the same pictures into port/reference, and they are compared
#   SHOTS=name: another folder than shots, for two runs at a time; KEEP=1: the saves of the run before stay
#   RR_SIZE=1280x720 and RR_EVERY=60 are the defaults (rr_gl.c); INPUT_FILE: nativeshvc/docs/api.md, --input
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
docker image inspect ct-linux-test:2 >/dev/null 2>&1 || docker build -q -t ct-linux-test:2 - <<'DOCKER'
FROM ubuntu:22.04
RUN apt-get update && apt-get install -y --no-install-recommends gcc make libc6-dev libegl-dev libgl-dev libegl1 libgl1-mesa-dri libegl-mesa0 netpbm gdb mesa-vulkan-drivers libvulkan1 libvulkan-dev glslang-tools python3 python3-numpy && rm -rf /var/lib/apt/lists/*
DOCKER
bash "$ROOT/port/build-shaders.sh"
SHOTS="$ROOT/port/${SHOTS:-shots}"
[ -n "${KEEP:-}" ] || rm -rf "$SHOTS"
mkdir -p "$SHOTS"
[ -z "${2:-}" ] || cp "$2" "$SHOTS/input.txt"
docker run --rm --memory=6g -v "$ROOT:/w" -v "$SHOTS:/w/port/shots" -w /w -e RR_SIZE="${RR_SIZE:-1280x720}" -e RR_EVERY="${RR_EVERY:-60}" -e RR_SCALE="${RR_SCALE:-2}" -e RR_MANY="${RR_MANY:-1}" -e RR_TIMES=1 -e RR_RATE="${RR_RATE:-}" -e REFERENCE="${REFERENCE:-}" \
  -e UPDATES="$1" -i ct-linux-test:2 bash -s <<'IN'
mkdir -p port/build
cat > port/build/window.c.new <<'C'
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
void host_window_sizes(int *pw, int *ph, float *tw, float *th)
{
    const char *size = getenv("RR_SIZE");
    *pw = 1280, *ph = 720;
    if (size)
        sscanf(size, "%dx%d", pw, ph);
    *tw = (float)*pw, *th = (float)*ph;
}
C
cmp -s port/build/window.c.new port/build/window.c || cp port/build/window.c.new port/build/window.c
bash port/build-switch.sh --inside linux </dev/null || exit 1
rm -rf /tmp/res && mkdir -p /tmp/res/shaders && ln -s /w/chronotrigger/native/ct/assets/game.dat /tmp/res/ && cp port/gen/shaders/* /tmp/res/shaders/
export PORT_RESDIR=/tmp/res
input=; [ ! -f port/shots/input.txt ] || input="--input port/shots/input.txt"
run() {   # build, folder
  PORT_SAVEDIR=/w/port/$2/save timeout 280 port/build/$1/ct --headless --updates $UPDATES --shots port/$2 $input </dev/null || echo "$1 ended with $?"
}
run linux shots &
if [ -n "$REFERENCE" ]; then
  # which pictures are drawn is chosen as rr_gl.c does it
  cat > port/build/every.c.new <<'C'
#include <stdlib.h>
#include "rr.h"
int vulkan_draw(rr_frame *f);
int vulkan_read(uint32_t *argb, int *w, int *h);
static unsigned long long frame_no;
int rr_draw(rr_frame *f) { frame_no++; return vulkan_draw(f); }
int rr_read(uint32_t *argb, int *w, int *h)
{
    const char *every = getenv("RR_EVERY");
    return frame_no % (unsigned long long)(every ? atoi(every) : 1) ? 0 : vulkan_read(argb, w, h);
}
C
  cmp -s port/build/every.c.new port/build/every.c || cp port/build/every.c.new port/build/every.c
  bash port/build-switch.sh --inside reference </dev/null || exit 1
  python3 - <<'PY'
import re, subprocess
tool = open('nativeshvc/tools/nshvc-shaders').read()
pre, post = (re.search(n + r" = '''(.*?)'''", tool, re.S).group(1) for n in ('PRE', 'POST'))
for name in ('turned', 'movie'):
    open('/tmp/%s.frag' % name, 'w').write(pre + open('chronotrigger/native/ct/shaders/%s.shade' % name).read() + post)
    subprocess.run(['glslangValidator', '-V', '-Inativeshvc/src/engine/shaders', '-o', '/tmp/res/shaders/%s.spv' % name, '/tmp/%s.frag' % name],
                   check=True, stdout=subprocess.DEVNULL)
PY
  rm -rf port/reference; mkdir -p port/reference
  run reference reference
fi
wait
[ -z "$REFERENCE" ] || python3 - <<'PY'
import glob, numpy, os
def read(p):
    a = open(p, 'rb').read().split(b'\n', 3)
    w, h = map(int, a[1].split())
    return numpy.frombuffer(a[3], numpy.uint8).reshape(h, w, 3).astype(int)
names = sorted(os.path.basename(p) for p in glob.glob('port/shots/*.ppm'))
same = 0
for n in names:
    if not os.path.exists('port/reference/' + n):
        print(n, 'has no reference')
        continue
    d = abs(read('port/shots/' + n) - read('port/reference/' + n)).max(axis=2)
    if d.max() <= 2:
        same += 1
    else:
        print('%s: %.3f%% of the dots differ, by %d at most, %.3f%% by more than 16' % (n, (d > 2).mean() * 100, d.max(), (d > 16).mean() * 100))
print('%d of %d pictures are the same as the reference' % (same, len(names)))
PY
for d in shots reference; do
  [ -d port/$d ] || continue
  (cd port/$d; for f in *.ppm; do [ -e "$f" ] || continue; pnmtopng "$f" > "${f%.ppm}.png" 2>/dev/null && rm "$f"; done; echo "$d: $(ls *.png 2>/dev/null | wc -l) pictures")
done
IN
