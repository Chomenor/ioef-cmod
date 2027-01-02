/*
===========================================================================
Copyright (C) 1999-2005 Id Software, Inc.
Copyright (C) 2020 Noah Metzger (chomenor@gmail.com)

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

#ifdef CMOD_ENGINE_ASPECT_CORRECT
// Use local filesystem headers to support acessing pk3 hash to determine mod compatibility
#include "../filesystem/fslocal.h"
#include "../client/client.h"

static struct {
	qboolean uiEnabled;
	qboolean cgameEnabled;
	qboolean fixedFov;
	cvarHandle_t viewSizeCvarHandle;

	qboolean damageShadersRegistered;
	qhandle_t painBlobShader;
	qhandle_t painShieldBlobShader;
	qhandle_t shieldBlobShader;

	//
	// Everything below this point is set by AspectCorrect_UpdateValues
	//

	cvarHandle_t fovCvarHandle;
	cvarHandle_t gunZCvarHandle;

	float scaleFactor;

	float xCenterOffset;
	float yCenterOffset;

	float xStretchFactor;
	float yStretchFactor;
} asc;

typedef enum {
	SCALE_CENTER,
	SCALE_STRETCH,
	SCALE_AUTO		// stretch graphics that fill screen, center otherwise
} scaleMode_t;

int compatibleVMHashes[] = {
	1129759511,		// Team Elite (teamelite/teamelite.pk3)
	358480674,		// Nano EF (nanoef/znanoef.pk3)
	-526952486,		// TOS Weapons 2 (tw2/pak0.pk3)
	-534723038,		// Mario Mod 2 (marmod2/mariomod0.pk3)
	540461259,		// XMas Mod (xmasmod/xmas_pak0.pk3)
};

#define UI_ASPECT_CORRECT_ENABLED ( ui_aspectCorrect->integer >= 0 ? ui_aspectCorrect->integer : cg_aspectCorrect->integer )
#define CGAME_ASPECT_CORRECT_ENABLED ( clc.state >= CA_ACTIVE ? cg_aspectCorrect->integer : UI_ASPECT_CORRECT_ENABLED )
#define ASPECT_CORRECT_GUN_POS_ENABLED ( cg_aspectCorrectGunPos->integer >= 0 ? cg_aspectCorrectGunPos->integer : cg_aspectCorrect->integer )

// Should be same as default set in other places to avoid unwanted overrides
#define CG_FOV_DEFAULT "85*"

// Have cgame render at this fov, then convert to actual fov afterwards
#define CGAME_FOV 80

#define GUN_OFFSET( fov ) ( fov > 80.0f ? -0.2f * ( fov - 80.0f ) : 0 )		// CG_AddViewWeapon
#define SCREEN_QUAD_RADIUS( fov ) ( fov > 80 ? 8.0f + ( fov - 80 ) * 0.2f : 8.0f )	// CG_DrawScreenQuad
#define SCREEN_QUAD_RADIUS_EXT( fov ) ( SCREEN_QUAD_RADIUS( fov ) + ( fov > 120 ? ( fov - 120 ) * 0.4f : 0 ) )

#define CONVERT_FOV( old_fov, old_size, new_size ) \
	( atan2( new_size, ( old_size ) / tan( ( old_fov ) / 360.0f * M_PI ) ) * 360.0f / M_PI )

/*
================
AspectCorrect_UpdateValues
================
*/
static void AspectCorrect_UpdateValues( void ) {
	asc.xStretchFactor = cls.glconfig.vidWidth / 640.0f;
	asc.yStretchFactor = cls.glconfig.vidHeight / 480.0f;

	if ( cls.glconfig.vidWidth * 3 > cls.glconfig.vidHeight * 4 ) {
		asc.scaleFactor = asc.yStretchFactor;
		asc.xCenterOffset = ( cls.glconfig.vidWidth - 640.0f * asc.scaleFactor ) / 2.0f;
		asc.yCenterOffset = 0.0f;
	} else {
		asc.scaleFactor = asc.xStretchFactor;
		asc.xCenterOffset = 0.0f;
		asc.yCenterOffset = ( cls.glconfig.vidHeight - 480.0f * asc.scaleFactor ) / 2.0f;
	}

	{
		vmCvar_t temp;
#ifdef CMOD_SETTINGS
		Cvar_Register( &temp, "cg_fov", CG_FOV_DEFAULT, 0, qtrue );
		asc.fovCvarHandle = temp.handle;
		Cvar_Register( &temp, "cg_gunZ", "0", 0, qtrue );
#else
		Cvar_Register( &temp, "cg_fov", CG_FOV_DEFAULT, 0 );
		asc.fovCvarHandle = temp.handle;
		Cvar_Register( &temp, "cg_gunZ", "0", 0 );
#endif
		asc.gunZCvarHandle = temp.handle;
	}
}

