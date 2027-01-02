/*
===========================================================================
Copyright (C) 2026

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

#ifdef CMOD_WINDOW_HANDLING

#ifdef USE_INTERNAL_SDL_HEADERS
#	include "SDL3/SDL.h"
#else
#	include <SDL3/SDL.h>
#endif

#include <errno.h>

#include "../client/client.h"
#include "window_handling_glimp.h"

// Shared with sdl_glimp.c
windowHandlingShared_t *whShared;

// Enable debug commands
#define WH_DEBUG_COMMANDS

static struct {
	qboolean initialized;
	cvar_t *whDebug;

	// release mouse during fullscreen menu/console
	// -1 = auto (multi-monitor borderless fullscreen only) (default)
	// 0 = disabled
	// 1 = enabled (clicking out of game in exclusive fullscreen may minimize)
	cvar_t *cmod_cursorReleaseFullscreen;

#ifdef CMOD_RESOLUTION_HANDLING
	cvar_t *r_borderlessFullscreen;
#endif

	// tracking delayed vid_restart due to resize
	struct {
		qboolean pending;
		unsigned int pendingTime;
		int pendingWidth;
		int pendingHeight;
	} resizeRestart;

	// don't attempt another vid_restart until at least this frame number is reached
	// (so an error during vid_restart doesn't permanently block future restarts)
	int vidRestartRetryFrame;

	// window dimensions are saved to cvar on a delay following resize events
	// this slightly protects against unnecessary writes but not very thoroughly
	// (e.g. fullscreen-to-windowed switches trigger write)
	unsigned int resizeSavePending;

#ifdef CMOD_RESTORE_WINDOW_POSITION
	qboolean restartPositionSaved;
	cvar_t *r_restoreWindowPosition;
	cvar_t *vid_xpos;
	cvar_t *vid_ypos;
	cvar_t *vid_maximized;
#endif

#ifdef CMOD_FAST_RESIZE
	struct {
		// UI/Cgame modules support live resize via resolution query extension
		qboolean uiSupportRegistered;
		qboolean cgameSupportRegistered;

		// last size whose live resize failed; avoid retrying it every frame
		int failedWidth;
		int failedHeight;

		// Drawing is unsafe until the video restart replaces the GL context.
		qboolean restartRequired;
	} fastResize;
#endif

#ifdef CMOD_FAST_FULLSCREEN_SWITCH
	// fullscreen transition failed; avoid retrying it every frame
	qboolean failedFullscreenSwitch;
#endif

#ifdef CMOD_FREE_MENU_CURSOR
	struct {
		SDL_Cursor *cursor;

		// size and hotspot in SDL window coordinates, plus the bitmap size in pixels
		char path[MAX_QPATH];
		int width, height;
		int hotX, hotY;
		SDL_Point pixelSize;
		float gamma;
	} cursorIcon;

	struct {
		// enable engine cursor support during menus
		cvar_t *cmod_menuCursorRelease;

		// mainly for testing purposes
		cvar_t *cmod_menuCursorSystemPointer;
		cvar_t *cmod_menuCursorUIDraw;

		// requested icon path and geometry in render pixels
		char iconPath[MAX_QPATH];
		float renderWidth, renderHeight;
		float renderHotX, renderHotY;
		float pixelDensity;
		int cursorMode;		// granted CURSOR_FLAG_* mode, or zero when inactive
		qboolean error;		// fall back to regular UI cursor during this session
	} menuCursor;
#endif
} whState;

// *************************************************************************************************
// Utility Functions
// *************************************************************************************************

/*
=================
WH_DebugMessage
=================
*/
static Q_PRINTF_FUNC(1, 2) void WH_DebugMessage( const char *fmt, ... ) {
	va_list argptr;
	char msg[MAXPRINTMSG];

	va_start( argptr, fmt );
	Q_vsnprintf( msg, sizeof( msg ), fmt, argptr );
	va_end( argptr );

	if ( !whState.whDebug || whState.whDebug->integer ) {
		Com_Printf( "Window Handling: %s\n", msg );
	}
}

/*
=================
WH_WarnAssert
=================
*/
static qboolean WH_WarnAssert( qboolean value, const char *expr, const char *fn ) {
	static qboolean warned;
	if ( !value && ( !whState.whDebug || whState.whDebug->integer || !warned ) ) {
		Com_Printf( "Window Handling: Assertion Warning - '%s' was false in '%s'\n", expr, fn );
		warned = qtrue;
	}
	return value;
}

/*
=================
WH_ErrAssert
=================
*/
static qboolean WH_ErrAssert( qboolean value, const char *expr, const char *fn ) {
	if ( !value ) {
		Com_Error( ERR_FATAL, "Window Handling: Assertion Failed - '%s' was false in '%s'\n", expr, fn );
	}
	return value;
}

#define WH_WARN_ASSERT( expr ) WH_WarnAssert( ( expr ) ? qtrue : qfalse, #expr, __func__ )
#define WH_ERR_ASSERT( expr ) WH_ErrAssert( ( expr ) ? qtrue : qfalse, #expr, __func__ )

// *************************************************************************************************
// General
// *************************************************************************************************

#define GET_SDL_WINDOW ( whShared && whShared->SDL_window ? *whShared->SDL_window : NULL )

extern int com_frameNumber;

/*
=================
WH_TriggerVidRestart
=================
*/
static void WH_TriggerVidRestart( void ) {
	// Set the retry frame before the call because an error can abort this frame.
	whState.vidRestartRetryFrame = com_frameNumber + 30;
	CL_Vid_Restart_f();
}

/*
=================
WH_FullscreenMouseCapture

Returns qtrue if mouse should be captured due to fullscreen.
=================
*/
static qboolean WH_FullscreenMouseCapture( void ) {
	if ( !cls.glconfig.isFullscreen ) {
		return qfalse;
	}

	if ( whState.cmod_cursorReleaseFullscreen->integer == -1 ) {
		SDL_Window *window = GET_SDL_WINDOW;
		if ( WH_WARN_ASSERT( window ) && SDL_GetWindowFullscreenMode( window ) == NULL ) {
			int count = 0;
			SDL_DisplayID *displays = SDL_GetDisplays( &count );
			if ( WH_WARN_ASSERT( displays ) ) {
				SDL_free(displays);
			}
			return count == 1;
		}
		return qtrue;
	}

	return whState.cmod_cursorReleaseFullscreen->integer <= 0;
}

/*
=================
WH_CheckResizeSave

Check for updating r_customwidth and r_customheight due to a user resize.
=================
*/
static void WH_CheckResizeSave( qboolean skipDelay ) {
	SDL_Window *SDL_window = GET_SDL_WINDOW;
	if ( SDL_window && whState.resizeSavePending ) {
		if ( SDL_GetWindowFlags( SDL_window ) & (
				SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED ) ) {
			whState.resizeSavePending = 0;
		} else if ( skipDelay || Sys_Milliseconds() >= whState.resizeSavePending ) {
			int width = 0;
			int height = 0;
			whState.resizeSavePending = 0;
			if ( Cvar_VariableIntegerValue( "r_allowResize" ) &&
					SDL_GetWindowSize( SDL_window, &width, &height ) && width >= 64 && height >= 32 ) {
				Cvar_SetValue( "r_customwidth", width );
				Cvar_SetValue( "r_customheight", height );
				Cvar_Set( "r_mode", "-1" );
			}
		}
	}
}

