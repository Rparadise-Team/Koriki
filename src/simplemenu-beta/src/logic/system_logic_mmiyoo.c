#include <fcntl.h>
#include <limits.h>
#include <linux/soundcard.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <stdint.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#include <linux/vt.h>
#include <linux/kd.h>
#include <dirent.h>
#include <sys/socket.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <mi_ao.h>
#include <mi_sys.h>
#include <mi_common.h>
#include <mi_disp.h>
#include <SDL/SDL.h>
#include <SDL/SDL_sound.h>
#include <SDL/SDL_mixer.h>
#include "../headers/logic.h"
#include "../headers/system_logic.h"
#include "../headers/globals.h"
#include "../headers/utils.h"
#include "../headers/cJSON.h"

// Set Volume (Raw)
#define MI_AO_SETVOLUME 0x4008690b
#define MI_AO_GETVOLUME 0xc008690c
#define MI_AO_SETMUTE 0x4008690d


volatile uint32_t *memregs;
int32_t memdev = 0;
int oldCPU;
static int MMplus;
static int firstLaunch = 1;
static int percBat = 0;
static int is_charging;

//typedef struct {
//    int channel_value;
//    int adc_value;
//} SAR_ADC_CONFIG_READ;
 
//#define SARADC_IOC_MAGIC 'a'
//#define IOCTL_SAR_INIT _IO(SARADC_IOC_MAGIC, 0)
//#define IOCTL_SAR_SET_CHANNEL_READ_VALUE _IO(SARADC_IOC_MAGIC, 1)

//static SAR_ADC_CONFIG_READ  adcCfg = {0,0};
//static int sar_fd = 0;

//static void initADC(void) {
//    sar_fd = open("/dev/sar", O_WRONLY);
//    ioctl(sar_fd, IOCTL_SAR_INIT, NULL);
//}

int readChargerConnected(void);

/* Charger state. Before, on Plus/Flip it ran axp_test with popen on every
   battery read: once all the game lists are in memory (search index) the fork
   can fail, popen returns NULL and fgets(NULL) crashed SimpleMenu. Now the same
   AXP register is read over I2C (V1/V4: GPIO59), no process; on a failed read
   the last state is kept. */
void checkCharging(void) {
  MMplus = access("/customer/app/axp_test", F_OK);
  int c = readChargerConnected();
  if (c >= 0)
    is_charging = c;
}

int readBattFile(void);

static int checkADC(void) {
	int old_is_charging = is_charging;
	int percBatTemp = 0;
	
    checkCharging();
	
	//MMplus = access("/customer/app/axp_test", F_OK); //read battery from batmon

    
    if (is_charging == 0) {
      /* if (MMplus == 0) {
             char *cmd = "cd /customer/app/ ; ./axp_test";
             int axp_response_size = 100;
             char buf[axp_response_size];

             FILE *fp;
             fp = popen(cmd, "r");
             if (fgets(buf, axp_response_size, fp) != NULL) {
                sscanf(buf,  "{\"battery\":%d, \"voltage\":%*d, \"charging\":%*d}", &percBatTemp);
             }
             pclose(fp);
        } else {
            ioctl(sar_fd, IOCTL_SAR_SET_CHANNEL_READ_VALUE, &adcCfg);
            if (adcCfg.adc_value >= 528) {
                percBatTemp = adcCfg.adc_value - 478;
            }
            else if ((adcCfg.adc_value >= 512) && (adcCfg.adc_value < 528)) {
                percBatTemp = (int)(adcCfg.adc_value * 2.125 - 1068);
            }
            else if ((adcCfg.adc_value >= 480) && (adcCfg.adc_value < 512)) {
                percBatTemp = (int)(adcCfg.adc_value * 0.51613 - 243.742);
            }  */
        // batmon's shared value; if it can not be read, keep the shown one
        // (before, a failed read was taken as 0 %)
        percBatTemp = readBattFile();
        if (percBatTemp < 0)
            return (firstLaunch == 1) ? 0 : percBat;

        if ((firstLaunch == 1) || (old_is_charging == 1)) {
            // Calibration needed at first launch or when the
            // user just unplugged his charger
            firstLaunch = 0;
            percBat = percBatTemp;
        } else {
            if (percBat > percBatTemp) {
                percBat--;
            } else if (percBat < percBatTemp) {
                percBat++;
            }
        }
        
        if (percBat < 0) {
            percBat = 0;
		} else if (percBat > 100) {
            percBat = 100;
		}
        
    } else {
        // The handheld is currently charging
		firstLaunch = 1;
        percBat = 500;
    }  
    
    return percBat;
}

