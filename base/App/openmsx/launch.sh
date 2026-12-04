#!/bin/sh
# Lanzador de openMSX 17.0 para Koriki (Miyoo Mini)
# Uso: launch.sh [rom|disco|cinta]
echo $0 $*
cd $(dirname "$0")
mydir=$(pwd)
echo performance > /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor
sync

setvolume () {
  vol=$(/customer/app/jsonval vol)
  volume=$((($vol*3)+40))
  /customer/app/tinymix set 6 $volume
}

getvolume() {
  vol=$(/customer/app/jsonval vol)
  volume=$((($vol*3)-60))
  echo $volume
}

set_snd_level() {
    local target_vol="$1"
    local current_vol
    local start_time
    local elapsed_time

    start_time=$(date +%s)
    while [ ! -e /proc/mi_modules/mi_ao/mi_ao0 ]; do
        sleep 0.2
        elapsed_time=$(( $(date +%s) - start_time ))
        if [ "$elapsed_time" -ge 30 ]; then
            echo "Timed out waiting for /proc/mi_modules/mi_ao/mi_ao0"
            return 1
        fi
    done

    start_time=$(date +%s)
    while true; do
        echo "set_ao_volume 0 ${target_vol}" > /proc/mi_modules/mi_ao/mi_ao0
        echo "set_ao_volume 1 ${target_vol}" > /proc/mi_modules/mi_ao/mi_ao0
        current_vol=$(getvolume)

        if [ "$current_vol" = "$target_vol" ]; then
            echo "Volume set to ${current_vol}dB"
            return 0
        fi

        elapsed_time=$(( $(date +%s) - start_time ))
        if [ "$elapsed_time" -ge 30 ]; then
            echo "Timed out trying to set volume"
            return 1
        fi

        sleep 0.2
    done
}

get_screen_resolution() {
    max_attempts=10
    attempt=0

    echo "get_screen_resolution: start"
    while [ "$attempt" -lt "$max_attempts" ]; do
        screen_resolution=$(cat /tmp/screen_resolution)
        if [ -n "$screen_resolution" ]; then
            echo "get_screen_resolution: success, resolution: $screen_resolution"
            break
        fi
        echo "get_screen_resolution: attempt $attempt failed"
        attempt=$((attempt + 1))
        sleep 0.5
    done

    res_x=$(echo "$screen_resolution" | cut -d 'x' -f 1)
    res_y=$(echo "$screen_resolution" | cut -d 'x' -f 2)

    echo "change resolution to $res_x x $res_y"

    fbset -g "$res_x" "$res_y" "$res_x" "$((res_y * 2))" 32
}

# Pantalla a 640x480 al arrancar, tambien en la Mini v4 / Flip (752x560),
# como Gmu y OpenBOR. Al salir, get_screen_resolution restaura la real.
fbset -g 640 480 640 960 32

sv=`cat /proc/sys/vm/swappiness`

# 60 by default
echo 10 > /proc/sys/vm/swappiness

/mnt/SDCARD/Koriki/bin/cpuclock 1400

# Volumen en dos pasadas, como Gmu/OpenBOR_PLUS:
#  1) setvolume: mezclador del codec (tinymix)
#  2) set_snd_level: espera a que openMSX abra mi_ao y aplica el volumen al canal
volume=$(getvolume)
setvolume &
set_snd_level "${volume}" &

# El explorador de ROMs del menu de openMSX empieza en $HOME
if [ -d /mnt/SDCARD/Roms/MSX ]; then
	export HOME=/mnt/SDCARD/Roms/MSX
else
	export HOME=$mydir
fi
# openMSX guarda su configuracion y partidas en ./home
export OPENMSX_HOME=$mydir/home
export OPENMSX_SYSTEM_DATA=$mydir/share
mkdir -p "$OPENMSX_HOME"

# SDL2 "Mini" de Koriki/lib (steward-fu): drivers de video/render "Mini" y
# "Miyoo Mini", los que se eligen por defecto. ./lib solo lleva libtheoradec.
export LD_LIBRARY_PATH=./lib:$LD_LIBRARY_PATH

# Diagnostico: descomentar para anotar los FPS cada 2 s en fps.txt
#export OPENMSX_FPS_LOG=$mydir/fps.txt
# Pruebas de rendimiento: comandos de openMSX al arrancar (ver LEEME)
#export OPENMSX_TEST="set mute on"

# Maquina segun el tipo de juego (BIOS en ./share/systemroms; si falta, /mnt/SDCARD/BIOS):
#   cartuchos (.rom .mx1 .mx2 .ri) -> C-BIOS MSX2+ (no necesita BIOS)
#   discos y cintas                -> Philips NMS 8250 (MSX2.ROM, MSX2EXT.ROM, PHILIPSDISK.rom)
#   ColecoVision (.col)            -> ColecoVision (coleco.rom)
# Los .7z los extrae antes el lanzador .simplemenu/launchers/openmsx_standalone
MACHINE_DISK=Philips_NMS_8250
MACHINE_COLECO=ColecoVision

# Tipo de juego por la extension (en .zip/.gz, por el archivo de dentro)
media_type() {
	name=$(echo "$1" | tr 'A-Z' 'a-z')
	case "$name" in
		*.zip) name=$(unzip -l "$1" 2>/dev/null | tr 'A-Z' 'a-z') ;;
		*.gz)  name=${name%.gz} ;;
	esac
	case "$name" in
		*.dsk*|*.di1*|*.di2*|*.dmk*|*.xsa*) echo disk ;;
		*.cas*|*.wav*) echo tape ;;
		*.col*) echo coleco ;;
		*) echo rom ;;
	esac
}

if [ -z "$1" ]; then
	SDL_NOMOUSE=1 ./openmsx > log.txt 2>&1
else
	case $(media_type "$1") in
		disk)   SDL_NOMOUSE=1 ./openmsx -machine $MACHINE_DISK -diska "$1" > log.txt 2>&1 ;;
		tape)   SDL_NOMOUSE=1 ./openmsx -machine $MACHINE_DISK -cassetteplayer "$1" > log.txt 2>&1 ;;
		coleco) SDL_NOMOUSE=1 ./openmsx -machine $MACHINE_COLECO -carta "$1" > log.txt 2>&1 ;;
		*)      SDL_NOMOUSE=1 ./openmsx "$1" > log.txt 2>&1 ;;
	esac
fi
sync

unset LD_LIBRARY_PATH

/mnt/SDCARD/Koriki/bin/cpuclock 1200
echo ondemand > /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor
sync

echo $sv > /proc/sys/vm/swappiness
get_screen_resolution
