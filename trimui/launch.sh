#!/bin/sh
# RASTER on the stock TrimUI system (Brick Pro).
# Everything RASTER writes (recordings, settings, logs) stays in this folder.
DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$DIR" || exit 1
export RASTER_PLATFORM=trimui-stock
export LD_LIBRARY_PATH="$DIR/lib:/usr/trimui/lib:/usr/lib:$LD_LIBRARY_PATH"
export HOME="$DIR"
chmod +x ./raster 2>/dev/null
mkdir -p clips recordings
# Keep the logs from last time too: after a crash, that's where the answer is.
for l in raster-log launch-log; do [ -f $l.txt ] && mv -f $l.txt $l-last-time.txt; done


# SKIFF or GRAFT already know this pad's buttons? Borrow them.
for app in SKIFF GRAFT; do
    if [ ! -f "$DIR/pad.cfg" ] && [ -f "$DIR/../$app/pad.cfg" ]; then
        cp "$DIR/../$app/pad.cfg" "$DIR/pad.cfg"
    fi
done

# A note of what this system looks like, for when something needs fixing.
{
    echo "=== RASTER launch $(date)"
    uname -a
    echo "--- graphics"; ls -l /usr/lib/libGLES* /usr/lib/libEGL* /usr/trimui/lib/libGLES* /usr/trimui/lib/libEGL* 2>&1
    echo "--- memory"; grep -E "MemTotal|MemAvailable" /proc/meminfo
    echo "--- video decoder"; ls -l /dev/cedar_dev /dev/video* 2>&1
    echo "--- SDL"; ls -l /usr/lib/libSDL2* /usr/trimui/lib/libSDL2* 2>&1
    echo "--- input"; cat /proc/bus/input/devices 2>/dev/null | grep -E "^N:|^H:"
    echo "--- running"
    for d in /proc/[0-9]*; do
        c=$(tr '\0' ' ' < "$d/cmdline" 2>/dev/null)
        [ -n "$c" ] && echo "${d#/proc/}: $c"
    done
} > launch-log.txt 2>&1

# Full speed while RASTER runs: decoding video needs it. Note what's set now, hold
# the CPU at full speed, and put everything back afterwards, even if RASTER stops
# unexpectedly.
SAVED="$DIR/.cpu-saved"
SYS="${RASTER_SYS:-/sys}"   # (tests point this at a pretend system)
cpu_report() {
    for p in $SYS/devices/system/cpu/cpufreq/policy* $SYS/devices/system/cpu/cpu[0-9]*/cpufreq; do
        [ -f "$p/scaling_governor" ] || continue
        echo "  $p: $(cat $p/scaling_governor) $(cat $p/scaling_min_freq 2>/dev/null)-$(cat $p/scaling_max_freq 2>/dev/null) kHz, now $(cat $p/scaling_cur_freq 2>/dev/null)"
    done
    n=0; off=0
    for s in $SYS/devices/system/cpu/cpu[0-9]*/cpuidle/state[1-9]*/disable; do
        [ -f "$s" ] || continue
        n=$((n + 1)); [ "$(cat $s)" = "1" ] && off=$((off + 1))
    done
    echo "  deep naps: $n states, $off switched off"
}
cpu_fast() {
    # note everything first, then change it: several of these paths are the same setting
    : > "$SAVED"
    for p in $SYS/devices/system/cpu/cpufreq/policy* $SYS/devices/system/cpu/cpu[0-9]*/cpufreq; do
        [ -f "$p/scaling_governor" ] || continue
        echo "gov $p $(cat $p/scaling_governor)" >> "$SAVED"
        echo "min $p $(cat $p/scaling_min_freq)" >> "$SAVED"
    done
    for s in $SYS/devices/system/cpu/cpu[0-9]*/cpuidle/state[1-9]*/disable; do
        [ -f "$s" ] && echo "idle $s $(cat $s)" >> "$SAVED"
    done
    for p in $SYS/devices/system/cpu/cpufreq/policy* $SYS/devices/system/cpu/cpu[0-9]*/cpufreq; do
        [ -f "$p/scaling_governor" ] || continue
        grep -qw performance "$p/scaling_available_governors" 2>/dev/null && echo performance > "$p/scaling_governor" 2>/dev/null
        cat "$p/cpuinfo_max_freq" > "$p/scaling_min_freq" 2>/dev/null
    done
    for s in $SYS/devices/system/cpu/cpu[0-9]*/cpuidle/state[1-9]*/disable; do
        [ -f "$s" ] && echo 1 > "$s" 2>/dev/null
    done
}
cpu_restore() {
    [ -f "$SAVED" ] || return
    while read kind path val; do
        case "$kind" in
            gov) echo "$val" > "$path/scaling_governor" 2>/dev/null ;;
            min) echo "$val" > "$path/scaling_min_freq" 2>/dev/null ;;
            idle) echo "$val" > "$path" 2>/dev/null ;;
        esac
    done < "$SAVED"
    rm -f "$SAVED"
}
cpu_restore   # left over from a run that didn't finish? put it back first
trap 'cpu_restore; sync; exit' INT TERM HUP

{ echo "--- cpu before"; cpu_report; } >> launch-log.txt 2>&1
cpu_fast
{ echo "--- cpu while RASTER runs"; cpu_report; } >> launch-log.txt 2>&1

# The USB camera driver, if this system keeps it as a separate file (usually it's built in).
[ -d /sys/module/uvcvideo ] || modprobe uvcvideo >/dev/null 2>&1

./raster >> launch-log.txt 2>&1
code=$?
# For a camera that doesn't show up: what the system itself says about it, all in one log.
{
    echo "--- the system's side of USB cameras"
    [ -d /sys/module/uvcvideo ] && echo "camera driver: there" || echo "camera driver: NOT there"
    zcat /proc/config.gz 2>/dev/null | grep -E "CONFIG_(USB_VIDEO_CLASS|MEDIA_USB_SUPPORT|VIDEO_V4L2)="
    ls -l /dev/video* 2>&1
    dmesg 2>/dev/null | grep -iE "usb|uvc|otg" | tail -n 60
} >> raster-log.txt 2>&1
{ echo "--- cpu at the end (before putting it back)"; cpu_report; } >> launch-log.txt 2>&1
cpu_restore
{ echo "--- cpu put back"; cpu_report; } >> launch-log.txt 2>&1
echo "=== exit $code" >> launch-log.txt
sync