void to_string(char str[], int num) {
    int i, rem, len = 0, n;

    n = num;
    while (n != 0) {
        len++;
        n /= 10;
    }
    for (i = 0; i < len; i++) {
        rem = num % 10;
        num = num / 10;
        str[len - (i + 1)] = rem + '0';
    }
    str[len] = '\0';
}

void setCPU(uint32_t mhz) {
    currentCPU = mhz;
}

static char *load_file(const char *path) {
    FILE *file = fopen(path, "rb");
    if (file == NULL)
        return NULL;

    char *body = NULL;
    if (fseek(file, 0, SEEK_END) == 0) {
        long length = ftell(file);
        if (length >= 0 && fseek(file, 0, SEEK_SET) == 0) {
            body = malloc((size_t)length + 1);
            if (body != NULL) {
                if (fread(body, 1, (size_t)length, file) != (size_t)length ||
                    fgetc(file) != EOF || ferror(file) ||
                    memchr(body, '\0', (size_t)length) != NULL) {
                    free(body);
                    body = NULL;
                } else {
                    body[length] = '\0';
                }
            }
        }
    }
    fclose(file);
    return body;
}

static const char *getSettingsFile(void) {
    const char *settings_file = getenv("SETTINGS_FILE");
	if (settings_file == NULL) {
		FILE* pipe = popen("dmesg | fgrep '[FSP] Flash is detected (0x1100, 0x68, 0x40, 0x18) ver1.1'", "r");
		if (!pipe) {
			FILE* configv4 = fopen("/appconfigs/system.json.old", "r");
			if (!configv4) {
				settings_file = "/appconfigs/system.json";
			} else {
				settings_file = "/mnt/SDCARD/system.json";
			}
			
			if (configv4) fclose(configv4);
			
		} else {
			char buffer[64];
			int flash_detected = 0;
			
			while (fgets(buffer, sizeof(buffer), pipe) != NULL) {
				if (strstr(buffer, "[FSP] Flash is detected (0x1100, 0x68, 0x40, 0x18) ver1.1") != NULL) {
					flash_detected = 1;
					break;
				}
			}
			
			pclose(pipe);
			
			if (flash_detected) {
				settings_file = "/mnt/SDCARD/system.json";
			} else {
				settings_file = "/appconfigs/system.json";
			}
		}
	}
    return settings_file;
}

static cJSON *readSystemSettings(const char *path) {
    char *body = load_file(path);
    if (body == NULL)
        return NULL;

    cJSON *settings = cJSON_ParseWithOpts(body, NULL, 1);
    free(body);
    if (!cJSON_IsObject(settings)) {
        cJSON_Delete(settings);
        return NULL;
    }
    return settings;
}

int getCurrentSystemValue(const char *key) {
    cJSON *settings = readSystemSettings(getSettingsFile());
    cJSON *item = cJSON_GetObjectItem(settings, key);
    int value = cJSON_IsNumber(item) ? item->valueint : 0;
    cJSON_Delete(settings);
    return value;
}

void setSystemValue(const char *key, int value) {
    const char *path = getSettingsFile();
    cJSON *settings = readSystemSettings(path);
    cJSON *item = cJSON_GetObjectItem(settings, key);
    if (!cJSON_IsNumber(item)) {
        cJSON_Delete(settings);
        return;
    }

    cJSON_SetNumberValue(item, value);
    char *body = cJSON_Print(settings);
    cJSON_Delete(settings);
    if (body == NULL)
        return;

    /* Keymon uses its own .tmp file next to the same settings file. */
    char temporary[PATH_MAX];
    int length = snprintf(temporary, sizeof(temporary), "%s.simplemenu.tmp", path);
    if (length >= 0 && (size_t)length < sizeof(temporary)) {
        FILE *file = fopen(temporary, "w");
        if (file != NULL) {
            int written = fputs(body, file) != EOF &&
                          fflush(file) == 0 && fsync(fileno(file)) == 0;
            int closed = fclose(file);
            if (!written || closed != 0 || rename(temporary, path) != 0)
                unlink(temporary);
        }
    }
    free(body);
}

