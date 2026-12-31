#ifdef CMOD_SDL_RENDERER_INTERFACE
#ifndef CMOD_SDL3_RENDERER_IMPORT_H
#define CMOD_SDL3_RENDERER_IMPORT_H

#include "sdl3_renderer_interface.h"

#define SDL_Init (ri.sdl3->fn_Init)
#define SDL_WasInit (ri.sdl3->fn_WasInit)
#define SDL_QuitSubSystem (ri.sdl3->fn_QuitSubSystem)
#define SDL_GetCurrentVideoDriver (ri.sdl3->fn_GetCurrentVideoDriver)
#define SDL_GetError (ri.sdl3->fn_GetError)

#define SDL_calloc (ri.sdl3->fn_calloc)
#define SDL_free (ri.sdl3->fn_free)
#define SDL_CreateSurfaceFrom (ri.sdl3->fn_CreateSurfaceFrom)
#define SDL_DestroySurface (ri.sdl3->fn_DestroySurface)

#define SDL_GetPrimaryDisplay (ri.sdl3->fn_GetPrimaryDisplay)
#define SDL_GetDisplayForWindow (ri.sdl3->fn_GetDisplayForWindow)
#define SDL_GetDesktopDisplayMode (ri.sdl3->fn_GetDesktopDisplayMode)
#define SDL_GetDisplayUsableBounds (ri.sdl3->fn_GetDisplayUsableBounds)
#define SDL_GetFullscreenDisplayModes (ri.sdl3->fn_GetFullscreenDisplayModes)
#define SDL_GetClosestFullscreenDisplayMode (ri.sdl3->fn_GetClosestFullscreenDisplayMode)

#define SDL_CreateWindow (ri.sdl3->fn_CreateWindow)
#define SDL_DestroyWindow (ri.sdl3->fn_DestroyWindow)
#define SDL_ShowWindow (ri.sdl3->fn_ShowWindow)
#define SDL_MinimizeWindow (ri.sdl3->fn_MinimizeWindow)
#define SDL_SyncWindow (ri.sdl3->fn_SyncWindow)
#define SDL_GetWindowFlags (ri.sdl3->fn_GetWindowFlags)
#define SDL_GetWindowPosition (ri.sdl3->fn_GetWindowPosition)
#define SDL_SetWindowPosition (ri.sdl3->fn_SetWindowPosition)
#define SDL_GetWindowSizeInPixels (ri.sdl3->fn_GetWindowSizeInPixels)
#define SDL_SetWindowFullscreen (ri.sdl3->fn_SetWindowFullscreen)
#define SDL_SetWindowFullscreenMode (ri.sdl3->fn_SetWindowFullscreenMode)
#define SDL_SetWindowIcon (ri.sdl3->fn_SetWindowIcon)

#define SDL_GL_CreateContext (ri.sdl3->fn_GL_CreateContext)
#define SDL_GL_DestroyContext (ri.sdl3->fn_GL_DestroyContext)
#define SDL_GL_ResetAttributes (ri.sdl3->fn_GL_ResetAttributes)
#define SDL_GL_SetAttribute (ri.sdl3->fn_GL_SetAttribute)
#define SDL_GL_GetAttribute (ri.sdl3->fn_GL_GetAttribute)
#define SDL_GL_GetProcAddress (ri.sdl3->fn_GL_GetProcAddress)
#define SDL_GL_ExtensionSupported (ri.sdl3->fn_GL_ExtensionSupported)
#define SDL_GL_SetSwapInterval (ri.sdl3->fn_GL_SetSwapInterval)
#define SDL_GL_SwapWindow (ri.sdl3->fn_GL_SwapWindow)

#endif
#endif
