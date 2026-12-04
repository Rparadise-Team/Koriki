#ifndef MENU_COLORS_DEFINED
#define MENU_COLORS_DEFINED

/* Colours of the settings screens and pop-up windows, chosen by the user from
   a palette (Screen settings > Menu colors) and saved in menucolors.sav. */
enum {
	MENU_COLOR_HEADER_BG,
	MENU_COLOR_HEADER_TEXT,
	MENU_COLOR_TEXT,
	MENU_COLOR_SELECTED_TEXT,
	MENU_COLOR_SELECTED_BAR,
	MENU_COLOR_BACKGROUND,
	MENU_COLOR_COUNT
};

void loadMenuColors(void);
void saveMenuColors(void);
void resetMenuColors(void);
void cycleMenuColor(int which, int step);
int *menuColor(int which);
void menuSeparatorColor(int out[3]);
const char *menuColorName(int which);
const char *menuColorElementName(int which);

#endif