void saveConfiguration1() {
    FILE *configFile = fopen("/mnt/SDCARD/.simplemenu/bootscreen.sav", "w");
    if (configFile != NULL) {
        fprintf(configFile, "Loading screen: %s\n", loadingScreenEnabled ? "yes" : "no");
        fclose(configFile);
    }
}

void loadConfiguration1() {
    FILE *configFile = fopen("/mnt/SDCARD/.simplemenu/bootscreen.sav", "r");
    if (configFile != NULL) {
        char option[20];
        fscanf(configFile, "Loading screen: %s", option);
        if (strcmp(option, "yes") == 0) {
            loadingScreenEnabled = 1;
        } else {
            loadingScreenEnabled = 0;
        }
        fclose(configFile);
    } else {
        loadingScreenEnabled = 1;
	}
}

void saveConfiguration2() {
    FILE *configFile = fopen("/mnt/SDCARD/.simplemenu/music.sav", "w");
    if (configFile != NULL) {
        fprintf(configFile, "Music in menu: %s\n", musicEnabled ? "yes" : "no");
        fclose(configFile);
    }
}

void loadConfiguration2() {
    FILE *configFile = fopen("/mnt/SDCARD/.simplemenu/music.sav", "r");
    if (configFile != NULL) {
        char option[20];
        fscanf(configFile, "Music in menu: %s", option);
        if (strcmp(option, "yes") == 0) {
            musicEnabled = 1;
        } else {
            musicEnabled = 0;
        }
        fclose(configFile);
    } else {
        musicEnabled = 1;
	}
}

void saveConfiguration3(int level) {
	int Blue, Green, Red;
    FILE *configFile = fopen("/mnt/SDCARD/.simplemenu/gamma.sav", "w");
    if (configFile != NULL) {
        fprintf(configFile, "%d\n", level);
        fclose(configFile);
    }
	
	switch (level) {
        case -5:
            Blue = 140;
            Green = 105;
            Red = 70;
            break;
        case -4:
            Blue = 140;
            Green = 110;
            Red = 80;
            break;
        case -3:
            Blue = 140;
            Green = 115;
            Red = 90;
            break;
        case -2:
            Blue = 140;
            Green = 120;
            Red = 100;
            break;
        case -1:
            Blue = 140;
            Green = 125;
            Red = 110;
            break;
        case 0:
            Blue = 128;
            Green = 128;
            Red = 128;
            break;
        case 1:
            Blue = 110;
            Green = 125;
            Red = 140;
            break;
        case 2:
            Blue = 100;
            Green = 120;
            Red = 140;
            break;
        case 3:
            Blue = 90;
            Green = 115;
            Red = 140;
            break;
        case 4:
            Blue = 80;
            Green = 110;
            Red = 140;
            break;
        case 5:
            Blue = 70;
            Green = 105;
            Red = 140;
            break;
        default:
            // Handle invalid level
            Blue = 128;
            Green = 128;
            Red = 128;
    }
    
    Gamma(Blue, Green, Red);

}

int loadConfiguration3() {
    int Blue, Green, Red, level;
    FILE *configFile = fopen("/mnt/SDCARD/.simplemenu/gamma.sav", "r");
    if (configFile != NULL) {
        fscanf(configFile, "%d", &level);
        fclose(configFile);
    } else {
        // Default level if configuration file doesn't exist
        level = 0;
    }

	switch (level) {
        case -5:
            Blue = 140;
            Green = 105;
            Red = 70;
            break;
        case -4:
            Blue = 140;
            Green = 110;
            Red = 80;
            break;
        case -3:
            Blue = 140;
            Green = 115;
            Red = 90;
            break;
        case -2:
            Blue = 140;
            Green = 120;
            Red = 100;
            break;
        case -1:
            Blue = 140;
            Green = 125;
            Red = 110;
            break;
        case 0:
            Blue = 128;
            Green = 128;
            Red = 128;
            break;
        case 1:
            Blue = 110;
            Green = 125;
            Red = 140;
            break;
        case 2:
            Blue = 100;
            Green = 120;
            Red = 140;
            break;
        case 3:
            Blue = 90;
            Green = 115;
            Red = 140;
            break;
        case 4:
            Blue = 80;
            Green = 110;
            Red = 140;
            break;
        case 5:
            Blue = 70;
            Green = 105;
            Red = 140;
            break;
        default:
            // Handle invalid level
            Blue = 128;
            Green = 128;
            Red = 128;
    }
    
    Gamma(Blue, Green, Red);
	
	return level;
}

