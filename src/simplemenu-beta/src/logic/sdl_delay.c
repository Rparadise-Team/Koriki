/*
 * Real sleeping SDL_Delay for Miyoo Mini.
 *
 * Koriki's libSDL-1.2 implements SDL_Delay as a sched_yield()+SDL_GetTicks()
 * busy loop (the kernel runs with HZ=100 and highres=off, so every sleep is
 * rounded to 10 ms ticks). That keeps the CPU busy all the time: the main loop
 * spins until the next frame and SDL's timer thread, which calls SDL_Delay(1)
 * in a loop as soon as any SDL_AddTimer is active, spins a whole core.
 *
 * libSDL calls SDL_Delay through its PLT, so defining it here (and exporting
 * it from the executable, see Makefile) replaces the library version for the
 * whole process. A menu does not need sub-tick precision: sleeping lets the
 * CPU idle and the ondemand governor lower the clock.
 */
#ifdef MIYOOMINI
#include <errno.h>
#include <sched.h>
#include <time.h>
#include <SDL/SDL.h>

__attribute__((visibility("default"), used))
void SDL_Delay(Uint32 ms)
{
	struct timespec ts;

	if (ms == 0) {
		sched_yield();
		return;
	}
	ts.tv_sec  = ms / 1000;
	ts.tv_nsec = (long)(ms % 1000) * 1000000L;
	while (nanosleep(&ts, &ts) == -1 && errno == EINTR)
		;
}
#endif /* MIYOOMINI */
