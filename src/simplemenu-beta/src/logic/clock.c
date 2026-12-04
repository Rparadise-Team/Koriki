/* 24 h clock to the left of the wifi icon (Miyoo Mini).
 *
 * Box: same size as the battery icon, at the battery's height, its right edge
 * at the left of the wifi icon (the space is kept when wifi is off) with the
 * same gap the theme leaves between wifi and battery. Digits as tall as the
 * visible part of the battery icon, never wider than the battery icon, in the
 * theme font and the theme font colour (items_font_color).
 *
 * The colon blinks every second. A blink does not redraw the menu: the pixels
 * under the clock are saved when the full screen is drawn, and each second
 * only the clock area is repainted and flipped (clockTick from the main loop).
 * Time zone: TZ exported by runtime.sh (App/Clock/timezone.txt).
 *
 * Optional theme.ini keys ([GENERAL]), to adjust it per theme:
 *   clock = 0                  no clock
 *   clock_color = RRGGBB       instead of items_font_color
 *   clock_height = N           digit height in px (default: visible battery)
 *   clock_width = N            max width in px (default: battery width)
 *   clock_x = N                right edge (default: left of the wifi icon)
 *   clock_y = N                vertical centre (default: battery centre)
 *   clock_valign = bottom      digits sit on the bottom of the drawn battery
 *   clock_gap = N              gap to the wifi icon / game count
 *   clock_anchor = game_count  right edge at the left of the game count
 *                              (text2), centred on its line
 */
#if defined MIYOOMINI
#include <time.h>
#include <string.h>
#include <SDL/SDL.h>
#include <SDL/SDL_ttf.h>
#include "../headers/globals.h"
#include "../headers/ini2.h"
#include "../headers/graphics.h"

static SDL_Surface *glyph[11];         // '0'..'9', ':'
static int glyphTop;                    // y offset of the glyph surfaces
static int cellW, colonW, clockH;
static int ready = 0;                   // 0 to build, 1 built, -1 no clock
static int builtColor[3] = {-1, -1, -1};
static int baseRight, usedGap;          // right edge without anchor, gap

// theme settings (-1 = default)
static int tEnabled = 1, tHeight = -1, tWidth = -1, tX = -1, tY = -1, tGap = -1;
static int tColor[3] = {-1, -1, -1}, tAnchorCount = 0, tBottom = 0;
int clockGameCountLeft = -1;            // left x of the game count drawn last
static SDL_Surface *bg = NULL;          // screen pixels under the clock
static SDL_Rect area;                   // clock area on screen
static int shownState = -1;             // state the clock was drawn in, -1 none
static time_t shownSec = 0;

/* opaque bounding box of an icon; returns 0 if fully transparent */
static int iconBox(SDL_Surface *s, int *x1, int *y1, int *x2, int *y2) {
	if (s == NULL || s->format->BytesPerPixel != 4 || !s->format->Amask)
		return 0;
	int found = 0;
	*x1 = s->w; *y1 = s->h; *x2 = -1; *y2 = -1;
	SDL_LockSurface(s);
	for (int y = 0; y < s->h; y++) {
		Uint32 *row = (Uint32 *)((Uint8 *)s->pixels + y * s->pitch);
		for (int x = 0; x < s->w; x++) {
			Uint8 r, g, b, a;
			SDL_GetRGBA(row[x], s->format, &r, &g, &b, &a);
			if (a > 16) {
				if (x < *x1) *x1 = x;
				if (x > *x2) *x2 = x;
				if (y < *y1) *y1 = y;
				if (y > *y2) *y2 = y;
				found = 1;
			}
		}
	}
	SDL_UnlockSurface(s);
	return found;
}

static void freeGlyphs(void) {
	for (int i = 0; i < 11; i++) {
		if (glyph[i]) SDL_FreeSurface(glyph[i]);
		glyph[i] = NULL;
	}
	if (bg) SDL_FreeSurface(bg);
	bg = NULL;
}

/* pixels, like batt_x / wifi_x (not scaled) */
static int themeInt(ini_t *cfg, const char *key) {
	const char *v = ini_get(cfg, "GENERAL", key);
	if (v == NULL || *v == 0)
		return -1;
	return atoi(v);
}

