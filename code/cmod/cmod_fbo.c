/*
===========================================================================
Copyright (C) 1999-2005 Id Software, Inc.
Copyright (C) 2006 Kirk Barnes
Copyright (C) 2006-2008 Robert Beckebans <trebor_7@users.sourceforge.net>
Copyright (C) 2016 James Canete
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

// Rudimentary framebuffer gamma support that works on at least some systems
// Based on opengl-tutorial.org/intermediate-tutorials/tutorial-14-render-to-texture
// and ioq3 opengl2 renderer

#if defined( CMOD_GL1_FRAMEBUFFER_GAMMA ) && defined( RENDERER_GL1 )
#include "../renderergl1/tr_local.h"
#ifdef CMOD_SDL3
#ifdef USE_INTERNAL_SDL_HEADERS
#include "SDL3/SDL.h"
#else
#include <SDL3/SDL.h>
#endif
#else
#include "SDL.h"
#endif
#ifdef CMOD_SDL_RENDERER_INTERFACE
#include "sdl/sdl3_renderer_import.h"
#endif

/* ******************************************************************************** */
// Framebuffer State
/* ******************************************************************************** */

static struct {
	GLuint render_texture;
	GLuint gamma_program;
	GLint texture_uniform;
	GLint gamma_uniform;
	GLuint quad_vertexbuffer;

	GLuint draw_framebuffer;
	GLuint draw_renderbuffer_depth;
	GLuint draw_renderbuffer_color;

	GLuint resolve_framebuffer;
	GLuint resolve_renderbuffer_depth;
#ifdef CMOD_FAST_RESIZE
	GLint uvscale_uniform;
	int texture_width, texture_height;
#endif
} fbo_state;

// Preserve OOM across retries and shutdown. Reset only in framebuffer_init and framebuffer_resize.
static qboolean fbo_outOfMemory;

/* ******************************************************************************** */
// GL Functions
/* ******************************************************************************** */

// Using extern because these function pointers are all already defined in sdl_glimp.c
#define GLE(ret, name, ...) extern name##proc * qgl##name;
QGL_1_5_PROCS;
QGL_2_0_PROCS;
QGL_ARB_framebuffer_object_PROCS;
QGL_EXT_direct_state_access_PROCS;
#undef GLE

// The shared GL1 loader does not expose glReadBuffer.
typedef void APIENTRY ReadBufferproc(GLenum mode);
static ReadBufferproc *qglReadBuffer;

// Drain every error. Remember OOM across allocation attempts and teardown
// to avoid retries in an invalid context.
static qboolean fbo_check_errors(const char *phase) {
	GLenum error;
	qboolean success = qtrue;
	while((error = qglGetError()) != GL_NO_ERROR) {
		ri.Printf(PRINT_DEVELOPER, "GL1 framebuffer: GL error 0x%X %s\n", error, phase);
		if(error == GL_OUT_OF_MEMORY) fbo_outOfMemory = qtrue;
		success = qfalse;
	}
	return success;
}

static struct
{
	GLuint drawFramebuffer;
	GLuint readFramebuffer;
	GLuint renderbuffer;
}
glDsaState;

static void GL_BindFramebuffer(GLenum target, GLuint framebuffer)
{
	switch (target)
	{
		case GL_FRAMEBUFFER_EXT:
			if (framebuffer != glDsaState.drawFramebuffer || framebuffer != glDsaState.readFramebuffer)
			{
				qglBindFramebuffer(target, framebuffer);
				glDsaState.drawFramebuffer = glDsaState.readFramebuffer = framebuffer;
			}
			break;

		case GL_DRAW_FRAMEBUFFER_EXT:
			if (framebuffer != glDsaState.drawFramebuffer)
			{
				qglBindFramebuffer(target, framebuffer);
				glDsaState.drawFramebuffer = framebuffer;
			}
			break;

		case GL_READ_FRAMEBUFFER_EXT:
			if (framebuffer != glDsaState.readFramebuffer)
			{
				qglBindFramebuffer(target, framebuffer);
				glDsaState.readFramebuffer = framebuffer;
			}
			break;
	}
}

static GLenum APIENTRY GLDSA_CheckNamedFramebufferStatusEXT(GLuint framebuffer, GLenum target)
{
	GL_BindFramebuffer(target, framebuffer);
	return qglCheckFramebufferStatus(target);
}

static GLvoid APIENTRY GLDSA_NamedFramebufferRenderbufferEXT(GLuint framebuffer,
	GLenum attachment, GLenum renderbuffertarget, GLuint renderbuffer)
{
	GL_BindFramebuffer(GL_FRAMEBUFFER_EXT, framebuffer);
	qglFramebufferRenderbuffer(GL_FRAMEBUFFER_EXT, attachment, renderbuffertarget, renderbuffer);
}

static GLvoid APIENTRY GLDSA_NamedRenderbufferStorageEXT(GLuint renderbuffer,
	GLenum internalformat, GLsizei width, GLsizei height)
{
	if(renderbuffer != glDsaState.renderbuffer) {
		qglBindRenderbuffer(GL_RENDERBUFFER_EXT, renderbuffer);
		glDsaState.renderbuffer = renderbuffer; }
	qglRenderbufferStorage(GL_RENDERBUFFER_EXT, internalformat, width, height);
}

