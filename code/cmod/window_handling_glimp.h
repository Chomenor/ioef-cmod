/*
===========================================================================
Copyright (C) 1999-2005 Id Software, Inc.

This file is part of Quake III Arena source code.

Quake III Arena source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.

Quake III Arena source code is distributed in the hope that it will be
useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Quake III Arena source code; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
===========================================================================
*/

// Shared bwetween sdl_glimp.c and window_handling.c

#define R_MODE_AUTO -10

struct windowHandlingShared_s {
    // Set by sdl_glimp.c
	SDL_Window **SDL_window;
	glconfig_t *rend_glconfig;
#ifdef CMOD_RESOLUTION_HANDLING
	// Size and aspect are always set. Returns qtrue if SDL provided a valid desktop mode.
	qboolean ( *GLimp_GetDisplaySizeForMode )( int mode, qboolean fullscreen, SDL_DisplayID display,
        int *widthOut, int *heightOut, float *aspectOut, qboolean verbose );
#endif
#ifdef CMOD_FAST_RESIZE
	resizeResult_t ( *R_ResizeRenderer )( int width, int height );
#endif

    // Set by window_handling.c
    SDL_DisplayID ( *WH_GetInitDisplay )( void );
    qboolean ( *WH_SelectFullscreenMode )( SDL_DisplayID display, int width, int height,
        SDL_DisplayMode *fullscreenModeOut, qboolean *borderlessOut, qboolean verbose );
    void ( *WH_GetInitWindowPosition )( SDL_DisplayID display, int width, int height,
            int *x, int *y, SDL_WindowFlags *flagsOut );
#ifdef CMOD_FREE_MENU_CURSOR
	byte *( *LoadCursorImage )( const char *name, int *width, int *height );
#endif
};
