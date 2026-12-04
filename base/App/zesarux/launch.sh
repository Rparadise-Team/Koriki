#!/bin/sh
# Lanzador de ZEsarUX (ZX Spectrum Next) para Koriki (Miyoo Mini)
# Uso: launch.sh [archivo]   (.nex .tap .tzx .z80 .sna .snx .dsk ... ; sin archivo arranca NextZXOS)
# El lanzador .simplemenu/launchers/zesarux_standalone para audioserver antes (audiofix).
echo $0 $*
cd $(dirname "$0")
mydir=$(pwd)

# CPU: ver LEEME (el Next es pesado: 1600 MHz, el maximo de cpuclock; a 1400 los juegos
# del Next que usan el copper no llegan a 50 fps). cpu.txt permite cambiarla sin tocar este script
CPU=1600
[ -f "$mydir/cpu.txt" ] && CPU=$(cat "$mydir/cpu.txt")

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

    while [ "$attempt" -lt "$max_attempts" ]; do
        screen_resolution=$(cat /tmp/screen_resolution)
        if [ -n "$screen_resolution" ]; then
            break
        fi
        attempt=$((attempt + 1))
        sleep 0.5
    done

    res_x=$(echo "$screen_resolution" | cut -d 'x' -f 1)
    res_y=$(echo "$screen_resolution" | cut -d 'x' -f 2)

    fbset -g "$res_x" "$res_y" "$res_x" "$((res_y * 2))" 32
}

# Pantalla a 640x480 al arrancar, tambien en la Mini v4 / Flip (752x560),
# como openMSX, Gmu y OpenBOR. Al salir, get_screen_resolution restaura la real.
fbset -g 640 480 640 960 32

sv=`cat /proc/sys/vm/swappiness`
echo 10 > /proc/sys/vm/swappiness

/mnt/SDCARD/Koriki/bin/cpuclock $CPU

# Volumen en dos pasadas, como openMSX/Gmu/OpenBOR_PLUS:
#  1) setvolume: mezclador del codec (tinymix)
#  2) set_snd_level: espera a que ZEsarUX abra mi_ao y aplica el volumen al canal
volume=$(getvolume)
setvolume &
set_snd_level "${volume}" &

# Carpeta de juegos para el explorador de ZEsarUX (Smart load)
gamesdir=/mnt/SDCARD/Roms
for d in /mnt/SDCARD/Roms/ZXNEXT /mnt/SDCARD/Roms/ZXS; do
	if [ -d "$d" ]; then gamesdir=$d; break; fi
done

# ZEsarUX guarda su configuracion en $HOME/.zesaruxrc (se reescribe al salir).
# Se crea desde zesaruxrc.koriki la primera vez y cada vez que cambia RCVERSION
# (la anterior queda en .zesaruxrc.old)
RCVERSION=2
export HOME=$mydir/home
mkdir -p "$HOME/quicksave"
if [ ! -f "$HOME/.zesaruxrc" ] || [ "$(cat "$HOME/.rcversion" 2>/dev/null)" != "$RCVERSION" ]; then
	[ -f "$HOME/.zesaruxrc" ] && mv "$HOME/.zesaruxrc" "$HOME/.zesaruxrc.old"
	sed -e "s|@APPDIR@|$mydir|g" -e "s|@GAMESDIR@|$gamesdir|g" "$mydir/zesaruxrc.koriki" > "$HOME/.zesaruxrc"
	echo "$RCVERSION" > "$HOME/.rcversion"
fi
# Una vez: quita --disable-autoframeskip de la configuracion guardada. Con el autoframeskip
# de Koriki, si un frame acaba tarde el siguiente se emula sin dibujarlo (max. 2 seguidos)
# y el juego y el sonido van a velocidad real
if [ "$(cat "$HOME/.fsversion" 2>/dev/null)" != "1" ]; then
	sed -i '/^--disable-autoframeskip/d' "$HOME/.zesaruxrc"
	echo 1 > "$HOME/.fsversion"
fi

# Herramientas propias en bin/ (gunzip, tar, unrar, sox; unrar usa sus librerias de lib/),
# y el SDL2 "Mini" de Koriki/lib (drivers de video "Mini")
export PATH=$mydir/bin:$PATH
export LD_LIBRARY_PATH=/mnt/SDCARD/Koriki/lib:/config/lib:/customer/lib:$LD_LIBRARY_PATH
# Archivos temporales de ZEsarUX (descomprimir .gz .tar .rar, convertir .wav)
export TMPDIR=/tmp

# Diagnostico: ZESARUX_VERBOSE=2 (o 3) en el entorno escribe mas detalle en log.txt
VERB=""
[ -n "$ZESARUX_VERBOSE" ] && VERB="--verbose $ZESARUX_VERBOSE"

# Machine by file type, always on the command line (it overrides the saved one, so
# the machine saved on exit does not matter):
#   no file, .nex .snx -> ZX Spectrum Next (NextZXOS)
#   any other file      -> Spectrum 48K, or 128K if the name says "128" (TOSEC style).
#                          Much lighter than the Next; .z80/.sna/.szx set their own model.
#                          Many old 48K/16K games fail in 128 BASIC, so 48K is the default
#   The Next draws at double resolution (zoom 1); the 128K needs zoom 2 to fill the screen
machine=TBBlue
zoom=1
if [ -n "$1" ]; then
	case "$(echo "${1##*.}" | tr 'A-Z' 'a-z')" in
		nex|snx) machine=TBBlue ;;
		*) machine=48k; zoom=2
		   case "$(basename "$1")" in *128*) machine=128k ;; esac ;;
	esac
fi

if [ -z "$1" ]; then
	SDL_NOMOUSE=1 "$mydir/zesarux" $VERB --machine $machine --zoom $zoom --realvideo > "$HOME/log.txt" 2>&1
else
	SDL_NOMOUSE=1 "$mydir/zesarux" $VERB --machine $machine --zoom $zoom --realvideo "$1" > "$HOME/log.txt" 2>&1
fi
sync

unset LD_LIBRARY_PATH

/mnt/SDCARD/Koriki/bin/cpuclock 1200
echo ondemand > /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor
sync

echo $sv > /proc/sys/vm/swappiness
get_screen_resolution