// *************************************************************************************************
// Mode Selection
// *************************************************************************************************

#ifdef CMOD_RESOLUTION_HANDLING
/*
=================
WH_GetDesktopDisplayMode

Wrapper for SDL_GetDesktopDisplayMode with extra logging and sanity check.
Returns the "native" configuration for the given display.
Returns NULL on error.
=================
*/
static const SDL_DisplayMode *WH_GetDesktopDisplayMode( SDL_DisplayID display ) {
	const SDL_DisplayMode *desktopMode = SDL_GetDesktopDisplayMode( display );
	if ( !desktopMode ) {
		WH_DebugMessage( "WH_GetDesktopDisplayMode->SDL_GetDesktopDisplayMode() "
			"returned NULL for display %i", display );
		return NULL;
	}
	if ( desktopMode->w <= 0 || desktopMode->h <= 0 ) {
		WH_DebugMessage( "WH_GetDesktopDisplayMode->SDL_GetDesktopDisplayMode() "
			"returned invalid dimensions %ix%i for display %i",
			desktopMode->w, desktopMode->h, display );
		return NULL;
	}
	return desktopMode;
}
#endif

/*
=================
WH_SelectFullscreenMode

Selects the desktop or exclusive mode for fullscreen initialization.
When borderless is set, pass NULL to SDL_SetWindowFullscreenMode instead of the
returned desktop mode. The mode still supplies the initial size and refresh rate.
=================
*/
static qboolean WH_SelectFullscreenMode( SDL_DisplayID display, int width, int height,
		SDL_DisplayMode *fullscreenModeOut, qboolean *borderlessOut, qboolean verbose ) {
	float requestedRefresh;
	qboolean highDpi = qfalse;
	*borderlessOut = qfalse;

#ifdef CMOD_RESOLUTION_HANDLING
	if ( Cvar_VariableIntegerValue( "r_modeFullscreen" ) == -2 && whState.r_borderlessFullscreen->integer ) {
		const SDL_DisplayMode *desktopMode = WH_GetDesktopDisplayMode( display );
		if ( !desktopMode ) {
			return qfalse;
		}
		*fullscreenModeOut = *desktopMode;
		*borderlessOut = qtrue;
		if ( verbose ) {
			Com_Printf( "Fullscreen: Using borderless %dx%d at %g Hz with %g pixel density\n",
				fullscreenModeOut->w, fullscreenModeOut->h, fullscreenModeOut->refresh_rate,
				fullscreenModeOut->pixel_density );
		}
		return qtrue;
	}
#endif

	requestedRefresh = Cvar_VariableIntegerValue( "r_displayRefresh" );
#ifdef CMOD_HIGH_DPI
	highDpi = Cvar_VariableIntegerValue( "r_highDpi" ) != 0;
#endif
	// Accept supported dimensions larger than requested, matching the renderer's fallback.
	if ( !SDL_GetClosestFullscreenDisplayMode( display, width, height,
			requestedRefresh, highDpi, fullscreenModeOut ) ) {
		Com_Printf( S_COLOR_YELLOW "Warning: WH_SelectFullscreenMode->SDL_GetClosestFullscreenDisplayMode() "
			"failed for %dx%d at %g Hz: %s\n", width, height, requestedRefresh, SDL_GetError() );
		return qfalse;
	}

	if ( verbose ) {
			Com_Printf( "Fullscreen: Requested exclusive %dx%d at %g Hz\n", width, height, requestedRefresh );
			Com_Printf( "Fullscreen: Using exclusive %dx%d at %g Hz with %g pixel density\n",
				fullscreenModeOut->w, fullscreenModeOut->h, fullscreenModeOut->refresh_rate,
				fullscreenModeOut->pixel_density );
		}
	return qtrue;
}

// *************************************************************************************************
// Position Restoration
// *************************************************************************************************

#ifdef CMOD_RESTORE_WINDOW_POSITION
#define POSITION_RESTORE_ACTIVE ( ( whState.restartPositionSaved || whState.r_restoreWindowPosition->integer ) && \
		*whState.vid_xpos->string && *whState.vid_ypos->string )

/*
=================
WH_GetCurrentPosition

Returns the window center in SDL screen coordinates, or the display center in
fullscreen mode. Outputs are only set on success.
=================
*/
static qboolean WH_GetCurrentPosition( int *centerX, int *centerY ) {
	SDL_Window *window = GET_SDL_WINDOW;
	SDL_Rect rect;

	if ( !window ) {
		return qfalse;
	}

	// Use the actual window state; r_fullscreen may already request a different mode.
	if ( SDL_GetWindowFlags( window ) & SDL_WINDOW_FULLSCREEN ) {
		SDL_DisplayID display = SDL_GetDisplayForWindow( window );
		if ( !display ) {
			WH_DebugMessage( "WH_GetCurrentPosition->SDL_GetDisplayForWindow() failed: %s", SDL_GetError() );
			return qfalse;
		}
		if ( !SDL_GetDisplayBounds( display, &rect ) ) {
			WH_DebugMessage( "WH_GetCurrentPosition->SDL_GetDisplayBounds() failed: %s", SDL_GetError() );
			return qfalse;
		}
		if ( SDL_GetWindowFullscreenMode( window ) ) {
			// Width and height need to be in terms of the desktop mode pixel density, but
			// SDL_GetDisplayBounds can use the pixel density of the current exclusive mode,
			// espcially on Wayland.
			const SDL_DisplayMode *desktopMode = WH_GetDesktopDisplayMode( display );
			if ( !desktopMode ) {
				*centerX = rect.x;
				*centerY = rect.y;
				return qtrue;
			}
			rect.w = desktopMode->w;
			rect.h = desktopMode->h;
		}
	} else {
		if ( !SDL_GetWindowPosition( window, &rect.x, &rect.y ) ) {
			WH_DebugMessage( "WH_GetCurrentPosition->SDL_GetWindowPosition() failed: %s", SDL_GetError() );
			return qfalse;
		}
		// Use window coordinates, not the drawable's pixel dimensions.
		if ( !SDL_GetWindowSize( window, &rect.w, &rect.h ) ) {
			WH_DebugMessage( "WH_GetCurrentPosition->SDL_GetWindowSize() failed: %s", SDL_GetError() );
			return qfalse;
		}
	}

	if ( rect.w <= 0 || rect.h <= 0 ) {
		WH_DebugMessage( "WH_GetCurrentPosition - Cannot save position with invalid dimensions %ix%i", rect.w, rect.h );
		return qfalse;
	}

	*centerX = rect.x + rect.w / 2;
	*centerY = rect.y + rect.h / 2;
	return qtrue;
}
#endif

/*
=================
WH_GetInitDisplay

Returns display to use when initializing a window in windowed or fullscreen mode.
Returns 0 on error.
=================
*/
static SDL_DisplayID WH_GetInitDisplay( void ) {
	SDL_DisplayID display = 0;

#ifdef CMOD_RESTORE_WINDOW_POSITION
	if ( POSITION_RESTORE_ACTIVE ) {
		// Resolve against the current layout; SDL display IDs do not survive video shutdown.
		// SDL also selects the nearest display if the point is outside all displays.
		SDL_Point center;
		center.x = whState.vid_xpos->integer;
		center.y = whState.vid_ypos->integer;
		display = SDL_GetDisplayForPoint( &center );
		if ( !display ) {
			WH_DebugMessage( "WH_GetInitDisplay()->SDL_GetDisplayForPoint() failed: %s", SDL_GetError() );
		}
	}
#endif

	if( !display ) {
		display = SDL_GetPrimaryDisplay();
		if( !display ) {
			Com_Printf( S_COLOR_YELLOW "Warning: WH_GetInitDisplay()->SDL_GetPrimaryDisplay() failed: %s\n",
				SDL_GetError() );
		}
	}

	return display;
}