/*
================
AspectCorrect_VMFromCompatibleMod
================
*/
qboolean AspectCorrect_VMFromCompatibleMod( const char *module, const fsc_file_t *sourceFile ) {
	if ( sourceFile && sourceFile->sourcetype == FSC_SOURCETYPE_PK3 ) {
		unsigned int pk3Hash = FSC_GetBaseFile( sourceFile, &fs.index )->pk3_hash;
		int i;

		for ( i = 0; i < ARRAY_LEN( compatibleVMHashes ); ++i ) {
			if ( (unsigned int)compatibleVMHashes[i] == pk3Hash ) {
				return qtrue;
			}
		}
	}

	return qfalse;
}

/*
================
AspectCorrect_OnVmCreate

Called when a VM is about to be instantiated. sourceFile may be null in error cases.
================
*/
void AspectCorrect_OnVmCreate( const char *module, const fsc_file_t *sourceFile ) {
	qboolean *enabled;

	if ( !Q_stricmp( module, "cgame" ) ) {
		enabled = &asc.cgameEnabled;
		asc.fixedFov = qfalse;
		asc.damageShadersRegistered = qfalse;
	} else if ( !Q_stricmp( module, "ui" ) ) {
		enabled = &asc.uiEnabled;
	} else {
		return;
	}

	if ( cl_engineAspectCorrect->integer >= 2 ||
			( cl_engineAspectCorrect->integer && AspectCorrect_VMFromCompatibleMod( module, sourceFile ) ) ) {
		*enabled = qtrue;
		Com_Printf( "Enabling engine aspect scaling support for module %s\n", module );
		if ( enabled == &asc.cgameEnabled ) {
			vmCvar_t temp;
#ifdef CMOD_SETTINGS
			Cvar_Register( &temp, "cg_viewsize", "100", 0, qtrue );
#else
			Cvar_Register( &temp, "cg_viewsize", "100", 0 );
#endif
			asc.viewSizeCvarHandle = temp.handle;
		}
		AspectCorrect_UpdateValues();
	} else {
		*enabled = qfalse;
	}
}

#if defined( CMOD_FAST_RESIZE ) || defined( CMOD_FREE_MENU_CURSOR )
/*
================
AspectCorrect_ModuleActive

The module always uses virtual coordinates when this mode is active.
================
*/
qboolean AspectCorrect_ModuleActive( vmType_t vm_type ) {
	if ( vm_type == VM_UI ) {
		return asc.uiEnabled;
	}
	if ( vm_type == VM_CGAME ) {
		return asc.cgameEnabled;
	}
	return qfalse;
}
#endif