static GLvoid APIENTRY GLDSA_NamedRenderbufferStorageMultisampleEXT(GLuint renderbuffer,
	GLsizei samples, GLenum internalformat, GLsizei width, GLsizei height)
{
	if(renderbuffer != glDsaState.renderbuffer) {
		qglBindRenderbuffer(GL_RENDERBUFFER_EXT, renderbuffer);
		glDsaState.renderbuffer = renderbuffer; }
	qglRenderbufferStorageMultisample(GL_RENDERBUFFER_EXT, samples, internalformat, width, height);
}

static qboolean fbo_gls_init(void) {
	// Require only the functions used by the active framebuffer configuration.
	#define LOAD_FBO_PROC(name) do { \
		qgl##name = (name##proc *) SDL_GL_GetProcAddress("gl" #name); \
		if(!qgl##name) { \
			Com_Printf("fbo_init failed due to missing gl" #name "\n"); \
			return qfalse; \
		} \
	} while(0)

	LOAD_FBO_PROC(GenBuffers);
	LOAD_FBO_PROC(BindBuffer);
	LOAD_FBO_PROC(BufferData);
	LOAD_FBO_PROC(DeleteBuffers);

	LOAD_FBO_PROC(CreateShader);
	LOAD_FBO_PROC(ShaderSource);
	LOAD_FBO_PROC(CompileShader);
	LOAD_FBO_PROC(GetShaderiv);
	LOAD_FBO_PROC(GetShaderInfoLog);
	LOAD_FBO_PROC(DeleteShader);
	LOAD_FBO_PROC(CreateProgram);
	LOAD_FBO_PROC(AttachShader);
	LOAD_FBO_PROC(BindAttribLocation);
	LOAD_FBO_PROC(LinkProgram);
	LOAD_FBO_PROC(DetachShader);
	LOAD_FBO_PROC(GetProgramiv);
	LOAD_FBO_PROC(DeleteProgram);
	LOAD_FBO_PROC(UseProgram);
	LOAD_FBO_PROC(GetUniformLocation);
	LOAD_FBO_PROC(Uniform1i);
	LOAD_FBO_PROC(Uniform1f);
#ifdef CMOD_FAST_RESIZE
	LOAD_FBO_PROC(Uniform2f);
#endif
	LOAD_FBO_PROC(EnableVertexAttribArray);
	LOAD_FBO_PROC(VertexAttribPointer);
	LOAD_FBO_PROC(DisableVertexAttribArray);

	LOAD_FBO_PROC(GenFramebuffers);
	LOAD_FBO_PROC(BindFramebuffer);
	LOAD_FBO_PROC(ReadBuffer);
	LOAD_FBO_PROC(CheckFramebufferStatus);
	LOAD_FBO_PROC(FramebufferTexture2D);
	LOAD_FBO_PROC(FramebufferRenderbuffer);
	LOAD_FBO_PROC(DeleteFramebuffers);
	LOAD_FBO_PROC(GenRenderbuffers);
	LOAD_FBO_PROC(BindRenderbuffer);
	LOAD_FBO_PROC(RenderbufferStorage);
	LOAD_FBO_PROC(DeleteRenderbuffers);
	if(r_ext_multisample->integer) {
		LOAD_FBO_PROC(RenderbufferStorageMultisample);
		LOAD_FBO_PROC(BlitFramebuffer);
	}
	#undef LOAD_FBO_PROC

	qglCheckNamedFramebufferStatusEXT = GLDSA_CheckNamedFramebufferStatusEXT;
	qglNamedFramebufferRenderbufferEXT = GLDSA_NamedFramebufferRenderbufferEXT;
	qglNamedRenderbufferStorageEXT = GLDSA_NamedRenderbufferStorageEXT;
	qglNamedRenderbufferStorageMultisampleEXT = GLDSA_NamedRenderbufferStorageMultisampleEXT;
	return qtrue;
}

/* ******************************************************************************** */
// Shutdown
/* ******************************************************************************** */

static void free_render_texture(GLuint texture) {
	qglDeleteTextures(1, &texture);
	if(glState.currenttextures[glState.currenttmu] == (int)texture) {
		glState.currenttextures[glState.currenttmu] = 0; } }

