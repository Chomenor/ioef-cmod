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

#ifdef CMOD_VM_EXTENSIONS
#include "../qcommon/q_shared.h"
#include "../qcommon/qcommon.h"

#ifdef CMOD_SERVER_BROWSER_SUPPORT
int CL_ServerStatusExt( char *serverAddress, char *serverStatusString, int maxLen, char *extString, int extLen );
#endif

#define VMEXT_TRAP_OFFSET 2400
#define VMEXT_TRAP_GETVALUE 700

typedef enum {
#ifdef CMOD_SERVER_BROWSER_SUPPORT
	VMEXT_LAN_SERVERSTATUS_EXT,
#endif
#ifdef CMOD_CLIENT_ALT_SWAP_SUPPORT
	VMEXT_ALTSWAP_SET_STATE,
#endif
#ifdef CMOD_SUPPORT_STATUS_SCORES_OVERRIDE
	VMEXT_STATUS_SCORES_OVERRIDE_SET_ARRAY,
#endif
#ifdef CMOD_FAST_RESIZE
	VMEXT_GET_RESOLUTION,
#endif
#ifdef CMOD_FREE_MENU_CURSOR
	VMEXT_UPDATE_MENU_CURSOR,
#endif

	VMEXT_FUNCTION_COUNT
} vmext_function_id_t;

