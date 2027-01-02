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

// Included in renderer modules, at end of tr_common.h.

void Stef_RendererMiscInit( void );
void Stef_RendererMiscShutdown( void );
void Stef_BrightnessPrintInfo( void );

#ifdef CMOD_FREE_MENU_CURSOR
byte *Stef_LoadCursorImage( const char *name, int *width, int *height );
#endif

#ifdef CMOD_BRIGHTNESS_CORE
extern unsigned char s_gammatable[256];
void Stef_BrightnessInit( void );
void Stef_BrightnessOnDestroyWindow( void );
void Stef_BrightnessUpdateGamma( void );
#endif

#if defined( CMOD_GL1_SHADER_OVERBRIGHT ) && defined( RENDERER_GL1 )
void RB_SetGL2D( void );
float Stef_GL1ShaderOverbrightFactor( void );
void RB_ShaderOverbright( void );
#endif

#if defined( CMOD_GL2_FRAMEBUFFER_GAMMA ) && defined( RENDERER_GL2 )
qboolean Stef_GL2GammaInit( void );
qboolean Stef_GL2GammaActive( void );
qboolean Stef_GL2GammaOnly( void );
qboolean Stef_GL2GammaPresent( void );
void Stef_GL2GammaBeginRead( void );
void Stef_GL2GammaEndRead( void );
void Stef_GL2GammaShutdown( void );
void Stef_GL2ResolveViewDepth( void );
#endif