void saveConfiguration4() {
    FILE *configFile = fopen("/mnt/SDCARD/.simplemenu/wifi.sav", "w");
    if (configFile != NULL) {
        fprintf(configFile, "wifi: %s\n", wifiEnabled ? "on" : "off");
        fclose(configFile);
    }
}

void loadConfiguration4() {
    FILE *configFile = fopen("/mnt/SDCARD/.simplemenu/wifi.sav", "r");
    if (configFile != NULL) {
        char option[20];
        fscanf(configFile, "wifi: %s", option);
        if (strcmp(option, "on") == 0) {
            wifiEnabled = 1;
        } else {
            wifiEnabled = 0;
        }
        fclose(configFile);
    } else {
        wifiEnabled = 0;
	}
}

void saveConfiguration5(int tapeValue) {
    FILE *configFile = fopen("/mnt/SDCARD/.simplemenu/tape.sav", "w");
    if (configFile != NULL) {
        fprintf(configFile, "%d\n", tapeValue);
        fclose(configFile);
    }
}

int loadConfiguration5() {
    FILE *configFile = fopen("/mnt/SDCARD/.simplemenu/tape.sav", "r");
	if (configFile != NULL) {
        fscanf(configFile, "%d", &tapeValue);
        fclose(configFile);
    } else {
        tapeValue = 0;
    }
	
    return tapeValue;
}

void turnScreenOnOrOff(int state) {
    const char *path1 = "/proc/mi_modules/fb/mi_fb0";
	const char *path2 = "/sys/class/pwm/pwmchip0/pwm0/enable";
    const char *blank = state ? "GUI_SHOW 0 off" : "GUI_SHOW 0 on";
	const char *power = state ? "0" : "1";
    int fd1 = open(path1, O_RDWR);
    int ret1 = write(fd1, blank, strlen(blank));
	int fd2 = open(path2, O_RDWR);
    int ret2 = write(fd2, power, strlen(power));
	
    if (ret1==-1) {
        generateError("FATAL ERROR", 1);
    }
    close(fd1);
	
    if (ret2==-1) {
        generateError("FATAL ERROR", 1);
    }
    close(fd2);
}

void clearTimer() {
    if (timeoutTimer != NULL) {
        SDL_RemoveTimer(timeoutTimer);
    }
    timeoutTimer = NULL;
}

uint32_t suspend() {
    if (timeoutValue!=0) {
        clearTimer();
        //oldCPU=currentCPU;
        turnScreenOnOrOff(1);
        isSuspended=1;
    }
    return 0;
};

void resetScreenOffTimer() {
    if (isSuspended) {
        turnScreenOnOrOff(0);
        //currentCPU=oldCPU;
        isSuspended=0;
    }
    clearTimer();
    timeoutTimer=SDL_AddTimer(timeoutValue * 1e3, suspend, NULL);
}

/* Close every descriptor except stdin/stdout/stderr. SimpleMenu exec()s the
   game launcher and comes back by exec too, so descriptors without
   close-on-exec (/dev/mi_sys, /dev/mi_gfx, /dev/mi_ao opened by SDL and the MI
   libs) were inherited by RetroArch and added up on every game (measured on
   Plus: two of each after one game). */
void closeInheritedFds(void) {
	DIR *d = opendir("/proc/self/fd");
	if (d == NULL)
		return;
	int dfd = dirfd(d), fds[256], n = 0;
	struct dirent *e;
	while ((e = readdir(d)) != NULL && n < 256) {
		int fd = atoi(e->d_name);
		if (fd > 2 && fd != dfd)
			fds[n++] = fd;
	}
	closedir(d);
	for (int i = 0; i < n; i++)
		close(fds[i]);
}

