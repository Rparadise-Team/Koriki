#include <stdio.h>
#include <string.h>
#include "../headers/menu_colors.h"

#define MENU_COLORS_FILE "/mnt/SDCARD/.simplemenu/menucolors.sav"

typedef struct {
	const char *name;
	int rgb[3];
} PaletteColor;

/* 128 colours in rainbow order (red, orange, yellow, green, cyan, blue, violet,
   then pinks/magentas) and the neutrals (in the direction that joins best). Inside each hue
   sector the lightness goes up and down alternately so that neighbours look
   alike (smallest average CIE Lab step between consecutive colours). */
static PaletteColor palette[] = {
	{ "Maroon",         {100,   0,  30} },
	{ "Wine",           {110,  20,  50} },
	{ "Dark red",       {124,   0,   2} },
	{ "Ruby",           {200,   0,  40} },
	{ "Crimson",        {220,  20,  60} },
	{ "Neon red",       {255,   0,  60} },
	{ "Red",            {253,  35,  39} },
	{ "Scarlet",        {255,  36,   0} },
	{ "Sunset",         {255,  80,  60} },
	{ "Watermelon",     {250,  80, 100} },
	{ "Salmon",         {250, 128, 114} },
	{ "Blush",          {240, 140, 160} },
	{ "Khaki",          {195, 176, 145} },
	{ "Tan",            {210, 180, 140} },
	{ "Beige",          {230, 210, 170} },
	{ "Peach",          {255, 203, 164} },
	{ "Pastel orange",  {255, 190, 130} },
	{ "Caramel",        {200, 130,  60} },
	{ "Clay",           {180, 110,  80} },
	{ "Coral",          {255, 127,  80} },
	{ "Tangerine",      {255, 150,  50} },
	{ "Orange",         {255, 140,   0} },
	{ "Pumpkin",        {255, 117,  24} },
	{ "Neon orange",    {255,  95,   0} },
	{ "Ember",          {230,  60,  20} },
	{ "Rust",           {183,  65,  14} },
	{ "Terracotta",     {204,  78,  52} },
	{ "Sienna",         {160,  82,  45} },
	{ "Brown",          {130,  70,  20} },
	{ "Chocolate",      { 90,  50,  20} },
	{ "Earth",          {130,  95,  60} },
	{ "Army green",     { 75,  83,  32} },
	{ "Olive",          {110, 120,  30} },
	{ "Olive gold",     {180, 160,  40} },
	{ "Mustard",        {225, 173,   1} },
	{ "Amber",          {255, 191,   0} },
	{ "Honey",          {240, 180,  40} },
	{ "Gold",           {212, 175,  55} },
	{ "Desert",         {220, 190, 120} },
	{ "Lichen",         {170, 190, 120} },
	{ "Pastel yellow",  {255, 240, 150} },
	{ "Butter",         {255, 225, 120} },
	{ "Yellow",         {250, 220,   0} },
	{ "Lemon",          {255, 247,   0} },
	{ "Gameboy light",  {155, 188,  15} },
	{ "Lime",           {160, 230,   0} },
	{ "Toxic green",    {170, 255,  60} },
	{ "Chartreuse",     {127, 255,   0} },
	{ "Kelly green",    { 76, 187,  23} },
	{ "Leaf",           {100, 180,  50} },
	{ "Avocado",        { 86, 130,   3} },
	{ "Olive drab",     {107, 142,  35} },
	{ "Fern",           { 80, 150,  70} },
	{ "Forest green",   { 34, 100,  34} },
	{ "Gameboy dark",   { 15,  56,  15} },
	{ "Hunter green",   { 53,  94,  59} },
	{ "Sage",           {150, 170, 130} },
	{ "Light green",    {130, 220, 110} },
	{ "Green",          { 40, 200,  60} },
	{ "Neon green",     { 57, 255,  20} },
	{ "Spring green",   {  0, 255, 127} },
	{ "Mint",           {150, 255, 180} },
	{ "Pastel green",   {180, 240, 170} },
	{ "Seafoam",        {159, 226, 191} },
	{ "Aquamarine",     {127, 255, 212} },
	{ "Cyan",           {  0, 210, 220} },
	{ "Teal",           {  0, 128, 128} },
	{ "Dark green",     {  0,  90,  30} },
	{ "Sea green",      { 46, 139,  87} },
	{ "Emerald",        {  0, 155,  90} },
	{ "Lagoon",         {  0, 200, 160} },
	{ "Turquoise",      { 60, 220, 190} },
	{ "Neon cyan",      {  0, 255, 255} },
	{ "Arctic",         {130, 240, 255} },
	{ "Ice blue",       {180, 230, 255} },
	{ "Sky blue",       {110, 190, 250} },
	{ "Electric blue",  {  0, 180, 255} },
	{ "Blue",           {  0, 120, 255} },
	{ "Cobalt",         {  0,  71, 171} },
	{ "Denim",          { 21,  96, 189} },
	{ "Steel blue",     { 70, 130, 180} },
	{ "Cerulean",       {  0, 123, 167} },
	{ "Slate",          { 90, 100, 120} },
	{ "Deep sea",       {  0,  50,  80} },
	{ "Midnight",       { 25,  25,  60} },
	{ "Dark blue",      {  0,  40, 110} },
	{ "Navy",           {  0,   0,  80} },
	{ "Ultramarine",    { 40,  30, 200} },
	{ "Violet",         {200, 120, 255} },
	{ "Amethyst",       {153, 102, 204} },
	{ "Lavender",       {190, 170, 240} },
	{ "Periwinkle",     {150, 160, 255} },
	{ "Royal blue",     { 65, 105, 225} },
	{ "Iris",           { 90,  80, 200} },
	{ "Grape",          {100,  40, 150} },
	{ "Twilight",       { 60,  40, 100} },
	{ "Eggplant",       { 60,  20,  60} },
	{ "Deep violet",    { 60,   0,  90} },
	{ "Indigo",         { 75,   0, 130} },
	{ "Purple",         {150,  60, 220} },
	{ "Electric violet", {140,   0, 255} },
	{ "Neon purple",    {180,   0, 255} },
	{ "Fuchsia",        {255,   0, 255} },
	{ "Orchid",         {218, 112, 214} },
	{ "Mauve",          {200, 130, 170} },
	{ "Lilac",          {200, 162, 200} },
	{ "Cotton candy",   {255, 195, 235} },
	{ "Bubblegum",      {255, 170, 200} },
	{ "Pink",           {255,  90, 170} },
	{ "Neon pink",      {255,  20, 200} },
	{ "Magenta",        {230,   0, 140} },
	{ "Hot pink",       {255,  40, 150} },
	{ "Rose",           {230,  60, 110} },
	{ "Cherry",         {210,  30,  90} },
	{ "Raspberry",      {180,  20,  80} },
	{ "Dark magenta",   {120,   0,  90} },
	{ "Plum",           {120,  40, 100} },
	{ "Mulberry",       {140,  60, 120} },
	{ "Black",          {  0,   0,   0} },
	{ "Charcoal",       { 30,  30,  30} },
	{ "Dark gray",      { 50,  50,  50} },
	{ "Field gray",     { 90, 100,  90} },
	{ "Gray",           {125, 125, 125} },
	{ "Console gray",   {170, 170, 170} },
	{ "Light gray",     {190, 190, 190} },
	{ "Silver",         {220, 220, 220} },
	{ "Cream",          {255, 250, 220} },
	{ "White",          {255, 255, 255} },
};
#define PALETTE_SIZE ((int)(sizeof(palette) / sizeof(palette[0])))