/*
==================
VMExt_CheckGetString

Handles GetValue calls returning strings.
Returns qtrue on match and writes result to buffer, qfalse otherwise.
==================
*/
static qboolean VMExt_CheckGetString( const char *command, char *buffer, unsigned int size, vmType_t vm_type ) {
#ifdef CMOD_CROSSHAIR
	if ( !Q_stricmp( command, "crosshair_get_current_shader" ) ) {
		// Returns 0 to display no crosshair, >0 for shdader handle value, or -1 if engine crosshair mode is inactive.
		Com_sprintf( buffer, size, "%i", CMCrosshair_GetCurrentShader() );
		return qtrue;
	}
	if ( !Q_stricmp( command, "crosshair_advance_current" ) ) {
		// Returns 1 if successful, 0 if engine crosshair mode is inactive.
		Com_sprintf( buffer, size, "%i", CMCrosshair_VMAdvanceCurrentCrosshair( VMPermissions_CheckTrusted( vm_type ) ) );
		return qtrue;
	}
	if ( !Q_stricmp( command, "crosshair_register_support" ) ) {
		CMCrosshair_RegisterVMSupport( vm_type );
		Q_strncpyz( buffer, "1", size );
		return qtrue;
	}
#endif
#ifdef CMOD_VM_CONFIG_VALUES
	{
		int i;
		static const char *keys[][2] = {
			// Display this version value in the UI menu pane.
			{ "ui_version_string", "cMod HM v1.32" },

			// Enable UI options for various cvar settings.
#ifdef CMOD_MAP_BRIGHTNESS_SETTINGS
			{ "ui_support_r_ext_mapLightingGamma", "1" },
			{ "ui_support_r_ext_overBrightFactor", "1" },
#endif
			{ "ui_support_r_intensity", "1" },
#ifdef CMOD_FRACTIONAL_INTENSITY
			{ "ui_support_r_intensity_fractional", "1" },
#endif
			{ "ui_support_r_swapInterval", "1" },
			{ "ui_support_r_ext_max_anisotropy", "1" },
#ifdef USE_OPENAL
			{ "ui_support_s_useOpenAL", "1" },
#else
			{ "ui_support_s_useOpenAL", "0" },
#endif

			// Disable UI options for deprecated settings.
			{ "ui_no_cd_key", "1" },
			{ "ui_no_a3d", "1" },
			{ "ui_skip_k_language", "1" },
			{ "ui_skip_r_glDriver", "1" },
			{ "ui_skip_r_allowExtensions", "1" },
			{ "ui_skip_r_colorbits", "1" },
			{ "ui_skip_r_depthbits", "1" },
			{ "ui_skip_r_stencilbits", "1" },
			{ "ui_skip_r_texturebits", "1" },
			{ "ui_skip_r_lowEndVideo", "1" },
			{ "ui_skip_r_finish", "1" },
			{ "ui_skip_s_khz", "1" },
			{ "ui_skip_strafe", "1" },
			{ "ui_suppress_cg_viewsize", "1" },
			{ "ui_suppress_cl_freelook", "1" },

			// Use extension commands instead of cvars to access/modify certain settings to allow more engine implementation flexibility.
			{ "ui_support_cmd_get_multisample", "1" },
			{ "ui_support_cmd_set_multisample", "1" },
			{ "ui_support_cmd_get_framebuffer", "1" },
			{ "ui_support_cmd_set_framebuffer", "1" },
#ifdef CMOD_MOUSE_WARPING_OPTION
			{ "ui_support_cmd_get_raw_mouse", "1" },
			{ "ui_support_cmd_set_raw_mouse", "1" },
#endif

			// Indicate support for console commands.
			{ "ui_support_minimize", "1" },
			{ "ui_support_screenshotJPEG", "1" },

			// Indicate that "globalservers" command with parameter 0 fetches all masters.
			{ "ui_support_globalservers_multi_fetch", "1" },

#ifdef CMOD_SAFE_MASTER_QUERY
			{ "ui_globalservers_safe_query_index", "-1" },
#endif

#ifdef CMOD_RESOLUTION_HANDLING
			// Indicates that the r_mode cvar only applies to windowed mode, not fullscreen.
			{ "ui_using_windowed_r_mode", "1" },
#endif

			// Indicates that the UI can use more modern settings for the "video options" templates in the video data menu.
			{ "ui_modern_video_templates", "1" },
#ifdef CMOD_FAST_FULLSCREEN_SWITCH
			{ "ui_fullscreen_switch_button", "1" },
#endif
		};

		for ( i = 0; i < ARRAY_LEN( keys ); ++i ) {
			if ( !Q_stricmp( command, keys[i][0] ) ) {
				Q_strncpyz( buffer, keys[i][1], size );
				return qtrue;
			}
		}
	}

#ifdef USE_RENDERER_DLOPEN
	// Only trusted VM can set cl_renderer, so only display UI renderer option when actually supported
	if ( ( !Q_stricmp( command, "ui_support_cl_renderer_opengl1" ) ||
			!Q_stricmp( command, "ui_support_cl_renderer_opengl2" ) ) && VMPermissions_CheckTrusted( vm_type ) ) {
		Q_strncpyz( buffer, "1", size );
		return qtrue;
	}
#endif

	if ( !Q_stricmp( command, "ui_using_global_s_volume" ) ) {
		// Indicate whether s_volume scales everything including music, and that the UI should label it as something like
		// "overall volume" instead of "effects volume".
		const char *result = !Q_stricmp( Cvar_VariableString( "s_backend" ), "base" ) ? "1" : "0";
		Q_strncpyz( buffer, result, size );
		return qtrue;
	}

	if ( !Q_stricmp( command, "cmd_get_multisample" ) ) {
		Com_sprintf( buffer, size, "%i", Cvar_VariableIntegerValue( "r_ext_multisample" ) );
		return qtrue;
	}
	if ( !Q_stricmpn( command, "cmd_set_multisample ", sizeof( "cmd_set_multisample " ) - 1 ) ) {
		int value = atoi( &command[sizeof( "cmd_set_multisample " ) - 1] );
		if ( value >= 4 )
			value = 4;
		else if ( value >= 2 )
			value = 2;
		else
			value = 0;

		// For now just set both the standard and framebuffer multisample values
		// It's not pretty but it seems to work sufficiently well
#ifdef CMOD_CVAR_HANDLING
		Cvar_SetSafe( "r_ext_multisample", va( "%i", value ), VMPermissions_CheckTrusted( vm_type ) );
		Cvar_SetSafe( "r_ext_framebuffer_multisample", va( "%i", value ), VMPermissions_CheckTrusted( vm_type ) );
#else
		Cvar_SetSafe( "r_ext_multisample", va( "%i", value ) );
		Cvar_SetSafe( "r_ext_framebuffer_multisample", va( "%i", value ) );
#endif
		return qtrue;
	}

	if ( !Q_stricmp( command, "cmd_get_framebuffer" ) ) {
		// Returns whether framebuffer is currently enabled
		if ( !Q_stricmp( Cvar_VariableString( "cl_renderer" ), "opengl2" ) ) {
			Q_strncpyz( buffer, Cvar_VariableIntegerValue( "r_ext_framebuffer_object" ) ? "1" : "0", size );
		} else {
			Q_strncpyz( buffer, Cvar_VariableIntegerValue( "r_framebuffer" ) ? "1" : "0", size );
		}
		return qtrue;
	}
	if ( !Q_stricmpn( command, "cmd_set_framebuffer ", sizeof( "cmd_set_framebuffer " ) - 1 ) ) {
		int value = atoi( &command[sizeof( "cmd_set_framebuffer " ) - 1] ) ? 1 : 0;
		// For now just set both opengl1 (r_framebuffer) and opengl2 (r_ext_framebuffer_object) values
#ifdef CMOD_CVAR_HANDLING
		Cvar_SetSafe( "r_framebuffer", va( "%i", value ), VMPermissions_CheckTrusted( vm_type ) );
		Cvar_SetSafe( "r_ext_framebuffer_object", va( "%i", value ), VMPermissions_CheckTrusted( vm_type ) );
#else
		Cvar_SetSafe( "r_framebuffer", va( "%i", value ) );
		Cvar_SetSafe( "r_ext_framebuffer_object", va( "%i", value ) );
#endif
		return qtrue;
	}

#ifdef CMOD_MOUSE_WARPING_OPTION
	if ( !Q_stricmp( command, "cmd_get_raw_mouse" ) ) {
		Com_sprintf( buffer, size, "%i", !Cvar_VariableIntegerValue( "in_mouse_warping" ) );
		return qtrue;
	}
	if ( !Q_stricmpn( command, "cmd_set_raw_mouse ", sizeof( "cmd_set_raw_mouse " ) - 1 ) ) {
		int value = atoi( &command[sizeof( "cmd_set_raw_mouse " ) - 1] );
#ifdef CMOD_CVAR_HANDLING
		Cvar_SetSafe( "in_mouse_warping", value ? "0" : "1", VMPermissions_CheckTrusted( vm_type ) );
#else
		Cvar_SetSafe( "in_mouse_warping", value ? "0" : "1" );
#endif
		Cbuf_AddText( "in_restart\n" );
		return qtrue;
	}
#endif
#endif

	return qfalse;
}

