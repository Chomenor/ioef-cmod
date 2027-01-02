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

// Define indicating which renderer we are in should be set by build
#if defined( RENDERER_GL1 )
	#if defined( RENDERER_GL2 )
		#error Conflicting RENDERER_ define
	#endif
	#include "../renderergl1/tr_local.h"
	#define IS_GL1 1
	#define IS_GL2 0
#elif defined( RENDERER_GL2 )
	#if defined( RENDERER_GL1 )
		#error Conflicting RENDERER_ define
	#endif
	#include "../renderergl2/tr_local.h"
	#define IS_GL1 0
	#define IS_GL2 1
#else
	#error Missing RENDERER_ define
#endif

#ifdef CMOD_BRIGHTNESS_CORE

// Support the old monitor-level gamma ramp as fallback when framebuffer isn't available.
#define HARDWARE_GAMMA_SUPPORT

// r_ignorehwgamma 1 disables all hardware gamma-like modes, including framebuffer gamma,
// for consistency with original meaning of this setting.
// r_ignorehwgamma 1* disables only actual display-based hardware gamma.
#define DISABLE_HARDWARE_GAMMA ( r_ignorehwgamma->integer )
#define FALLBACK_GAMMA_ONLY ( r_ignorehwgamma->integer && !strchr( r_ignorehwgamma->string, '*' ) )

typedef enum {
	GAMMA_FALLBACK,
	GAMMA_FRAMEBUFFER,
	GAMMA_HARDWARE,
} gammaMode_t;

typedef enum {
	OVERBRIGHT_DISABLED,
	OVERBRIGHT_FRAMEBUFFER,
	OVERBRIGHT_HARDWARE,
	OVERBRIGHT_SHADER,
} overbrightMode_t;

static struct {
	qboolean initialized;
	gammaMode_t gammaMode;
	overbrightMode_t overbrightMode;
	float oldGamma;

#ifdef HARDWARE_GAMMA_SUPPORT
	// Reapply gamma once to match original behavior due to r_gamma->modified.
	// This seems to help with some gamma issues, but it still seems unreliable.
	// Might be an SDL bug?
	qboolean hardwareGammaReapplied;
#endif
} bright_cfg;

/*
=================
GetTargetGamma
=================
*/
static float GetTargetGamma( void ) {
	#ifdef CMOD_CVAR_HANDLING
		// range check handled in cvar system instead
	#else
		if ( r_gamma->value < 0.5f ) {
			ri.Cvar_Set( "r_gamma", "0.5" );
		} else if ( r_gamma->value > 3.0f ) {
			ri.Cvar_Set( "r_gamma", "3.0" );
		}
	#endif

	return r_gamma->value;
}

/*
=================
GetTargetOverbrightFactor
=================
*/
static float GetTargetOverbrightFactor( void ) {
	#ifdef CMOD_MAP_BRIGHTNESS_SETTINGS
		float overbrightFactor = r_overBrightFactor->value;
	#else
		// Do a bit of clamping similar to GL1 R_SetColorMappings
		int overBrightBits = r_overBrightBits->integer;
		if ( overBrightBits < 0 ) {
			overBrightBits = 0;
		}
		if ( overBrightBits  > 2 ) {
			overBrightBits = 2;
		}
		float overbrightFactor = 1 << overBrightBits;
	#endif

	#ifdef CMOD_MAP_AUTO_ADJUST
		if ( r_autoOverBrightFactorShift->value < 0.0f && overbrightFactor > 1.0f )
			overbrightFactor = MAX( 1.0f, overbrightFactor + r_autoOverBrightFactorShift->value );
		if ( r_autoOverBrightFactorShift->value > 0.0f && overbrightFactor < 2.0f )
			overbrightFactor = MIN( 2.0f, overbrightFactor + r_autoOverBrightFactorShift->value );
		if ( r_autoOverBrightFactorMax->value > 0.0f && r_autoOverBrightFactorMax->value < overbrightFactor )
			overbrightFactor = r_autoOverBrightFactorMax->value;
	#endif

	if ( !isfinite( overbrightFactor ) || overbrightFactor < 1.0f ) {
		return 1.0f;
	}
	return overbrightFactor;
}

/*
=================
IsFramebufferGammaSupported
=================
*/
static qboolean IsFramebufferGammaSupported( void ) {
	#if defined( RENDERER_GL2 ) && defined( CMOD_GL2_FRAMEBUFFER_GAMMA )
		return Stef_GL2GammaActive();
	#endif
	#if defined( RENDERER_GL1 ) && defined( CMOD_GL1_FRAMEBUFFER_GAMMA )
		return tr.framebuffer_active;
	#endif
	return qfalse;
}

