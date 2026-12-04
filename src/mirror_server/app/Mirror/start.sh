#!/bin/sh
# Miyoo Mini Plus screen mirror test. Usage: start.sh [port] [fps] [quality]
D=$(dirname "$0")
. /mnt/SDCARD/Koriki/etc/profile >/dev/null 2>&1
killall mjpgd 2>/dev/null
# The encoder fix lives in RAM and must be applied once per boot, before first use.
if [ ! -f /tmp/venc_fix3_done ]; then
    cp "$D/kp" /tmp/kp && chmod +x /tmp/kp
    if /tmp/kp patch > /tmp/kp.log 2>&1; then
        touch /tmp/venc_fix3_done
    else
        echo "encoder fix failed, not starting (see /tmp/kp.log)"; exit 1
    fi
fi
# the previous instance may still be exiting (mjpgd itself waits for it before
# touching the encoder); unlink first so the copy never hits "text file busy"
rm -f /tmp/mjpgd
cp "$D/mjpgd" /tmp/mjpgd && chmod +x /tmp/mjpgd
/tmp/mjpgd ${1:-8080} ${2:-30} ${3:-60} ${4:-1} ${5:-1} ${6:-1} > /tmp/mjpgd.log 2>&1 &
# RetroArch keeps the game clock at 1200 MHz or more while this exists
touch /tmp/mirror
sleep 1
IP=$(ifconfig wlan0 | sed -n 's/.*inet addr:\([0-9.]*\).*/\1/p')
echo "open http://$IP:${1:-8080}/"
