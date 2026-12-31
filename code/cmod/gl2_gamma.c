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

#if defined( CMOD_GL2_FRAMEBUFFER_GAMMA ) && defined( RENDERER_GL2 )
#include "../renderergl2/tr_local.h"
#include "../renderergl2/tr_dsa.h"
#ifdef CMOD_SDL3
#ifdef USE_INTERNAL_SDL_HEADERS
#include "SDL3/SDL.h"
#else
#include <SDL3/SDL.h>
#endif
#else
#ifdef USE_INTERNAL_SDL_HEADERS
#include "SDL.h"
#else
#include <SDL.h>
#endif
#endif
#ifdef CMOD_SDL_RENDERER_INTERFACE
#include "sdl/sdl3_renderer_import.h"
#endif

// GL2's shared loader does not expose glReadBuffer. Keep the capture-only entry
// point local, and include its availability in the early gamma decision.
typedef void (APIENTRY *gammaReadBufferProc)( GLenum mode );

// These objects deliberately do not enter tr.images/tr.fbos. They are owned here,
// so an optional initialization failure can be rolled back before brightness is
// selected, without disturbing the renderer's image hash or allocation lists.
// On success the renderer borrows them; FBO_Init creates only auxiliary targets.
static struct {
	qboolean active;
	qboolean gammaOnly;
	image_t color, depth;
	FBO_t render, resolve;
	GLuint program;
	GLint textureUniform, gammaUniform, greyscaleUniform;
	gammaReadBufferProc readBuffer;
	qboolean reading;
	FBO_t *savedFbo;
	GLint savedReadBuffer;
} gammaState;

// Keep errors from earlier renderer work separate from gamma resource failures.
static void Gamma_ReportPriorErrors( const char *phase ) {
	GLenum error;
	while ( ( error = qglGetError() ) != GL_NO_ERROR ) {
		ri.Printf( PRINT_DEVELOPER, "GL2 gamma: pre-existing GL error 0x%x before %s\n", error, phase );
	}
}

static qboolean Gamma_CheckErrors( const char *operation ) {
	GLenum error;
	qboolean success = qtrue;
	while ( ( error = qglGetError() ) != GL_NO_ERROR ) {
		ri.Printf( PRINT_WARNING, "GL2 gamma: %s failed (GL error 0x%x)\n", operation, error );
		success = qfalse;
	}
	return success;
}

static GLuint Gamma_CompileShader( GLenum type, const char *source ) {
	GLuint shader = qglCreateShader( type );
	GLint compiled = GL_FALSE;
	const GLchar *parts[3];
	char log[2048] = { 0 };
	qboolean modern = glRefConfig.glslMajorVersion > 1 ||
		( glRefConfig.glslMajorVersion == 1 && glRefConfig.glslMinorVersion >= 30 );

	if ( !shader ) {
		return 0;
	}
	// Match GL2's desktop GLSL dialects, including core contexts. This internal
	// presenter always uses built-in source, independently of r_externalGLSL.
	parts[0] = modern ? ( glRefConfig.glslMajorVersion > 1 || glRefConfig.glslMinorVersion >= 50 ?
		"#version 150\n" : "#version 130\n" ) : "#version 120\n";
	parts[1] = !modern ? "" : type == GL_VERTEX_SHADER ?
		"#define attribute in\n#define varying out\n" :
		"#define varying in\n#define texture2D texture\nout vec4 out_Color;\n#define gl_FragColor out_Color\n";
	parts[2] = source;
	qglShaderSource( shader, ARRAY_LEN( parts ), parts, NULL );
	qglCompileShader( shader );
	qglGetShaderiv( shader, GL_COMPILE_STATUS, &compiled );
	if ( !compiled ) {
		qglGetShaderInfoLog( shader, sizeof( log ), NULL, log );
		ri.Printf( PRINT_WARNING, "GL2 gamma: shader compilation failed: %s\n", log );
		qglDeleteShader( shader );
		return 0;
	}
	return shader;
}