/*
=================
BuildGammaRamp

Based on R_SetColorMappings.
=================
*/
static void BuildGammaRamp( float gamma, float overbrightFactor, unsigned char *table ) {
	int i;
	int inf;
	for ( i = 0; i < 256; i++ ) {
		inf = (gamma != 1 ? 255 * pow ( i/255.0f, 1.0f / gamma ) : i) * overbrightFactor + 0.5f;
		if (inf < 0) {
			inf = 0;
		}
		if (inf > 255) {
			inf = 255;
		}
		table[i] = inf;
	}
}

#ifdef HARDWARE_GAMMA_SUPPORT
static qboolean hardwareGammaNeedsCleanup;

/*
=================
ApplyHardwareGamma

Called on init and when gamma changes. Returns qtrue on success.
=================
*/
static qboolean ApplyHardwareGamma( qboolean useOverbright ) {
	unsigned char table[256];
	hardwareGammaNeedsCleanup = qtrue;
	BuildGammaRamp( GetTargetGamma(), useOverbright ? tr.overbrightFactor : 1.0f, table );
	return GLimp_SetGamma( table, table, table );
}

/*
=================
CleanupHardwareGamma

Restore identity ramp when shutting down renderer or leaving hardware gamma mode.
=================
*/
static void CleanupHardwareGamma( void ) {
	if ( hardwareGammaNeedsCleanup ) {
		unsigned char table[256];
		BuildGammaRamp( 1.0f, 1.0f, table );
		GLimp_SetGamma( table, table, table );
		hardwareGammaNeedsCleanup = qfalse;
	}
}
#endif

/*
=================
UpdateSGamma

Update s_gammatable which is used for fallback texture gamma under GAMMA_FALLBACK.
=================
*/
static void UpdateSGamma( void ) {
	float overbrightFactor = bright_cfg.overbrightMode == OVERBRIGHT_HARDWARE ? tr.overbrightFactor : 1.0f;
	BuildGammaRamp( GetTargetGamma(), overbrightFactor, s_gammatable );
}

/*
=================
R_GammaCorrect

Color shift screenshot/video frame images.
=================
*/
void R_GammaCorrect( byte *buffer, int bufSize ) {
	float gamma = bright_cfg.gammaMode == GAMMA_HARDWARE ? GetTargetGamma() : 1.0f;
	float overbright = bright_cfg.overbrightMode == OVERBRIGHT_HARDWARE ? tr.overbrightFactor : 1.0f;
	if ( gamma != 1.0f || overbright != 1.0f ) {
		int i;
		static unsigned char table[256];
		static float oldGamma;
		static float oldOverbright;
		if ( oldGamma != gamma || oldOverbright != overbright ) {
			BuildGammaRamp( gamma, overbright, table );
			oldGamma = gamma;
			oldOverbright = overbright;
		}
		for ( i = 0; i < bufSize; i++ ) {
			buffer[i] = table[buffer[i]];
		}
	}
}

