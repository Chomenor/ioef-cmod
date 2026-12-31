#ifdef CMOD_SDL_RENDERER_INTERFACE
#ifndef CMOD_SDL_RENDERER_INTERFACE_H
#define CMOD_SDL_RENDERER_INTERFACE_H

#ifdef USE_INTERNAL_SDL_HEADERS
#include "SDL3/SDL.h"
#else
#include <SDL3/SDL.h>
#endif

// SDL's analyzer aliases would route these two calls to the C runtime.
#undef SDL_calloc
#undef SDL_free

struct cmod_sdl3_renderer_s {
	// Prefix members to avoid platform macros such as CreateWindow.
#define CMOD_SDL3_PROC(result, name, args) result (SDLCALL *fn_##name) args;
#include "sdl3_renderer_procs.h"
#undef CMOD_SDL3_PROC
};

#endif
#endif
