# Screen Mirror for the Miyoo Mini Plus (Koriki)
#   make        build mjpgd and kp into app/Mirror
#   make dist   also assemble dist/ with the SD card layout (App/Mirror + .simplemenu)
#   make apk    Android / Fire TV receiver: android/KorikiMirror.apk (needs the Android SDK, see android/build.sh)

TOOLCHAIN ?= /opt/miyoomini-toolchain
CROSS     ?= $(TOOLCHAIN)/bin/arm-linux-gnueabihf-
SYSROOT   ?= $(TOOLCHAIN)/arm-miyoomini-linux-gnueabihf/sysroot
CC        := $(CROSS)gcc
CFLAGS    ?= -O2 -Wall -mcpu=cortex-a7 -mfpu=neon-vfpv4 -ftree-vectorize
PY        ?= python3

APP := app/Mirror

all: $(APP)/mjpgd $(APP)/kp

src/page.h: src/page.html src/gen_page.py
	$(PY) src/gen_page.py $< $@

$(APP)/mjpgd: src/mjpgd.c src/aud.c src/aud.h src/page.h
	$(CC) $(CFLAGS) -o $@ src/mjpgd.c src/aud.c -I$(SYSROOT)/usr/include -L$(SYSROOT)/usr/lib \
		-lmi_venc -lmi_gfx -lmi_sys -lmi_common -ldl -lpthread

$(APP)/kp: src/kp.c src/pat.h src/pat2.h
	$(CC) -O2 -Wall -o $@ src/kp.c

dist: all
	rm -rf dist android/build android/KorikiMirror.apk
	mkdir -p dist/App dist/.simplemenu
	cp -r $(APP) dist/App/
	cp -r simplemenu/apps dist/.simplemenu/

apk:
	android/build.sh

clean:
	rm -f $(APP)/mjpgd $(APP)/kp src/page.h
	rm -rf dist android/build android/KorikiMirror.apk

.PHONY: all dist apk clean