void framebuffer_shutdown(void) {
	// The gamma program is the first resource retained by initialization.
	if(fbo_state.gamma_program) fbo_check_errors("before shutdown");
	if(fbo_state.draw_framebuffer) GL_BindFramebuffer(GL_FRAMEBUFFER_EXT, 0);

	if(fbo_state.render_texture) free_render_texture(fbo_state.render_texture);
	if(fbo_state.gamma_program) qglDeleteProgram(fbo_state.gamma_program);
	if(fbo_state.quad_vertexbuffer) qglDeleteBuffers(1, &fbo_state.quad_vertexbuffer);
	if(fbo_state.draw_renderbuffer_depth) qglDeleteRenderbuffers(1, &fbo_state.draw_renderbuffer_depth);
	if(fbo_state.draw_renderbuffer_color) qglDeleteRenderbuffers(1, &fbo_state.draw_renderbuffer_color);
	if(fbo_state.draw_framebuffer) qglDeleteFramebuffers(1, &fbo_state.draw_framebuffer);
	if(fbo_state.resolve_framebuffer) qglDeleteFramebuffers(1, &fbo_state.resolve_framebuffer);
	if(fbo_state.resolve_renderbuffer_depth) qglDeleteRenderbuffers(1, &fbo_state.resolve_renderbuffer_depth);
	if(fbo_state.gamma_program) fbo_check_errors("during shutdown");

	Com_Memset(&fbo_state, 0, sizeof(fbo_state));
	Com_Memset(&glDsaState, 0, sizeof(glDsaState));
	tr.framebuffer_active = qfalse;
	ri.Cvar_Set( "r_framebufferAnaglyphUnsupported", "0" ); }

/* ******************************************************************************** */
// Initialization
/* ******************************************************************************** */

/* *** Render Texture *** */

static void bind_render_texture(GLuint texture) {
	if ( glState.currenttextures[glState.currenttmu] != (int)texture ) {
		glState.currenttextures[glState.currenttmu] = (int)texture;
		qglBindTexture(GL_TEXTURE_2D, texture); } }

static void attach_render_texture_to_fbo(GLenum fbo, GLuint texture) {
	GL_BindFramebuffer(GL_FRAMEBUFFER_EXT, fbo);
	qglFramebufferTexture2D(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, texture, 0); }

#ifdef CMOD_FAST_RESIZE
/* Capacity is independent of the viewport. Reserve the current display's
 * pixel extent to avoid reallocating storage for every step of a window drag. */
static void fbo_get_alloc_size(int width, int height, int *allocWidth, int *allocHeight) {
	extern SDL_Window *SDL_window;
	SDL_DisplayID display = SDL_window ? SDL_GetDisplayForWindow(SDL_window) : 0;
	const SDL_DisplayMode *mode = display ? SDL_GetDesktopDisplayMode(display) : NULL;
	int maxTextureSize = 0, maxRenderbufferSize = 0;
	int limit;

	*allocWidth = width;
	*allocHeight = height;
	qglGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTextureSize);
	qglGetIntegerv(GL_MAX_RENDERBUFFER_SIZE_EXT, &maxRenderbufferSize);
	limit = MIN(maxTextureSize, maxRenderbufferSize);
	if(mode && mode->w > 0 && mode->h > 0 && mode->pixel_density > 0.0f) {
		// This is only a capacity estimate. Actual rendering dimensions always
		// come directly from SDL_GetWindowSizeInPixels, without manual scaling.
		double desktopWidth = ceil((double)mode->w * mode->pixel_density);
		double desktopHeight = ceil((double)mode->h * mode->pixel_density);
		if(desktopWidth > 0.0 && desktopWidth <= limit && desktopHeight > 0.0 && desktopHeight <= limit) {
			*allocWidth = MAX(width, (int)desktopWidth);
			*allocHeight = MAX(height, (int)desktopHeight);
		}
	}
}
#endif

static GLuint create_render_texture(void) {
	// Returns texture name on success, 0 on error
	// Name must come from glGenTextures; a fixed name can collide with engine
	// textures generated after a framebuffer_shutdown released it
	GLuint texture = 0;
	qglGenTextures(1, &texture);
	if(!texture) return 0;
	bind_render_texture(texture);
#ifdef CMOD_FAST_RESIZE
	qglTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, fbo_state.texture_width, fbo_state.texture_height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
#else
	qglTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, glConfig.vidWidth, glConfig.vidHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
#endif

	// Set all necessary texture parameters.
	qglTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	qglTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

	//if (textureFilterAnisotropic)
	//	qglTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, 1);

	qglTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	qglTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	return texture; }

/* *** Gamma Program *** */

static GLuint glsl_create_compiled_shader(const GLchar *source, GLenum shaderType) {
	// Returns shader index on success, 0 on error
	GLint compiled = 0;
	GLuint shader = qglCreateShader(shaderType);
	if(!shader) return 0;
	qglShaderSource(shader, 1, &source, NULL);
	qglCompileShader(shader);
	qglGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
	if(!compiled) {
		char errorBuffer[4096];
		qglGetShaderInfoLog(shader, sizeof(errorBuffer), NULL, errorBuffer);
		Com_Printf("glsl_create_compiled_shader: compilation error - %s\n", errorBuffer);
		qglDeleteShader(shader);
		return 0; }
	return shader; }

static GLuint glsl_link_program(GLint shader1, GLint shader2) {
	// Returns program index on success, 0 on error
	GLint result = 0;
	GLuint program = qglCreateProgram();
	if(!program) return 0;

	qglAttachShader(program, shader1);
	qglAttachShader(program, shader2);
	qglBindAttribLocation(program, 0, "vertexPosition_modelspace");
	qglLinkProgram(program);
	qglDetachShader(program, shader1);
	qglDetachShader(program, shader2);

	qglGetProgramiv(program, GL_LINK_STATUS, &result);
	if(!result) {
		qglDeleteProgram(program);
		return 0; }

	return program; }