/* theme (re)loaded: read its clock settings, rebuild on next draw */
void clockThemeChanged(struct ini_t *cfg) {
	freeGlyphs();
	ready = 0;
	shownState = -1;
	clockGameCountLeft = -1;
	tEnabled = 1; tHeight = tWidth = tX = tY = tGap = -1;
	tColor[0] = -1; tAnchorCount = 0; tBottom = 0;
	if (cfg == NULL)
		return;
	const char *v = ini_get(cfg, "GENERAL", "clock");
	if (v != NULL && atoi(v) == 0)
		tEnabled = 0;
	tHeight = themeInt(cfg, "clock_height");
	tWidth = themeInt(cfg, "clock_width");
	tX = themeInt(cfg, "clock_x");
	tY = themeInt(cfg, "clock_y");
	tGap = themeInt(cfg, "clock_gap");
	v = ini_get(cfg, "GENERAL", "clock_color");
	if (v != NULL && strlen(v) >= 6) {
		unsigned int c = strtoul(v, NULL, 16);
		tColor[0] = (c >> 16) & 0xff; tColor[1] = (c >> 8) & 0xff; tColor[2] = c & 0xff;
	}
	v = ini_get(cfg, "GENERAL", "clock_valign");
	if (v != NULL && strcmp(v, "bottom") == 0)
		tBottom = 1;
	v = ini_get(cfg, "GENERAL", "clock_anchor");
	if (v != NULL && strcmp(v, "game_count") == 0)
		tAnchorCount = 1;
}

static int *clockColor(void) {
	return tColor[0] >= 0 ? tColor : menuSections[currentSectionNumber].menuItemsFontColor;
}

/* Render '0'..'9' and ':' and measure them from the pixels (some theme fonts,
   like the pixel ones, report wrong glyph metrics). Cell = widest digit,
   rows y0..y1 = digit ink inside the rendered surfaces. Keeps the surfaces in
   out[] if given, else frees them. */
static int renderGlyphs(TTF_Font *f, SDL_Color c, SDL_Surface **out,
		int *cell, int *colon, int *y0, int *y1) {
	SDL_Surface *g[11];
	int ok = 1;
	*cell = 0; *colon = 0; *y0 = 1 << 20; *y1 = -1;
	for (int i = 0; i < 11; i++) {
		char t[2] = { i < 10 ? '0' + i : ':', 0 };
		int w = 0;
		TTF_SizeUTF8(f, t, &w, NULL);
		if (i < 10) { if (w > *cell) *cell = w; } else *colon = w;
		g[i] = TTF_RenderUTF8_Blended(f, t, c);
		if (g[i] == NULL) { ok = 0; continue; }
		int x1, gy1, x2, gy2;
		if (i < 10 && iconBox(g[i], &x1, &gy1, &x2, &gy2)) {
			if (gy1 < *y0) *y0 = gy1;
			if (gy2 > *y1) *y1 = gy2;
		}
	}
	for (int i = 0; i < 11; i++) {
		if (out && ok) out[i] = g[i];
		else if (g[i]) SDL_FreeSurface(g[i]);
	}
	return ok && *cell > 0 && *y1 >= *y0;
}

/* digit height and total width of "00:00" at a font size */
static int measure(int size, int *h, int *w) {
	TTF_Font *f = TTF_OpenFont(menuFont, size);
	if (f == NULL)
		return 0;
	SDL_Color white = {255, 255, 255, 0};
	int cell, colon, y0, y1;
	int ok = renderGlyphs(f, white, NULL, &cell, &colon, &y0, &y1);
	TTF_CloseFont(f);
	*h = y1 - y0 + 1;
	*w = 4 * cell + colon;
	return ok;
}