/*
==================
VMExt_CheckGetFunction

Handles GetValue calls returning extended functions.
Returns trap id on success, -1 otherwise.
==================
*/
static int VMExt_CheckGetFunction( const char *command, vmType_t vm_type ) {
#ifdef CMOD_SERVER_BROWSER_SUPPORT
	if ( !Q_stricmp( command, "trap_lan_serverstatus_ext" ) )
		return VMEXT_LAN_SERVERSTATUS_EXT;
#endif
#ifdef CMOD_CLIENT_ALT_SWAP_SUPPORT
	if ( !Q_stricmp( command, "trap_altswap_set_state" ) )
		return VMEXT_ALTSWAP_SET_STATE;
#endif
#ifdef CMOD_SUPPORT_STATUS_SCORES_OVERRIDE
	if ( !Q_stricmp( command, "trap_status_scores_override_set_array" ) )
		return VMEXT_STATUS_SCORES_OVERRIDE_SET_ARRAY;
#endif
#ifdef CMOD_FAST_RESIZE
	if ( ( vm_type == VM_UI || vm_type == VM_CGAME ) && !Q_stricmp( command, "trap_get_resolution" ) ) {
		return VMEXT_GET_RESOLUTION;
	}
#endif
#ifdef CMOD_FREE_MENU_CURSOR
	if ( vm_type == VM_UI && !Q_stricmp( command, "trap_update_menu_cursor" ) ) {
		return VMEXT_UPDATE_MENU_CURSOR;
	}
#endif

	return -1;
}