/*
================
AspectCorrect_AdjustFrom640

Adjusted for resolution and screen aspect ratio
================
*/
static void AspectCorrect_AdjustFrom640( float *x, float *y, float *w, float *h, scaleMode_t mode ) {
	AspectCorrect_UpdateValues();

	if ( mode == SCALE_STRETCH || ( mode == SCALE_AUTO && *w == 640.0f ) ) {
		*x *= asc.xStretchFactor;
		*w *= asc.xStretchFactor;
	} else {
		*x = *x * asc.scaleFactor + asc.xCenterOffset;
		*w *= asc.scaleFactor;
	}

	if ( mode == SCALE_STRETCH || ( mode == SCALE_AUTO && *h == 480.0f ) ) {
		*y *= asc.yStretchFactor;
		*h *= asc.yStretchFactor;
	} else {
		*y = *y * asc.scaleFactor + asc.yCenterOffset;
		*h *= asc.scaleFactor;
	}
}

/*
================
AspectCorrect_AdjustFrom640Int

Adjusted for resolution and screen aspect ratio
================
*/
static void AspectCorrect_AdjustFrom640Int( int *x, int *y, int *w, int *h, scaleMode_t mode ) {
	float fx = *x, fy = *y, fw = *w, fh = *h;
	AspectCorrect_AdjustFrom640( &fx, &fy, &fw, &fh, mode );
	*x = fx;
	*y = fy;
	*w = fw + 0.001f;
	*h = fh + 0.001f;
}

/*
================
AspectCorrect_DrawStretchPic
================
*/
static void AspectCorrect_DrawStretchPic( float x, float y, float w, float h,
		float s1, float t1, float s2, float t2, qhandle_t hShader, scaleMode_t mode ) {
	AspectCorrect_AdjustFrom640( &x, &y, &w, &h, mode );
	re.DrawStretchPic( x, y, w, h, s1, t1, s2, t2, hShader );
}

/*
================
AspectCorrect_GetFovSetting

Get the current target fov, adjusting for cg_fov trailing '*' scaling specifier if needed.
================
*/
static float AspectCorrect_GetFovSetting( vmType_t vm_type ) {
	float fov;
	static cvar_t *cvar_cg_fov;

	if ( vm_type == VM_CGAME && asc.fixedFov ) {
		// Match the base FOV used by CG_CalcFov for DF_FIXED_FOV.
		return 80.0f;
	}

	if ( !cvar_cg_fov ) {
		cvar_cg_fov = Cvar_Get( "cg_fov", "85*", 0 );
	}
	fov = Com_Clamp( 1, 120, cvar_cg_fov->value );

	if ( strchr( cvar_cg_fov->string, '*' ) ) {
		// Convert hor+ fov
		fov = CONVERT_FOV( fov, cls.glconfig.vidHeight * 4.0f / 3.0f, cls.glconfig.vidWidth );
	}

	return fov;
}

/*
================
AspectCorrect_RenderScene
================
*/
static void AspectCorrect_RenderScene( vmType_t vm_type, const refdef_t *fd, scaleMode_t mode ) {
	refdef_t newfd = *fd;
	AspectCorrect_AdjustFrom640Int( &newfd.x, &newfd.y, &newfd.width, &newfd.height, mode );

	if ( fd->width == 640 && fd->height == 480 ) {
		if ( cl.snap.ps.pm_type == PM_INTERMISSION && cls.glconfig.vidWidth * 3 > cls.glconfig.vidHeight * 4
				&& mode == SCALE_AUTO ) {
			newfd.fov_x = CONVERT_FOV( newfd.fov_y, cls.glconfig.vidHeight, cls.glconfig.vidWidth );
		} else if ( cl.snap.ps.pm_type == PM_INTERMISSION || cl.snap.ps.introTime > cl.serverTime ) {
			newfd.fov_y = CONVERT_FOV( newfd.fov_x, cls.glconfig.vidWidth, cls.glconfig.vidHeight );
		} else {
			// Recalculate both x and y fov
			float factor = ( vm_type == VM_CGAME && asc.fixedFov ) ? 1.0f :
					tan( CGAME_FOV / 360.0f * M_PI ) / tan( AspectCorrect_GetFovSetting( vm_type ) / 360.0f * M_PI );
			float x = cls.glconfig.vidWidth / tan( newfd.fov_x / 360.0f * M_PI );
			newfd.fov_x = atan2( cls.glconfig.vidWidth, x * factor ) * 360.0f / M_PI;
			x = ( cls.glconfig.vidWidth * 3.0f / 4.0f ) / tan( newfd.fov_y / 360.0f * M_PI );
			newfd.fov_y = atan2( cls.glconfig.vidHeight, x * factor ) * 360.0f / M_PI;
		}
	}

	re.RenderScene( &newfd );
}