/*
=================
WH_GetInitWindowPosition

Returns SDL coordinates or SDL_WINDOWPOS_* values for window initialization.
Width and height are the dimensions of the new window.
=================
*/
static void WH_GetInitWindowPosition( SDL_DisplayID display, int width, int height,
		int *x, int *y, SDL_WindowFlags *flagsOut ) {
	*x = *y = SDL_WINDOWPOS_UNDEFINED;

#ifdef CMOD_RESTORE_WINDOW_POSITION
	if ( POSITION_RESTORE_ACTIVE && whState.vid_maximized->integer ) {
		*flagsOut |= SDL_WINDOW_MAXIMIZED;
	}
#endif

	if ( Cvar_VariableIntegerValue( "r_centerWindow" ) ) {
		*x = *y = SDL_WINDOWPOS_CENTERED_DISPLAY( display );

#ifdef CMOD_RESTORE_WINDOW_POSITION
		// Center the window on initial startup, not subsequent vid_restart.
		if ( !whState.restartPositionSaved ) {
			return;
		}
#endif
	}

#ifdef CMOD_RESTORE_WINDOW_POSITION
	if ( POSITION_RESTORE_ACTIVE ) {
		SDL_Rect bounds;
		int windowX, windowY;

		// Keep a centered fallback if bounds are unavailable or the saved placement cannot fit.
		*x = *y = SDL_WINDOWPOS_CENTERED_DISPLAY( display );

		if ( !SDL_GetDisplayUsableBounds( display, &bounds ) ) {
			WH_DebugMessage( "WH_GetInitWindowPosition->SDL_GetDisplayUsableBounds() failed: %s", SDL_GetError() );
			return;
		}
		if ( width <= 0 || height <= 0 || bounds.w <= 0 || bounds.h <= 0 ) {
			return;
		}

		// Calculate window origin from the saved center coordinates
		windowX = whState.vid_xpos->integer - width / 2;
		windowY = whState.vid_ypos->integer - height / 2;

		// Leave the window centered if any part is out of bounds
		if ( windowX < bounds.x || windowX > bounds.x + bounds.w - width ||
				windowY < bounds.y || windowY > bounds.y + bounds.h - height ) {
			return;
		}

		if ( !Cvar_VariableIntegerValue( "r_noborder" ) ) {
			// Leave space for the title bar
			const int minY = bounds.y + 32;
			windowY = MAX( windowY, minY );
			if ( windowY > bounds.y + bounds.h - height ) {
				return;
			}
		}

		*x = windowX;
		*y = windowY;

		WH_DebugMessage( "Restoring window position %ix%i on display %u", *x, *y, (unsigned int)display );
		return;
	}
#endif
}

// *************************************************************************************************
// Resize Handling
// *************************************************************************************************

#define WH_RESIZE_RESTART_DELAY 1000

#ifdef CMOD_FAST_RESIZE

// Does not guarantee resize request will succeed
#define FAST_RESIZE_AVAILABLE ( WH_ResizeModulesSupported() && whShared && whShared->R_ResizeRenderer )

/*
=================
FastResize_ResetVMSupport

Reset registration when a new UI or cgame VM is created.
=================
*/
static void FastResize_ResetVMSupport( const char *module ) {
	if ( !Q_stricmp( module, "ui" ) ) {
		whState.fastResize.uiSupportRegistered = qfalse;
	} else if ( !Q_stricmp( module, "cgame" ) ) {
		whState.fastResize.cgameSupportRegistered = qfalse;
	}
}

/*
=================
WH_ResizeModulesSupported
=================
*/
static qboolean WH_ResizeModulesSupported( void ) {
	qboolean uiSupported = whState.fastResize.uiSupportRegistered;
	qboolean cgameSupported = whState.fastResize.cgameSupportRegistered;
#ifdef CMOD_ENGINE_ASPECT_CORRECT
	uiSupported |= AspectCorrect_ModuleActive( VM_UI );
	cgameSupported |= AspectCorrect_ModuleActive( VM_CGAME );
#endif
	// Use the current VM pointers, so an unloaded cgame cannot block the menu.
	return ( !uivm || uiSupported ) && ( !cgvm || cgameSupported );
}

/*
=================
Stef_FastResize_GetResolution

Calling this function indicates VM support for fast resizing.
VM should continue to poll this function each frame.
=================
*/
void Stef_FastResize_GetResolution( vmType_t vm_type, int *width, int *height ) {
	if ( vm_type == VM_UI ) {
		whState.fastResize.uiSupportRegistered = qtrue;
	} else if ( vm_type == VM_CGAME ) {
		whState.fastResize.cgameSupportRegistered = qtrue;
	}

	if ( width && height ) {
#ifdef CMOD_ENGINE_ASPECT_CORRECT
		if ( AspectCorrect_ModuleActive( vm_type ) ) {
			*width = 640;
			*height = 480;
			return;
		}
#endif
		*width = cls.glconfig.vidWidth;
		*height = cls.glconfig.vidHeight;
	}
}

/*
=================
WH_TryFastResize
=================
*/
static resizeResult_t WH_TryFastResize( int width, int height ) {
	resizeResult_t result;

	if ( !FAST_RESIZE_AVAILABLE || ( width == whState.fastResize.failedWidth &&
			height == whState.fastResize.failedHeight ) ) {
		return RESIZE_FAILED;
	}
	result = whShared->R_ResizeRenderer( width, height );
	if ( result != RESIZE_SUCCESS ) {
		// Avoid repeating expensive allocation failures while awaiting a restart.
		whState.fastResize.failedWidth = width;
		whState.fastResize.failedHeight = height;
		return result;
	}

	// Update the dimensions and preserve the fullscreen state set by SDL events.
	cls.glconfig.vidWidth = width;
	cls.glconfig.vidHeight = height;

	// Roughly emulate the r_customPixelAspect behavior...
	// The windowAspect value is theoretically accessible to the cgame and ui but doesn't
	// seem to be used for anything in EF in practice.
	{
		float customAspect = 1.0f;
#ifdef CMOD_RESOLUTION_HANDLING
		int mode = Cvar_VariableIntegerValue( cls.glconfig.isFullscreen ? "r_modeFullscreen" : "r_mode" );
#else
		int mode = Cvar_VariableIntegerValue( "r_mode" );
#endif
		if ( mode == -1 ) {
			customAspect = Cvar_VariableValue( "r_customPixelAspect" );
		}
		cls.glconfig.windowAspect = (float)width / ( (float)height * customAspect );
		whShared->rend_glconfig->windowAspect = cls.glconfig.windowAspect;
	}

	WH_DebugMessage( "Live resize to %ix%i pixels", width, height );
	return RESIZE_SUCCESS;
}

#endif	// CMOD_FAST_RESIZE

