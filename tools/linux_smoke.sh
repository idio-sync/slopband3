#!/usr/bin/env bash
# Starts a Linux build of band3 as far as its launcher, which needs no game, on
# a machine with no screen, GPU or sound card: Xvfb's X11 display, Mesa's
# software Vulkan (lavapipe) and a PipeWire of its own with a silent output.
# Fails unless band3 draws its window on Vulkan, plays through PipeWire
# (pipewire_audio) and quits when it's told to. The nightly runs it on the zip
# it made (.github/workflows/nightly.yml, `smoke`):
#
#   sudo apt-get install xvfb mesa-vulkan-drivers pipewire wireplumber dbus-daemon
#   tools/linux_smoke.sh <band3's folder> <folder for its log and pictures>
set -u
band3=$(cd "$1" && pwd)
mkdir -p "$2"
out=$(cd "$2" && pwd)

if [ -z "${BAND3_SMOKE_INNER:-}" ]; then
  # a runtime folder, a D-Bus session and a display of its own
  XDG_RUNTIME_DIR=$(mktemp -d) && export XDG_RUNTIME_DIR
  chmod 700 "$XDG_RUNTIME_DIR"
  export BAND3_SMOKE_INNER=1
  exec dbus-run-session -- xvfb-run -a -s "-screen 0 1280x720x24" bash "$0" "$band3" "$out"
fi

failed=0
check() {
  if [ "$2" = 0 ]; then echo "ok    $1"; else echo "FAIL  $1"; failed=1; fi
}

pipewire > "$out/pipewire.log" 2>&1 &
sleep 1
wireplumber > "$out/wireplumber.log" 2>&1 &
sleep 2
pw-cli create-node adapter '{ factory.name=support.null-audio-sink node.name=smoke-sink node.description=Smoke media.class=Audio/Sink object.linger=true audio.position=[FL FR] }' > /dev/null
sleep 1

chmod +x "$band3/band3"
export BAND3_PRESENT_DUMP=$out SDL_VIDEO_DRIVER=x11
unset WAYLAND_DISPLAY
"$band3/band3" --launcher=true --renderer=native --pipewire_audio=true \
  --user_data_root="$out/user" > "$out/band3.txt" 2>&1 &
pid=$!

# the first saved picture is the 300th present; software Vulkan is slow, and
# makes the native renderer's pipelines meanwhile
for _ in $(seq 180); do
  kill -0 $pid 2>/dev/null || break
  compgen -G "$out/present-*.png" > /dev/null && break
  sleep 1
done
kill -0 $pid 2>/dev/null
check "band3 is running (${SECONDS} s in)" $?
pw-link -l > "$out/links.txt" 2>&1
grep -A2 'band3:output' "$out/links.txt" | grep -q 'smoke-sink'
check "PipeWire has band3 playing to the output" $?
kill -TERM $pid 2>/dev/null
for _ in $(seq 20); do kill -0 $pid 2>/dev/null || break; sleep 1; done
if kill -0 $pid 2>/dev/null; then
  check "band3 quits when told to" 1
  kill -KILL $pid
else
  wait $pid
  check "band3 quits when told to (exit code $?)" 0
fi

cat "$band3"/logs/*.log > "$out/band3.log" 2>/dev/null
grep -q 'presenting through SDL_gpu (vulkan' "$out/band3.log"
check "the window is drawn on Vulkan" $?
grep -q "the game's sound plays through PipeWire" "$out/band3.log"
check "the SDK took band3's PipeWire driver" $?
! grep -q 'crash-trace' "$out/band3.log"
check "nothing crashed" $?
python3 - "$out" <<'PY'
import glob, struct, sys, zlib
files = sorted(glob.glob(sys.argv[1] + "/present-*.png"))
if not files:
    sys.exit("no picture was saved")
data, at, idat = open(files[-1], "rb").read(), 8, b""
while at < len(data):
    size, kind = struct.unpack(">I4s", data[at:at + 8])
    if kind == b"IHDR":
        width, height, _, colour = struct.unpack(">IIBB", data[at + 8:at + 18])
    if kind == b"IDAT":
        idat += data[at + 8:at + 8 + size]
    at += size + 12
values = len(set(zlib.decompress(idat)))
print(f"      {files[-1]}: {width}x{height}, {values} different byte values")
# a black or cleared window has a handful
sys.exit(0 if values > 100 else "the picture is blank")
PY
check "the launcher shows" $?

echo "--- band3's log, warnings and what starts"
grep -E ' [WEC] |gpu band3|native present|native view gpu|PipeWire|SDL video' "$out/band3.log" | grep -v 'is now' | cut -c12-230 | head -60
tail -5 "$out/band3.txt"
[ $failed = 0 ] || { echo "--- links"; cat "$out/links.txt"; echo "--- wireplumber"; tail -5 "$out/wireplumber.log"; }
exit $failed