static GLuint glsl_create_gamma_program(void) {
	// Returns program index on success, 0 on error
	float overBrightFactor = tr.overbrightFactor;
	GLuint vertex_shader = 0;
	GLuint fragment_shader = 0;
	GLuint gamma_program = 0;
	const char vertex_data[] = "#version 120\n"
		"attribute vec3 vertexPosition_modelspace;\n"
		"varying vec2 UV;\n"
#ifdef CMOD_FAST_RESIZE
		"uniform vec2 uvScale;\n"
		"void main(){\n"
		"   gl_Position = vec4(vertexPosition_modelspace,1);\n"
		"   UV = ((vertexPosition_modelspace.xy+vec2(1,1))/2.0) * uvScale;\n"
#else
		"void main(){\n"
		"   gl_Position = vec4(vertexPosition_modelspace,1);\n"
		"   UV = (vertexPosition_modelspace.xy+vec2(1,1))/2.0;\n"
#endif
		"}\n";
	char fragment_data[1000];
	Com_sprintf(fragment_data, sizeof(fragment_data), "#version 120\n"
		"varying vec2 UV;\n"
		"uniform sampler2D renderedTexture;\n"
		"uniform float gamma;\n"
		"void main()\n"
		"{\n"
		"   vec3 color = texture2D( renderedTexture, UV  ).xyz;\n"
		"   color.rgb = pow(color.rgb, vec3(gamma)) * %f;\n"
		"   gl_FragColor = vec4(color, 1.0);\n"
		"}\n", overBrightFactor);

	// Compile shaders
	vertex_shader = glsl_create_compiled_shader(vertex_data, GL_VERTEX_SHADER);
	if(!vertex_shader) {
		Com_Printf("glsl_create_gamma_program: failed to compile vertex shader\n");
		goto end; }
	fragment_shader = glsl_create_compiled_shader(fragment_data, GL_FRAGMENT_SHADER);
	if(!fragment_shader) {
		Com_Printf("glsl_create_gamma_program: failed to compile fragment shader\n");
		goto end; }
	//Com_Printf("vertex_shader(%i) fragment_shader(%i)\n", vertex_shader, fragment_shader);

	// Link program
	gamma_program = glsl_link_program(vertex_shader, fragment_shader);
	if(!gamma_program) {
		Com_Printf("glsl_create_gamma_program: failed to link gamma program\n");
		goto end; }
	//Com_Printf("gamma_program(%i)\n", gamma_program);

	end:
	if(vertex_shader) qglDeleteShader(vertex_shader);
	if(fragment_shader) qglDeleteShader(fragment_shader);
	return gamma_program; }

/* *** Quad Vertexbuffer *** */

static GLuint create_quad_vertexbuffer(void) {
	GLuint quad_vertexbuffer = 0;
	static const GLfloat g_quad_vertex_buffer_data[] = {
		-1.0f, -1.0f, 0.0f,
		 1.0f, -1.0f, 0.0f,
		-1.0f,  1.0f, 0.0f,
		-1.0f,  1.0f, 0.0f,
		 1.0f, -1.0f, 0.0f,
		 1.0f,  1.0f, 0.0f };

	qglGenBuffers(1, &quad_vertexbuffer);
	qglBindBuffer(GL_ARRAY_BUFFER, quad_vertexbuffer);
	qglBufferData(GL_ARRAY_BUFFER, sizeof(g_quad_vertex_buffer_data), g_quad_vertex_buffer_data, GL_STATIC_DRAW);
	qglBindBuffer(GL_ARRAY_BUFFER, 0);
	return quad_vertexbuffer; }

/* *** Main Initialization *** */

static qboolean fbo_allocate_renderbuffers(int width, int height) {
	// The draw and resolve buffers must use the same depth/stencil format for blits.
	GLenum depthFormat = glConfig.stencilBits > 0 ? GL_DEPTH24_STENCIL8 : GL_DEPTH_COMPONENT24_ARB;
	int samples = r_ext_multisample->integer;

	if(samples) {
		qglNamedRenderbufferStorageMultisampleEXT(fbo_state.draw_renderbuffer_color, samples, GL_RGBA8, width, height);
		if(!fbo_check_errors("allocating multisample color storage")) return qfalse;
		qglNamedRenderbufferStorageMultisampleEXT(fbo_state.draw_renderbuffer_depth, samples, depthFormat, width, height);
		if(!fbo_check_errors("allocating multisample depth storage")) return qfalse;
		qglNamedRenderbufferStorageEXT(fbo_state.resolve_renderbuffer_depth, depthFormat, width, height);
	} else {
		qglNamedRenderbufferStorageEXT(fbo_state.draw_renderbuffer_depth, depthFormat, width, height);
	}
	return fbo_check_errors("allocating depth storage");
}