/* the colours SimpleMenu always had: nothing changes until the user picks
   others (looked up by name, so the palette order can change) */
static const char *defaults[MENU_COLOR_COUNT] = {
	"Red",		/* header background */
	"White",	/* header text */
	"Red",		/* text */
	"White",	/* selected text */
	"Dark red",	/* selected bar */
	"Black",	/* background */
};

static int paletteIndex(const char *name) {
	for (int i = 0; i < PALETTE_SIZE; i++)
		if (strcmp(palette[i].name, name) == 0)
			return i;
	return 0;
}

static const char *elementNames[MENU_COLOR_COUNT] = {
	"Header background ",
	"Header text ",
	"Text ",
	"Selected text ",
	"Selected bar ",
	"Background ",
};

static int current[MENU_COLOR_COUNT];
static int loaded = 0;

void resetMenuColors(void) {
	for (int i = 0; i < MENU_COLOR_COUNT; i++)
		current[i] = paletteIndex(defaults[i]);
	loaded = 1;
}

/* menucolors.sav: one line with the palette position of each element, in
   element order ("3 54 3 54 6 127"). A missing or damaged file, or an out of
   range value, leaves the defaults. */
void loadMenuColors(void) {
	int v[MENU_COLOR_COUNT];
	resetMenuColors();
	FILE *f = fopen(MENU_COLORS_FILE, "r");
	if (f == NULL)
		return;
	int n = 0;
	while (n < MENU_COLOR_COUNT && fscanf(f, "%d", &v[n]) == 1)
		n++;
	fclose(f);
	if (n != MENU_COLOR_COUNT)
		return;
	for (int i = 0; i < MENU_COLOR_COUNT; i++)
		if (v[i] >= 0 && v[i] < PALETTE_SIZE)
			current[i] = v[i];
}

void saveMenuColors(void) {
	FILE *f = fopen(MENU_COLORS_FILE, "w");
	if (f == NULL)
		return;
	for (int i = 0; i < MENU_COLOR_COUNT; i++)
		fprintf(f, "%d%c", current[i], i == MENU_COLOR_COUNT - 1 ? '\n' : ' ');
	fclose(f);
}

void cycleMenuColor(int which, int step) {
	if (!loaded)
		loadMenuColors();
	if (which < 0 || which >= MENU_COLOR_COUNT)
		return;
	current[which] = (current[which] + step + PALETTE_SIZE) % PALETTE_SIZE;
}

int *menuColor(int which) {
	if (!loaded)
		loadMenuColors();
	return palette[current[which]].rgb;
}

/* borders and separator lines: the selected bar colour darkened, as the
   original (50,0,0) next to the dark red bar */
void menuSeparatorColor(int out[3]) {
	int *bar = menuColor(MENU_COLOR_SELECTED_BAR);
	for (int i = 0; i < 3; i++)
		out[i] = (bar[i] * 2 + 2) / 5;
}

const char *menuColorName(int which) {
	if (!loaded)
		loadMenuColors();
	return palette[current[which]].name;
}

const char *menuColorElementName(int which) {
	return elementNames[which];
}