/* SDL 1.2 fbcon locks VT switching and puts its VT in graphics mode with a
   medium-raw keyboard; SDL_Quit undoes it. A SimpleMenu that died without it
   (crash, kill -9) leaves that state and the next one hangs waiting for its VT
   (black screen) or, if a signal wakes it, gets no buttons. Measured on Plus:
   tty1/tty2 left in KD_GRAPHICS + K_MEDIUMRAW. Restore what SDL_Quit would
   (switch unlocked, text mode, unicode keyboard like the other VTs) before SDL
   starts; on a clean start there is nothing to change. */
void resetVirtualTerminals(void) {
	char path[16];
	int mode;
	for (int n = 1; n <= 8; n++) {
		snprintf(path, sizeof(path), "/dev/tty%d", n);
		int fd = open(path, O_RDWR | O_NOCTTY);
		if (fd < 0)
			continue;
		if (n == 1)
			ioctl(fd, VT_UNLOCKSWITCH, 1);
		if (ioctl(fd, KDGETMODE, &mode) == 0 && mode == KD_GRAPHICS) {
			ioctl(fd, KDSETMODE, KD_TEXT);
			ioctl(fd, KDSKBMODE, K_UNICODE);
		}
		close(fd);
	}
}

void initSuspendTimer() {
    /* a previous instance may have died with the screen off (suspend()):
       isSuspended starts at 0, so make the screen really be on */
    turnScreenOnOrOff(0);
    timeoutTimer=SDL_AddTimer(timeoutValue * 1e3, suspend, NULL);
    isSuspended=0;
    logMessage("INFO","initSuspendTimer","Suspend timer initialized");
}

// Increments between -60 and 9 or 40 and 109
int setVolumeRaw(int volume, int add, int tiny) {
	int fix;
    int recent_volume = 0;
	int set = 0;
    
    int fd = open("/dev/mi_ao", O_RDWR);
	
	fix = getCurrentSystemValue("audiofix");
	
	if (fix == 1) {
        if (fd >= 0) {
            int buf2[] = {0, 0};
            uint64_t buf1[] = {sizeof(buf2), (uintptr_t)buf2};
            ioctl(fd, MI_AO_GETVOLUME, buf1);
            recent_volume = buf2[1];
            if (add) {
                buf2[1] += add;
                if (buf2[1] > 9) buf2[1] = 9;
                else if (buf2[1] < -60) buf2[1] = -60;
            } else buf2[1] = volume;
            if (buf2[1] != recent_volume) ioctl(fd, MI_AO_SETVOLUME, buf1);
            close(fd);
            }
	} else if (fix == 0) {
		set = tiny+add; //tinymix work in 100-40 // 0-(-60)
        if (set >= 109) set = 109;
        else if (set <= 40) set = 40;
		char command[100];
		sprintf(command, "tinymix set 6 %d", set);
		system(command);
        if (fd >= 0) {
            int buf2[] = {0, 0};
            uint64_t buf1[] = {sizeof(buf2), (uintptr_t)buf2};
            ioctl(fd, MI_AO_GETVOLUME, buf1);
            recent_volume = buf2[1];
            if (add) {
                buf2[1] += add;
                if (buf2[1] > 9) buf2[1] = 9;
                else if (buf2[1] < -60) buf2[1] = -60;
            } else buf2[1] = volume;
            if (buf2[1] != recent_volume) ioctl(fd, MI_AO_SETVOLUME, buf1);
            close(fd);
            }
	}
  
  return recent_volume;
}

