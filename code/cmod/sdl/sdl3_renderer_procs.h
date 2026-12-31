#ifdef CMOD_SDL_RENDERER_INTERFACE
// Included once per expansion of the table declaration or initializer.
CMOD_SDL3_PROC(bool, Init, (SDL_InitFlags flags))
CMOD_SDL3_PROC(SDL_InitFlags, WasInit, (SDL_InitFlags flags))
CMOD_SDL3_PROC(void, QuitSubSystem, (SDL_InitFlags flags))
CMOD_SDL3_PROC(const char *, GetCurrentVideoDriver, (void))
CMOD_SDL3_PROC(const char *, GetError, (void))

CMOD_SDL3_PROC(void *, calloc, (size_t nmemb, size_t size))
CMOD_SDL3_PROC(void, free, (void *mem))
CMOD_SDL3_PROC(SDL_Surface *, CreateSurfaceFrom,
	(int width, int height, SDL_PixelFormat format, void *pixels, int pitch))
CMOD_SDL3_PROC(void, DestroySurface, (SDL_Surface *surface))

CMOD_SDL3_PROC(SDL_DisplayID, GetPrimaryDisplay, (void))
CMOD_SDL3_PROC(SDL_DisplayID, GetDisplayForWindow, (SDL_Window *window))
CMOD_SDL3_PROC(const SDL_DisplayMode *, GetDesktopDisplayMode, (SDL_DisplayID displayID))
CMOD_SDL3_PROC(bool, GetDisplayUsableBounds, (SDL_DisplayID displayID, SDL_Rect *rect))
CMOD_SDL3_PROC(SDL_DisplayMode **, GetFullscreenDisplayModes, (SDL_DisplayID displayID, int *count))
CMOD_SDL3_PROC(bool, GetClosestFullscreenDisplayMode,
	(SDL_DisplayID displayID, int w, int h, float refresh_rate, bool include_high_density_modes, SDL_DisplayMode *closest))

CMOD_SDL3_PROC(SDL_Window *, CreateWindow, (const char *title, int w, int h, SDL_WindowFlags flags))
CMOD_SDL3_PROC(void, DestroyWindow, (SDL_Window *window))
CMOD_SDL3_PROC(bool, ShowWindow, (SDL_Window *window))
CMOD_SDL3_PROC(bool, MinimizeWindow, (SDL_Window *window))
CMOD_SDL3_PROC(bool, SyncWindow, (SDL_Window *window))
CMOD_SDL3_PROC(SDL_WindowFlags, GetWindowFlags, (SDL_Window *window))
CMOD_SDL3_PROC(bool, GetWindowPosition, (SDL_Window *window, int *x, int *y))
CMOD_SDL3_PROC(bool, SetWindowPosition, (SDL_Window *window, int x, int y))
CMOD_SDL3_PROC(bool, GetWindowSizeInPixels, (SDL_Window *window, int *w, int *h))
CMOD_SDL3_PROC(bool, SetWindowFullscreen, (SDL_Window *window, bool fullscreen))
CMOD_SDL3_PROC(bool, SetWindowFullscreenMode, (SDL_Window *window, const SDL_DisplayMode *mode))
CMOD_SDL3_PROC(bool, SetWindowIcon, (SDL_Window *window, SDL_Surface *icon))

CMOD_SDL3_PROC(SDL_GLContext, GL_CreateContext, (SDL_Window *window))
CMOD_SDL3_PROC(bool, GL_DestroyContext, (SDL_GLContext context))
CMOD_SDL3_PROC(void, GL_ResetAttributes, (void))
CMOD_SDL3_PROC(bool, GL_SetAttribute, (SDL_GLAttr attr, int value))
CMOD_SDL3_PROC(bool, GL_GetAttribute, (SDL_GLAttr attr, int *value))
CMOD_SDL3_PROC(SDL_FunctionPointer, GL_GetProcAddress, (const char *proc))
CMOD_SDL3_PROC(bool, GL_ExtensionSupported, (const char *extension))
CMOD_SDL3_PROC(bool, GL_SetSwapInterval, (int interval))
CMOD_SDL3_PROC(bool, GL_SwapWindow, (SDL_Window *window))
#endif