static void fbo_clear_storage(int width, int height) {
	GLbitfield mask = GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT;

	// Initialize the entire allocation, regardless of the previous view's scissor and write masks.
	GL_BindFramebuffer(GL_FRAMEBUFFER_EXT, fbo_state.draw_framebuffer);
	qglScissor(0, 0, width, height);
	qglColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	GL_State(glState.glStateBits | GLS_DEPTHMASK_TRUE);
	qglClearColor(0.0f, 0.0f, 0.0f, 1.0f);
	qglClearDepth(1.0f);
	if(glConfig.stencilBits > 0) {
		qglStencilMask(~0U);
		qglClearStencil(0);
		mask |= GL_STENCIL_BUFFER_BIT;
	}
	qglClear(mask);
	GL_BindFramebuffer(GL_FRAMEBUFFER_EXT, 0);
}

static qboolean fbo_create_resources(void) {
	GLenum code = 0;
	GLenum depthAttachment = glConfig.stencilBits > 0 ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT_EXT;
	int maxRenderbufferSize = 0;
	int width = glConfig.vidWidth, height = glConfig.vidHeight;

	// The gamma shaders use GLSL 1.20, even on the ARB framebuffer path.
	if(!QGL_VERSION_ATLEAST(2, 1)) {
		Com_Printf("fbo_init requires OpenGL 2.1 or later\n");
		return qfalse; }

	if(!QGL_VERSION_ATLEAST(3, 0) && !SDL_GL_ExtensionSupported("GL_ARB_framebuffer_object")) {
		Com_Printf("fbo_init failed due to missing GL_ARB_framebuffer_object\n");
		return qfalse; }

	if(!fbo_gls_init()) return qfalse;

#ifdef CMOD_FAST_RESIZE
	{
		int maxTextureSize = 0;
		if(!fbo_state.texture_width || !fbo_state.texture_height) {
			fbo_get_alloc_size(glConfig.vidWidth, glConfig.vidHeight, &fbo_state.texture_width, &fbo_state.texture_height); }
		qglGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTextureSize);
		qglGetIntegerv(GL_MAX_RENDERBUFFER_SIZE_EXT, &maxRenderbufferSize);
		if(fbo_state.texture_width > maxTextureSize || fbo_state.texture_height > maxTextureSize ||
				fbo_state.texture_width > maxRenderbufferSize || fbo_state.texture_height > maxRenderbufferSize) {
			Com_Printf("fbo_init failed to verify storage limits\n");
			return qfalse; }
	}
#endif

	qglGetIntegerv(GL_MAX_RENDERBUFFER_SIZE_EXT, &maxRenderbufferSize);
	if(glConfig.vidWidth > maxRenderbufferSize || glConfig.vidHeight > maxRenderbufferSize) {
		Com_Printf("fbo_init failed to verify renderbuffer max size\n");
		return qfalse; }

	fbo_state.gamma_program = glsl_create_gamma_program();
	if(!fbo_state.gamma_program) {
		Com_Printf("fbo_init failed to create gamma program\n");
		return qfalse; }
	fbo_state.texture_uniform = qglGetUniformLocation(fbo_state.gamma_program, "renderedTexture");
	if(fbo_state.texture_uniform < 0) {
		fbo_state.texture_uniform = 0;
		Com_Printf("fbo_init failed to create texture uniform\n");
		return qfalse; }
	fbo_state.gamma_uniform = qglGetUniformLocation(fbo_state.gamma_program, "gamma");
#ifdef CMOD_FAST_RESIZE
	fbo_state.uvscale_uniform = qglGetUniformLocation(fbo_state.gamma_program, "uvScale");
	if(fbo_state.uvscale_uniform < 0) {
		Com_Printf("fbo_init failed to create uvscale uniform\n");
		return qfalse; }
#endif

	fbo_state.quad_vertexbuffer = create_quad_vertexbuffer();
	if(!fbo_state.quad_vertexbuffer) {
		Com_Printf("fbo_init failed to create quad vertexbuffer\n");
		return qfalse; }

	// Based on FBO_Create
	qglGenFramebuffers(1, &fbo_state.draw_framebuffer);
	if(!fbo_state.draw_framebuffer) {
		Com_Printf("fbo_init failed to create draw framebuffer\n");
		return qfalse; }

	fbo_state.render_texture = create_render_texture();
	if(!fbo_state.render_texture) {
		Com_Printf("fbo_init failed to create render texture\n");
		return qfalse; }
	if(!fbo_check_errors("allocating framebuffer texture")) return qfalse;

	qglGenRenderbuffers(1, &fbo_state.draw_renderbuffer_depth);
	if(!fbo_state.draw_renderbuffer_depth) {
		Com_Printf("fbo_init failed to create depth renderbuffer\n");
		return qfalse; }
	if(r_ext_multisample->integer) {
		qglGenRenderbuffers(1, &fbo_state.draw_renderbuffer_color);
		qglGenFramebuffers(1, &fbo_state.resolve_framebuffer);
		qglGenRenderbuffers(1, &fbo_state.resolve_renderbuffer_depth);
		if(!fbo_state.draw_renderbuffer_color || !fbo_state.resolve_framebuffer || !fbo_state.resolve_renderbuffer_depth) {
			Com_Printf("fbo_init failed to create multisample buffers\n");
			return qfalse; }
	}