// Read volume from system config and set this automatic
int getCurrentVolume() {
	int sysvolume = getCurrentSystemValue("vol");
	int fix = getCurrentSystemValue("audiofix");
	int mute = getCurrentSystemValue("mute");
	int volume = (sysvolume * 3) - 60;
	int tiny = (sysvolume * 3) + 40;

	if (mute == 0 && fix == 0) {
		char command[100];
		sprintf(command, "tinymix set 6 %d", tiny);
		system(command);
	}

	/* one open/close: before, fv was used after close (the unmute ioctl for
	   vol >= 1 never ran) and closed twice, which could close another fd */
	int fv = open("/dev/mi_ao", O_RDWR);
	if (fv >= 0) {
		int buf2[] = {0, 0};
		uint64_t buf1[] = {sizeof(buf2), (uintptr_t)buf2};
		if (mute == 0 && (fix == 0 || fix == 1)) {
			ioctl(fv, MI_AO_GETVOLUME, buf1);
			buf2[1] = volume;
			ioctl(fv, MI_AO_SETVOLUME, buf1);
		} else if (mute == 1) {
			buf2[1] = 1;
			ioctl(fv, MI_AO_SETMUTE, buf1);
		}
		close(fv);
	}

	return sysvolume;
}

// Increments between 0 and 23 or 40 and 109
int setVolume(int volume, int add) {
    int recent_volume = 0;
	int tinyvol = 0;
    int rawVolumeValue = 0;
    int rawAdd = 0;
	
    rawVolumeValue = (volume * 3) - 60;
	tinyvol = (volume * 3) + 40;
    rawAdd = (add * 3);
    
    recent_volume = setVolumeRaw(rawVolumeValue, rawAdd, tinyvol);
    return recent_volume;
}

void setMute(int mute) {
	if (mute == 1 ){
		int fd = open("/dev/mi_ao", O_RDWR);
    if (fd >= 0) {
        int buf2[] = {0, mute};
        uint64_t buf1[] = {sizeof(buf2), (uintptr_t)buf2};

        ioctl(fd, MI_AO_SETMUTE, buf1);
        close(fd);
        }
	}
	if (mute == 0) {
		int fd = open("/dev/mi_ao", O_RDWR);
    if (fd >= 0) {
        int buf2[] = {0, mute};
        uint64_t buf1[] = {sizeof(buf2), (uintptr_t)buf2};

        ioctl(fd, MI_AO_SETMUTE, buf1);
        close(fd);
        }
	}
}

static Mix_Music *music = NULL;

void startmusic() {
	if (music != NULL) {
        stopmusic();
    }
	
    if(SDL_Init(SDL_INIT_AUDIO) != 0) {
        fprintf(stderr, "error init SDL: %s\n", SDL_GetError());
        return;
    }
	
	Sound_Init();

    if(Mix_OpenAudio(48000, AUDIO_S16SYS, 2, 4096) == -1) {
        fprintf(stderr, "error init SDL_mixer: %s\n", Mix_GetError());
        /* SDL may be left with its audio open on the fallback dsp driver
           (miao is not available while audioserver owns the device); shut it
           down so the next startmusic() probes the drivers again */
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return;
    }

    music = Mix_LoadMUS("/mnt/SDCARD/Media/music.wav");
    if(music == NULL) {
        fprintf(stderr, "error to load audio file: %s\n", Mix_GetError());
        return;
    }

    Mix_PlayMusic(music, -1);
}

/* After switching audiofix the device may still be held for a moment by the
   audioserver that is exiting (kernel: "Dev0 has been already enable device"),
   so a single startmusic() could fall back to a dead driver and the menu went
   silent. Retry until the music is really playing (max ~2 s). */
void startmusicRetry(void) {
	for (int i = 0; i < 10; i++) {
		startmusic();
		if (music != NULL && Mix_PlayingMusic())
			return;
		stopmusic();
		usleep(200000);
	}
}

void stopmusic() {
	Mix_HaltMusic();
	Mix_FreeMusic(music);
    Mix_CloseAudio();
	Sound_Quit();
	/* Mix_CloseAudio() does nothing if Mix_OpenAudio() failed, which left SDL's
	   audio open and every later startmusic() failing ("already opened"):
	   the menu music never came back after switching audiofix */
	SDL_QuitSubSystem(SDL_INIT_AUDIO);
	music = NULL;
}

void HW_Init() {
	brightness = getCurrentBrightness();
    //initADC();
	loadConfiguration1();
	loadConfiguration2();
	loadConfiguration3();
	loadConfiguration4();
    getCurrentVolume();
	if (musicEnabled) {
	startmusic();
	}
	setBrightness(brightness);
    logMessage("INFO","HW_Init","HW Initialized");
}

void rumble() {

}