static qboolean Gamma_CreateProgram( void ) {
	static const char vertexSource[] =
		"attribute vec4 attr_Position;\n"
		"attribute vec2 attr_TexCoord0;\n"
		"varying vec2 var_TexCoords;\n"
		"void main() { gl_Position = attr_Position; var_TexCoords = attr_TexCoord0; }\n";
	static const char fragmentSource[] =
		"uniform sampler2D u_TextureMap;\n"
		"uniform float u_InvGamma;\n"
		"uniform float u_Greyscale;\n"
		"varying vec2 var_TexCoords;\n"
		"void main() {\n"
		"  vec4 color = texture2D(u_TextureMap, var_TexCoords);\n"
		"  float luma = dot(color.rgb, vec3(0.2125, 0.7154, 0.0721));\n"
		"  color.rgb = mix(color.rgb, vec3(luma), u_Greyscale);\n"
		"  color.rgb = pow(clamp(color.rgb, 0.0, 1.0), vec3(u_InvGamma));\n"
		"  gl_FragColor = color;\n"
		"}\n";
	GLuint vertex = Gamma_CompileShader( GL_VERTEX_SHADER, vertexSource );
	GLuint fragment = 0;
	GLint linked = GL_FALSE;
	char log[2048] = { 0 };

	if ( vertex ) {
		fragment = Gamma_CompileShader( GL_FRAGMENT_SHADER, fragmentSource );
	}
	if ( vertex && fragment ) {
		gammaState.program = qglCreateProgram();
		if ( gammaState.program ) {
			qglAttachShader( gammaState.program, vertex );
			qglAttachShader( gammaState.program, fragment );
			qglBindAttribLocation( gammaState.program, ATTR_INDEX_POSITION, "attr_Position" );
			qglBindAttribLocation( gammaState.program, ATTR_INDEX_TEXCOORD, "attr_TexCoord0" );
			qglLinkProgram( gammaState.program );
			qglGetProgramiv( gammaState.program, GL_LINK_STATUS, &linked );
			if ( !linked ) {
				qglGetProgramInfoLog( gammaState.program, sizeof( log ), NULL, log );
				ri.Printf( PRINT_WARNING, "GL2 gamma: shader link failed: %s\n", log );
			}
			qglDetachShader( gammaState.program, vertex );
			qglDetachShader( gammaState.program, fragment );
		}
	}
	if ( vertex ) qglDeleteShader( vertex );
	if ( fragment ) qglDeleteShader( fragment );
	if ( !linked ) return qfalse;

	gammaState.textureUniform = qglGetUniformLocation( gammaState.program, "u_TextureMap" );
	gammaState.gammaUniform = qglGetUniformLocation( gammaState.program, "u_InvGamma" );
	gammaState.greyscaleUniform = qglGetUniformLocation( gammaState.program, "u_Greyscale" );
	return gammaState.textureUniform >= 0 && gammaState.gammaUniform >= 0 &&
		gammaState.greyscaleUniform >= 0 && Gamma_CheckErrors( "creating presentation shader" );
}