static void build(void) {
	ready = -1;
	if (!tEnabled || battX < 0 || surfaceBatt20 == NULL || screen == NULL)
		return;
	int bx1, by1, bx2, by2;
	if (!iconBox(surfaceBatt20, &bx1, &by1, &bx2, &by2)) {
		bx1 = 0; by1 = 0; bx2 = surfaceBatt20->w - 1; by2 = surfaceBatt20->h - 1;
	}
	int visH = by2 - by1 + 1;
	int centerY = battY + by1 + visH / 2;
	int maxW = surfaceBatt20->w;
	if (tHeight > 0) visH = tHeight;
	if (tWidth > 0) maxW = tWidth;
	if (tY >= 0) centerY = tY;
	else if (tAnchorCount) centerY = text2Y;

	// right edge: left of the wifi icon (as drawn when on), same gap as wifi->battery
	int right, gap = tGap >= 0 ? tGap : 4;
	int wx1, wy1, wx2, wy2;
	if (wifiX >= 0 && iconBox(surfaceWifiOn, &wx1, &wy1, &wx2, &wy2)) {
		int g = (battX + bx1) - (wifiX + wx2 + 1);
		if (tGap < 0 && g >= 0 && g <= 40) gap = g;
		right = wifiX + wx1 - gap;
	} else {
		right = battX + bx1 - gap;
	}
	if (tX >= 0) right = tX;
	baseRight = right;
	usedGap = gap;

	// largest font size whose digits fit in the battery's height and width
	int size = 0, h, w;
	if (!measure(40, &h, &w) || h <= 0)
		return;
	int s = 40 * visH / h + 4;
	for (; s >= 6; s--) {
		if (measure(s, &h, &w) && h <= visH && w <= maxW) { size = s; break; }
	}
	if (!size)
		return;

	TTF_Font *f = TTF_OpenFont(menuFont, size);
	if (f == NULL)
		return;
	int *fc = clockColor();
	SDL_Color color = { fc[0], fc[1], fc[2], 0 };
	memcpy(builtColor, fc, sizeof(builtColor));
	int y0, y1;
	int ok = renderGlyphs(f, color, glyph, &cellW, &colonW, &y0, &y1);
	TTF_CloseFont(f);
	if (!ok)
		return;

	// digits vertically centred on centerY
	int digitH = y1 - y0 + 1;
	int visTop = centerY - digitH / 2;
	if (tBottom)
		visTop = battY + by2 - digitH + 1;
	area.w = 4 * cellW + colonW;
	area.x = right - area.w;
	area.y = visTop - 2;                    // margin for antialiasing
	area.h = digitH + 4;
	glyphTop = visTop - y0 - area.y;        // surface top, relative to area.y
	clockH = glyph[0]->h;
	if (area.y < 0)
		{ freeGlyphs(); return; }

	bg = SDL_CreateRGBSurface(SDL_SWSURFACE, area.w, area.h,
			screen->format->BitsPerPixel, screen->format->Rmask,
			screen->format->Gmask, screen->format->Bmask, 0);
	if (bg == NULL)
		{ freeGlyphs(); return; }
	ready = 1;
}

static void paint(time_t now) {
	struct tm tmv;
	localtime_r(&now, &tmv);
	int d[4] = { tmv.tm_hour / 10, tmv.tm_hour % 10, tmv.tm_min / 10, tmv.tm_min % 10 };
	SDL_Rect clip = area, old;
	SDL_GetClipRect(screen, &old);
	SDL_SetClipRect(screen, &clip);      // never touch pixels outside the box
	int x = area.x;
	for (int i = 0; i < 4; i++) {
		SDL_Rect r = { x + (cellW - glyph[d[i]]->w) / 2, area.y + glyphTop, 0, 0 };
		SDL_BlitSurface(glyph[d[i]], NULL, screen, &r);
		x += cellW;
		if (i == 1) {
			if ((now & 1) == 0) {
				SDL_Rect rc = { x + (colonW - glyph[10]->w) / 2, area.y + glyphTop, 0, 0 };
				SDL_BlitSurface(glyph[10], NULL, screen, &rc);
			}
			x += colonW;
		}
	}
	SDL_SetClipRect(screen, &old);
	shownSec = now;
}

/* called at the end of a full redraw, for states that show the battery */
void drawClock(void) {
	if (ready == 1 && memcmp(builtColor, clockColor(), sizeof(builtColor))) {
		freeGlyphs();
		ready = 0;
	}
	if (ready == 0)
		build();
	if (ready != 1)
		return;
	int right = baseRight;
	if (tAnchorCount && clockGameCountLeft >= 0)
		right = clockGameCountLeft - usedGap;
	area.x = right - area.w;
	if (area.x < 0)
		return;
	SDL_Rect r = area;
	SDL_BlitSurface(screen, &r, bg, NULL);   // save what is under the clock
	paint(time(NULL));
	shownState = currentState;
}

/* full redraw starting: forget the saved background */
void clockInvalidate(void) {
	shownState = -1;
}

/* main loop, when no full redraw is pending: blink / next minute */
void clockTick(void) {
	if (shownState < 0 || shownState != currentState)
		return;
	time_t now = time(NULL);
	if (now == shownSec)
		return;
	SDL_Rect r = area;
	SDL_BlitSurface(bg, NULL, screen, &r);
	paint(now);
	SDL_Flip(screen);
}
#endif