/* Charger state for the 1 s watcher in screen.c, cheap and without popen:
   Plus/Flip: AXP register 0x00, bits 4/6 = external power present (what
   axp_test reports as "charging"); V1/V4: GPIO 59. Returns -1 if unknown. */
int readChargerConnected(void) {
	if (access("/customer/app/axp_test", F_OK) == 0) {
		unsigned char reg = 0x00, val = 0;
		struct i2c_msg msg[2] = {
			{ .addr = 0x34, .flags = 0,        .len = 1, .buf = &reg },
			{ .addr = 0x34, .flags = I2C_M_RD, .len = 1, .buf = &val },
		};
		struct i2c_rdwr_ioctl_data packets = { .msgs = msg, .nmsgs = 2 };
		int fd = open("/dev/i2c-1", O_RDWR);
		if (fd < 0)
			return -1;
		int ret = ioctl(fd, I2C_RDWR, &packets);
		close(fd);
		if (ret < 0)
			return -1;
		return (val & 0x50) ? 1 : 0;
	} else {
		int value = -1;
		FILE *file = fopen("/sys/devices/gpiochip0/gpio/gpio59/value", "r");
		if (file != NULL) {
			if (fscanf(file, "%i", &value) != 1)
				value = -1;
			fclose(file);
		}
		return value;
	}
}

/* batmon's shared value (/tmp/batt), -1 if missing or unreadable */
int readBattFile(void) {
	int v = -1;
	FILE *file = fopen("/tmp/batt", "r");
	if (file != NULL) {
		if (fscanf(file, "%i", &v) != 1)
			v = -1;
		fclose(file);
	}
	return v;
}

/* next getBatteryLevel() takes batmon's value as is, instead of moving the
   shown percentage 1 % per call */
void batteryRecalibrate(void) {
	firstLaunch = 1;
}

int getBatteryLevel() {
    int charge = 0;
    
    charge = checkADC();
    
    if (charge <= 5)       return 1;
    else if (charge <= 10) return 2;
    else if (charge <= 15) return 3;
    else if (charge <= 20) return 4;
    else if (charge <= 25) return 5;
    else if (charge <= 30) return 6;
    else if (charge <= 35) return 7;
    else if (charge <= 40) return 8;
    else if (charge <= 45) return 9;
    else if (charge <= 50) return 10;
    else if (charge <= 55) return 11;
    else if (charge <= 60) return 12;
    else if (charge <= 65) return 13;
    else if (charge <= 70) return 14;
    else if (charge <= 75) return 15;
    else if (charge <= 80) return 16;
    else if (charge <= 85) return 17;
    else if (charge <= 90) return 18;
    else if (charge <= 95) return 19;
    else if (charge <= 100) return 20;
    else                   return 21;
}

int getCurrentBrightness() {
    return getCurrentSystemValue("brightness");
}

int getMaxBrightness() {
    return 10;
}

/* Wifi icon state when wifi is on (Plus/Flip): 4 = host of Koriki's ADHOC
   (App/Wifi startap() sets the fixed IP 192.168.4.100; clients get .101-.120),
   1 = connected (operstate "up"), 3 = on but not connected (measured: when the
   network is lost operstate goes "down" while the IP is kept). Cheap: one
   ioctl and one sysfs read, no popen. */
int readWifiLink(void) {
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd >= 0) {
		struct ifreq ifr;
		memset(&ifr, 0, sizeof(ifr));
		strncpy(ifr.ifr_name, "wlan0", IFNAMSIZ - 1);
		int isAp = ioctl(fd, SIOCGIFADDR, &ifr) == 0 &&
			((struct sockaddr_in *)&ifr.ifr_addr)->sin_addr.s_addr == inet_addr("192.168.4.100");
		close(fd);
		if (isAp)
			return 4;
	}
	char st[16] = "";
	FILE *f = fopen("/sys/class/net/wlan0/operstate", "r");
	if (f != NULL) {
		if (fgets(st, sizeof(st), f) == NULL)
			st[0] = 0;
		fclose(f);
	}
	return strncmp(st, "up", 2) == 0 ? 1 : 3;
}