/*
==================
VMExt_HandleVMSyscall

Handles VM system calls for GetValue or other extended functions.
Returns qtrue to abort standard syscall handling, qfalse otherwise.
==================
*/
qboolean VMExt_HandleVMSyscall( intptr_t *args, vmType_t vm_type, vm_t *vm, intptr_t *retval ) {
	int function_id;
	*retval = 0;

	// Handle GetValue call
	if ( args[0] == VMEXT_TRAP_GETVALUE ) {
		unsigned int size = args[2];
		char *buffer = VMA( 1 );
		const char *command = VMA( 3 );

#ifdef CMOD_VM_BOUNDS_CHECKS
		VM_CHECKBOUNDS( vm, args[1], size );
		if ( !size ) {
			return qtrue;
		}
#endif

		if ( size ) {
			*buffer = '\0';
		}

		if ( VMExt_CheckGetString( command, buffer, size, vm_type ) ) {
			*retval = 1;
		} else {
			function_id = VMExt_CheckGetFunction( command, vm_type );
			if ( function_id >= 0 ) {
				Com_sprintf( buffer, size, "%i", VMEXT_TRAP_OFFSET + function_id );
				*retval = 1;
			}
		}

		return qtrue;
	}

	// Handle extension function calls
	function_id = args[0] - VMEXT_TRAP_OFFSET;
	if ( function_id >= 0 && function_id < VMEXT_FUNCTION_COUNT ) {

#ifdef CMOD_SERVER_BROWSER_SUPPORT
		if ( function_id == VMEXT_LAN_SERVERSTATUS_EXT ) {
#ifdef CMOD_VM_BOUNDS_CHECKS
			VM_CHECKBOUNDS( vm, args[2], args[3] );
			if ( args[5] > 0 ) {
				VM_CHECKBOUNDS( vm, args[4], args[5] );
			}
#endif
			*retval = CL_ServerStatusExt( VMA(1), VMA(2), args[3], VMA(4), args[5] );
			return qtrue;
		}
#endif
#ifdef CMOD_CLIENT_ALT_SWAP_SUPPORT
		if ( function_id == VMEXT_ALTSWAP_SET_STATE ) {
			ClientAltSwap_SetState( args[1] );
			*retval = qtrue;
			return qtrue;
		}
#endif
#ifdef CMOD_SUPPORT_STATUS_SCORES_OVERRIDE
		if ( function_id == VMEXT_STATUS_SCORES_OVERRIDE_SET_ARRAY ) {
			SV_StatusScoresOverride_SetArray( VMA(1), args[2] );
			*retval = qtrue;
			return qtrue;
		}
#endif
#ifdef CMOD_FAST_RESIZE
		if ( function_id == VMEXT_GET_RESOLUTION && ( vm_type == VM_UI || vm_type == VM_CGAME ) ) {
#ifdef CMOD_VM_BOUNDS_CHECKS
			VM_CHECKBOUNDS( vm, args[1], sizeof( int ) );
			VM_CHECKBOUNDS( vm, args[2], sizeof( int ) );
#endif
			Stef_FastResize_GetResolution( vm_type, VMA(1), VMA(2) );
			*retval = qtrue;
			return qtrue;
		}
#endif
#ifdef CMOD_FREE_MENU_CURSOR
		if ( function_id == VMEXT_UPDATE_MENU_CURSOR && vm_type == VM_UI ) {
#ifdef CMOD_VM_BOUNDS_CHECKS
			VM_CHECKBOUNDS2( vm, args[7], args[8], sizeof( float ) );
#endif
			*retval = Stef_MenuCursor_Update( args[1], VMA(2), VMF(3), VMF(4), VMF(5), VMF(6), VMA(7), VMA(8) );
			return qtrue;
		}
#endif

		Com_Error( ERR_DROP, "Unsupported VM extension function call: %i", function_id );
	}

	return qfalse;
}

/*
==================
VMExt_Init
==================
*/
void VMExt_Init( void ) {
	Cvar_Get( "//trap_GetValue", va( "%i", VMEXT_TRAP_GETVALUE ), CVAR_PROTECTED | CVAR_ROM );
}

#endif
