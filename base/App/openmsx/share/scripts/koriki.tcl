# Controles de la Miyoo Mini (Koriki) para openMSX 17.0
#
# Teclas que manda cada boton (driver SDL2 "Mini"):
#   Cruceta = UP/DOWN/LEFT/RIGHT   A = SPACE    B = LCTRL
#   X = LSHIFT   Y = LALT          L1 = E       R1 = T
#   L2 = TAB     R2 = BACKSPACE    SELECT = RCTRL
#   START = RETURN                 MENU = ESCAPE
#
# Una tecla con bind_default ya no llega al MSX: solo hace lo que pone aqui.
# Las que no aparecen pasan tal cual al teclado MSX:
#   cruceta = cursores, A = espacio, B = CTRL, X = SHIFT, Y = GRAPH,
#   START = RETURN.
#
# Matriz del teclado MSX usada abajo (fila, bit):
#   F1 = 6 0x20   F2 = 6 0x40   F3 = 6 0x80   F4 = 7 0x01   F5 = 7 0x02
#   ESC = 7 0x04  STOP = 7 0x10  M = 4 0x04   N = 4 0x08

namespace eval koriki {

# Pulsa/suelta una tecla del MSX mientras se mantiene el boton
proc map_key {pckey row mask} {
	bind_default "keyb $pckey"         "keymatrixdown $row $mask"
	bind_default "keyb $pckey,release" "keymatrixup $row $mask"
}

# --- Botones ---
map_key E     6 0x20   ;# L1     -> F1 (pausa en muchos juegos)
map_key T     7 0x02   ;# R1     -> F5
# SELECT no hace nada en el MSX: keymon lo usa como modificador
# (SELECT + cruceta = brillo/volumen) y no queremos que llegue al juego.
# ESC del MSX esta en el teclado en pantalla (L2).
bind_default "keyb RCTRL"         {}
bind_default "keyb RCTRL,release" {}

bind_default "keyb ESCAPE" main_menu_toggle     ;# MENU -> menu de openMSX
bind_default "keyb TAB"    toggle_osd_keyboard  ;# L2   -> teclado en pantalla

# R2 mantenido -> avance rapido
bind_default "keyb BACKSPACE"         "set throttle off"
bind_default "keyb BACKSPACE,release" "set throttle on"

# --- Joystick en el puerto A (ademas de las teclas) ---
# Cruceta = direcciones, A = disparo 1, B = disparo 2
proc plug_joystick {} {
	catch {
		set ::keyjoystick1.up    UP
		set ::keyjoystick1.down  DOWN
		set ::keyjoystick1.left  LEFT
		set ::keyjoystick1.right RIGHT
		set ::keyjoystick1.triga SPACE
		set ::keyjoystick1.trigb LCTRL
	}
	catch {plug joyporta keyjoystick1}
	# Volver a conectarlo si se cambia de maquina desde el menu
	after machine_switch ::koriki::plug_joystick
}
after realtime 0 ::koriki::plug_joystick

# --- BIOS en /mnt/SDCARD/BIOS ---
# share/settings.xml ya la trae; esto la anade si el settings.xml del usuario
# es anterior (se aplica a partir del siguiente arranque).
proc ensure_bios_pool {} {
	set bios /mnt/SDCARD/BIOS
	if {![file isdirectory $bios]} return
	foreach pool $::__filepool {
		if {[dict get $pool -path] eq $bios} return
	}
	filepool add -path $bios -types system_rom
}
ensure_bios_pool

# --- Pantalla estirada (horizontal_stretch 256) ---
# share/settings.xml ya la trae; si el settings.xml del usuario es anterior,
# se pone una sola vez. La marca en OPENMSX_HOME hace que despues se respete
# lo que se elija en el menu Video.
proc ensure_stretch {} {
	if {![info exists ::env(OPENMSX_HOME)]} return
	set mark [file join $::env(OPENMSX_HOME) koriki_stretch_256]
	if {[file exists $mark]} return
	catch {set ::horizontal_stretch 256}
	catch {close [open $mark w]}
}
ensure_stretch

# --- Registro de FPS (diagnostico) ---
# Se activa con OPENMSX_FPS_LOG=<archivo> en launch.sh. Cada 2 s anota los
# frames dibujados por segundo y si el MSX va a 50 o 60 Hz.
# speed = segundos de MSX emulados por segundo real (100% = tiempo real).
variable last_emu ""
variable last_ms ""
proc fps_log {} {
	variable last_emu
	variable last_ms
	catch {
		set hz "?"
		catch {set hz [expr {([vdpreg 9] & 2) ? 50 : 60}]}
		set speed "?"
		set emu [machine_info time]
		set ms [clock milliseconds]
		if {$last_emu ne "" && $ms > $last_ms} {
			set speed [format %.0f%% [expr {100.0 * ($emu - $last_emu) * 1000.0 / ($ms - $last_ms)}]]
		}
		set last_emu $emu
		set last_ms $ms
		set f [open $::env(OPENMSX_FPS_LOG) a]
		# 'clock format' necesita la libreria de scripts de Tcl (no incluida)
		puts $f "t=[expr {[clock seconds] - $::koriki::t0}]s fps=[format %.1f [openmsx_info fps]] speed=$speed msx=${hz}Hz scale=$::scale_factor"
		close $f
	}
	after realtime 2 ::koriki::fps_log
}
variable t0 [clock seconds]

# --- Pruebas de rendimiento ---
# OPENMSX_TEST en launch.sh: comandos que se ejecutan al arrancar, p. ej.
#   export OPENMSX_TEST="set mute on"
if {[info exists ::env(OPENMSX_TEST)]} {
	after realtime 1 {catch {uplevel #0 $::env(OPENMSX_TEST)}}
}
if {[info exists ::env(OPENMSX_FPS_LOG)]} {
	after realtime 2 ::koriki::fps_log
}

} ;# namespace eval koriki