/*
=================
Stef_BrightnessInit
=================
*/
void Stef_BrightnessInit( void ) {
	bright_cfg.initialized = qtrue;
	bright_cfg.oldGamma = GetTargetGamma();
	tr.overbrightFactor = GetTargetOverbrightFactor();

	#ifdef RENDERER_GL2
		// This renderer has hardcoded overbright shaders
		bright_cfg.overbrightMode = OVERBRIGHT_SHADER;
	#endif

	if ( FALLBACK_GAMMA_ONLY ) {
		Com_Printf( "WARNING: Disabling gamma and overbright due to r_ignorehwgamma cvar.\n" );

	} else {
		#if defined( RENDERER_GL1) && defined( CMOD_GL1_FRAMEBUFFER_GAMMA )
			// Uses tr.overbrightFactor
			framebuffer_init();
		#endif
		#if defined( RENDERER_GL2 ) && defined( CMOD_GL2_FRAMEBUFFER_GAMMA )
			Stef_GL2GammaInit();
		#endif

		if ( IsFramebufferGammaSupported() ) {
			bright_cfg.gammaMode = GAMMA_FRAMEBUFFER;
			#ifndef RENDERER_GL2
				bright_cfg.overbrightMode = OVERBRIGHT_FRAMEBUFFER;
			#endif
		}

		#ifdef HARDWARE_GAMMA_SUPPORT
			if ( !DISABLE_HARDWARE_GAMMA && bright_cfg.gammaMode == GAMMA_FALLBACK ) {
				qboolean useOverbright = IS_GL1 && glConfig.isFullscreen;
				if ( ApplyHardwareGamma( useOverbright ) ) {
					bright_cfg.gammaMode = GAMMA_HARDWARE;
					if ( useOverbright ) {
						bright_cfg.overbrightMode = OVERBRIGHT_HARDWARE;
					}
				}
			}
		#endif

		#if defined( RENDERER_GL1 ) && defined( CMOD_GL1_SHADER_OVERBRIGHT )
			if ( bright_cfg.gammaMode == GAMMA_FALLBACK &&
					bright_cfg.overbrightMode == OVERBRIGHT_DISABLED ) {
				bright_cfg.overbrightMode = OVERBRIGHT_SHADER;
				// The fullscreen blend can at most double the destination color.
				if ( tr.overbrightFactor > 2.0f ) {
					tr.overbrightFactor = 2.0f;
				}
			}
		#endif
	}

	#ifdef HARDWARE_GAMMA_SUPPORT
		if ( bright_cfg.gammaMode != GAMMA_HARDWARE ) {
			CleanupHardwareGamma();
		}
	#endif

	glConfig.deviceSupportsGamma = bright_cfg.gammaMode != GAMMA_FALLBACK;
	if ( bright_cfg.overbrightMode == OVERBRIGHT_DISABLED ) {
		tr.overbrightFactor = 1.0f;
	}
	tr.identityLight = 1.0f / tr.overbrightFactor;
	tr.identityLightByte = 255 * tr.identityLight;
	UpdateSGamma();
}

#if defined( RENDERER_GL1 ) && defined( CMOD_GL1_SHADER_OVERBRIGHT )
/*
=================
Stef_GL1ShaderOverbrightFactor

Presentation depends on the overbright mode, independently of the gamma mode.
=================
*/
float Stef_GL1ShaderOverbrightFactor( void ) {
	return bright_cfg.overbrightMode == OVERBRIGHT_SHADER ? tr.overbrightFactor : 1.0f;
}
#endif

/*
=================
Stef_BrightnessOnDestroyWindow
=================
*/
void Stef_BrightnessOnDestroyWindow( void ) {
	#ifdef HARDWARE_GAMMA_SUPPORT
		CleanupHardwareGamma();
	#endif
}

/*
=================
Stef_BrightnessUpdateGamma

Checks for and applies changes to the r_gamma cvar. Can be called once per frame.
=================
*/
void Stef_BrightnessUpdateGamma( void ) {
	#ifdef HARDWARE_GAMMA_SUPPORT
		if ( bright_cfg.gammaMode == GAMMA_HARDWARE &&
				( !bright_cfg.hardwareGammaReapplied || GetTargetGamma() != bright_cfg.oldGamma ) ) {
			ApplyHardwareGamma( bright_cfg.overbrightMode == OVERBRIGHT_HARDWARE );
			bright_cfg.hardwareGammaReapplied = qtrue;
		}
	#endif

	if ( GetTargetGamma() != bright_cfg.oldGamma ) {
		UpdateSGamma();
	}

	bright_cfg.oldGamma = GetTargetGamma();
}

/*
=================
Stef_BrightnessPrintInfo

Called from GfxInfo_f, which is called at renderer startup, and by gfxinfo command.
=================
*/
void Stef_BrightnessPrintInfo( void ) {
#if defined( RENDERER_GL1 ) && defined( CMOD_GL1_SHADER_OVERBRIGHT )
	if ( bright_cfg.overbrightMode == OVERBRIGHT_SHADER ) {
		ri.Printf( PRINT_ALL, "GAMMA: %s w/ %g fullscreen blend overbright factor\n",
				bright_cfg.gammaMode == GAMMA_HARDWARE ? "hardware" : "software", tr.overbrightFactor );
	} else
#endif
	if ( bright_cfg.gammaMode == GAMMA_FRAMEBUFFER ) {
		ri.Printf( PRINT_ALL, "GAMMA: framebuffer w/ %g overbright factor\n", tr.overbrightFactor );
	} else if ( bright_cfg.gammaMode == GAMMA_HARDWARE ) {
		ri.Printf( PRINT_ALL, "GAMMA: hardware w/ %g overbright factor\n", tr.overbrightFactor );
	} else {
		ri.Printf( PRINT_ALL, "GAMMA: software\n" );
	}
}