/*
================
AspectCorrect_GetGunAdjust

Get the cg_gunZ correction value to patch gun location.
================
*/
static float AspectCorrect_GetGunAdjust( void ) {
	float fov = AspectCorrect_GetFovSetting( VM_CGAME );

	if ( ASPECT_CORRECT_GUN_POS_ENABLED ) {
		// Normalize to 4:3
		fov = CONVERT_FOV( fov, cls.glconfig.vidWidth, cls.glconfig.vidHeight * 4.0f / 3.0f );
	}

	// Calculate gun offset we want to use and subtract original adjustment done by cgame
	return Cvar_VariableValue( "cg_gunZ" ) + GUN_OFFSET( fov ) - GUN_OFFSET( CGAME_FOV );
}

/*
================
AspectCorrect_OverrideVMCvar

Hack to force a certain value for a cvar in VM.
================
*/
static void AspectCorrect_OverrideVMCvar( vmCvar_t *cvar, float value ) {
	cvar->value = value;
	cvar->integer = value;
	Com_sprintf( cvar->string, sizeof( cvar->string ), "%f", value );
	cvar->modificationCount = -( ( value + 1000 ) * 1000 );
}

/*
================
AspectCorrect_IsDamageShader

Large damage indicators from CG_DrawScreenBlob can also match the fullscreen sprite checks.
================
*/
static qboolean AspectCorrect_IsDamageShader( qhandle_t shader ) {
	if ( !shader ) {
		return qfalse;
	}

	if ( !asc.damageShadersRegistered ) {
		asc.painBlobShader = re.RegisterShader( "gfx/misc/painblob" );
		asc.painShieldBlobShader = re.RegisterShader( "gfx/misc/painshieldblob" );
		asc.shieldBlobShader = re.RegisterShader( "gfx/misc/shieldblob" );
		asc.damageShadersRegistered = qtrue;
	}

	return shader == asc.painBlobShader || shader == asc.painShieldBlobShader || shader == asc.shieldBlobShader;
}

