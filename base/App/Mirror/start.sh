#!/bin/sh
# Miyoo Mini Plus screen mirror test. Usage: start.sh [port] [fps] [quality]
D=$(dirname "$0")
. /mnt/SDCARD/Koriki/etc/profile >/dev/null 2>&1
killall mjpgd 2>/dev/null
rm -f /tmp/mirror
# The encoder fix lives in RAM and must be applied once per boot, before first use.
if [ ! -f /tmp/venc_fix3_done ]; then
    if cp "$D/kp" /tmp/kp && chmod +x /tmp/kp && /tmp/kp patch > /tmp/kp.log 2>&1; then
        touch /tmp/venc_fix3_done
    else
        echo "encoder fix failed, not starting (see /tmp/kp.log)"; exit 1
    fi
fi
# the previous instance may still be exiting (mjpgd itself waits for it before
# touching the encoder); unlink first so the copy never hits "text file busy"
rm -f /tmp/mjpgd
if ! cp "$D/mjpgd" /tmp/mjpgd || ! chmod +x /tmp/mjpgd; then
    echo "could not prepare mjpgd"; exit 1
fi
port=${1:-8080}
/tmp/mjpgd "$port" "${2:-30}" "${3:-60}" "${4:-1}" "${5:-1}" "${6:-1}" > /tmp/mjpgd.log 2>&1 &
pid=$!
# The fresh log proves this instance bound the port and opened the encoder.
# Also require an HTTP response before publishing the clock marker.
if ! timeout -t 10 sh -c '
    while kill -0 "$1" 2>/dev/null; do
        if grep -q "^listening on port $2\$" /tmp/mjpgd.log &&
           grep -q "^capture " /tmp/mjpgd.log &&
           wget -Y off -q -T 1 -O - "http://127.0.0.1:$2/stats" | grep -q "^size [1-9]"; then
            kill -0 "$1" 2>/dev/null
            exit $?
        fi
        sleep 1
    done
    exit 1
' sh "$pid" "$port" || ! touch /tmp/mirror; then
    rm -f /tmp/mirror
    if kill -TERM "$pid" 2>/dev/null; then
        # Let mjpgd stop and destroy the VENC channel before forcing exit.
        for second in 1 2 3 4 5; do
            kill -0 "$pid" 2>/dev/null || break
            sleep 1
        done
        if kill -KILL "$pid" 2>/dev/null; then
            echo "mjpgd forced to stop; check encoder"
        fi
    fi
    echo "mjpgd startup failed (see /tmp/mjpgd.log)"
    exit 1
fi
IP=$(ifconfig wlan0 | sed -n 's/.*inet addr:\([0-9.]*\).*/\1/p')
echo "open http://$IP:$port/"