/*
=================
WH_ResetResizeState

Reset resize tracking.
=================
*/
static void WH_ResetResizeState( void ) {
	whState.resizeRestart.pending = qfalse;
#ifdef CMOD_FAST_RESIZE
	whState.fastResize.failedWidth = 0;
	whState.fastResize.failedHeight = 0;
#endif
}

/*
=================
WH_CheckResize

Poll the drawable after input processing and before rendering the client frame.
Return qtrue if video needs to restart this frame.
=================
*/
static qboolean WH_CheckResize( void ) {
	SDL_Window *window = GET_SDL_WINDOW;
	int width, height;
	unsigned int time;

	if ( !whState.initialized || !cls.rendererStarted || !window ) {
		return qfalse;
	}
	if ( CL_VideoRecording() || ( SDL_GetWindowFlags( window ) & SDL_WINDOW_MINIMIZED ) ||
			!SDL_GetWindowSizeInPixels( window, &width, &height ) || width <= 0 || height <= 0 ) {
		whState.resizeRestart.pending = qfalse;
		return qfalse;
	}
	if ( width == cls.glconfig.vidWidth && height == cls.glconfig.vidHeight ) {
		WH_ResetResizeState();
		return qfalse;
	}

#ifdef CMOD_FAST_RESIZE
	switch ( WH_TryFastResize( width, height ) ) {
		case RESIZE_SUCCESS:
			WH_ResetResizeState();
			return qfalse;
		case RESIZE_RESTART_REQUIRED:
			// Block this and subsequent screen updates until the renderer is restarted.
			whState.fastResize.restartRequired = qtrue;
			whState.resizeRestart.pending = qfalse;
			// Save any pending window size before shutdown discards it.
			WH_CheckResizeSave( qtrue );
			return qtrue;
		case RESIZE_FAILED:
			break;
	}
#endif

	time = (unsigned int)Sys_Milliseconds();
	if ( !whState.resizeRestart.pending || width != whState.resizeRestart.pendingWidth ||
			height != whState.resizeRestart.pendingHeight ) {
		whState.resizeRestart.pending = qtrue;
		whState.resizeRestart.pendingWidth = width;
		whState.resizeRestart.pendingHeight = height;
		whState.resizeRestart.pendingTime = time;
	} else if ( time - whState.resizeRestart.pendingTime >= WH_RESIZE_RESTART_DELAY ) {
		// Keep the elapsed delay for a retry at this size if the restart is interrupted.
		WH_DebugMessage( "Restarting for resize to %ix%i", width, height );
		return qtrue;
	}
	return qfalse;
}

// *************************************************************************************************
// Fullscreen Switching
// *************************************************************************************************

#define IS_WINDOW_FULLSCREEN ( !!( SDL_GetWindowFlags( SDL_window ) & SDL_WINDOW_FULLSCREEN ) )

/*
=================
WH_RecordFullscreenState

Update all the variables that reflect fullscreen state.
=================
*/
static void WH_RecordFullscreenState( qboolean isFullscreen ) {
	cls.glconfig.isFullscreen = isFullscreen;
	Cvar_Set( "r_fullscreen", isFullscreen ? "1" : "0" );

	// Update displayFrequency field (probably only used for diagnostics)
	cls.glconfig.displayFrequency = 0;
	if ( isFullscreen ) {
		SDL_Window *window = GET_SDL_WINDOW;
		if ( WH_WARN_ASSERT( window ) ) {
			const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode( SDL_GetDisplayForWindow( window ) );
			if ( WH_WARN_ASSERT( mode ) ) {
				cls.glconfig.displayFrequency = (int)( mode->refresh_rate + 0.5f );
			}
		}
	}

	// Update renderer glconfig copy
	if ( WH_WARN_ASSERT( whShared && whShared->rend_glconfig ) ) {
		whShared->rend_glconfig->isFullscreen = isFullscreen;
		whShared->rend_glconfig->displayFrequency = cls.glconfig.displayFrequency;
	}
}

#ifdef CMOD_FAST_FULLSCREEN_SWITCH
/*
=================
WH_UpdateFullscreenMode

Update SDL fullscreen mode ahead of fullscreen switch so exclusive fullscreen
gets the correct monitor and configuration. Returns qtrue on success.
=================
*/
static qboolean WH_UpdateFullscreenMode( void ) {
	qboolean borderless = qtrue;
	SDL_DisplayMode fullscreenMode;

	// For now just fall back to borderless if CMOD_RESOLUTION_HANDLING is unset
	// because we need the GLimp_GetDisplaySizeForMode function
	// (This happens on Emscripten which only supports borderless anyway)
#ifdef CMOD_RESOLUTION_HANDLING
	SDL_Window *SDL_window = GET_SDL_WINDOW;
	int width = 0;
	int height = 0;
	float aspect;

	if ( !WH_WARN_ASSERT( SDL_window ) ) {
		return qfalse;
	}

	SDL_DisplayID display = SDL_GetDisplayForWindow( SDL_window );
	if ( !display ) {
		WH_DebugMessage( "WH_UpdateFullscreenMode->SDL_GetDisplayForWindow failed" );
		return qfalse;
	}

	if ( !whShared->GLimp_GetDisplaySizeForMode( R_MODE_AUTO, qtrue, display,
			&width, &height, &aspect, whState.whDebug->integer ? qtrue : qfalse ) ) {
		WH_DebugMessage( "WH_UpdateFullscreenMode could not determine desktop mode for display %u",
			(unsigned int)display );
		return qfalse;
	}

	if ( !WH_SelectFullscreenMode( display, width, height, &fullscreenMode, &borderless,
			whState.whDebug->integer ? qtrue : qfalse ) ) {
		WH_DebugMessage( "WH_UpdateFullscreenMode->WH_SelectFullscreenMode failed" );
		return qfalse;
	}

	if( !SDL_SetWindowFullscreenMode( SDL_window, borderless ? NULL : &fullscreenMode ) ) {
		WH_DebugMessage( "WH_UpdateFullscreenMode->SDL_SetWindowFullscreenMode failed" );
		return qfalse;
	}
#endif

	return qtrue;
}

/*
=================
WH_SwitchFullscreen

Switch into or out of fullscreen. Returns qtrue on success.
=================
*/
static qboolean WH_SwitchFullscreen( qboolean fullscreen ) {
	SDL_Window *SDL_window = GET_SDL_WINDOW;
	if ( !WH_WARN_ASSERT ( SDL_window ) ) {
		return qfalse;
	}
	if ( !SDL_SetWindowFullscreen( SDL_window, fullscreen ) ) {
		WH_DebugMessage( "WH_SwitchFullscreen->SDL_SetWindowFullscreen failed" );
		return qfalse;
	}
	if ( !SDL_SyncWindow( SDL_window ) ) {
		WH_DebugMessage( "WH_SwitchFullscreen->SDL_SyncWindow failed" );
		return qfalse;
	}
	if ( IS_WINDOW_FULLSCREEN != fullscreen ) {
		WH_DebugMessage( "WH_SwitchFullscreen failed to confirm fullscreen %s",
			fullscreen ? "enabled" : "disabled" );
		return qfalse;
	}
	// Workaround for apparent SDL bug causing intermittent stuck visible cursor on Windows
	if ( SDL_GetKeyboardFocus() == SDL_window && SDL_GetWindowRelativeMouseMode( SDL_window ) ) {
		int width, height;
		float x, y;
		SDL_GetMouseState( &x, &y );
		// SDL checks this position on button events even in relative mode. A position left
		// outside the resized window makes the first click clear mouse focus and show the cursor.
		if ( SDL_GetWindowSize( SDL_window, &width, &height ) && width > 0 && height > 0 &&
				( x < 0 || x >= width || y < 0 || y >= height ) ) {
			SDL_WarpMouseInWindow( SDL_window, width / 2, height / 2 );
		}
	}
	WH_DebugMessage( "WH_SwitchFullscreen successfully set fullscreen %s",
		fullscreen ? "enabled" : "disabled" );
	return qtrue;
}
#endif