static qboolean Gamma_CreateImage( image_t *image, const char *name, GLenum internalFormat,
		GLenum format, GLenum type ) {
	GLint filter = format == GL_RGBA ? GL_LINEAR : GL_NEAREST;
	Q_strncpyz( image->imgName, name, sizeof( image->imgName ) );
	image->width = image->uploadWidth = glConfig.vidWidth;
	image->height = image->uploadHeight = glConfig.vidHeight;
	image->internalFormat = internalFormat;
	image->type = IMGTYPE_COLORALPHA;
	image->flags = IMGFLAG_NO_COMPRESSION | IMGFLAG_CLAMPTOEDGE | IMGFLAG_NOLIGHTSCALE;
	qglGenTextures( 1, &image->texnum );
	if ( !image->texnum ) return qfalse;

	// Unlike R_CreateImage, failures here must not abort before brightness fallback.
	qglTextureImage2DEXT( image->texnum, GL_TEXTURE_2D, 0, internalFormat,
		image->width, image->height, 0, format, type, NULL );
	qglTextureParameteriEXT( image->texnum, GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter );
	qglTextureParameteriEXT( image->texnum, GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter );
	qglTextureParameteriEXT( image->texnum, GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
	qglTextureParameteriEXT( image->texnum, GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
	if ( format != GL_RGBA && !QGL_VERSION_ATLEAST( 3, 0 ) ) {
		qglTextureParameteriEXT( image->texnum, GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_LUMINANCE );
	}
	return Gamma_CheckErrors( "allocating render texture" );
}

static qboolean Gamma_CreateBuffer( GLuint *buffer, GLenum format, int samples ) {
	qglGenRenderbuffers( 1, buffer );
	if ( !*buffer ) return qfalse;
	// Some drivers require a bind before named renderbuffer allocation.
	GL_BindRenderbuffer( *buffer );
	qglNamedRenderbufferStorageMultisampleEXT( *buffer, samples, format,
		glConfig.vidWidth, glConfig.vidHeight );
	return Gamma_CheckErrors( "allocating multisample renderbuffer" );
}

static qboolean Gamma_CreateFbo( FBO_t *fbo, const char *name, int samples, GLenum colorFormat,
		GLenum depthFormat ) {
	GLenum status;
	Q_strncpyz( fbo->name, name, sizeof( fbo->name ) );
	fbo->width = glConfig.vidWidth;
	fbo->height = glConfig.vidHeight;
	fbo->colorFormat = colorFormat;
	fbo->depthFormat = depthFormat;
	qglGenFramebuffers( 1, &fbo->frameBuffer );
	if ( !fbo->frameBuffer ) return qfalse;

	if ( samples ) {
		if ( !Gamma_CreateBuffer( &fbo->colorBuffers[0], colorFormat, samples ) ||
				!Gamma_CreateBuffer( &fbo->depthBuffer, depthFormat, samples ) ) return qfalse;
		qglNamedFramebufferRenderbufferEXT( fbo->frameBuffer, GL_COLOR_ATTACHMENT0,
			GL_RENDERBUFFER, fbo->colorBuffers[0] );
		qglNamedFramebufferRenderbufferEXT( fbo->frameBuffer, GL_DEPTH_ATTACHMENT,
			GL_RENDERBUFFER, fbo->depthBuffer );
		if ( depthFormat == GL_DEPTH24_STENCIL8 ) {
			qglNamedFramebufferRenderbufferEXT( fbo->frameBuffer, GL_STENCIL_ATTACHMENT,
				GL_RENDERBUFFER, fbo->depthBuffer );
		}
	} else {
		FBO_AttachImage( fbo, &gammaState.color, GL_COLOR_ATTACHMENT0, 0 );
		FBO_AttachImage( fbo, &gammaState.depth, GL_DEPTH_ATTACHMENT, 0 );
		if ( depthFormat == GL_DEPTH24_STENCIL8 ) {
			FBO_AttachImage( fbo, &gammaState.depth, GL_STENCIL_ATTACHMENT, 0 );
		}
	}
	status = qglCheckNamedFramebufferStatusEXT( fbo->frameBuffer, GL_FRAMEBUFFER );
	if ( status != GL_FRAMEBUFFER_COMPLETE ) {
		ri.Printf( PRINT_WARNING, "GL2 gamma: %s framebuffer incomplete (0x%x)\n", name, status );
		return qfalse;
	}
	return Gamma_CheckErrors( "creating framebuffer" );
}

static void Gamma_DeleteFbo( FBO_t *fbo ) {
	if ( fbo->colorBuffers[0] ) qglDeleteRenderbuffers( 1, &fbo->colorBuffers[0] );
	if ( fbo->depthBuffer ) qglDeleteRenderbuffers( 1, &fbo->depthBuffer );
	if ( fbo->frameBuffer ) qglDeleteFramebuffers( 1, &fbo->frameBuffer );
}

void Stef_GL2GammaShutdown( void ) {
	if ( gammaState.program || gammaState.color.texnum || gammaState.depth.texnum ||
			gammaState.render.frameBuffer || gammaState.resolve.frameBuffer ) {
		Gamma_ReportPriorErrors( "shutdown" );
		GL_BindNullFramebuffers();
		glState.currentFBO = NULL;
		GL_BindNullTextures();
		GL_BindNullProgram();
		Gamma_DeleteFbo( &gammaState.render );
		Gamma_DeleteFbo( &gammaState.resolve );
		if ( gammaState.color.texnum ) qglDeleteTextures( 1, &gammaState.color.texnum );
		if ( gammaState.depth.texnum ) qglDeleteTextures( 1, &gammaState.depth.texnum );
		if ( gammaState.program ) qglDeleteProgram( gammaState.program );
		Gamma_CheckErrors( "releasing gamma resources" );
	}
	if ( tr.renderFbo == &gammaState.render ) tr.renderFbo = NULL;
	if ( tr.msaaResolveFbo == &gammaState.resolve ) tr.msaaResolveFbo = NULL;
	if ( tr.renderImage == &gammaState.color ) tr.renderImage = NULL;
	if ( tr.renderDepthImage == &gammaState.depth ) tr.renderDepthImage = NULL;
	Com_Memset( &gammaState, 0, sizeof( gammaState ) );
	ri.Cvar_Set( "r_framebufferAnaglyphUnsupported", "0" );
}

// Called only from Stef_BrightnessInit, before any gamma-dependent image upload.
qboolean Stef_GL2GammaInit( void ) {
	int samples = 0, framebufferSamples;
	qboolean gammaOnly;
	GLenum colorFormat, depthFormat;
	if ( gammaState.active ) return qtrue;
	if ( !glRefConfig.framebufferObject || qglesMajorVersion || glConfig.stereoEnabled ||
			r_anaglyphMode->integer ) return qfalse;
	if ( glConfig.vidWidth <= 0 || glConfig.vidHeight <= 0 ||
			glConfig.vidWidth > glConfig.maxTextureSize || glConfig.vidHeight > glConfig.maxTextureSize ||
			glConfig.vidWidth > glRefConfig.maxRenderbufferSize ||
			glConfig.vidHeight > glRefConfig.maxRenderbufferSize ) {
		ri.Printf( PRINT_WARNING, "GL2 gamma: unsupported render-target size\n" );
		return qfalse;
	}

	Gamma_ReportPriorErrors( "initialization" );
	gammaState.readBuffer = (gammaReadBufferProc)SDL_GL_GetProcAddress( "glReadBuffer" );
	if ( !gammaState.readBuffer ) {
		ri.Printf( PRINT_WARNING, "GL2 gamma: glReadBuffer unavailable\n" );
		return qfalse;
	}
	if ( glRefConfig.framebufferMultisample && glRefConfig.framebufferBlit ) {
		qglGetIntegerv( GL_MAX_SAMPLES, &samples );
		samples = MIN( samples, r_ext_framebuffer_multisample->integer );
		if ( samples < 2 ) samples = 0;
	}
	framebufferSamples = samples;
	gammaOnly = !r_hdr->integer && !framebufferSamples;
	if ( gammaOnly ) {
		// This configuration previously rendered directly to the window. Preserve
		// its actual MSAA count without enabling the HDR/MSAA exposure path or
		// changing the framebuffer MSAA setting on subsequent renderer restarts.
		GL_BindFramebuffer( GL_FRAMEBUFFER, 0 );
		glState.currentFBO = NULL;
		qglGetIntegerv( GL_SAMPLES, &samples );
		if ( !Gamma_CheckErrors( "querying window multisampling" ) ) goto fail;
		if ( samples < 2 ) samples = 0;
		if ( samples && ( !glRefConfig.framebufferMultisample || !glRefConfig.framebufferBlit ) ) {
			ri.Printf( PRINT_WARNING, "GL2 gamma: cannot preserve window multisampling\n" );
			goto fail;
		}
	}
	colorFormat = r_hdr->integer && glRefConfig.textureFloat ? GL_RGBA16F_ARB : GL_RGBA8;
	depthFormat = glConfig.stencilBits > 0 ? GL_DEPTH24_STENCIL8 : GL_DEPTH_COMPONENT24;
	if ( !Gamma_CreateProgram() ||
			!Gamma_CreateImage( &gammaState.color, "_gammaRender", colorFormat, GL_RGBA, GL_UNSIGNED_BYTE ) ||
			!Gamma_CreateImage( &gammaState.depth, "_gammaDepth", depthFormat,
				depthFormat == GL_DEPTH24_STENCIL8 ? GL_DEPTH_STENCIL : GL_DEPTH_COMPONENT,
				depthFormat == GL_DEPTH24_STENCIL8 ? GL_UNSIGNED_INT_24_8 : GL_UNSIGNED_INT ) ||
			!Gamma_CreateFbo( &gammaState.render, "_gammaRender", samples, colorFormat, depthFormat ) ||
			( samples && !Gamma_CreateFbo( &gammaState.resolve, "_gammaResolve", 0, colorFormat, depthFormat ) ) ) {
		goto fail;
	}

	// Initialize storage before a menu-only frame or capture can read it.
	GL_BindFramebuffer( GL_FRAMEBUFFER, gammaState.render.frameBuffer );
	qglScissor( 0, 0, glConfig.vidWidth, glConfig.vidHeight );
	qglColorMask( GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE );
	qglStencilMask( ~0U );
	qglClearColor( 0, 0, 0, 1 );
	qglClear( GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | ( glConfig.stencilBits > 0 ? GL_STENCIL_BUFFER_BIT : 0 ) );
	GL_BindNullFramebuffers();
	glState.currentFBO = NULL;
	GL_BindNullTextures();
	if ( !Gamma_CheckErrors( "finishing gamma initialization" ) ) goto fail;

	// Commit only after every gamma-specific resource has been validated. No later
	// image, shader or framebuffer initialization is allowed to replace these.
	tr.renderImage = &gammaState.color;
	tr.renderDepthImage = &gammaState.depth;
	tr.renderFbo = &gammaState.render;
	tr.msaaResolveFbo = samples ? &gammaState.resolve : NULL;
	gammaState.gammaOnly = gammaOnly;
	gammaState.active = qtrue;
	if ( framebufferSamples != r_ext_framebuffer_multisample->integer ) {
		ri.Cvar_SetValue( "r_ext_framebuffer_multisample", framebufferSamples );
	}
	ri.Cvar_Set( "r_framebufferAnaglyphUnsupported", "1" );
	return qtrue;

fail:
	// Creation can fail before an object name exists (for example, shader OOM).
	// Consume those errors even when shutdown has no allocated objects to release.
	Gamma_CheckErrors( "initializing gamma resources" );
	Stef_GL2GammaShutdown();
	ri.Printf( PRINT_WARNING, "GL2 framebuffer gamma unavailable; using brightness fallback\n" );
	return qfalse;
}

qboolean Stef_GL2GammaActive( void ) {
	return gammaState.active;
}

// A gamma-only target must not implicitly enable the HDR/MSAA exposure path.
qboolean Stef_GL2GammaOnly( void ) {
	return gammaState.active && gammaState.gammaOnly;
}

qboolean Stef_GL2GammaPresent( void ) {
	vec4_t vertices[4] = { { -1, -1, 0, 1 }, { 1, -1, 0, 1 }, { 1, 1, 0, 1 }, { -1, 1, 0, 1 } };
	vec2_t texCoords[4] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
	GLboolean stencil;
	if ( !gammaState.active ) return qfalse;
	if ( tess.numIndexes ) RB_EndSurface();

	if ( tr.msaaResolveFbo ) {
		FBO_FastBlit( tr.renderFbo, NULL, tr.msaaResolveFbo, NULL, GL_COLOR_BUFFER_BIT, GL_NEAREST );
	}
	FBO_Bind( NULL );
	qglViewport( 0, 0, glConfig.vidWidth, glConfig.vidHeight );
	qglScissor( 0, 0, glConfig.vidWidth, glConfig.vidHeight );
	GL_Cull( CT_TWO_SIDED );
	qglColorMask( GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE );
	GL_State( GLS_DEPTHTEST_DISABLE | GLS_SRCBLEND_ONE | GLS_DSTBLEND_ZERO );
	qglGetBooleanv( GL_STENCIL_TEST, &stencil );
	qglDisable( GL_STENCIL_TEST );
	GL_UseProgram( gammaState.program );
	GL_BindToTMU( &gammaState.color, 0 );
	qglUniform1i( gammaState.textureUniform, 0 );
	qglUniform1f( gammaState.gammaUniform, 1.0f / Com_Clamp( 0.5f, 3.0f, r_gamma->value ) );
	qglUniform1f( gammaState.greyscaleUniform, Com_Clamp( 0.0f, 1.0f, r_greyscale->value ) );
	RB_InstantQuad2( vertices, texCoords );
	if ( stencil ) qglEnable( GL_STENCIL_TEST );
	// The quad replaced the tess buffers. Force RB_StretchPic to start a new batch.
	tess.shader = NULL;
	backEnd.projection2D = qfalse;
	return qtrue;
}

void Stef_GL2GammaBeginRead( void ) {
	GLint drawBuffer;
	if ( !gammaState.active ) return;
	if ( tess.numIndexes ) RB_EndSurface();
	gammaState.savedFbo = glState.currentFBO;
	// Capture commands can precede the next frame's drawing, after a swap. Draw
	// the retained source again without swapping; never read an MSAA framebuffer
	// or apply gamma to an already-corrected source.
	Stef_GL2GammaPresent();
	qglGetIntegerv( GL_READ_BUFFER, &gammaState.savedReadBuffer );
	qglGetIntegerv( GL_DRAW_BUFFER, &drawBuffer );
	gammaState.readBuffer( drawBuffer );
	gammaState.reading = qtrue;
}

void Stef_GL2GammaEndRead( void ) {
	if ( !gammaState.reading ) return;
	gammaState.readBuffer( gammaState.savedReadBuffer );
	FBO_Bind( gammaState.savedFbo );
	backEnd.projection2D = qfalse;
	gammaState.reading = qfalse;
}

// The main pass can write depth for surfaces skipped by the prepass.
// Use the renderer's MSAA targets even when framebuffer gamma is inactive.
// The caller binds the next target after the blit.
void Stef_GL2ResolveViewDepth( void ) {
	ivec4_t box;
	VectorSet4( box, backEnd.viewParms.viewportX, backEnd.viewParms.viewportY,
		backEnd.viewParms.viewportWidth, backEnd.viewParms.viewportHeight );
	FBO_FastBlit( tr.renderFbo, box, tr.msaaResolveFbo, box, GL_DEPTH_BUFFER_BIT, GL_NEAREST );
}

#endif // CMOD_GL2_FRAMEBUFFER_GAMMA && RENDERER_GL2
