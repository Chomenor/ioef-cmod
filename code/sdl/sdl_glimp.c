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

#ifdef CMOD_SDL3
#ifdef USE_INTERNAL_SDL_HEADERS
#	include "SDL3/SDL.h"
#else
#	include <SDL3/SDL.h>
#endif
#else
#ifdef USE_INTERNAL_SDL_HEADERS
#	include "SDL.h"
#else
#	include <SDL.h>
#endif
#endif

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#include "../renderercommon/tr_common.h"
#include "../sys/sys_local.h"
#include "sdl_icon.h"

#ifdef CMOD_WINDOW_HANDLING
#include "../cmod/window_handling_glimp.h"
static windowHandlingShared_t whShared;
#endif
#ifdef CMOD_SDL_RENDERER_INTERFACE
#include "../cmod/sdl/sdl3_renderer_import.h"
#endif

typedef enum
{
	RSERR_OK,

	RSERR_INVALID_FULLSCREEN,
	RSERR_INVALID_MODE,

	RSERR_UNKNOWN
} rserr_t;

SDL_Window *SDL_window = NULL;
static SDL_GLContext SDL_glContext = NULL;

#ifdef CMOD_GLIMP_SHUTDOWN_FIX
static void GLimp_ClearProcAddresses( void );
#endif

cvar_t *r_allowSoftwareGL; // Don't abort out if a hardware visual can't be obtained
cvar_t *r_allowResize; // make window resizable
cvar_t *r_centerWindow;
cvar_t *r_sdlDriver;
cvar_t *r_preferOpenGLES;
#ifdef CMOD_HIGH_DPI
static cvar_t *r_highDpi;
#endif
#ifdef CMOD_RESOLUTION_HANDLING
extern cvar_t *r_customPixelAspect;
cvar_t *r_modeFullscreen;
cvar_t *r_customWidthFullscreen;
cvar_t *r_customHeightFullscreen;
#endif
#ifdef CMOD_CLAMP_WINDOW_SIZE
cvar_t *r_clampWindowSize;
#endif

int qglMajorVersion, qglMinorVersion;
int qglesMajorVersion, qglesMinorVersion;

#ifdef CMOD_SDL3
typedef void (APIENTRYP qglActiveTextureARB_t) (GLenum texture);
typedef void (APIENTRYP qglClientActiveTextureARB_t) (GLenum texture);
typedef void (APIENTRYP qglMultiTexCoord2fARB_t) (GLenum target, GLfloat s, GLfloat t);

typedef void (APIENTRYP qglLockArraysEXT_t) (GLint first, GLsizei count);
typedef void (APIENTRYP qglUnlockArraysEXT_t) (void);
#else
void (APIENTRYP qglActiveTextureARB) (GLenum texture);
void (APIENTRYP qglClientActiveTextureARB) (GLenum texture);
void (APIENTRYP qglMultiTexCoord2fARB) (GLenum target, GLfloat s, GLfloat t);

void (APIENTRYP qglLockArraysEXT) (GLint first, GLsizei count);
void (APIENTRYP qglUnlockArraysEXT) (void);
#endif

#ifdef CMOD_SUPPORT_NON_POWER_OF_TWO_TEXTURES
qboolean useNonPowerOfTwoTextures = qfalse;
#endif

#ifdef CMOD_SDL3
qglActiveTextureARB_t qglActiveTextureARB;
qglClientActiveTextureARB_t qglClientActiveTextureARB;
qglMultiTexCoord2fARB_t qglMultiTexCoord2fARB;

qglLockArraysEXT_t qglLockArraysEXT;
qglUnlockArraysEXT_t qglUnlockArraysEXT;

#endif
#define GLE(ret, name, ...) name##proc * qgl##name = NULL;
QGL_1_1_PROCS;
QGL_1_1_FIXED_FUNCTION_PROCS;
QGL_DESKTOP_1_1_PROCS;
QGL_DESKTOP_1_1_FIXED_FUNCTION_PROCS;
QGL_ES_1_1_PROCS;
QGL_ES_1_1_FIXED_FUNCTION_PROCS;
QGL_1_3_PROCS;
QGL_1_5_PROCS;
QGL_2_0_PROCS;
QGL_3_0_PROCS;
QGL_ARB_occlusion_query_PROCS;
QGL_ARB_framebuffer_object_PROCS;
QGL_ARB_vertex_array_object_PROCS;
QGL_EXT_direct_state_access_PROCS;
#undef GLE

/*
===============
GLimp_Shutdown
===============
*/
void GLimp_Shutdown( void )
{
#ifdef CMOD_WINDOW_HANDLING
	ri.Stef_WindowHandling_OnGlimpShutdown();
#endif
	ri.IN_Shutdown();

#ifdef CMOD_GLIMP_SHUTDOWN_FIX
	if( SDL_glContext != NULL )
	{
		GLimp_ClearProcAddresses();
#ifdef CMOD_SDL3
		SDL_GL_DestroyContext( SDL_glContext );
#else
		SDL_GL_DeleteContext( SDL_glContext );
#endif
		SDL_glContext = NULL;
	}

	if( SDL_window != NULL )
	{
		SDL_DestroyWindow( SDL_window );
		SDL_window = NULL;
	}
#endif

	SDL_QuitSubSystem( SDL_INIT_VIDEO );
}

/*
===============
GLimp_Minimize

Minimize the game so that user is back at the desktop
===============
*/
void GLimp_Minimize( void )
{
	SDL_MinimizeWindow( SDL_window );
}


/*
===============
GLimp_LogComment
===============
*/
void GLimp_LogComment( char *comment )
{
}

/*
===============
GLimp_CompareModes
===============
*/
static int GLimp_CompareModes( const void *a, const void *b )
{
	const float ASPECT_EPSILON = 0.001f;
	SDL_Rect *modeA = (SDL_Rect *)a;
	SDL_Rect *modeB = (SDL_Rect *)b;
	float aspectA = (float)modeA->w / (float)modeA->h;
	float aspectB = (float)modeB->w / (float)modeB->h;
	int areaA = modeA->w * modeA->h;
	int areaB = modeB->w * modeB->h;
	float aspectDiffA = fabs( aspectA - displayAspect );
	float aspectDiffB = fabs( aspectB - displayAspect );
	float aspectDiffsDiff = aspectDiffA - aspectDiffB;

	if( aspectDiffsDiff > ASPECT_EPSILON )
		return 1;
	else if( aspectDiffsDiff < -ASPECT_EPSILON )
		return -1;
	else
		return areaA - areaB;
}


/*
===============
GLimp_DetectAvailableModes
===============
*/
static void GLimp_DetectAvailableModes(void)
{
	int i, j;
	char buf[ MAX_STRING_CHARS ] = { 0 };
	int numSDLModes;
	SDL_Rect *modes;
	int numModes = 0;

#ifdef CMOD_SDL3
	SDL_DisplayID display = SDL_GetDisplayForWindow( SDL_window );
	if( display <= 0 )
	{
		ri.Printf( PRINT_WARNING, "Couldn't get display for window, no resolutions detected: %s\n", SDL_GetError() );
		return;
	}

	SDL_DisplayMode **displayModes = SDL_GetFullscreenDisplayModes( display, &numSDLModes );
	const SDL_DisplayMode *desktopMode = SDL_GetDesktopDisplayMode( display );

	if( !desktopMode || !displayModes || numSDLModes <= 0 )
	{
		SDL_free( displayModes );
		ri.Printf( PRINT_WARNING, "Couldn't get display modes, no resolutions detected: %s\n", SDL_GetError() );
		return;
	}
	SDL_DisplayMode windowMode = *desktopMode;
#else
	SDL_DisplayMode windowMode;
	int display = SDL_GetWindowDisplayIndex( SDL_window );
	if( display < 0 )
	{
		ri.Printf( PRINT_WARNING, "Couldn't get window display index, no resolutions detected: %s\n", SDL_GetError() );
		return;
	}
	numSDLModes = SDL_GetNumDisplayModes( display );

	if( SDL_GetWindowDisplayMode( SDL_window, &windowMode ) < 0 || numSDLModes <= 0 )
	{
		ri.Printf( PRINT_WARNING, "Couldn't get window display mode, no resolutions detected: %s\n", SDL_GetError() );
		return;
	}
#endif

	modes = SDL_calloc( (size_t)numSDLModes, sizeof( SDL_Rect ) );
	if ( !modes )
	{
#ifdef CMOD_SDL3
		SDL_free( displayModes );
#endif
		ri.Error( ERR_FATAL, "Out of memory" );
	}

#ifdef CMOD_SDL3
	// Filter the available modes down to ones that we care about
#endif
	for( i = 0; i < numSDLModes; i++ )
	{
#ifdef CMOD_SDL3
		SDL_DisplayMode *mode = displayModes[i];

		if( !mode || !mode->w || !mode->h )
#else
		SDL_DisplayMode mode;

		if( SDL_GetDisplayMode( display, i, &mode ) < 0 )
			continue;

		if( !mode.w || !mode.h )
#endif
		{
			ri.Printf( PRINT_ALL, "Display supports any resolution\n" );
			SDL_free( modes );
#ifdef CMOD_SDL3
			SDL_free( displayModes );
#endif
			return;
		}

#ifdef CMOD_SDL3
		if( windowMode.format != mode->format )
#else
		if( windowMode.format != mode.format )
#endif
			continue;

		// SDL can give the same resolution with different refresh rates.
		// Only list resolution once.
		for( j = 0; j < numModes; j++ )
		{
#ifdef CMOD_SDL3
			if( mode->w == modes[ j ].w && mode->h == modes[ j ].h )
#else
			if( mode.w == modes[ j ].w && mode.h == modes[ j ].h )
#endif
				break;
		}

		if( j != numModes )
			continue;

#ifdef CMOD_SDL3
		//FIXME: do we need to handle pixel density somehow?
		// Not sure if/how SDL abstracts this...

		modes[ numModes ].w = mode->w;
		modes[ numModes ].h = mode->h;
#else
		modes[ numModes ].w = mode.w;
		modes[ numModes ].h = mode.h;
#endif
		numModes++;
	}

	if( numModes > 1 )
		qsort( modes, numModes, sizeof( SDL_Rect ), GLimp_CompareModes );

	for( i = 0; i < numModes; i++ )
	{
		const char *newModeString = va( "%ux%u ", modes[ i ].w, modes[ i ].h );

		if( strlen( newModeString ) < (int)sizeof( buf ) - strlen( buf ) )
			Q_strcat( buf, sizeof( buf ), newModeString );
		else
			ri.Printf( PRINT_WARNING, "Skipping mode %ux%u, buffer too small\n", modes[ i ].w, modes[ i ].h );
	}

	if( *buf )
	{
		buf[ strlen( buf ) - 1 ] = 0;
		ri.Printf( PRINT_ALL, "Available modes: '%s'\n", buf );
		ri.Cvar_Set( "r_availableModes", buf );
	}
#ifdef CMOD_SDL3

	SDL_free( modes );
	SDL_free( displayModes );
#else
	SDL_free( modes );
#endif
}