/*
=================
WH_CheckFullscreen

Return qtrue if the requested fullscreen change requires a video restart.
=================
*/
static qboolean WH_CheckFullscreen( void ) {
	SDL_Window *SDL_window = GET_SDL_WINDOW;
	if ( SDL_window ) {
		qboolean fullscreen = IS_WINDOW_FULLSCREEN;
		if ( fullscreen != cls.glconfig.isFullscreen ) {
			// SDL-triggered switch
			WH_DebugMessage( "WH_CheckFullscreen recording OS-triggered fullscreen %s.",
				fullscreen ? "enabled" : "disabled" );
			WH_RecordFullscreenState( fullscreen );
		} else if ( !!Cvar_VariableIntegerValue( "r_fullscreen" ) != fullscreen ) {
			// User requested switch
			qboolean requestedFullscreen = !fullscreen;
			if ( requestedFullscreen && Cvar_VariableIntegerValue( "in_nograb" ) ) {
				Com_Printf( "Fullscreen not allowed with in_nograb 1\n" );
				Cvar_Set( "r_fullscreen", "0" );
				return qfalse;
			}
			if ( CL_VideoRecording() ) {
				return qfalse;
			}

#ifdef CMOD_FAST_FULLSCREEN_SWITCH
			if ( FAST_RESIZE_AVAILABLE && !whState.failedFullscreenSwitch ) {
				if ( requestedFullscreen && !WH_UpdateFullscreenMode() ) {
					whState.failedFullscreenSwitch = qtrue;
					goto restart;
				}
				if ( !WH_SwitchFullscreen( requestedFullscreen ) ) {
					whState.failedFullscreenSwitch = qtrue;
					goto restart;
				}
				WH_DebugMessage( "WH_CheckFullscreen successful switch to fullscreen %s.",
					requestedFullscreen ? "enabled" : "disabled" );
				WH_RecordFullscreenState( requestedFullscreen );
				return qfalse;
			}
#endif

			restart:
			WH_DebugMessage( "Requesting vid_restart due to r_fullscreen change" );
			return qtrue;
		}
	}
	return qfalse;
}

// *************************************************************************************************
// Cursor Handling
// *************************************************************************************************

#ifdef CMOD_FREE_MENU_CURSOR

// Must match UI module
#define CURSOR_FLAG_ENGINE_MANAGED 1	// Engine supplies the cursor coordinates
#define CURSOR_FLAG_UI_DRAWN 2			// UI draws the cursor at the coordinates supplied by the engine
#define CURSOR_FLAG_OUT_OF_WINDOW 4		// Engine estimates the cursor is out of window (Optional info for UI)

/*
=================
WH_ClearCursorIcon
=================
*/
static void WH_ClearCursorIcon( void ) {
	// Destroying the active SDL cursor also restores the system cursor.
	SDL_DestroyCursor( whState.cursorIcon.cursor );
	Com_Memset( &whState.cursorIcon, 0, sizeof( whState.cursorIcon ) );
}

/*
=================
WH_ScaleCursorImage
=================
*/
static SDL_Surface *WH_ScaleCursorImage( SDL_Surface *source, int width, int height, float gamma ) {
	SDL_Surface *surface = SDL_ScaleSurface( source, width, height, SDL_SCALEMODE_LINEAR );
	byte table[256];
	int i, x, y;
	if ( !surface || gamma == 1.0f ) {
		return surface;
	}
	for ( i = 0; i < 256; ++i ) {
		table[i] = (byte)( 255.0 * pow( i / 255.0, 1.0 / gamma ) + 0.5 );
	}
	for ( y = 0; y < surface->h; ++y ) {
		byte *p = (byte *)surface->pixels + y * surface->pitch;
		for ( x = 0; x < surface->w; ++x, p += 4 ) {
			p[0] = table[p[0]];
			p[1] = table[p[1]];
			p[2] = table[p[2]];
		}
	}
	return surface;
}

/*
=================
WH_CreateCursorIcon
=================
*/
static SDL_Cursor *WH_CreateCursorIcon( const char *path, int cursorWidth, int cursorHeight,
		int hotX, int hotY, SDL_Point pixelSize, float gamma ) {
	int width, height;
	byte *pixels;
	SDL_Surface *source, *base;
	SDL_Cursor *cursor = NULL;

	pixels = whShared->LoadCursorImage( path, &width, &height );
	if ( !pixels ) {
		return NULL;
	}
	WH_DebugMessage( "Creating cursor '%s' from %ix%i source pixels, logical size %ix%i, "
			"target %ix%i pixels, hotspot (%i, %i), gamma %g", path, width, height,
			cursorWidth, cursorHeight, pixelSize.x, pixelSize.y, hotX, hotY, gamma );
	if ( width <= 0 || width > INT_MAX / 4 || height <= 0 ) {
		Z_Free( pixels );
		return NULL;
	}
	source = SDL_CreateSurfaceFrom( width, height, SDL_PIXELFORMAT_RGBA32, pixels, width * 4 );
	if ( !source ) {
		Z_Free( pixels );
		return NULL;
	}
	base = WH_ScaleCursorImage( source, cursorWidth, cursorHeight, gamma );
	if ( base ) {
		// SDL takes the cursor size and hotspot from the base image in window coordinates.
		if ( pixelSize.x > cursorWidth || pixelSize.y > cursorHeight ) {
			SDL_Surface *alternate = WH_ScaleCursorImage( source, pixelSize.x, pixelSize.y, gamma );
			if ( !alternate || !SDL_AddSurfaceAlternateImage( base, alternate ) ) {
				WH_DebugMessage( "Could not prepare high-DPI cursor image for '%s' (%s), using base image",
						path, SDL_GetError() );
			}
			SDL_DestroySurface( alternate );
		}
		cursor = SDL_CreateColorCursor( base, hotX, hotY );
		if ( !cursor && SDL_SurfaceHasAlternateImages( base ) ) {
			WH_DebugMessage( "Could not create cursor '%s' with high-DPI image (%s), retrying with base image",
					path, SDL_GetError() );
			SDL_RemoveSurfaceAlternateImages( base );
			cursor = SDL_CreateColorCursor( base, hotX, hotY );
		}
		if ( cursor ) {
			WH_DebugMessage( "Created cursor '%s' with %s", path,
					SDL_SurfaceHasAlternateImages( base ) ? "base and high-DPI images" : "base image only" );
		}
		SDL_DestroySurface( base );
	}
	SDL_DestroySurface( source );
	Z_Free( pixels );
	return cursor;
}