#ifdef CMOD_FAST_RESIZE
	width = fbo_state.texture_width;
	height = fbo_state.texture_height;
#endif
	if(!fbo_allocate_renderbuffers(width, height)) return qfalse;
	qglNamedFramebufferRenderbufferEXT(fbo_state.draw_framebuffer, depthAttachment, GL_RENDERBUFFER_EXT, fbo_state.draw_renderbuffer_depth);
	if(r_ext_multisample->integer) {
		qglNamedFramebufferRenderbufferEXT(fbo_state.draw_framebuffer, GL_COLOR_ATTACHMENT0_EXT, GL_RENDERBUFFER_EXT, fbo_state.draw_renderbuffer_color);
		qglNamedFramebufferRenderbufferEXT(fbo_state.resolve_framebuffer, depthAttachment, GL_RENDERBUFFER_EXT, fbo_state.resolve_renderbuffer_depth);
		attach_render_texture_to_fbo(fbo_state.resolve_framebuffer, fbo_state.render_texture); }
	else {
		attach_render_texture_to_fbo(fbo_state.draw_framebuffer, fbo_state.render_texture); }

	// Based on R_CheckFBO
	code = qglCheckNamedFramebufferStatusEXT(fbo_state.draw_framebuffer, GL_FRAMEBUFFER_EXT);
	if(code != GL_FRAMEBUFFER_COMPLETE_EXT) {
		Com_Printf("fbo_init failed due to draw framebuffer status code 0x%X\n", code);
		return qfalse; }
	if(r_ext_multisample->integer) {
		code = qglCheckNamedFramebufferStatusEXT(fbo_state.resolve_framebuffer, GL_FRAMEBUFFER_EXT);
		if(code != GL_FRAMEBUFFER_COMPLETE_EXT) {
			Com_Printf("fbo_init failed due to resolve framebuffer status code 0x%X\n", code);
			return qfalse; } }

	fbo_clear_storage(width, height);
	return qtrue;
}

static qboolean fbo_try_init(void) {
	qboolean created;

	// Earlier errors are diagnostic only, except for OOM.
	fbo_check_errors("before initialization");
	if(fbo_outOfMemory) return qfalse;
	created = fbo_create_resources();
	return fbo_check_errors("during initialization") && created;
}

static void fbo_init(void) {
	qboolean success;

	// Stereo rendering is currently unsupported.
	if(!r_framebuffer->integer || glConfig.stereoEnabled || r_anaglyphMode->integer) return;

	success = fbo_try_init();
#ifdef CMOD_FAST_RESIZE
	// Retry a failed display reserve at the actual render size only if GL
	// reported no OOM during the attempt or cleanup.
	if(!success && (fbo_state.texture_width > glConfig.vidWidth || fbo_state.texture_height > glConfig.vidHeight)) {
		framebuffer_shutdown();
		if(fbo_outOfMemory) return;
		Com_Printf("Retrying framebuffer allocation without display-sized reserve\n");
		fbo_state.texture_width = glConfig.vidWidth;
		fbo_state.texture_height = glConfig.vidHeight;
		success = fbo_try_init();
	}
#endif
	if(!success) {
		framebuffer_shutdown();
		return;
	}

	tr.framebuffer_active = qtrue;
	ri.Cvar_Set( "r_framebufferAnaglyphUnsupported", "1" );
}

void framebuffer_init(void) {
	fbo_outOfMemory = qfalse;
	fbo_init();
	if(fbo_outOfMemory) {
		ri.Printf(PRINT_WARNING, "GL_OUT_OF_MEMORY during framebuffer initialization. Disabling framebuffer gamma.\n");
	}
}

#ifdef CMOD_FAST_RESIZE
/* Reallocate existing GL objects. Bind the texture directly and update the
 * binding cache, which may otherwise skip the bind. */
static qboolean fbo_resize_storage(int width, int height) {
	GLenum drawStatus, resolveStatus = GL_FRAMEBUFFER_COMPLETE_EXT;

	// Once GL reports OOM, even a successful retry cannot establish that
	// the rest of the renderer's GL state is still usable.
	if(fbo_outOfMemory) return qfalse;

	qglBindTexture(GL_TEXTURE_2D, fbo_state.render_texture);
	glState.currenttextures[glState.currenttmu] = fbo_state.render_texture;
	qglTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	qglBindTexture(GL_TEXTURE_2D, 0);
	glState.currenttextures[glState.currenttmu] = 0;
	if(!fbo_check_errors("while resizing framebuffer texture")) return qfalse;

	if(!fbo_allocate_renderbuffers(width, height)) return qfalse;
	if(r_ext_multisample->integer) {
		resolveStatus = qglCheckNamedFramebufferStatusEXT(fbo_state.resolve_framebuffer, GL_FRAMEBUFFER_EXT);
	}
	drawStatus = qglCheckNamedFramebufferStatusEXT(fbo_state.draw_framebuffer, GL_FRAMEBUFFER_EXT);
	if(!fbo_check_errors("during storage reallocation") || drawStatus != GL_FRAMEBUFFER_COMPLETE_EXT ||
			resolveStatus != GL_FRAMEBUFFER_COMPLETE_EXT) return qfalse;

	// Keep the previous capacity available for recovery until the clear succeeds.
	fbo_clear_storage(width, height);
	if(!fbo_check_errors("while clearing resized storage")) return qfalse;
	fbo_state.texture_width = width;
	fbo_state.texture_height = height;
	return qtrue;
}

