#ifdef CMOD_SDL_RENDERER_INTERFACE
#include "../../qcommon/q_shared.h"
#include "../../renderercommon/tr_public.h"
#include "sdl3_renderer_interface.h"

const struct cmod_sdl3_renderer_s *CL_GetSDL3RendererInterface( void ) {
	static const struct cmod_sdl3_renderer_s sdl3 = {
#define CMOD_SDL3_PROC(result, name, args) .fn_##name = &SDL_##name,
#include "sdl3_renderer_procs.h"
#undef CMOD_SDL3_PROC
	};
	return &sdl3;
}
#endif