/*
===============
OpenGL ES compatibility
===============
*/
static void APIENTRY GLimp_GLES_ClearDepth( GLclampd depth ) {
	qglClearDepthf( depth );
}

static void APIENTRY GLimp_GLES_DepthRange( GLclampd near_val, GLclampd far_val ) {
	qglDepthRangef( near_val, far_val );
}

static void APIENTRY GLimp_GLES_DrawBuffer( GLenum mode ) {
	// unsupported
}

static void APIENTRY GLimp_GLES_PolygonMode( GLenum face, GLenum mode ) {
	// unsupported
}

/*
===============
GLimp_GetProcAddresses

Get addresses for OpenGL functions.
===============
*/
static qboolean GLimp_GetProcAddresses( qboolean fixedFunction ) {
	qboolean success = qtrue;
	const char *version;

#ifdef __SDL_NOGETPROCADDR__
#define GLE( ret, name, ... ) qgl##name = gl#name;
#else
#define GLE( ret, name, ... ) qgl##name = (name##proc *) SDL_GL_GetProcAddress("gl" #name); \
	if ( qgl##name == NULL ) { \
		ri.Printf( PRINT_ALL, "ERROR: Missing OpenGL function %s\n", "gl" #name ); \
		success = qfalse; \
	}
#endif

	// OpenGL 1.0 and OpenGL ES 1.0
	GLE(const GLubyte *, GetString, GLenum name)

	if ( !qglGetString ) {
		Com_Error( ERR_FATAL, "glGetString is NULL" );
	}

	version = (const char *)qglGetString( GL_VERSION );

	if ( !version ) {
		Com_Error( ERR_FATAL, "GL_VERSION is NULL" );
	}

	if ( Q_stricmpn( "OpenGL ES", version, 9 ) == 0 ) {
		char profile[6]; // ES, ES-CM, or ES-CL
		sscanf( version, "OpenGL %5s %d.%d", profile, &qglesMajorVersion, &qglesMinorVersion );
		// common lite profile (no floating point) is not supported
		if ( Q_stricmp( profile, "ES-CL" ) == 0 ) {
			qglesMajorVersion = 0;
			qglesMinorVersion = 0;
		}
	} else {
		sscanf( version, "%d.%d", &qglMajorVersion, &qglMinorVersion );
	}

	if ( fixedFunction ) {
		if ( QGL_VERSION_ATLEAST( 1, 1 ) ) {
			QGL_1_1_PROCS;
			QGL_1_1_FIXED_FUNCTION_PROCS;
			QGL_DESKTOP_1_1_PROCS;
			QGL_DESKTOP_1_1_FIXED_FUNCTION_PROCS;
		} else if ( qglesMajorVersion == 1 && qglesMinorVersion >= 1 ) {
			// OpenGL ES 1.1 (2.0 is not backward compatible)
			QGL_1_1_PROCS;
			QGL_1_1_FIXED_FUNCTION_PROCS;
			QGL_ES_1_1_PROCS;
			QGL_ES_1_1_FIXED_FUNCTION_PROCS;
			// error so this doesn't segfault due to NULL desktop GL functions being used
			Com_Error( ERR_FATAL, "Unsupported OpenGL Version: %s", version );
		} else {
			Com_Error( ERR_FATAL, "Unsupported OpenGL Version (%s), OpenGL 1.1 is required", version );
		}
	} else {
		if ( QGL_VERSION_ATLEAST( 2, 0 ) ) {
			QGL_1_1_PROCS;
			QGL_DESKTOP_1_1_PROCS;
			QGL_1_3_PROCS;
			QGL_1_5_PROCS;
			QGL_2_0_PROCS;
		} else if ( QGLES_VERSION_ATLEAST( 2, 0 ) ) {
			QGL_1_1_PROCS;
			QGL_ES_1_1_PROCS;
			QGL_1_3_PROCS;
			QGL_1_5_PROCS;
			QGL_2_0_PROCS;

			qglClearDepth = GLimp_GLES_ClearDepth;
			qglDepthRange = GLimp_GLES_DepthRange;
			qglDrawBuffer = GLimp_GLES_DrawBuffer;
			qglPolygonMode = GLimp_GLES_PolygonMode;
		} else {
			Com_Error( ERR_FATAL, "Unsupported OpenGL Version (%s), OpenGL 2.0 is required", version );
		}
	}

	if ( QGL_VERSION_ATLEAST( 3, 0 ) || QGLES_VERSION_ATLEAST( 3, 0 ) ) {
		QGL_3_0_PROCS;
	}

#undef GLE

	return success;
}

/*
===============
GLimp_ClearProcAddresses

Clear addresses for OpenGL functions.
===============
*/
static void GLimp_ClearProcAddresses( void ) {
#define GLE( ret, name, ... ) qgl##name = NULL;

	qglMajorVersion = 0;
	qglMinorVersion = 0;
	qglesMajorVersion = 0;
	qglesMinorVersion = 0;

	QGL_1_1_PROCS;
	QGL_1_1_FIXED_FUNCTION_PROCS;
	QGL_DESKTOP_1_1_PROCS;
	QGL_DESKTOP_1_1_FIXED_FUNCTION_PROCS;
	QGL_ES_1_1_PROCS;
	QGL_ES_1_1_FIXED_FUNCTION_PROCS;
	QGL_1_3_PROCS;
	QGL_1_5_PROCS;
	QGL_2_0_PROCS;
	QGL_3_0_PROCS;
	QGL_ARB_occlusion_query_PROCS;
	QGL_ARB_framebuffer_object_PROCS;
	QGL_ARB_vertex_array_object_PROCS;
	QGL_EXT_direct_state_access_PROCS;

	qglActiveTextureARB = NULL;
	qglClientActiveTextureARB = NULL;
	qglMultiTexCoord2fARB = NULL;

	qglLockArraysEXT = NULL;
	qglUnlockArraysEXT = NULL;

#undef GLE
}

#ifdef CMOD_RESOLUTION_HANDLING
// Arbitrary value passed from GLimp_Init through to GLimp_GetDisplaySizeForMode
// indicating to use the separate windowed/fullscreen cvars to select mode.
// Internal use only (not used for cvars or configs).
#ifndef CMOD_WINDOW_HANDLING
#define R_MODE_AUTO -10
#endif

/*
===============
GLimp_GetDisplaySizeForMode
===============
*/
#ifdef CMOD_SDL3
static qboolean GLimp_GetDisplaySizeForMode( int mode, qboolean fullscreen, SDL_DisplayID display,
		int *widthOut, int *heightOut, float *aspectOut, qboolean verbose ) {
	const SDL_DisplayMode *desktopMode = display ? SDL_GetDesktopDisplayMode( display ) : NULL;
#else
static qboolean GLimp_GetDisplaySizeForMode( int mode, qboolean fullscreen, int display,
		int *widthOut, int *heightOut, float *aspectOut, qboolean verbose ) {
	SDL_DisplayMode desktopModeInfo;
	const SDL_DisplayMode *desktopMode = SDL_GetDesktopDisplayMode( display, &desktopModeInfo ) == 0
			? &desktopModeInfo : NULL;
#endif
	qboolean hasDesktopMode = desktopMode && desktopMode->w > 0 && desktopMode->h > 0;

	if ( mode == R_MODE_AUTO ) {
		const cvar_t *modeCvar = fullscreen ? r_modeFullscreen : r_mode;

		// Check for the discontinued [width]x[height] format
		if ( strchr( modeCvar->string, 'x' ) || strchr( modeCvar->string, 'X' ) ) {
			mode = fullscreen ? -2 : -1;
			ri.Printf( PRINT_ALL, "Size specifier in %s no longer supported. Defaulting to mode %i.\n",
					modeCvar->name, mode );
		} else {
			mode = modeCvar->integer;
		}
	}

	if ( mode == -2 ) {
		*widthOut = hasDesktopMode ? desktopMode->w : 0;
		*heightOut = hasDesktopMode ? desktopMode->h : 0;
	} else if ( fullscreen && mode == -1 ) {
		*widthOut = r_customWidthFullscreen->integer;
		*heightOut = r_customHeightFullscreen->integer;
	} else if ( !R_GetModeInfo( widthOut, heightOut, aspectOut, mode ) ) {
		*widthOut = 0;
		*heightOut = 0;
	}

	// Fallback for invalid mode
	if ( *widthOut <= 0 || *heightOut <= 0 ) {
		if ( fullscreen && hasDesktopMode ) {
			*widthOut = desktopMode->w;
			*heightOut = desktopMode->h;
		} else {
			*widthOut = 1280;
			*heightOut = 720;
		}
		if ( verbose ) {
			ri.Printf( PRINT_ALL, "Invalid %s mode %i. Using %ix%i instead.\n",
				fullscreen ? "fullscreen" : "windowed", mode, *widthOut, *heightOut );
		}
	}

#ifdef CMOD_CLAMP_WINDOW_SIZE
	if ( display && !fullscreen && r_clampWindowSize->integer ) {
		const int decorationAllowance = 50;
		SDL_Rect usableBounds;
		qboolean hasUsableBounds = SDL_GetDisplayUsableBounds( display, &usableBounds );
		if ( hasUsableBounds && usableBounds.w > 0 && usableBounds.h > 0 ) {
			int oldWidth = *widthOut;
			int oldHeight = *heightOut;
			*widthOut = MIN( oldWidth, usableBounds.w - decorationAllowance );
			*widthOut = MAX( *widthOut, 320 );
			*heightOut = MIN( oldHeight, usableBounds.h - decorationAllowance );
			*heightOut = MAX( *heightOut, 240 );
			if ( oldWidth != *widthOut || oldHeight != *heightOut ) {
				Com_Printf( "Clamping window size %ix%i to %ix%i. Set r_clampWindowSize to 0 to disable.\n",
					oldWidth, oldHeight, *widthOut, *heightOut );
			}
		}
	}
#endif

	// This aspect value is theoretically accessible to the cgame and ui but doesn't
	// seem to be used for anything in EF in practice.
	if ( mode == -1 ) {
		*aspectOut = (float)*widthOut / ( *heightOut * r_customPixelAspect->value );
	} else {
		*aspectOut = (float)*widthOut / (float)*heightOut;
	}

	if ( verbose ) {
		ri.Printf( PRINT_ALL, "Specified %s size %ix%i (mode %i, aspect %f)\n",
			fullscreen ? "fullscreen" : "windowed", *widthOut, *heightOut, mode, *aspectOut );
	}

	return hasDesktopMode;
}
#endif

/*
===============
GLimp_SetMode
===============
*/
static int GLimp_SetMode(int mode, qboolean fullscreen, qboolean noborder, qboolean fixedFunction)
{
	struct GLimp_ContextType {
		int profileMask;
		int majorVersion;
		int minorVersion;
	} contexts[4];
	int numContexts, type;
	const char *glstring;
	int perChannelColorBits;
	int colorBits, depthBits, stencilBits;
	int samples;
	int i = 0;
	SDL_Surface *icon = NULL;
#ifdef CMOD_SDL3
	Uint64 flags = SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL;
	const SDL_DisplayMode *desktopMode = NULL;
	SDL_DisplayMode fullscreenMode;
	SDL_DisplayID display = 0;
#else
	Uint32 flags = SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL;
	SDL_DisplayMode desktopMode;
	int display = 0;
#endif
	int x = SDL_WINDOWPOS_UNDEFINED, y = SDL_WINDOWPOS_UNDEFINED;
#ifdef CMOD_RESOLUTION_HANDLING
	int windowedWidth;
	int windowedHeight;
#endif
#ifdef CMOD_WINDOW_HANDLING
	qboolean borderless = qfalse;
#endif

	ri.Printf( PRINT_ALL, "Initializing OpenGL display\n");

	if ( r_allowResize->integer )
		flags |= SDL_WINDOW_RESIZABLE;

#ifdef CMOD_HIGH_DPI
	if ( r_highDpi->integer ) {
		flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
	}
#endif

#ifdef CMOD_SDL3
#ifdef CMOD_WINDOW_HANDLING
	// Let the window handling module determine the display
	display = whShared.WH_GetInitDisplay();
#else
	// Prefer the existing window's display, then fall back to the primary display.
	if( SDL_window != NULL )
	{
		display = SDL_GetDisplayForWindow( SDL_window );
		if( !display )
			ri.Printf( PRINT_DEVELOPER, "SDL_GetDisplayForWindow() failed: %s\n", SDL_GetError() );
	}

	if( !display )
	{
		display = SDL_GetPrimaryDisplay();
		if( !display )
			ri.Printf( PRINT_WARNING, "SDL_GetPrimaryDisplay() failed: %s\n", SDL_GetError() );
	}
#endif

	if( display )
	{
		desktopMode = SDL_GetDesktopDisplayMode( display );
		if( !desktopMode )
			ri.Printf( PRINT_WARNING, "SDL_GetDesktopDisplayMode() failed: %s\n", SDL_GetError() );
	}

	if( SDL_window && ( !desktopMode || desktopMode->w <= 0 || desktopMode->h <= 0 ) )
	{
		SDL_DisplayID primaryDisplay = SDL_GetPrimaryDisplay();
		if( primaryDisplay && primaryDisplay != display )
		{
			display = primaryDisplay;
			desktopMode = SDL_GetDesktopDisplayMode( display );
			if( !desktopMode )
				ri.Printf( PRINT_WARNING, "SDL_GetDesktopDisplayMode() for primary display failed: %s\n", SDL_GetError() );
		}
	}

	if( desktopMode && desktopMode->w > 0 && desktopMode->h > 0 )
	{
		displayAspect = (float)desktopMode->w / (float)desktopMode->h;

		ri.Printf( PRINT_ALL, "Display aspect: %.3f\n", displayAspect );
	}
	else
	{
		desktopMode = NULL;
		displayAspect = 4.0f / 3.0f;
		ri.Printf( PRINT_ALL, "Cannot determine display aspect, assuming 1.333\n" );
	}
#else
#ifdef USE_ICON
	icon = SDL_CreateRGBSurfaceFrom(
			(void *)CLIENT_WINDOW_ICON.pixel_data,
			CLIENT_WINDOW_ICON.width,
			CLIENT_WINDOW_ICON.height,
			CLIENT_WINDOW_ICON.bytes_per_pixel * 8,
			CLIENT_WINDOW_ICON.bytes_per_pixel * CLIENT_WINDOW_ICON.width,
#ifdef Q3_LITTLE_ENDIAN
			0x000000FF, 0x0000FF00, 0x00FF0000, 0xFF000000
#else
			0xFF000000, 0x00FF0000, 0x0000FF00, 0x000000FF
#endif
			);
#endif

	// If a window exists, note its display index
	if( SDL_window != NULL )
	{
		display = SDL_GetWindowDisplayIndex( SDL_window );
		if( display < 0 )
		{
			ri.Printf( PRINT_DEVELOPER, "SDL_GetWindowDisplayIndex() failed: %s\n", SDL_GetError() );
			display = 0;
		}
	}

	if( SDL_GetDesktopDisplayMode( display, &desktopMode ) == 0 )
	{
		displayAspect = (float)desktopMode.w / (float)desktopMode.h;

		ri.Printf( PRINT_ALL, "Display aspect: %.3f\n", displayAspect );
	}
	else
	{
		Com_Memset( &desktopMode, 0, sizeof( SDL_DisplayMode ) );

		ri.Printf( PRINT_ALL,
				"Cannot determine display aspect, assuming 1.333\n" );
	}
#endif

#ifdef CMOD_RESOLUTION_HANDLING
	// Obtain and set the correct windowed size even on fullscreen since SDL can
	// use it when transitioning back to windowed mode
	GLimp_GetDisplaySizeForMode( mode, qfalse, display,
		&glConfig.vidWidth, &glConfig.vidHeight, &glConfig.windowAspect, qtrue );
	windowedWidth = glConfig.vidWidth;
	windowedHeight = glConfig.vidHeight;

	if ( fullscreen ) {
		GLimp_GetDisplaySizeForMode( mode, qtrue, display,
			&glConfig.vidWidth, &glConfig.vidHeight, &glConfig.windowAspect, qtrue );
	}
#else
	ri.Printf (PRINT_ALL, "...setting mode %d:", mode );

	if (mode == -2)
	{
#ifdef CMOD_SDL3
		// use desktop video resolution
		if( !desktopMode )
		{
			ri.Printf( PRINT_ALL, "Cannot determine desktop resolution\n" );
			return RSERR_INVALID_MODE;
		}

		glConfig.vidWidth = desktopMode->w;
		glConfig.vidHeight = desktopMode->h;
#else
		// use desktop video resolution
		if( desktopMode.h > 0 )
		{
			glConfig.vidWidth = desktopMode.w;
			glConfig.vidHeight = desktopMode.h;
		}
		else
		{
			glConfig.vidWidth = 640;
			glConfig.vidHeight = 480;
			ri.Printf( PRINT_ALL,
					"Cannot determine display resolution, assuming 640x480\n" );
		}

#endif
		glConfig.windowAspect = (float)glConfig.vidWidth / (float)glConfig.vidHeight;
	}
	else if ( !R_GetModeInfo( &glConfig.vidWidth, &glConfig.vidHeight, &glConfig.windowAspect, mode ) )
	{
		ri.Printf( PRINT_ALL, " invalid mode\n" );
		return RSERR_INVALID_MODE;
	}
	ri.Printf( PRINT_ALL, " %d %d\n", glConfig.vidWidth, glConfig.vidHeight);
#endif

#ifdef CMOD_SDL3
	glConfig.displayFrequency = 0;
	if( fullscreen )
	{
#ifdef CMOD_WINDOW_HANDLING
		if ( !whShared.WH_SelectFullscreenMode( display, glConfig.vidWidth, glConfig.vidHeight,
				&fullscreenMode, &borderless, qtrue ) ) {
			return RSERR_INVALID_FULLSCREEN;
		}
#else
		float requestedRefresh = ri.Cvar_VariableIntegerValue( "r_displayRefresh" );

		// Use a complete SDL mode, accepting supported dimensions larger than requested.
#ifdef CMOD_HIGH_DPI
		if( !SDL_GetClosestFullscreenDisplayMode( display, glConfig.vidWidth, glConfig.vidHeight,
				requestedRefresh, r_highDpi->integer != 0, &fullscreenMode ) )
#else
		if( !SDL_GetClosestFullscreenDisplayMode( display, glConfig.vidWidth, glConfig.vidHeight,
				requestedRefresh, false, &fullscreenMode ) )
#endif
		{
			ri.Printf( PRINT_WARNING, "SDL_GetClosestFullscreenDisplayMode() failed for %dx%d at %g Hz: %s\n",
					glConfig.vidWidth, glConfig.vidHeight, requestedRefresh, SDL_GetError() );
			return RSERR_INVALID_FULLSCREEN;
		}

		ri.Printf( PRINT_ALL, "Fullscreen mode: requested %dx%d at %g Hz, using %dx%d at %g Hz\n",
				glConfig.vidWidth, glConfig.vidHeight, requestedRefresh,
				fullscreenMode.w, fullscreenMode.h, fullscreenMode.refresh_rate );
#endif

		if ( glConfig.vidWidth != fullscreenMode.w || glConfig.vidHeight != fullscreenMode.h ) {
			glConfig.vidWidth = fullscreenMode.w;
			glConfig.vidHeight = fullscreenMode.h;
			glConfig.windowAspect = (float)glConfig.vidWidth / (float)glConfig.vidHeight;
		}
		glConfig.displayFrequency = (int)( fullscreenMode.refresh_rate + 0.5f );
	}

#ifdef USE_ICON
	icon = SDL_CreateSurfaceFrom(
			CLIENT_WINDOW_ICON.width,
			CLIENT_WINDOW_ICON.height,
			SDL_PIXELFORMAT_RGBA32,
			(void *)CLIENT_WINDOW_ICON.pixel_data,
			CLIENT_WINDOW_ICON.bytes_per_pixel * CLIENT_WINDOW_ICON.width);
#endif
#endif

#ifdef CMOD_RESTORE_WINDOW_POSITION
	// Determine placement based on saved position if available
	whShared.WH_GetInitWindowPosition( display, windowedWidth, windowedHeight, &x, &y, &flags );

	// Don't try to maximize in the recovery fallback mode.
	if ( mode == 3 ) {
		flags &= ~SDL_WINDOW_MAXIMIZED;
	}
#else
	// Center window
	if( r_centerWindow->integer && !fullscreen )
	{
#ifdef CMOD_SDL3
		x = y = SDL_WINDOWPOS_CENTERED_DISPLAY( display );
#else
		x = ( desktopMode.w / 2 ) - ( glConfig.vidWidth / 2 );
		y = ( desktopMode.h / 2 ) - ( glConfig.vidHeight / 2 );
#endif
	}
#endif

	// Destroy existing state if it exists
	if( SDL_glContext != NULL )
	{
		GLimp_ClearProcAddresses();
#ifdef CMOD_SDL3
		SDL_GL_DestroyContext( SDL_glContext );
#else
		SDL_GL_DeleteContext( SDL_glContext );
#endif
		SDL_glContext = NULL;
	}

	if( SDL_window != NULL )
	{
#ifndef CMOD_WINDOW_HANDLING
		SDL_GetWindowPosition( SDL_window, &x, &y );
		ri.Printf( PRINT_DEVELOPER, "Existing window at %dx%d before being destroyed\n", x, y );
#endif
		SDL_DestroyWindow( SDL_window );
		SDL_window = NULL;
	}

	if( fullscreen )
	{
		flags |= SDL_WINDOW_FULLSCREEN;
		glConfig.isFullscreen = qtrue;
	}
	else
	{
		if( noborder )
			flags |= SDL_WINDOW_BORDERLESS;

		glConfig.isFullscreen = qfalse;
	}

	colorBits = r_colorbits->value;
	if ((!colorBits) || (colorBits >= 32))
		colorBits = 24;

	if (!r_depthbits->value)
		depthBits = 24;
	else
		depthBits = r_depthbits->value;

	stencilBits = r_stencilbits->value;
	samples = r_ext_multisample->value;

	numContexts = 0;

	if ( !fixedFunction ) {
		int profileMask;
		qboolean preferOpenGLES;

		SDL_GL_ResetAttributes();
		SDL_GL_GetAttribute( SDL_GL_CONTEXT_PROFILE_MASK, &profileMask );

		preferOpenGLES = ( r_preferOpenGLES->integer == 1 ||
		                 ( r_preferOpenGLES->integer == -1 && profileMask == SDL_GL_CONTEXT_PROFILE_ES ) );

		if ( preferOpenGLES ) {
#ifdef __EMSCRIPTEN__
			// WebGL 2.0 isn't fully backward compatible so you have to ask for it specifically
			contexts[numContexts].profileMask = SDL_GL_CONTEXT_PROFILE_ES;
			contexts[numContexts].majorVersion = 3;
			contexts[numContexts].minorVersion = 0;
			numContexts++;
#endif

			contexts[numContexts].profileMask = SDL_GL_CONTEXT_PROFILE_ES;
			contexts[numContexts].majorVersion = 2;
			contexts[numContexts].minorVersion = 0;
			numContexts++;
		}

		contexts[numContexts].profileMask = SDL_GL_CONTEXT_PROFILE_CORE;
		contexts[numContexts].majorVersion = 3;
		contexts[numContexts].minorVersion = 2;
		numContexts++;

		contexts[numContexts].profileMask = 0;
		contexts[numContexts].majorVersion = 2;
		contexts[numContexts].minorVersion = 0;
		numContexts++;

		if ( !preferOpenGLES ) {
#ifdef __EMSCRIPTEN__
			contexts[numContexts].profileMask = SDL_GL_CONTEXT_PROFILE_ES;
			contexts[numContexts].majorVersion = 3;
			contexts[numContexts].minorVersion = 0;
			numContexts++;
#endif

			contexts[numContexts].profileMask = SDL_GL_CONTEXT_PROFILE_ES;
			contexts[numContexts].majorVersion = 2;
			contexts[numContexts].minorVersion = 0;
			numContexts++;
		}
	} else {
		contexts[numContexts].profileMask = 0;
		contexts[numContexts].majorVersion = 1;
		contexts[numContexts].minorVersion = 1;
		numContexts++;
	}

	for (i = 0; i < 16; i++)
	{
		int testColorBits, testDepthBits, testStencilBits;
		int realColorBits[3];

		// 0 - default
		// 1 - minus colorBits
		// 2 - minus depthBits
		// 3 - minus stencil
		if ((i % 4) == 0 && i)
		{
			// one pass, reduce
			switch (i / 4)
			{
				case 2 :
					if (colorBits == 24)
						colorBits = 16;
					break;
				case 1 :
					if (depthBits == 24)
						depthBits = 16;
					else if (depthBits == 16)
						depthBits = 8;
				case 3 :
					if (stencilBits == 24)
						stencilBits = 16;
					else if (stencilBits == 16)
						stencilBits = 8;
			}
		}

		testColorBits = colorBits;
		testDepthBits = depthBits;
		testStencilBits = stencilBits;

		if ((i % 4) == 3)
		{ // reduce colorBits
			if (testColorBits == 24)
				testColorBits = 16;
		}

		if ((i % 4) == 2)
		{ // reduce depthBits
			if (testDepthBits == 24)
				testDepthBits = 16;
			else if (testDepthBits == 16)
				testDepthBits = 8;
		}

		if ((i % 4) == 1)
		{ // reduce stencilBits
			if (testStencilBits == 24)
				testStencilBits = 16;
			else if (testStencilBits == 16)
				testStencilBits = 8;
			else
				testStencilBits = 0;
		}

		if (testColorBits == 24)
			perChannelColorBits = 8;
		else
			perChannelColorBits = 4;

#ifdef __sgi /* Fix for SGIs grabbing too many bits of color */
		if (perChannelColorBits == 4)
			perChannelColorBits = 0; /* Use minimum size for 16-bit color */

		/* Need alpha or else SGIs choose 36+ bit RGB mode */
		SDL_GL_SetAttribute( SDL_GL_ALPHA_SIZE, 1);
#endif

		SDL_GL_SetAttribute( SDL_GL_RED_SIZE, perChannelColorBits );
		SDL_GL_SetAttribute( SDL_GL_GREEN_SIZE, perChannelColorBits );
		SDL_GL_SetAttribute( SDL_GL_BLUE_SIZE, perChannelColorBits );
		SDL_GL_SetAttribute( SDL_GL_DEPTH_SIZE, testDepthBits );
		SDL_GL_SetAttribute( SDL_GL_STENCIL_SIZE, testStencilBits );

		SDL_GL_SetAttribute( SDL_GL_MULTISAMPLEBUFFERS, samples ? 1 : 0 );
		SDL_GL_SetAttribute( SDL_GL_MULTISAMPLESAMPLES, samples );

		if(r_stereoEnabled->integer)
		{
			glConfig.stereoEnabled = qtrue;
			SDL_GL_SetAttribute(SDL_GL_STEREO, 1);
		}
		else
		{
			glConfig.stereoEnabled = qfalse;
			SDL_GL_SetAttribute(SDL_GL_STEREO, 0);
		}
		
#ifdef CMOD_SDL3
		SDL_GL_SetAttribute( SDL_GL_DOUBLEBUFFER, 1 );

#else
		SDL_GL_SetAttribute( SDL_GL_DOUBLEBUFFER, 1 );

#if 0 // if multisampling is enabled on X11, this causes create window to fail.
		// If not allowing software GL, demand accelerated
		if( !r_allowSoftwareGL->integer )
			SDL_GL_SetAttribute( SDL_GL_ACCELERATED_VISUAL, 1 );
#endif

#endif
		for ( type = 0; type < numContexts; type++ ) {
			char contextName[32];

			switch ( contexts[type].profileMask ) {
				default:
				case 0:
					Com_sprintf( contextName, sizeof( contextName ), "OpenGL %d.%d",
					             contexts[type].majorVersion, contexts[type].minorVersion );
					break;
				case SDL_GL_CONTEXT_PROFILE_CORE:
					Com_sprintf( contextName, sizeof( contextName ), "OpenGL %d.%d Core",
					             contexts[type].majorVersion, contexts[type].minorVersion );
					break;
				case SDL_GL_CONTEXT_PROFILE_ES:
					Com_sprintf( contextName, sizeof( contextName ), "OpenGL ES %d.%d",
					             contexts[type].majorVersion, contexts[type].minorVersion );
					break;
			}

			SDL_GL_SetAttribute( SDL_GL_CONTEXT_PROFILE_MASK, contexts[type].profileMask );
			SDL_GL_SetAttribute( SDL_GL_CONTEXT_MAJOR_VERSION, contexts[type].majorVersion );
			SDL_GL_SetAttribute( SDL_GL_CONTEXT_MINOR_VERSION, contexts[type].minorVersion );

#ifdef CMOD_RESOLUTION_HANDLING
#ifdef CMOD_SDL3
#ifdef CMOD_MAC_FULLSCREEN_RESTORE_FIX
			// Establish Cocoa's windowed restore size before requesting borderless fullscreen.
			if( borderless ) {
				flags &= ~SDL_WINDOW_FULLSCREEN;
			}
#endif
			if( ( SDL_window = SDL_CreateWindow( CLIENT_WINDOW_TITLE,
					windowedWidth, windowedHeight, flags ) ) == NULL )
#else
			if( ( SDL_window = SDL_CreateWindow( CLIENT_WINDOW_TITLE, x, y,
					windowedWidth, windowedHeight, flags ) ) == NULL )
#endif
#else
#ifdef CMOD_SDL3
			if( ( SDL_window = SDL_CreateWindow( CLIENT_WINDOW_TITLE,
					glConfig.vidWidth, glConfig.vidHeight, flags ) ) == NULL )
#else
			if( ( SDL_window = SDL_CreateWindow( CLIENT_WINDOW_TITLE, x, y,
					glConfig.vidWidth, glConfig.vidHeight, flags ) ) == NULL )
#endif
#endif
			{
#ifdef CMOD_WINDOW_HANDLING
				// Window failure could be attribute dependent; allow trying other contexts
				ri.Printf( PRINT_WARNING, "SDL_CreateWindow failed for context %i: %s\n", type, SDL_GetError( ) );
				continue;
#else
				ri.Printf( PRINT_DEVELOPER, "SDL_CreateWindow failed: %s\n", SDL_GetError( ) );
				break;
#endif
			}

			SDL_glContext = SDL_GL_CreateContext( SDL_window );
			if ( !SDL_glContext )
			{
				SDL_DestroyWindow( SDL_window );
				SDL_window = NULL;
				ri.Printf( PRINT_ALL, "SDL_GL_CreateContext() for %s context failed: %s\n", contextName, SDL_GetError() );
				continue;
			}

			if ( !GLimp_GetProcAddresses( fixedFunction ) )
			{
				ri.Printf( PRINT_ALL, "GLimp_GetProcAddresses() for %s context failed\n", contextName );
				GLimp_ClearProcAddresses();
#ifdef CMOD_SDL3
				SDL_GL_DestroyContext( SDL_glContext );
#else
				SDL_GL_DeleteContext( SDL_glContext );
#endif
				SDL_glContext = NULL;
				SDL_DestroyWindow( SDL_window );
				SDL_window = NULL;
				continue;
			}

			if ( contexts[type].profileMask == SDL_GL_CONTEXT_PROFILE_CORE ) {
				const char *renderer;

				renderer = (const char *)qglGetString( GL_RENDERER );

				if ( !renderer || strstr( renderer, "Software Renderer" ) || strstr( renderer, "Software Rasterizer" ) )
				{
					ri.Printf( PRINT_ALL, "GL_RENDERER is %s, rejecting %s context\n", renderer, contextName );

					GLimp_ClearProcAddresses();
#ifdef CMOD_SDL3
					SDL_GL_DestroyContext( SDL_glContext );
#else
					SDL_GL_DeleteContext( SDL_glContext );
#endif
					SDL_glContext = NULL;
					SDL_DestroyWindow( SDL_window );
					SDL_window = NULL;
					continue;
				}
			}

			break;
		}

		if ( !SDL_window ) {
			continue;
		}

		if ( !SDL_glContext ) {
			SDL_DestroyWindow( SDL_window );
			SDL_window = NULL;
			continue;
		}

#ifdef CMOD_SDL3
		// Set window position if specified
		if( x != SDL_WINDOWPOS_UNDEFINED && y != SDL_WINDOWPOS_UNDEFINED )
		{
			SDL_SetWindowPosition( SDL_window, x, y );
		}

		if( fullscreen )
		{
#ifdef CMOD_WINDOW_HANDLING
			if( !SDL_SetWindowFullscreenMode( SDL_window, borderless ? NULL : &fullscreenMode ) )
#else
			if( !SDL_SetWindowFullscreenMode( SDL_window, &fullscreenMode ) )
#endif
			{
				ri.Printf( PRINT_WARNING, "SDL_SetWindowFullscreenMode failed: %s\n", SDL_GetError( ) );
				goto mode_failed;
			}
#ifdef CMOD_MAC_FULLSCREEN_RESTORE_FIX
			if( borderless && !SDL_SetWindowFullscreen( SDL_window, true ) )
			{
				ri.Printf( PRINT_WARNING, "SDL_SetWindowFullscreen failed: %s\n", SDL_GetError( ) );
				goto mode_failed;
			}
#endif
		}
#else
		if( fullscreen )
		{
			SDL_DisplayMode desiredMode;

			switch( testColorBits )
			{
				case 16: desiredMode.format = SDL_PIXELFORMAT_RGB565; break;
				case 24: desiredMode.format = SDL_PIXELFORMAT_RGB24;  break;
				default: ri.Printf( PRINT_DEVELOPER, "testColorBits is %d, can't fullscreen\n", testColorBits ); continue;
			}

			desiredMode.w = glConfig.vidWidth;
			desiredMode.h = glConfig.vidHeight;
			desiredMode.refresh_rate = glConfig.displayFrequency = ri.Cvar_VariableIntegerValue( "r_displayRefresh" );
			desiredMode.driverdata = NULL;

			if( SDL_SetWindowDisplayMode( SDL_window, &desiredMode ) < 0 )
			{
				ri.Printf( PRINT_DEVELOPER, "SDL_SetWindowDisplayMode failed: %s\n", SDL_GetError( ) );
				continue;
			}
		}
#endif

		SDL_SetWindowIcon( SDL_window, icon );

		qglClearColor( 0, 0, 0, 1 );
		qglClear( GL_COLOR_BUFFER_BIT );
		SDL_GL_SwapWindow( SDL_window );

#ifdef CMOD_SDL3
		if( !SDL_GL_SetSwapInterval( r_swapInterval->integer ) )
#else
		if( SDL_GL_SetSwapInterval( r_swapInterval->integer ) == -1 )
#endif
		{
			ri.Printf( PRINT_DEVELOPER, "SDL_GL_SetSwapInterval failed: %s\n", SDL_GetError( ) );
		}

		SDL_GL_GetAttribute( SDL_GL_RED_SIZE, &realColorBits[0] );
		SDL_GL_GetAttribute( SDL_GL_GREEN_SIZE, &realColorBits[1] );
		SDL_GL_GetAttribute( SDL_GL_BLUE_SIZE, &realColorBits[2] );
		SDL_GL_GetAttribute( SDL_GL_DEPTH_SIZE, &glConfig.depthBits );
		SDL_GL_GetAttribute( SDL_GL_STENCIL_SIZE, &glConfig.stencilBits );

		glConfig.colorBits = realColorBits[0] + realColorBits[1] + realColorBits[2];

		ri.Printf( PRINT_ALL, "Using %d color bits, %d depth, %d stencil display.\n",
				glConfig.colorBits, glConfig.depthBits, glConfig.stencilBits );
		break;
	}

#ifdef CMOD_SDL3
	if( !SDL_window )
	{
		SDL_DestroySurface( icon );
		ri.Printf( PRINT_ALL, "Couldn't get a visual\n" );
		return RSERR_INVALID_MODE;
	}

	if( !SDL_ShowWindow( SDL_window ) )
	{
		ri.Printf( PRINT_WARNING, "SDL_ShowWindow() failed: %s\n", SDL_GetError() );
		goto mode_failed;
	}

	{
		int width = 0, height = 0;

		// Give asynchronous window changes time to settle before checking the window state.
		if( !SDL_SyncWindow( SDL_window ) )
		{
			ri.Printf( PRINT_WARNING, "SDL_SyncWindow() failed: %s\n", SDL_GetError() );
		}

		if( fullscreen && !( SDL_GetWindowFlags( SDL_window ) & SDL_WINDOW_FULLSCREEN ) )
		{
			ri.Printf( PRINT_WARNING, "Window did not enter fullscreen\n" );
			goto mode_failed;
		}

		if( !SDL_GetWindowSizeInPixels( SDL_window, &width, &height ) || width <= 0 || height <= 0 )
		{
			ri.Printf( PRINT_WARNING, "Could not determine drawable size: %s\n", SDL_GetError() );
			goto mode_failed;
		}

		if( width != glConfig.vidWidth || height != glConfig.vidHeight )
		{
			ri.Printf( PRINT_ALL, "Drawable size is %dx%d, using it for rendering\n", width, height );
			glConfig.vidWidth = width;
			glConfig.vidHeight = height;
			glConfig.windowAspect = (float)width / (float)height;
		}
	}

	SDL_DestroySurface( icon );
#else
	SDL_FreeSurface( icon );

	if( !SDL_window )
	{
		ri.Printf( PRINT_ALL, "Couldn't get a visual\n" );
		return RSERR_INVALID_MODE;
	}

	SDL_ShowWindow( SDL_window );
#endif

	GLimp_DetectAvailableModes();

	glstring = (char *) qglGetString (GL_RENDERER);
	ri.Printf( PRINT_ALL, "GL_RENDERER: %s\n", glstring );

	return RSERR_OK;
#ifdef CMOD_SDL3

mode_failed:
	GLimp_ClearProcAddresses();
	SDL_GL_DestroyContext( SDL_glContext );
	SDL_glContext = NULL;
	SDL_DestroyWindow( SDL_window );
	SDL_window = NULL;
	SDL_DestroySurface( icon );
	return fullscreen ? RSERR_INVALID_FULLSCREEN : RSERR_INVALID_MODE;
#endif
}

/*
===============
GLimp_StartDriverAndSetMode
===============
*/
static qboolean GLimp_StartDriverAndSetMode(int mode, qboolean fullscreen, qboolean noborder, qboolean gl3Core)
{
	rserr_t err;

	if (!SDL_WasInit(SDL_INIT_VIDEO))
	{
		const char *driverName;

#ifdef CMOD_SDL3
		if (!SDL_Init(SDL_INIT_VIDEO))
#else
		if (SDL_Init(SDL_INIT_VIDEO) != 0)
#endif
		{
			ri.Printf( PRINT_ALL, "SDL_Init( SDL_INIT_VIDEO ) FAILED (%s)\n", SDL_GetError());
			return qfalse;
		}

		driverName = SDL_GetCurrentVideoDriver( );
		ri.Printf( PRINT_ALL, "SDL using driver \"%s\"\n", driverName );
		ri.Cvar_Set( "r_sdlDriver", driverName );
	}

	if (fullscreen && ri.Cvar_VariableIntegerValue( "in_nograb" ) )
	{
		ri.Printf( PRINT_ALL, "Fullscreen not allowed with in_nograb 1\n");
		ri.Cvar_Set( "r_fullscreen", "0" );
		r_fullscreen->modified = qfalse;
		fullscreen = qfalse;
	}
	
	err = GLimp_SetMode(mode, fullscreen, noborder, gl3Core);

	switch ( err )
	{
		case RSERR_INVALID_FULLSCREEN:
			ri.Printf( PRINT_ALL, "...WARNING: fullscreen unavailable in this mode\n" );
			return qfalse;
		case RSERR_INVALID_MODE:
			ri.Printf( PRINT_ALL, "...WARNING: could not set the given mode (%d)\n", mode );
			return qfalse;
		default:
			break;
	}

	return qtrue;
}


/*
===============
GLimp_InitExtensions
===============
*/
static void GLimp_InitExtensions( qboolean fixedFunction )
{
	if ( !r_allowExtensions->integer )
	{
		ri.Printf( PRINT_ALL, "* IGNORING OPENGL EXTENSIONS *\n" );
		return;
	}

	ri.Printf( PRINT_ALL, "Initializing OpenGL extensions\n" );

	glConfig.textureCompression = TC_NONE;

	// GL_EXT_texture_compression_s3tc
	if ( ( QGLES_VERSION_ATLEAST( 2, 0 ) || SDL_GL_ExtensionSupported( "GL_ARB_texture_compression" ) ) &&
	     SDL_GL_ExtensionSupported( "GL_EXT_texture_compression_s3tc" ) )
	{
		if ( r_ext_compressed_textures->value )
		{
			glConfig.textureCompression = TC_S3TC_ARB;
			ri.Printf( PRINT_ALL, "...using GL_EXT_texture_compression_s3tc\n" );
		}
		else
		{
			ri.Printf( PRINT_ALL, "...ignoring GL_EXT_texture_compression_s3tc\n" );
		}
	}
	else
	{
		ri.Printf( PRINT_ALL, "...GL_EXT_texture_compression_s3tc not found\n" );
	}

	// GL_S3_s3tc ... legacy extension before GL_EXT_texture_compression_s3tc.
	if (glConfig.textureCompression == TC_NONE)
	{
		if ( SDL_GL_ExtensionSupported( "GL_S3_s3tc" ) )
		{
			if ( r_ext_compressed_textures->value )
			{
				glConfig.textureCompression = TC_S3TC;
				ri.Printf( PRINT_ALL, "...using GL_S3_s3tc\n" );
			}
			else
			{
				ri.Printf( PRINT_ALL, "...ignoring GL_S3_s3tc\n" );
			}
		}
		else
		{
			ri.Printf( PRINT_ALL, "...GL_S3_s3tc not found\n" );
		}
	}

	// OpenGL 1 fixed function pipeline
	if ( fixedFunction )
	{
		// GL_EXT_texture_env_add
		glConfig.textureEnvAddAvailable = qfalse;
		if ( SDL_GL_ExtensionSupported( "GL_EXT_texture_env_add" ) )
		{
			if ( r_ext_texture_env_add->integer )
			{
				glConfig.textureEnvAddAvailable = qtrue;
				ri.Printf( PRINT_ALL, "...using GL_EXT_texture_env_add\n" );
			}
			else
			{
				glConfig.textureEnvAddAvailable = qfalse;
				ri.Printf( PRINT_ALL, "...ignoring GL_EXT_texture_env_add\n" );
			}
		}
		else
		{
			ri.Printf( PRINT_ALL, "...GL_EXT_texture_env_add not found\n" );
		}

		// GL_ARB_multitexture
		qglMultiTexCoord2fARB = NULL;
		qglActiveTextureARB = NULL;
		qglClientActiveTextureARB = NULL;
		if ( SDL_GL_ExtensionSupported( "GL_ARB_multitexture" ) )
		{
			if ( r_ext_multitexture->value )
			{
#ifdef CMOD_SDL3
				qglMultiTexCoord2fARB = (qglMultiTexCoord2fARB_t)SDL_GL_GetProcAddress( "glMultiTexCoord2fARB" );
				qglActiveTextureARB = (qglActiveTextureARB_t)SDL_GL_GetProcAddress( "glActiveTextureARB" );
				qglClientActiveTextureARB = (qglActiveTextureARB_t)SDL_GL_GetProcAddress( "glClientActiveTextureARB" );
#else
				qglMultiTexCoord2fARB = SDL_GL_GetProcAddress( "glMultiTexCoord2fARB" );
				qglActiveTextureARB = SDL_GL_GetProcAddress( "glActiveTextureARB" );
				qglClientActiveTextureARB = SDL_GL_GetProcAddress( "glClientActiveTextureARB" );
#endif

				if ( qglActiveTextureARB )
				{
					GLint glint = 0;
					qglGetIntegerv( GL_MAX_TEXTURE_UNITS_ARB, &glint );
					glConfig.numTextureUnits = (int) glint;
					if ( glConfig.numTextureUnits > 1 )
					{
						ri.Printf( PRINT_ALL, "...using GL_ARB_multitexture\n" );
					}
					else
					{
						qglMultiTexCoord2fARB = NULL;
						qglActiveTextureARB = NULL;
						qglClientActiveTextureARB = NULL;
						ri.Printf( PRINT_ALL, "...not using GL_ARB_multitexture, < 2 texture units\n" );
					}
				}
			}
			else
			{
				ri.Printf( PRINT_ALL, "...ignoring GL_ARB_multitexture\n" );
			}
		}
		else
		{
			ri.Printf( PRINT_ALL, "...GL_ARB_multitexture not found\n" );
		}

		// GL_EXT_compiled_vertex_array
		if ( SDL_GL_ExtensionSupported( "GL_EXT_compiled_vertex_array" ) )
		{
			if ( r_ext_compiled_vertex_array->value )
			{
				ri.Printf( PRINT_ALL, "...using GL_EXT_compiled_vertex_array\n" );
#ifdef CMOD_SDL3
				qglLockArraysEXT = (qglLockArraysEXT_t)SDL_GL_GetProcAddress( "glLockArraysEXT" );
				qglUnlockArraysEXT = (qglUnlockArraysEXT_t)SDL_GL_GetProcAddress( "glUnlockArraysEXT" );
#else
				qglLockArraysEXT = ( void ( APIENTRY * )( GLint, GLint ) ) SDL_GL_GetProcAddress( "glLockArraysEXT" );
				qglUnlockArraysEXT = ( void ( APIENTRY * )( void ) ) SDL_GL_GetProcAddress( "glUnlockArraysEXT" );
#endif
				if (!qglLockArraysEXT || !qglUnlockArraysEXT)
				{
					ri.Error (ERR_FATAL, "bad getprocaddress");
				}
			}
			else
			{
				ri.Printf( PRINT_ALL, "...ignoring GL_EXT_compiled_vertex_array\n" );
			}
		}
		else
		{
			ri.Printf( PRINT_ALL, "...GL_EXT_compiled_vertex_array not found\n" );
		}
	}

	textureFilterAnisotropic = qfalse;
	if ( SDL_GL_ExtensionSupported( "GL_EXT_texture_filter_anisotropic" ) )
	{
		if ( r_ext_texture_filter_anisotropic->integer ) {
			qglGetIntegerv( GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, (GLint *)&maxAnisotropy );
			if ( maxAnisotropy <= 0 ) {
				ri.Printf( PRINT_ALL, "...GL_EXT_texture_filter_anisotropic not properly supported!\n" );
				maxAnisotropy = 0;
			}
			else
			{
				ri.Printf( PRINT_ALL, "...using GL_EXT_texture_filter_anisotropic (max: %i)\n", maxAnisotropy );
				textureFilterAnisotropic = qtrue;
			}
		}
		else
		{
			ri.Printf( PRINT_ALL, "...ignoring GL_EXT_texture_filter_anisotropic\n" );
		}
	}
	else
	{
		ri.Printf( PRINT_ALL, "...GL_EXT_texture_filter_anisotropic not found\n" );
	}

	haveClampToEdge = qfalse;
	if ( QGL_VERSION_ATLEAST( 1, 2 ) || QGLES_VERSION_ATLEAST( 1, 0 ) || SDL_GL_ExtensionSupported( "GL_SGIS_texture_edge_clamp" ) )
	{
		ri.Printf( PRINT_ALL, "...using GL_SGIS_texture_edge_clamp\n" );
		haveClampToEdge = qtrue;
	}
	else
	{
		ri.Printf( PRINT_ALL, "...GL_SGIS_texture_edge_clamp not found\n" );
	}
#ifdef CMOD_SUPPORT_NON_POWER_OF_TWO_TEXTURES
	{
		cvar_t *npotCvar = ri.Cvar_Get( "r_ext_texture_non_power_of_two", "0", CVAR_ARCHIVE | CVAR_LATCH );
		useNonPowerOfTwoTextures = qfalse;
		if ( npotCvar->integer ) {
			if ( SDL_GL_ExtensionSupported( "GL_ARB_texture_non_power_of_two" ) )
			{
				ri.Printf( PRINT_ALL, "...using GL_ARB_texture_non_power_of_two\n" );
				useNonPowerOfTwoTextures = qtrue;
			}
			else
			{
				ri.Printf( PRINT_ALL, "...GL_ARB_texture_non_power_of_two not found\n" );
			}
		}
	}
#endif
}

#define R_MODE_FALLBACK 3 // 640 * 480

/*
===============
GLimp_Init

This routine is responsible for initializing the OS specific portions
of OpenGL
===============
*/
void GLimp_Init( qboolean fixedFunction )
{
#ifdef CMOD_RESOLUTION_HANDLING
	r_modeFullscreen = ri.Cvar_Get( "r_modeFullscreen", "-2", CVAR_ARCHIVE | CVAR_LATCH );
	r_customWidthFullscreen = ri.Cvar_Get( "r_customWidthFullscreen", "1280", CVAR_ARCHIVE | CVAR_LATCH );
	r_customHeightFullscreen = ri.Cvar_Get( "r_customHeightFullscreen", "720", CVAR_ARCHIVE | CVAR_LATCH );
#endif
#ifdef CMOD_CLAMP_WINDOW_SIZE
	r_clampWindowSize = ri.Cvar_Get( "r_clampWindowSize", "1", CVAR_ARCHIVE | CVAR_LATCH );
#endif
	ri.Printf( PRINT_DEVELOPER, "Glimp_Init( )\n" );

	r_allowSoftwareGL = ri.Cvar_Get( "r_allowSoftwareGL", "0", CVAR_LATCH );
	r_sdlDriver = ri.Cvar_Get( "r_sdlDriver", "", CVAR_ROM );
#ifdef CMOD_FAST_RESIZE
	r_allowResize = ri.Cvar_Get( "r_allowResize", "1", CVAR_ARCHIVE | CVAR_LATCH );
#else
	r_allowResize = ri.Cvar_Get( "r_allowResize", "0", CVAR_ARCHIVE | CVAR_LATCH );
#endif
	r_centerWindow = ri.Cvar_Get( "r_centerWindow", "0", CVAR_ARCHIVE | CVAR_LATCH );
	r_preferOpenGLES = ri.Cvar_Get( "r_preferOpenGLES", "-1", CVAR_ARCHIVE | CVAR_LATCH );
#ifdef CMOD_HIGH_DPI
	r_highDpi = ri.Cvar_Get( "r_highDpi", "0", CVAR_ARCHIVE | CVAR_LATCH );
#endif

	if( ri.Cvar_VariableIntegerValue( "com_abnormalExit" ) )
	{
		ri.Cvar_Set( "r_mode", va( "%d", R_MODE_FALLBACK ) );
		ri.Cvar_Set( "r_fullscreen", "0" );
		ri.Cvar_Set( "r_centerWindow", "0" );
		ri.Cvar_Set( "com_abnormalExit", "0" );
	}

#ifdef CMOD_SDL3
#ifdef __EMSCRIPTEN__
	// Setting fullscreen during init currently not supported
	ri.Cvar_Set( "r_fullscreen", "0" );
#endif
#endif

#ifdef CMOD_WINDOW_HANDLING
	Com_Memset( &whShared, 0, sizeof( whShared ) );
	whShared.SDL_window = &SDL_window;
	whShared.rend_glconfig = &glConfig;
#ifdef CMOD_RESOLUTION_HANDLING
	whShared.GLimp_GetDisplaySizeForMode = GLimp_GetDisplaySizeForMode;
#endif
#ifdef CMOD_FAST_RESIZE
#ifdef RENDERER_GL1
	whShared.R_ResizeRenderer = R_ResizeRenderer;
#endif
#endif
#ifdef CMOD_FREE_MENU_CURSOR
	whShared.LoadCursorImage = Stef_LoadCursorImage;
#endif
	ri.Stef_WindowHandling_OnGlimpInit( &whShared );
#endif

	ri.Sys_GLimpInit( );

	// Create the window and set up the context
#ifdef CMOD_RESOLUTION_HANDLING
	if(GLimp_StartDriverAndSetMode(R_MODE_AUTO, r_fullscreen->integer, r_noborder->integer, fixedFunction))
#else
	if(GLimp_StartDriverAndSetMode(r_mode->integer, r_fullscreen->integer, r_noborder->integer, fixedFunction))
#endif
		goto success;

	// Try again, this time in a platform specific "safe mode"
	ri.Sys_GLimpSafeInit( );

#ifdef CMOD_RESOLUTION_HANDLING
	if(GLimp_StartDriverAndSetMode(R_MODE_AUTO, r_fullscreen->integer, qfalse, fixedFunction))
#else
	if(GLimp_StartDriverAndSetMode(r_mode->integer, r_fullscreen->integer, qfalse, fixedFunction))
#endif
		goto success;

	// Finally, try the default screen resolution
#ifdef CMOD_RESOLUTION_HANDLING
	ri.Printf( PRINT_ALL, "Setting '%d' windowed / '%d' fullscreen mode failed, falling back on r_mode %d\n",
			r_mode->integer, r_modeFullscreen->integer, R_MODE_FALLBACK );

	if(GLimp_StartDriverAndSetMode(R_MODE_FALLBACK, qfalse, qfalse, fixedFunction))
		goto success;
#else
	if( r_mode->integer != R_MODE_FALLBACK )
	{
		ri.Printf( PRINT_ALL, "Setting r_mode %d failed, falling back on r_mode %d\n",
				r_mode->integer, R_MODE_FALLBACK );

		if(GLimp_StartDriverAndSetMode(R_MODE_FALLBACK, qfalse, qfalse, fixedFunction))
			goto success;
	}
#endif

	// Nothing worked, give up
	ri.Error( ERR_FATAL, "GLimp_Init() - could not load OpenGL subsystem" );

success:
	// These values force the UI to disable driver selection
	glConfig.driverType = GLDRV_ICD;
	glConfig.hardwareType = GLHW_GENERIC;

#ifdef CMOD_SDL3
	//FIXME SDL3 doesn't do gamma
	glConfig.deviceSupportsGamma = qfalse;
#else
#ifdef CMOD_BRIGHTNESS_CORE
	// Determined later by Stef_BrightnessInit
	glConfig.deviceSupportsGamma = qfalse;
#else
	// Only using SDL_SetWindowBrightness to determine if hardware gamma is supported
	glConfig.deviceSupportsGamma = !r_ignorehwgamma->integer &&
		SDL_SetWindowBrightness( SDL_window, 1.0f ) >= 0;
#endif
#endif

	// get our config strings
	Q_strncpyz( glConfig.vendor_string, (char *) qglGetString (GL_VENDOR), sizeof( glConfig.vendor_string ) );
	Q_strncpyz( glConfig.renderer_string, (char *) qglGetString (GL_RENDERER), sizeof( glConfig.renderer_string ) );
	if (*glConfig.renderer_string && glConfig.renderer_string[strlen(glConfig.renderer_string) - 1] == '\n')
		glConfig.renderer_string[strlen(glConfig.renderer_string) - 1] = 0;
	Q_strncpyz( glConfig.version_string, (char *) qglGetString (GL_VERSION), sizeof( glConfig.version_string ) );

	// manually create extension list if using OpenGL 3
	if ( qglGetStringi )
	{
		int i, numExtensions, extensionLength, listLength;
		const char *extension;

		qglGetIntegerv( GL_NUM_EXTENSIONS, &numExtensions );
		listLength = 0;

		for ( i = 0; i < numExtensions; i++ )
		{
			extension = (char *) qglGetStringi( GL_EXTENSIONS, i );
			extensionLength = strlen( extension );

			if ( ( listLength + extensionLength + 1 ) >= sizeof( glConfig.extensions_string ) )
				break;

			if ( i > 0 ) {
				Q_strcat( glConfig.extensions_string, sizeof( glConfig.extensions_string ), " " );
				listLength++;
			}

			Q_strcat( glConfig.extensions_string, sizeof( glConfig.extensions_string ), extension );
			listLength += extensionLength;
		}
	}
	else
	{
		Q_strncpyz( glConfig.extensions_string, (char *) qglGetString (GL_EXTENSIONS), sizeof( glConfig.extensions_string ) );
	}

	// initialize extensions
	GLimp_InitExtensions( fixedFunction );

	ri.Cvar_Get( "r_availableModes", "", CVAR_ROM );

	// This depends on SDL_INIT_VIDEO, hence having it here
	ri.IN_Init( SDL_window );
#ifdef CMOD_WINDOW_HANDLING
	ri.Cvar_Set( "r_fullscreen", glConfig.isFullscreen ? "1" : "0" );
#endif
}


/*
===============
GLimp_EndFrame

Responsible for doing a swapbuffers
===============
*/
void GLimp_EndFrame( void )
{
	// don't flip if drawing to front buffer
	if ( Q_stricmp( r_drawBuffer->string, "GL_FRONT" ) != 0 )
	{
		SDL_GL_SwapWindow( SDL_window );
	}

#ifndef CMOD_WINDOW_HANDLING
	if( r_fullscreen->modified )
	{
		int         fullscreen;
		qboolean    needToToggle;
#ifndef CMOD_RESOLUTION_HANDLING
		qboolean    sdlToggled = qfalse;
#endif

		// Find out the current state
		fullscreen = !!( SDL_GetWindowFlags( SDL_window ) & SDL_WINDOW_FULLSCREEN );

		if( r_fullscreen->integer && ri.Cvar_VariableIntegerValue( "in_nograb" ) )
		{
			ri.Printf( PRINT_ALL, "Fullscreen not allowed with in_nograb 1\n");
			ri.Cvar_Set( "r_fullscreen", "0" );
			r_fullscreen->modified = qfalse;
		}

		// Is the state we want different from the current state?
		needToToggle = !!r_fullscreen->integer != fullscreen;

		if( needToToggle )
		{
#ifndef CMOD_RESOLUTION_HANDLING
#ifdef CMOD_SDL3
			sdlToggled = SDL_SetWindowFullscreen( SDL_window, r_fullscreen->integer );
#else
			sdlToggled = SDL_SetWindowFullscreen( SDL_window, r_fullscreen->integer ) >= 0;
#endif

			// SDL_WM_ToggleFullScreen didn't work, so do it the slow way
			if( !sdlToggled )
#endif
				ri.Cmd_ExecuteText(EXEC_APPEND, "vid_restart\n");

			ri.IN_Restart( );
		}

		r_fullscreen->modified = qfalse;
	}
#endif
}