#if defined( RENDERER_GL1 ) && defined( CMOD_GL1_SHADER_OVERBRIGHT )
/*
=============
RB_ShaderOverbright

Based on OpenArena's R_BrightItUp / R_BrightScreen fixed-function blend.
With source RGB = factor - 1, DST_COLOR / ONE gives destination * factor.
Called once at presentation, after all scene and 2D drawing has finished.
=============
*/
void RB_ShaderOverbright( void ) {
	float factor = Stef_GL1ShaderOverbrightFactor();
	float color;
	GLint drawBuffer;
	GLboolean rgba[4], stencil, texture2D;

	if ( factor <= 1.0f ) {
		return;
	}
#ifdef CMOD_GL1_FRAMEBUFFER_GAMMA
	// fbo_test can enable framebuffer presentation after brightness selection.
	if ( tr.framebuffer_active ) {
		return;
	}
#endif

	qglGetBooleanv( GL_COLOR_WRITEMASK, rgba );
	qglGetBooleanv( GL_STENCIL_TEST, &stencil );
	qglGetIntegerv( GL_DRAW_BUFFER, &drawBuffer );

	RB_SetGL2D();
	GL_Cull( CT_TWO_SIDED );
	GL_State( GLS_DEPTHTEST_DISABLE | GLS_SRCBLEND_DST_COLOR | GLS_DSTBLEND_ONE );
	GL_SelectTexture( 0 );
	qglGetBooleanv( GL_TEXTURE_2D, &texture2D );
	qglDisable( GL_TEXTURE_2D );
	qglDisable( GL_STENCIL_TEST );

	// Anaglyph leaves the last eye's color mask active. Process all RGB channels
	// together and preserve alpha. GL_BACK blends each stereo back buffer separately.
	qglColorMask( GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE );
	if ( glConfig.stereoEnabled ) {
		qglDrawBuffer( GL_BACK );
	}

	color = factor - 1.0f;
	qglColor4f( color, color, color, 1.0f );
	qglBegin( GL_QUADS );
	qglVertex2f( 0, 0 );
	qglVertex2f( glConfig.vidWidth, 0 );
	qglVertex2f( glConfig.vidWidth, glConfig.vidHeight );
	qglVertex2f( 0, glConfig.vidHeight );
	qglEnd();

	qglColor4f( 1, 1, 1, 1 );
	qglColorMask( rgba[0], rgba[1], rgba[2], rgba[3] );
	if ( glConfig.stereoEnabled ) {
		qglDrawBuffer( drawBuffer );
	}
	if ( texture2D ) {
		qglEnable( GL_TEXTURE_2D );
	}
	if ( stencil ) {
		qglEnable( GL_STENCIL_TEST );
	}
}
#endif

#endif	// CMOD_BRIGHTNESS_CORE

#ifdef CMOD_FREE_MENU_CURSOR

#if IS_GL1
void R_LoadImage( const char *name, byte **pic, int *width, int *height );
#else
void R_LoadImage( const char *name, byte **pic, int *width, int *height, GLenum *picFormat, int *numMips );
#endif

/*
=================
Stef_LoadCursorImage

Load the image as RGBA32. Returns NULL on error. Valid result must be freed with Z_Free.
=================
*/
byte *Stef_LoadCursorImage( const char *name, int *width, int *height ) {
	byte *pixels;
#if IS_GL1
	R_LoadImage( name, &pixels, width, height );
#else
	GLenum format;
	int numMips;
	R_LoadImage( name, &pixels, width, height, &format, &numMips );
	if ( pixels && format != GL_RGBA8 && format != GL_SRGB8_ALPHA8_EXT ) {
		ri.Free( pixels );
		return NULL;
	}
#endif
	return pixels;
}

#endif	// CMOD_FREE_MENU_CURSOR

/*
=================
Stef_RendererMiscInit
=================
*/
void Stef_RendererMiscInit( void ) {
#ifdef CMOD_BRIGHTNESS_CORE
	ri.Cvar_Get( "r_framebufferAnaglyphUnsupported", "0", CVAR_ROM );
	ri.Cvar_Set( "r_framebufferAnaglyphUnsupported", "0" );
	Com_Memset( &bright_cfg, 0, sizeof( bright_cfg ) );
#endif
}

/*
=================
Stef_RendererMiscShutdown
=================
*/
void Stef_RendererMiscShutdown( void ) {
}