/* 0 off, 1 connected, 2 no wifi (V1/V4), 3 on but not connected, 4 ADHOC host */
int getCurrentWifi() {
    MMplus = access("/customer/app/axp_test", F_OK);
    
	if (MMplus == 0) {
        int w = getCurrentSystemValue("wifi");
        return (w == 1) ? readWifiLink() : w;
    } else {
		return 2;
    }
}

void setBrightness(int value) {
    FILE *f = fopen("/sys/class/pwm/pwmchip0/pwm0/duty_cycle", "w");
    if (f!=NULL) {
		if (value == 0) {
			if (access("/customer/app/axp_test", F_OK) != 0 && access("/tmp/new_res_available", F_OK) != 0) {
				fprintf(f, "%d", value + 6);
			} else {
				fprintf(f, "%d", value + 3);
			}
		} else {
        	fprintf(f, "%d", value * 10);
		}
        fclose(f);
    }
}

void Luma(int dev, int value) {
    MI_DISP_PubAttr_t attrs;
    memset(&attrs, 0, sizeof(MI_DISP_PubAttr_t));
    MI_DISP_GetPubAttr(dev, &attrs);

    attrs.eIntfType = E_MI_DISP_INTF_LCD;
    attrs.eIntfSync = E_MI_DISP_OUTPUT_USER;
    MI_DISP_SetPubAttr(dev, &attrs);

    MI_DISP_Enable(dev);

    MI_DISP_LcdParam_t params;
    memset(&params, 0, sizeof(MI_DISP_LcdParam_t));
    MI_DISP_GetLcdParam(dev, &params);
    params.stCsc.u32Luma = value;
    MI_DISP_SetLcdParam(dev, &params);
}

void Hue(int dev, int value) {
    MI_DISP_PubAttr_t attrs;
    memset(&attrs, 0, sizeof(MI_DISP_PubAttr_t));
    MI_DISP_GetPubAttr(dev, &attrs);

    attrs.eIntfType = E_MI_DISP_INTF_LCD;
    attrs.eIntfSync = E_MI_DISP_OUTPUT_USER;
    MI_DISP_SetPubAttr(dev, &attrs);

    MI_DISP_Enable(dev);

    MI_DISP_LcdParam_t params;
    memset(&params, 0, sizeof(MI_DISP_LcdParam_t));
    MI_DISP_GetLcdParam(dev, &params);
    params.stCsc.u32Hue = value;
    MI_DISP_SetLcdParam(dev, &params);
}

void Saturation(int dev, int value) {
    MI_DISP_PubAttr_t attrs;
    memset(&attrs, 0, sizeof(MI_DISP_PubAttr_t));
    MI_DISP_GetPubAttr(dev, &attrs);

    attrs.eIntfType = E_MI_DISP_INTF_LCD;
    attrs.eIntfSync = E_MI_DISP_OUTPUT_USER;
    MI_DISP_SetPubAttr(dev, &attrs);

    MI_DISP_Enable(dev);

    MI_DISP_LcdParam_t params;
    memset(&params, 0, sizeof(MI_DISP_LcdParam_t));
    MI_DISP_GetLcdParam(dev, &params);
    params.stCsc.u32Saturation = value;
    MI_DISP_SetLcdParam(dev, &params);
}

void Contrast(int dev, int value) {
    MI_DISP_PubAttr_t attrs;
    memset(&attrs, 0, sizeof(MI_DISP_PubAttr_t));
    MI_DISP_GetPubAttr(dev, &attrs);

    attrs.eIntfType = E_MI_DISP_INTF_LCD;
    attrs.eIntfSync = E_MI_DISP_OUTPUT_USER;
    MI_DISP_SetPubAttr(dev, &attrs);

    MI_DISP_Enable(dev);

    MI_DISP_LcdParam_t params;
    memset(&params, 0, sizeof(MI_DISP_LcdParam_t));
    MI_DISP_GetLcdParam(dev, &params);
    params.stCsc.u32Contrast = value;
    MI_DISP_SetLcdParam(dev, &params);
}

void Gamma(int Blue, int Green, int Red) {
    FILE *gammaFile = fopen("/proc/mi_modules/mi_disp/mi_disp0", "w");
    if (gammaFile != NULL) {
        fprintf(gammaFile, "colortemp 0 0 0 0 %d %d %d", Blue, Green, Red);
        fclose(gammaFile);
    }
}