/*
=================
WH_RestoreSystemCursor
=================
*/
static void WH_RestoreSystemCursor( void ) {
	if ( whState.cursorIcon.cursor && SDL_GetCursor() == whState.cursorIcon.cursor ) {
		SDL_SetCursor( SDL_GetDefaultCursor() );
	}
}

/*
=================
WH_UpdateCursorIcon

Returns qtrue on success.
=================
*/
static qboolean WH_UpdateCursorIcon( SDL_Window *window ) {
	qboolean uiDrawn = ( whState.menuCursor.cursorMode & CURSOR_FLAG_UI_DRAWN ) != 0;
	const char *path = uiDrawn ? "" : whState.menuCursor.iconPath;
	int width = 0, height = 0, hotX = 0, hotY = 0;
	SDL_Point pixelSize = { 0, 0 };
	float gamma = 1.0f;

	if ( whState.menuCursor.cmod_menuCursorSystemPointer->integer || ( Key_GetCatcher() & KEYCATCH_CONSOLE ) ) {
		// Keep OS cursor mode active, but draw the regular system cursor.
		WH_RestoreSystemCursor();
		return qtrue;
	}

	if ( !uiDrawn ) {
		float scale;
		if ( !path[0] || !cls.rendererStarted || !window || !whShared->LoadCursorImage ) {
			return qfalse;
		}

		// Convert render pixels to SDL window coordinates, limiting the longest side to 256.
		scale = fminf( 1.0f / whState.menuCursor.pixelDensity,
				256.0f / MAX( whState.menuCursor.renderWidth, whState.menuCursor.renderHeight ) );
		width = MAX( 1, (int)( whState.menuCursor.renderWidth * scale + 0.5f ) );
		height = MAX( 1, (int)( whState.menuCursor.renderHeight * scale + 0.5f ) );
		pixelSize.x = MAX( 1, (int)( width * whState.menuCursor.pixelDensity + 0.5f ) );
		pixelSize.y = MAX( 1, (int)( height * whState.menuCursor.pixelDensity + 0.5f ) );
		hotX = (int)Com_Clamp( 0, width - 1, whState.menuCursor.renderHotX * scale + 0.5f );
		hotY = (int)Com_Clamp( 0, height - 1, whState.menuCursor.renderHotY * scale + 0.5f );
		gamma = fminf( 1.5f, fmaxf( 1.0f, Cvar_VariableValue( "r_gamma" ) ) );
	}

	if ( !whState.cursorIcon.cursor || Q_stricmp( path, whState.cursorIcon.path ) ||
			width != whState.cursorIcon.width || height != whState.cursorIcon.height ||
			pixelSize.x != whState.cursorIcon.pixelSize.x || pixelSize.y != whState.cursorIcon.pixelSize.y ||
			hotX != whState.cursorIcon.hotX || hotY != whState.cursorIcon.hotY || gamma != whState.cursorIcon.gamma ) {
		WH_ClearCursorIcon();
		if ( uiDrawn ) {
			// An 8x1 bitmap with zero data and mask is fully transparent.
			const byte bits = 0;
			WH_DebugMessage( "Creating transparent 8x1 cursor for the UI-drawn pointer" );
			whState.cursorIcon.cursor = SDL_CreateCursor( &bits, &bits, 8, 1, 0, 0 );
		} else {
			whState.cursorIcon.cursor = WH_CreateCursorIcon( path, width, height, hotX, hotY, pixelSize, gamma );
		}
		if ( !whState.cursorIcon.cursor ) {
			WH_DebugMessage( "Could not create cursor (%s)", uiDrawn ? "transparent" : path );
			return qfalse;
		}
		Q_strncpyz( whState.cursorIcon.path, path, sizeof( whState.cursorIcon.path ) );
		whState.cursorIcon.width = width;
		whState.cursorIcon.height = height;
		whState.cursorIcon.pixelSize = pixelSize;
		whState.cursorIcon.hotX = hotX;
		whState.cursorIcon.hotY = hotY;
		whState.cursorIcon.gamma = gamma;
	}
	if ( SDL_GetCursor() != whState.cursorIcon.cursor && !SDL_SetCursor( whState.cursorIcon.cursor ) ) {
		WH_ClearCursorIcon();
	}
	return whState.cursorIcon.cursor != NULL;
}