/*
================
AspectCorrect_OnCgameSyscall

Returns qtrue to abort normal handling of syscall. retval specifies value to return to VM.
================
*/
qboolean AspectCorrect_OnCgameSyscall( intptr_t *args, intptr_t *retval ) {
	if ( asc.cgameEnabled ) {
		*retval = 0;

		switch( args[0] ) {
			case CG_GETGAMESTATE:
			{
				// Refresh the flag whenever cgame reads the initial or updated gamestate.
				const char *info = cl.gameState.stringData + cl.gameState.stringOffsets[ CS_SERVERINFO ];
				asc.fixedFov = ( atoi( Info_ValueForKey( info, "dmflags" ) ) & DF_FIXED_FOV ) != 0;
				break;
			}

			case CG_GETGLCONFIG:
			{
				glconfig_t *glconfig = VMA(1);
#ifdef CMOD_VM_BOUNDS_CHECKS
				VM_CHECKBOUNDS( cgvm, args[1], sizeof( glconfig_t ) );
#endif
				*glconfig = cls.glconfig;
				glconfig->vidWidth = 640;
				glconfig->vidHeight = 480;
				return qtrue;
			}

			case CG_R_ADDREFENTITYTOSCENE:
			{
				const refEntity_t *refent = VMA(1);
				if ( refent->reType == RT_SPRITE && refent->renderfx == RF_FIRST_PERSON &&
						refent->data.sprite.radius >= 8.0f && refent->shaderRGBA[0] == refent->shaderRGBA[1] &&
						refent->shaderRGBA[0] == refent->shaderRGBA[2] &&
						!AspectCorrect_IsDamageShader( refent->customShader ) ) {
					// Recalculate radius for fullscreen shaders from CG_DrawScreenQuad, such as
					// transporter effect, or Medusan Ambassador from tos weapons mod
					refEntity_t adjusted = *refent;
					float fov = AspectCorrect_GetFovSetting( VM_CGAME );
					if ( cl.snap.ps.pm_type == PM_INTERMISSION ) {
						if ( cls.glconfig.vidWidth * 3 > cls.glconfig.vidHeight * 4 && CGAME_ASPECT_CORRECT_ENABLED ) {
							fov = CONVERT_FOV( 90, cls.glconfig.vidHeight * 4.0f / 3.0f, cls.glconfig.vidWidth );
						} else {
							fov = 90;
						}
					}
					adjusted.data.sprite.radius = SCREEN_QUAD_RADIUS_EXT( fov );
					re.AddRefEntityToScene( &adjusted );
					return qtrue;
				}
				break;
			}

			case CG_R_RENDERSCENE:
				AspectCorrect_RenderScene( VM_CGAME, VMA(1), CGAME_ASPECT_CORRECT_ENABLED ? SCALE_AUTO : SCALE_STRETCH );
				return qtrue;

			case CG_R_DRAWSTRETCHPIC:
				AspectCorrect_DrawStretchPic( VMF(1), VMF(2), VMF(3), VMF(4), VMF(5), VMF(6), VMF(7), VMF(8), args[9],
						CGAME_ASPECT_CORRECT_ENABLED ? SCALE_AUTO : SCALE_STRETCH );
				return qtrue;

			case CG_CVAR_UPDATE:
			{
				vmCvar_t *cvar = VMA(1);
				if ( cvar->handle == asc.fovCvarHandle ) {
					AspectCorrect_OverrideVMCvar( cvar, CGAME_FOV );
					return qtrue;
				}
				if ( cvar->handle == asc.viewSizeCvarHandle ) {
					// Force cg_viewsize to 100, since aspect correction currently doesn't support partial views.
					AspectCorrect_OverrideVMCvar( cvar, 100 );
					return qtrue;
				}
				if ( cvar->handle == asc.gunZCvarHandle ) {
					AspectCorrect_OverrideVMCvar( cvar, AspectCorrect_GetGunAdjust() );
					return qtrue;
				}
				break;
			}
		}
	}

	return qfalse;
}

/*
================
AspectCorrect_OnUISyscall

Returns qtrue to abort normal handling of syscall. retval specifies value to return to VM.
================
*/
qboolean AspectCorrect_OnUISyscall( intptr_t *args, intptr_t *retval ) {
	if ( asc.uiEnabled ) {
		*retval = 0;

		switch( args[0] ) {
			case UI_GETGLCONFIG:
			{
				glconfig_t *glconfig = VMA(1);
#ifdef CMOD_VM_BOUNDS_CHECKS
				VM_CHECKBOUNDS( uivm, args[1], sizeof( glconfig_t ) );
#endif
				*glconfig = cls.glconfig;
				glconfig->vidWidth = 640;
				glconfig->vidHeight = 480;
				return qtrue;
			}

			case UI_R_RENDERSCENE:
				AspectCorrect_RenderScene( VM_UI, VMA(1), UI_ASPECT_CORRECT_ENABLED ? SCALE_CENTER : SCALE_STRETCH );
				return qtrue;

			case UI_R_DRAWSTRETCHPIC:
				AspectCorrect_DrawStretchPic( VMF(1), VMF(2), VMF(3), VMF(4), VMF(5), VMF(6), VMF(7), VMF(8), args[9],
						UI_ASPECT_CORRECT_ENABLED ? SCALE_AUTO : SCALE_STRETCH );
				return qtrue;
		}
	}

	return qfalse;
}

#endif