resizeResult_t framebuffer_resize(int width, int height) {
	fbo_outOfMemory = qfalse;
	if(!tr.framebuffer_active || width <= 0 || height <= 0) return RESIZE_FAILED;

	fbo_check_errors("before resize");
	if(fbo_outOfMemory) goto shutdown;
	if(width > fbo_state.texture_width || height > fbo_state.texture_height) {
		const int growWidth = MAX(width, fbo_state.texture_width);
		const int growHeight = MAX(height, fbo_state.texture_height);
		int newWidth, newHeight;
		int maxTextureSize = 0, maxRenderbufferSize = 0;
		fbo_get_alloc_size(growWidth, growHeight, &newWidth, &newHeight);
		qglGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTextureSize);
		qglGetIntegerv(GL_MAX_RENDERBUFFER_SIZE_EXT, &maxRenderbufferSize);
		if(!fbo_check_errors("while querying resize limits")) {
			if(fbo_outOfMemory) goto shutdown;
			return RESIZE_FAILED;
		}
		if(newWidth > maxTextureSize || newHeight > maxTextureSize ||
				newWidth > maxRenderbufferSize || newHeight > maxRenderbufferSize) {
			Com_Printf("framebuffer_resize failed to verify storage limits\n");
			return RESIZE_FAILED; }

		// Finish frames referencing the old storage before reallocating it.
		qglFinish();
		if(fbo_resize_storage(newWidth, newHeight)) return RESIZE_SUCCESS;

		// Drop the display reserve first, keeping existing capacity for subsequent drag steps.
		if((newWidth != growWidth || newHeight != growHeight) &&
				fbo_resize_storage(growWidth, growHeight)) return RESIZE_SUCCESS;

		// A change of orientation may only fit at the exact drawable size.
		if((growWidth != width || growHeight != height) &&
				fbo_resize_storage(width, height)) return RESIZE_SUCCESS;
	} else {
		fbo_clear_storage(fbo_state.texture_width, fbo_state.texture_height);
		if(fbo_check_errors("while clearing resized storage")) return RESIZE_SUCCESS;
		if(fbo_outOfMemory) goto shutdown;
		qglFinish();
	}

	// A failed clear can also mean the existing framebuffer is incomplete.
	// Only defer the restart after validating and clearing the old storage.
	if(!fbo_outOfMemory) {
		Com_Printf("framebuffer_resize failed; restoring previous size\n");
		if(fbo_resize_storage(fbo_state.texture_width, fbo_state.texture_height)) {
			return RESIZE_FAILED;
		}
	}

shutdown:
	framebuffer_shutdown();
	if(!fbo_outOfMemory) {
		// glConfig still describes the previous render size.
		fbo_init();
		if(tr.framebuffer_active) return RESIZE_FAILED;
	}
	if(fbo_outOfMemory) Com_Printf("framebuffer_resize: GL_OUT_OF_MEMORY; video restart required\n");
	else Com_Printf("framebuffer_resize failed to restore framebuffer gamma\n");
	return RESIZE_RESTART_REQUIRED;
}
#endif

/* ******************************************************************************** */
// Rendering
/* ******************************************************************************** */

