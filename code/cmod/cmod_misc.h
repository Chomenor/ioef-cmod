/*
===========================================================================
Copyright (C) 1999-2005 Id Software, Inc.
Copyright (C) 2017 Noah Metzger (chomenor@gmail.com)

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

// For misc cmod stuff, included at the end of qcommon.h

#ifdef CMOD_LONGJMP_FIX
#if defined (_WIN32) && !defined(_MSC_VER)
#define Q_setjmp __builtin_setjmp
#define Q_longjmp __builtin_longjmp
#elif defined(CMOD_MSVC_X64_SETJMP)
#define Q_setjmp Q_setjmp_c
#define Q_longjmp Q_longjmp_c
int Q_setjmp_c(void *);
int Q_longjmp_c(void *, int);
#else
#define Q_setjmp setjmp
#define Q_longjmp longjmp
#endif
#endif

#ifdef CMOD_VM_EXTENSIONS
qboolean VMExt_HandleVMSyscall( intptr_t *args, vmType_t vm_type, vm_t *vm, intptr_t *retval );
void VMExt_Init( void );
#endif

#ifdef CMOD_COMMON_STRING_FUNCTIONS
typedef struct {
	char *data;
	unsigned int position;
	unsigned int size;
	qboolean overflowed;
} cmod_stream_t;
void cmod_stream_append_string(cmod_stream_t *stream, const char *string);
void cmod_stream_append_string_separated(cmod_stream_t *stream, const char *string, const char *separator);
void cmod_stream_append_data(cmod_stream_t *stream, const char *data, unsigned int length);
unsigned int cmod_read_token(const char **current, char *buffer, unsigned int buffer_size, char delimiter);
unsigned int cmod_read_token_ws(const char **current, char *buffer, unsigned int buffer_size);
#endif

#ifdef CMOD_LOGGING_SYSTEM
// id, name, date mode
#define CMLogList \
	CMLogEntry(LOG_SERVER, "server", 1) \
	CMLogEntry(LOG_RECORD, "record", 1) \

#define CMLogEntry(id, name, date_mode) id,
typedef enum {
	CMLogList
	LOG_COUNT
} cmod_log_id_t;
#undef CMLogEntry

// Flags
#define LOGFLAG_COM_PRINTF 1
#define LOGFLAG_FLUSH 2
#define LOGFLAG_RAW_STRING 4

void cmod_logging_initialize(void);
void cmod_logging_frame(void);
void QDECL cmLog(cmod_log_id_t log_id, int flags, const char *fmt, ...) Q_PRINTF_FUNC(3, 4);
#endif

#ifdef CMOD_MAP_AUTO_ADJUST
void cmod_map_adjust_configure(const char *mapname);
#endif

#ifdef CMOD_CROSSHAIR
// Client hooks
int CMCrosshair_VMAdvanceCurrentCrosshair( qboolean trusted );
qhandle_t CMCrosshair_GetCurrentShader( void );
void CMCrosshair_UIInit(void);
void CMCrosshair_CGameInit( void );
void CMCrosshair_RegisterVMSupport( vmType_t vm_type );

// Filesystem hooks
fsc_file_t *CMCrosshair_FileLookupHook(const char *name);
#endif

#ifdef CMOD_VM_STRNCPY_FIX
void vm_strncpy(char *dst, char *src, int length);
#endif

#ifdef CMOD_ANTI_BURNIN
float cmod_anti_burnin_shift(float val);
#endif

#ifdef CMOD_COPYDEBUG_CMD
void cmod_copydebug_cmd(void);
void cmod_debug_get_console(cmod_stream_t *stream);
#endif

#ifdef CMOD_ENGINE_ASPECT_CORRECT
#if defined( CMOD_FAST_RESIZE ) || defined( CMOD_FREE_MENU_CURSOR )
qboolean AspectCorrect_ModuleActive( vmType_t vm_type );
#endif
void AspectCorrect_OnVmCreate( const char *module, const fsc_file_t *sourceFile );
qboolean AspectCorrect_OnCgameSyscall( intptr_t *args, intptr_t *retval );
qboolean AspectCorrect_OnUISyscall( intptr_t *args, intptr_t *retval );
#endif

#ifdef CMOD_CLIENT_ALT_SWAP_SUPPORT
void ClientAltSwap_CGameInit( void );
void ClientAltSwap_ModifyCommand( usercmd_t *cmd );
void ClientAltSwap_SetState( qboolean swap );
#endif

#ifdef CMOD_FAST_SOUND_RESET
void S_ResetStaleSounds( void );
#endif

#ifdef CMOD_CORE_VM_PERMISSIONS
qboolean VMPermissions_CheckTrusted( vmType_t vmType );
#endif

#ifdef CMOD_VM_PERMISSIONS
qboolean VMPermissions_CheckTrustedVMFile( const fsc_file_t *file, const char *debug_name );
void VMPermissions_OnVmCreate( const char *module, const fsc_file_t *sourceFile, qboolean is_dll );
#endif

#ifdef CMOD_CLIENT_MODCFG_HANDLING
typedef struct {
#ifdef CMOD_QVM_SELECTION
	int nativeUI;
	int nativeCgame;
#endif
} modCfgValues_t;

extern modCfgValues_t ModcfgHandling_CurrentValues;
void ModcfgHandling_ParseModConfig( int *stringOffsets, char *data );
#endif

#ifdef CMOD_IMPORT_SETTINGS
void Stef_ImportSettings_CheckImport( void );
#endif

#ifdef CMOD_MARIO_MOD_FIX
extern qboolean Stef_MarioModFix_ModActive;
void Stef_MarioModFix_OnVMCreate( const char *module, const fsc_file_t *sourceFile );
#endif

#ifdef CMOD_MULTI_MASTER_QUERY
void Stef_MultiMasterQuery_RunQuery( void );
void Stef_MultiMasterQuery_RunFrame( void );
#endif

#ifdef CMOD_SUPPORT_STATUS_SCORES_OVERRIDE
void SV_StatusScoresOverride_Reset( void );
void SV_StatusScoresOverride_SetArray( int *sharedArray, int clientCount );
int SV_StatusScoresOverride_AdjustScore( int defaultScore, int clientNum );
#endif

#ifdef CMOD_URI_REGISTER_COMMAND
void Stef_UriCmd( void );
#endif

#ifdef CMOD_ASSET_CHECKS
// Note: Non-NULL BSP data must include a trailing NUL at data[size], as supplied by FS_ReadData.
qboolean AssetCheck_VerifyFileData( const char *qpath, const fsc_file_t *file, char *data, unsigned int size );
qboolean AssetCheck_VerifyFile( const char *qpath, const fsc_file_t *file );
void AssetCheck_RegisterCommands( void );
#endif

#ifdef CMOD_NEW_MEMORY_ALLOC
void *Hunk_AllocSensitive( int size, char *label, char *file, int line );
#endif

#ifdef CMOD_WINDOW_HANDLING
typedef struct {
	qboolean grabCursor;
	qboolean showCursor;	// only applies when grabCursor = false
} window_handling_frame_output_t;

struct windowHandlingShared_s;

window_handling_frame_output_t Stef_WindowHandling_OnInputFrame( qboolean loading );
void Stef_WindowHandling_UpdateScreen( void );
void Stef_WindowHandling_OnVMCreate( const char *module );
qboolean Stef_WindowHandling_OnEvent( void *event );
void Stef_WindowHandling_OnGlimpInit( struct windowHandlingShared_s *shared );
void Stef_WindowHandling_OnGlimpShutdown( void );
void Stef_WindowHandling_OnClientInit( void );
void Stef_WindowHandling_OnClientShutdown( void );
#endif

#ifdef CMOD_FAST_RESIZE
qboolean Stef_WindowHandling_ResizeRestartRequired( void );
void Stef_FastResize_GetResolution( vmType_t vm_type, int *width, int *height );
#endif

#ifdef CMOD_FREE_MENU_CURSOR
qboolean IN_MouseAvailable( void );
int Stef_MenuCursor_Update( int requestFlags, const char *image, float width, float height,
		float hotX, float hotY, float *x, float *y );
#endif