/*
=================
WH_SetCursorDrawMode
=================
*/
static void WH_SetCursorMode( int cursorMode ) {
	if ( !cursorMode && whState.menuCursor.cursorMode ) {
		WH_RestoreSystemCursor();
		SDL_ResetHint( SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH );
	} else if ( cursorMode && !whState.menuCursor.cursorMode ) {
		// A click that focuses the menu can also select an item.
		SDL_SetHint( SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1" );
	}
	whState.menuCursor.cursorMode = cursorMode;
}

/*
=================
WH_CursorResetVMSupport
=================
*/
static void WH_CursorResetVMSupport( const char *module ) {
	if ( !Q_stricmp( module, "ui" ) ) {
		WH_SetCursorMode( 0 );
		WH_ClearCursorIcon();
		whState.menuCursor.error = qfalse;
	}
}

/*
=================
WH_CursorFrame
=================
*/
static void WH_CursorFrame( SDL_Window *window ) {
	if ( whState.menuCursor.cursorMode && !( Key_GetCatcher() & KEYCATCH_UI ) ) {
		WH_SetCursorMode( 0 );
	}

	if ( whState.menuCursor.cursorMode && !WH_UpdateCursorIcon( window ) ) {
		WH_SetCursorMode( 0 );
		whState.menuCursor.error = true;
	}
}

/*
=================
Stef_MenuCursor_Update

UI requests CURSOR_FLAG_ENGINE_MANAGED if it wants released cursor mode.
UI can also request CURSOR_FLAG_UI_DRAWN if it prefers to draw its own cursor.

The engine returns the granted flags. If CURSOR_FLAG_ENGINE_MANAGED is
returned the UI should get the cursor location from the x and y outputs.
If CURSOR_FLAG_UI_DRAWN is returned the UI should also draw the cursor at
this location.

Notes:
- The UI does not need to provide the icon path, dimensions, and hotspot if
requesting CURSOR_FLAG_UI_DRAWN.
- The engine may omit CURSOR_FLAG_UI_DRAWN even if it was requested
(e.g. due to console down, touch input active, etc.)
- The engine may pass CURSOR_FLAG_UI_DRAWN even if not requested.
- All positions and sizes are in terms of glconfig dimensions.
=================
*/
int Stef_MenuCursor_Update( int requestFlags, const char *image, float width, float height,
		float hotX, float hotY, float *x, float *y ) {
	SDL_Window *window = GET_SDL_WINDOW;
	int windowWidth, windowHeight;
	float mouseX, mouseY;
	float density = 0.0f;
	qboolean outOfWindow = qfalse;
	int cursorMode = 0;

	// Select draw mode
	if ( requestFlags & CURSOR_FLAG_ENGINE_MANAGED ) {
		if ( !( requestFlags & CURSOR_FLAG_UI_DRAWN ) && image && *image &&
				!whState.menuCursor.cmod_menuCursorUIDraw->integer ) {
			qboolean validIconGeometry = width > 0.0f && height > 0.0f &&
				isfinite( width ) && isfinite( height ) && isfinite( hotX ) && isfinite( hotY );
			if ( validIconGeometry ) {
				cursorMode = CURSOR_FLAG_ENGINE_MANAGED;
			}
		}
		if ( !cursorMode ) {
			cursorMode = CURSOR_FLAG_ENGINE_MANAGED | CURSOR_FLAG_UI_DRAWN;
		}
	}

	// Check disable conditions
	if ( cursorMode && ( !x || !y || !IN_MouseAvailable() ||
			!whState.menuCursor.cmod_menuCursorRelease->integer || !WH_WARN_ASSERT( window ) ||
			!WH_WARN_ASSERT( Key_GetCatcher() & KEYCATCH_UI ) || whState.menuCursor.error ||
			CL_VideoRecording() || WH_FullscreenMouseCapture() ) ) {
		cursorMode = 0;
	}

#ifdef CMOD_ENGINE_ASPECT_CORRECT
	if ( cursorMode && AspectCorrect_ModuleActive( VM_UI ) ) {
		// Currently not supported
		cursorMode = 0;
	}
#endif

	if ( cursorMode ) {
		density = SDL_GetWindowPixelDensity( window );
		if ( !isfinite( density ) || density <= 0.0f ) {
			cursorMode = 0;
		}
	}

	if ( cursorMode ) {
		if ( SDL_GetWindowRelativeMouseMode( window ) ) {
			// IN_Frame->IN_DeactivateMouse can release and center the mouse one frame after
			// the grant. Report that center now so the active menu item doesn't flicker.
			*x = cls.glconfig.vidWidth * 0.5f;
			*y = cls.glconfig.vidHeight * 0.5f;

		} else {
			// Get mouse position
			SDL_GetMouseState( &mouseX, &mouseY );

			// Check for out of window state
			// SDL can retain mouse focus while a pressed button is dragged outside
			outOfWindow = !window || SDL_GetMouseFocus() != window ||
				!SDL_GetWindowSize( window, &windowWidth, &windowHeight ) ||
				!( mouseX >= 0.0f && mouseX < windowWidth && mouseY >= 0.0f && mouseY < windowHeight );

			*x = mouseX * density;
			*y = mouseY * density;
		}
	}

	// Store icon parameters
	if ( cursorMode & CURSOR_FLAG_ENGINE_MANAGED ) {
		Q_strncpyz( whState.menuCursor.iconPath, image ? image : "", sizeof( whState.menuCursor.iconPath ) );
		whState.menuCursor.renderWidth = width;
		whState.menuCursor.renderHeight = height;
		whState.menuCursor.renderHotX = hotX;
		whState.menuCursor.renderHotY = hotY;
		whState.menuCursor.pixelDensity = density;
	}

	WH_SetCursorMode( cursorMode );

	if ( cursorMode & CURSOR_FLAG_UI_DRAWN ) {
		if ( outOfWindow || ( Key_GetCatcher() & KEYCATCH_CONSOLE ) ||
				whState.menuCursor.cmod_menuCursorSystemPointer->integer ) {
			cursorMode &= ~CURSOR_FLAG_UI_DRAWN;
		}
	}
	if ( outOfWindow ) {
		cursorMode |= CURSOR_FLAG_OUT_OF_WINDOW;
	}
	return cursorMode;
}

#endif  // CMOD_FREE_MENU_CURSOR

// *************************************************************************************************
// Debug Commands
// *************************************************************************************************

#ifdef WH_DEBUG_COMMANDS
/*
=================
WH_ShowDisplaysCmd
=================
*/
static void WH_ShowDisplaysCmd( void ) {
	int count, i;
	SDL_DisplayID *displays = SDL_GetDisplays( &count );
	SDL_Window *window = GET_SDL_WINDOW;

	if ( !displays ) {
		Com_Printf( "SDL_GetDisplays() failed: %s\n", SDL_GetError() );
	} else {
		Com_Printf( "SDL displays (%i):\n", count );
		for ( i = 0; i < count; ++i ) {
			const char *name = SDL_GetDisplayName( displays[i] );
			Com_Printf( "  SDL display ID %u: %s\n", (unsigned int)displays[i], name ? name : "<unknown>" );
		}
		SDL_free( displays );
	}

	if ( window ) {
		SDL_DisplayID display = SDL_GetDisplayForWindow( window );
		if ( display ) {
			Com_Printf( "Current window SDL display ID: %u\n", (unsigned int)display );
		} else {
			Com_Printf( "SDL_GetDisplayForWindow() failed: %s\n", SDL_GetError() );
		}
	} else {
		Com_Printf( "Current window SDL display ID: unavailable (no window)\n" );
	}
}

/*
=================
WH_PrintDisplayMode
=================
*/
static void WH_PrintDisplayMode( const SDL_DisplayMode *mode ) {
	Com_Printf( "  width: %i, height: %i, pixel density: %g, refresh rate: %g Hz\n",
		mode->w, mode->h, mode->pixel_density, mode->refresh_rate );
}

/*
=================
WH_ShowModesCmd
=================
*/
static void WH_ShowModesCmd( void ) {
	const char *arg;
	char *end;
	unsigned long displayValue;
	SDL_DisplayID display;
	const SDL_DisplayMode *desktopMode;
	SDL_DisplayMode **fullscreenModes;
	int count, i;

	if ( Cmd_Argc() != 2 ) {
		Com_Printf( "Usage: wh_show_modes <SDL display ID> (see wh_show_displays)\n" );
		return;
	}

	arg = Cmd_Argv( 1 );
	errno = 0;
	displayValue = strtoul( arg, &end, 10 );
	if ( arg[0] < '0' || arg[0] > '9' || *end || errno == ERANGE ||
		!displayValue || displayValue > SDL_MAX_UINT32 ) {
		Com_Printf( "Invalid SDL display ID: %s\n", arg );
		return;
	}
	display = (SDL_DisplayID)displayValue;

	Com_Printf( "SDL display ID %u:\n", (unsigned int)display );
	desktopMode = SDL_GetDesktopDisplayMode( display );
	if ( desktopMode ) {
		Com_Printf( "Desktop mode:\n" );
		WH_PrintDisplayMode( desktopMode );
	} else {
		Com_Printf( "SDL_GetDesktopDisplayMode() failed: %s\n", SDL_GetError() );
	}

	fullscreenModes = SDL_GetFullscreenDisplayModes( display, &count );
	if ( !fullscreenModes ) {
		Com_Printf( "SDL_GetFullscreenDisplayModes() failed: %s\n", SDL_GetError() );
		return;
	}

	Com_Printf( "Fullscreen modes (%i):\n", count );
	for ( i = 0; i < count; ++i ) {
		WH_PrintDisplayMode( fullscreenModes[i] );
	}
	SDL_free( fullscreenModes );
}
#endif  // WH_DEBUG_COMMANDS

// *************************************************************************************************
// Interface Functions
// *************************************************************************************************

/*
=================
Stef_WindowHandling_OnInputFrame

Decides whether to capture or show the cursor.
=================
*/
window_handling_frame_output_t Stef_WindowHandling_OnInputFrame( qboolean loading ) {
	SDL_Window *SDL_window = GET_SDL_WINDOW;
	window_handling_frame_output_t output;
	Com_Memset( &output, 0, sizeof( output ) );
	WH_ERR_ASSERT( whState.initialized );
	WH_ERR_ASSERT( SDL_window );

#ifdef CMOD_FREE_MENU_CURSOR
	WH_CursorFrame( SDL_window );
	if ( whState.menuCursor.cursorMode ) {
		output.grabCursor = qfalse;
		output.showCursor = qtrue;
		return output;
	}
#endif

	if( ( Key_GetCatcher( ) & KEYCATCH_CONSOLE ) && !WH_FullscreenMouseCapture() )
	{
		// Console is down in windowed mode
		output.grabCursor = qfalse;
	}
	else if( loading && !WH_FullscreenMouseCapture() )
	{
		// Loading in windowed mode
		output.grabCursor = qfalse;
	}
	else if( !SDL_window || !( SDL_GetWindowFlags( SDL_window ) & SDL_WINDOW_INPUT_FOCUS ) )
	{
		// Window not got focus
		output.grabCursor = qfalse;
	}
	else
		output.grabCursor = qtrue;

	if ( !output.grabCursor ) {
		output.showCursor = !WH_FullscreenMouseCapture();
	}

	return output;
}

/*
=================
Stef_WindowHandling_UpdateScreen

Only call from CL_Frame. VMs can call SCR_UpdateScreen while loading assets.
=================
*/
void Stef_WindowHandling_UpdateScreen( void ) {
	qboolean canRestart = com_frameNumber >= whState.vidRestartRetryFrame;

#ifdef CMOD_FAST_RESIZE
	if ( whState.fastResize.restartRequired ) {
		if ( canRestart ) {
			WH_TriggerVidRestart();
		}
		return;
	}
#endif

	WH_CheckResizeSave( qfalse );
	if ( canRestart && ( WH_CheckFullscreen() || WH_CheckResize() ) ) {
		WH_TriggerVidRestart();
		return;
	}

	SCR_UpdateScreen();
}

#ifdef CMOD_FAST_RESIZE
/*
=================
Stef_WindowHandling_ResizeRestartRequired
=================
*/
qboolean Stef_WindowHandling_ResizeRestartRequired( void ) {
	return whState.fastResize.restartRequired;
}
#endif

/*
=================
Stef_WindowHandling_OnVMCreate
=================
*/
void Stef_WindowHandling_OnVMCreate( const char *module ) {
#ifdef CMOD_FAST_RESIZE
	FastResize_ResetVMSupport( module );
#endif
#ifdef CMOD_FREE_MENU_CURSOR
	WH_CursorResetVMSupport( module );
#endif
}

/*
=================
Stef_WindowHandling_OnEvent

Returns qtrue to suppress normal handling of event.
=================
*/
qboolean Stef_WindowHandling_OnEvent( void *event ) {
	SDL_Event *e = event;
	WH_ERR_ASSERT( whState.initialized );

	switch( e->type )
	{
		case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
		case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
			return qtrue;

		case SDL_EVENT_WINDOW_RESIZED:
			whState.resizeSavePending = Sys_Milliseconds() + 200;
			return qtrue;

		case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
			// The pre-render poll handles the latest drawable size, including DPI changes.
			return qtrue;

	}

	return qfalse;
}

/*
=================
Stef_WindowHandling_OnGlimpInit
=================
*/
void Stef_WindowHandling_OnGlimpInit( windowHandlingShared_t *shared ) {
	WH_ERR_ASSERT( whState.initialized );
	whShared = shared;
	whState.vidRestartRetryFrame = 0;
#ifdef CMOD_FAST_RESIZE
	whState.fastResize.restartRequired = qfalse;
#endif
#ifdef CMOD_FAST_FULLSCREEN_SWITCH
	whState.failedFullscreenSwitch = qfalse;
#endif
	WH_ResetResizeState();

#ifdef CMOD_RESOLUTION_HANDLING
	// Register here so video restarts also apply latched changes.
	whState.r_borderlessFullscreen = Cvar_Get( "r_borderlessFullscreen", "0", CVAR_ARCHIVE | CVAR_LATCH );
#endif

	shared->WH_GetInitDisplay = WH_GetInitDisplay;
	shared->WH_SelectFullscreenMode = WH_SelectFullscreenMode;
	shared->WH_GetInitWindowPosition = WH_GetInitWindowPosition;
}

/*
=================
Stef_WindowHandling_OnGlimpShutdown
=================
*/
void Stef_WindowHandling_OnGlimpShutdown( void ) {
#ifdef CMOD_RESTORE_WINDOW_POSITION
	// Capture position before the window/video subsystem is destroyed.
	SDL_Window *SDL_window = GET_SDL_WINDOW;
	int xpos, ypos;
	if ( WH_WARN_ASSERT( SDL_window ) && WH_GetCurrentPosition( &xpos, &ypos ) ) {
		whState.restartPositionSaved = qtrue;
		Cvar_Set( "vid_xpos", va( "%i", xpos ) );
		Cvar_Set( "vid_ypos", va( "%i", ypos ) );
		Cvar_Set( "vid_maximized", ( SDL_GetWindowFlags( SDL_window ) & SDL_WINDOW_MAXIMIZED ) ? "1" : "0" );
		WH_DebugMessage( "Saved restart center %ix%i", xpos, ypos );
	}
#endif
#ifdef CMOD_FREE_MENU_CURSOR
	WH_SetCursorMode( 0 );
	WH_ClearCursorIcon();
#endif
	whState.resizeSavePending = qfalse;
	whShared = NULL;
}

/*
=================
Stef_WindowHandling_OnClientInit
=================
*/
void Stef_WindowHandling_OnClientInit( void ) {
	whState.initialized = qtrue;
	whState.whDebug = Cvar_Get( "wh_debug", "0", 0 );
	whState.cmod_cursorReleaseFullscreen = Cvar_Get( "cmod_cursorReleaseFullscreen", "-1", CVAR_ARCHIVE );
#ifdef CMOD_FREE_MENU_CURSOR
	whState.menuCursor.cmod_menuCursorRelease = Cvar_Get( "cmod_menuCursorRelease", "1", CVAR_ARCHIVE );
	whState.menuCursor.cmod_menuCursorSystemPointer = Cvar_Get( "cmod_menuCursorSystemPointer", "0", 0 );
	whState.menuCursor.cmod_menuCursorUIDraw = Cvar_Get( "cmod_menuCursorUIDraw", "0", 0 );
#endif
#ifdef CMOD_RESTORE_WINDOW_POSITION
	whState.r_restoreWindowPosition = Cvar_Get( "r_restoreWindowPosition", "1", CVAR_ARCHIVE );
	whState.vid_xpos = Cvar_Get( "vid_xpos", "", CVAR_ARCHIVE );
	whState.vid_ypos = Cvar_Get( "vid_ypos", "", CVAR_ARCHIVE );
	whState.vid_maximized = Cvar_Get( "vid_maximized", "0", CVAR_ARCHIVE );
#endif
#ifdef WH_DEBUG_COMMANDS
	Cmd_AddCommand( "wh_show_displays", WH_ShowDisplaysCmd );
	Cmd_AddCommand( "wh_show_modes", WH_ShowModesCmd );
#endif
}

/*
=================
Stef_WindowHandling_OnClientShutdown
=================
*/
void Stef_WindowHandling_OnClientShutdown( void ) {
	Com_Memset( &whState, 0, sizeof( whState ) );
#ifdef WH_DEBUG_COMMANDS
	Cmd_RemoveCommand( "wh_show_displays" );
	Cmd_RemoveCommand( "wh_show_modes" );
#endif
}

#endif