static void glsl_render(void) {
	float gamma = r_gamma->value;
	if(gamma < 0.5f) gamma = 0.5f;
	else if(gamma > 3.0f) gamma = 3.0f;

	GL_BindFramebuffer(GL_FRAMEBUFFER_EXT, 0);
	qglViewport(0,0,glConfig.vidWidth,glConfig.vidHeight);

	qglClear( GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

	GL_Cull( CT_TWO_SIDED );
	GL_State(GLS_DEPTHTEST_DISABLE);
	qglDisable(GL_CLIP_PLANE0);

	qglUseProgram(fbo_state.gamma_program);

	//qglActiveTextureARB(GL_TEXTURE0);
	GL_SelectTexture(0);
	bind_render_texture(fbo_state.render_texture);
	qglUniform1i(fbo_state.texture_uniform, 0);
	qglUniform1f(fbo_state.gamma_uniform, 1.0f / gamma);
#ifdef CMOD_FAST_RESIZE
	qglUniform2f(fbo_state.uvscale_uniform, (float)glConfig.vidWidth / fbo_state.texture_width,
		(float)glConfig.vidHeight / fbo_state.texture_height);
#endif

	// 1rst attribute buffer : vertices
	qglEnableVertexAttribArray(0);
	qglBindBuffer(GL_ARRAY_BUFFER, fbo_state.quad_vertexbuffer);

	qglVertexAttribPointer(
		0,                  // attribute 0. No particular reason for 0, but must match the layout in the shader.
		3,                  // size
		GL_FLOAT,           // type
		GL_FALSE,           // normalized?
		0,                  // stride
		(void*)0            // array buffer offset
	);

	// Draw the triangles !
	qglDrawArrays(GL_TRIANGLES, 0, 6); // 2*3 indices starting at 0 -> 2 triangles

	qglBindBuffer(GL_ARRAY_BUFFER, 0);
	qglDisableVertexAttribArray(0);

	bind_render_texture(0);
	qglUseProgram(0);

	GL_Cull( CT_FRONT_SIDED ); }

void framebuffer_begin_frame(void) {
	if(!tr.framebuffer_active) return;

	// Preserve the previous frame's color wherever this frame draws nothing.
	framebuffer_bind();
	qglScissor(0, 0, glConfig.vidWidth, glConfig.vidHeight);
	qglColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

	// Overdraw also counts pixels outside the scissored 3D views and on UI-only frames.
	if(r_measureOverdraw->integer) {
		qglClear(GL_STENCIL_BUFFER_BIT);
	}
}

static void fbo_resolve(GLbitfield mask) {
	GL_BindFramebuffer(GL_READ_FRAMEBUFFER_EXT, fbo_state.draw_framebuffer);
	GL_BindFramebuffer(GL_DRAW_FRAMEBUFFER_EXT, fbo_state.resolve_framebuffer);
	qglBlitFramebuffer(0, 0, glConfig.vidWidth, glConfig.vidHeight,
			0, 0, glConfig.vidWidth, glConfig.vidHeight, mask, GL_NEAREST);
}

void framebuffer_render(void) {
	if(tr.framebuffer_active) {
		// The scissor test is always enabled and may still hold a sub-window
		// 3D view rect. It affects framebuffer blits as well as drawing, so reset
		// it before the multisample resolve and the full-screen presentation.
		qglScissor(0,0,glConfig.vidWidth,glConfig.vidHeight);

		if(r_ext_multisample->integer) {
			fbo_resolve(GL_COLOR_BUFFER_BIT); }
		glsl_render();
	}
}

void framebuffer_read_pixels(int x, int y, int width, int height, byte *pixels) {
	GLuint savedDraw = glDsaState.drawFramebuffer;
	GLuint savedRead = glDsaState.readFramebuffer;
	GLint drawBuffer, readBuffer;

	if(!tr.framebuffer_active) {
		qglReadPixels(x, y, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels);
		return;
	}

	// Finish pending 2D work on the scene before resolving MSAA and applying
	// gamma. Redraw without swapping because the window back buffer may have
	// been discarded by the previous swap. The scene itself stays uncorrected.
	if(tess.numIndexes) {
		framebuffer_bind();
		RB_EndSurface();
	}
	framebuffer_render();
	qglGetIntegerv(GL_READ_BUFFER, &readBuffer);
	qglGetIntegerv(GL_DRAW_BUFFER, &drawBuffer);
	qglReadBuffer(drawBuffer);
	qglReadPixels(x, y, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels);
	qglReadBuffer(readBuffer);

	GL_BindFramebuffer(GL_DRAW_FRAMEBUFFER_EXT, savedDraw);
	GL_BindFramebuffer(GL_READ_FRAMEBUFFER_EXT, savedRead);
	backEnd.projection2D = qfalse;
}

void framebuffer_read_stencil(byte *pixels) {
	if(tr.framebuffer_active && r_ext_multisample->integer) {
		// The last view's scissor must not clip the full-frame overdraw measurement.
		qglDisable(GL_SCISSOR_TEST);
		fbo_resolve(GL_STENCIL_BUFFER_BIT);
		qglEnable(GL_SCISSOR_TEST);
		GL_BindFramebuffer(GL_READ_FRAMEBUFFER_EXT, fbo_state.resolve_framebuffer);
	}
	qglReadPixels(0, 0, glConfig.vidWidth, glConfig.vidHeight, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, pixels);
	framebuffer_bind();
}

void framebuffer_setup_depth_test(void) {
	// used for flares
	if(tr.framebuffer_active && r_ext_multisample->integer) {
		fbo_resolve(GL_DEPTH_BUFFER_BIT);
		GL_BindFramebuffer(GL_READ_FRAMEBUFFER_EXT, fbo_state.resolve_framebuffer);
	}
}

void framebuffer_bind(void) {
	if(tr.framebuffer_active) GL_BindFramebuffer(GL_FRAMEBUFFER_EXT, fbo_state.draw_framebuffer); }

void framebuffer_unbind(void) {
	if(tr.framebuffer_active) GL_BindFramebuffer(GL_FRAMEBUFFER_EXT, 0); }

void framebuffer_test(void) {
	if(tr.framebuffer_active) framebuffer_shutdown();
	else framebuffer_init(); }

#endif	// CMOD_GL1_FRAMEBUFFER_GAMMA && RENDERER_GL1
