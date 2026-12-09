/*
===========================================================================
Copyright (C) 2000 - 2013, Raven Software, Inc.
Copyright (C) 2001 - 2013, Activision, Inc.
Copyright (C) 2005 - 2015, ioquake3 contributors
Copyright (C) 2013 - 2015, OpenJK contributors

This file is part of the OpenJK source code.

OpenJK is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License version 2 as
published by the Free Software Foundation.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, see <http://www.gnu.org/licenses/>.
===========================================================================
*/

#ifndef TR_COMMON_H
#define TR_COMMON_H

#include "../rd-common/tr_public.h"
#include "../rd-common/tr_font.h"

extern refimport_t ri;

/*
================================================================================
 Noise Generation
================================================================================
*/
// Initialize the noise generator.
void R_NoiseInit( void );

// Get random 4-component vector.
float R_NoiseGet4f( float x, float y, float z, float t );

// Get the noise time.
float GetNoiseTime( int t );

/*
================================================================================
 Image Loading
================================================================================
*/
// Initialize the image loader.
void R_ImageLoader_Init();

typedef void (*ImageLoaderFn)( const char *filename, byte **pic, int *width, int *height );

// Adds a new image loader to handle a new image type. The extension should not
// begin with a period (a full stop).
qboolean R_ImageLoader_Add( const char *extension, ImageLoaderFn imageLoader );

// Load an image from file.
void R_LoadImage( const char *shortname, byte **pic, int *width, int *height );

// Load raw image data from TGA image.
void LoadTGA( const char *name, byte **pic, int *width, int *height );

// Load raw image data from JPEG image.
void LoadJPG( const char *filename, byte **pic, int *width, int *height );

// Load raw image data from PNG image.
void LoadPNG( const char *filename, byte **data, int *width, int *height );
void LoadPNGFromBuffer( char *buf, byte **data, int *width, int *height );	// xenjk: any size; frees buf

/*
xenjk: decoding from memory, callable from any thread. No FS, zone, hunk, cvar or print call is made: the pixels
come from `alloc` (malloc when NULL; the caller frees them), a failure is a status with its message in `error`, and the messages the
file-reading loaders print (libpng and libjpeg warnings) are collected in `warnings`. Pixels are RGBA, as the
loaders above give them: LoadPNG, LoadJPG and LoadTGA are built on these (LoadPNGFromBuffer is not).
*/
typedef enum {
	IMGDEC_OK,
	IMGDEC_NOMEM,		// the allocation failed
	IMGDEC_UNSUPPORTED,	// a header the loader refuses (format, colour type, size)
	IMGDEC_CORRUPT		// the decoder's own error, or the data ends early
} imgDecodeStatus_t;

#define IMGDEC_ANYSIZE	1	// PNG: accept sizes that are not powers of two

// where the pixels go: NULL for malloc / free
typedef struct imgDecodeAlloc_s {
	void	*( *alloc )( size_t bytes, void *ctx );
	void	( *release )( void *p, void *ctx );		// for a failure after the allocation
	void	*ctx;
} imgDecodeAlloc_t;

typedef struct imgDecoded_s {
	byte	*pic;				// from alloc (or malloc); NULL unless status is IMGDEC_OK
	int		width, height;		// set as soon as the header is read (TGA: also on a later failure)
	int		status;				// imgDecodeStatus_t
	char	error[256];
	char	warnings[512];		// newline-separated, truncated
} imgDecoded_t;

int R_DecodePNG( const byte *buf, size_t len, int flags, const imgDecodeAlloc_t *alloc, imgDecoded_t *out );
int R_DecodeJPG( const byte *buf, size_t len, int flags, const imgDecodeAlloc_t *alloc, imgDecoded_t *out );
int R_DecodeTGA( const byte *buf, size_t len, int flags, const imgDecodeAlloc_t *alloc, imgDecoded_t *out );
void R_DecodeWarn( imgDecoded_t *out, const char *msg );	// appends a line to out->warnings
void *R_DecodeAlloc( const imgDecodeAlloc_t *alloc, size_t bytes );	// (the decoders' own: alloc or malloc)
void R_DecodeRelease( const imgDecodeAlloc_t *alloc, void *p );


/*
================================================================================
 Image saving
================================================================================
*/
// Convert raw image data to JPEG format and store in buffer.
size_t RE_SaveJPGToBuffer( byte *buffer, size_t bufSize, int quality, int image_width, int image_height, byte *image_buffer, int padding );

// Save raw image data as JPEG image file.
void RE_SaveJPG( const char * filename, int quality, int image_width, int image_height, byte *image_buffer, int padding );

// Save raw image data as PNG image file.
int RE_SavePNG( const char *filename, byte *buf, size_t width, size_t height, int byteDepth );
int RE_SavePNGRGBA( const char *filename, const byte *buf, int width, int height );	// xenjk: RGBA, top row first
byte *RE_EncodePNGRGBA( const byte *buf, int width, int height, int level, int *outLen );	// xenjk: in memory, any thread; free() it
byte *RE_DecodePNGRGBA( const byte *data, int len, int *width, int *height );	// xenjk: any size, any thread; free() it

#endif
