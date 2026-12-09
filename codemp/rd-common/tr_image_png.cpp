/*
===========================================================================
Copyright (C) 1999 - 2005, Id Software, Inc.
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

#include "tr_common.h"
#include <stdlib.h>
#include <png.h>

void user_write_data( png_structp png_ptr, png_bytep data, png_size_t length ) {
	fileHandle_t fp = *(fileHandle_t*)png_get_io_ptr( png_ptr );
	ri.FS_Write( data, length, fp );
}
void user_flush_data( png_structp png_ptr ) {
	//TODO: ri.FS_Flush?
}

int RE_SavePNG( const char *filename, byte *buf, size_t width, size_t height, int byteDepth ) {
	fileHandle_t fp;
	png_structp png_ptr = NULL;
	png_infop info_ptr = NULL;
	unsigned int x, y;
	png_byte ** row_pointers = NULL;
	/* "status" contains the return value of this function. At first
	it is set to a value which means 'failure'. When the routine
	has finished its work, it is set to a value which means
	'success'. */
	int status = -1;
	/* The following number is set by trial and error only. I cannot
	see where it it is documented in the libpng manual.
	*/
	int depth = 8;

	fp = ri.FS_FOpenFileWrite( filename, qtrue );
	if ( !fp ) {
		goto fopen_failed;
	}

	png_ptr = png_create_write_struct (PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
	if (png_ptr == NULL) {
		goto png_create_write_struct_failed;
	}

	info_ptr = png_create_info_struct (png_ptr);
	if (info_ptr == NULL) {
		goto png_create_info_struct_failed;
	}

	/* Set up error handling. */

	if (setjmp (png_jmpbuf (png_ptr))) {
		goto png_failure;
	}

	/* Set image attributes. */

	png_set_IHDR (png_ptr,
		info_ptr,
		width,
		height,
		depth,
		PNG_COLOR_TYPE_RGB,
		PNG_INTERLACE_NONE,
		PNG_COMPRESSION_TYPE_DEFAULT,
		PNG_FILTER_TYPE_DEFAULT);

	/* Initialize rows of PNG. */

	row_pointers = (png_byte **)png_malloc (png_ptr, height * sizeof (png_byte *));
	for ( y=0; y<height; ++y ) {
		png_byte *row = (png_byte *)png_malloc (png_ptr, sizeof (uint8_t) * width * byteDepth);
		row_pointers[height-y-1] = row;
		for (x = 0; x < width; ++x) {
			byte *px = buf + (width * y + x)*3;
			*row++ = px[0];
			*row++ = px[1];
			*row++ = px[2];
		}
	}

	/* Write the image data to "fp". */

//	png_init_io (png_ptr, fp);
	png_set_write_fn( png_ptr, (png_voidp)&fp, user_write_data, user_flush_data );
	png_set_rows (png_ptr, info_ptr, row_pointers);
	png_write_png (png_ptr, info_ptr, PNG_TRANSFORM_IDENTITY, NULL);

	/* The routine has successfully written the file, so we set
	"status" to a value which indicates success. */

	status = 0;

	for (y = 0; y < height; y++) {
		png_free (png_ptr, row_pointers[y]);
	}
	png_free (png_ptr, row_pointers);

png_failure:
png_create_info_struct_failed:
	png_destroy_write_struct (&png_ptr, &info_ptr);
png_create_write_struct_failed:
	ri.FS_FCloseFile( fp );
fopen_failed:
	return status;
}

void user_read_data( png_structp png_ptr, png_bytep data, png_size_t length );
void png_print_error ( png_structp png_ptr, png_const_charp err )
{
	ri.Printf (PRINT_ERROR, "%s\n", err);
}

void png_print_warning ( png_structp png_ptr, png_const_charp warning )
{
	ri.Printf (PRINT_WARNING, "%s\n", warning);
}

bool IsPowerOfTwo ( int i ) { return (i & (i - 1)) == 0; }

struct PNGFileReader
{
	PNGFileReader ( char *buf ) : buf(buf), offset(0), png_ptr(NULL), info_ptr(NULL) {}
	~PNGFileReader()
	{
		ri.FS_FreeFile (buf);
		png_destroy_read_struct (&png_ptr, &info_ptr, NULL);
	}

	int Read ( byte **data, int *width, int *height, bool anySize = false )
	{
		// Setup the pointers
		*data = NULL;
		*width = 0;
		*height = 0;

		// Make sure we're actually reading PNG data.
		const int SIGNATURE_LEN = 8;

		byte ident[SIGNATURE_LEN];
		memcpy (ident, buf, SIGNATURE_LEN);

		if ( !png_check_sig (ident, SIGNATURE_LEN) )
		{
			ri.Printf (PRINT_ERROR, "PNG signature not found in given image.");
			return 0;
		}

		png_ptr = png_create_read_struct (PNG_LIBPNG_VER_STRING, NULL, png_print_error, png_print_warning);
		if ( png_ptr == NULL )
		{
			ri.Printf (PRINT_ERROR, "Could not allocate enough memory to load the image.");
			return 0;
		}

		info_ptr = png_create_info_struct (png_ptr);
		if ( setjmp (png_jmpbuf (png_ptr)) )
		{
			return 0;
		}

		// We've read the signature
		offset += SIGNATURE_LEN;

		// Setup reading information, and read header
		png_set_read_fn (png_ptr, (png_voidp)this, &user_read_data);
#ifdef PNG_HANDLE_AS_UNKNOWN_SUPPORTED
		// This generic "ignore all, except required chunks" requires 1.6.0 or newer"
		png_set_keep_unknown_chunks (png_ptr, PNG_HANDLE_CHUNK_NEVER, NULL, -1);
#endif
		png_set_sig_bytes (png_ptr, SIGNATURE_LEN);
		png_read_info (png_ptr, info_ptr);

		png_uint_32 width_;
		png_uint_32 height_;
		int depth;
		int colortype;

		png_get_IHDR (png_ptr, info_ptr, &width_, &height_, &depth, &colortype, NULL, NULL, NULL);

		// While modern OpenGL can handle non-PoT textures, it's faster to handle only PoT
		// so that the graphics driver doesn't have to fiddle about with the texture when uploading.
		if ( !anySize && ( !IsPowerOfTwo (width_) || !IsPowerOfTwo (height_) ) )
		{
			ri.Printf (PRINT_ERROR, "Width or height is not a power-of-two.\n");
			return 0;
		}

		// This function is equivalent to using what used to be LoadPNG32. LoadPNG8 also existed,
		// but this only seemed to be used by the RMG system which does not work in JKA. If this
		// does need to be re-implemented, then colortype should be PNG_COLOR_TYPE_PALETTE or
		// PNG_COLOR_TYPE_GRAY.
		if ( colortype != PNG_COLOR_TYPE_RGB && colortype != PNG_COLOR_TYPE_RGBA )
		{
			ri.Printf (PRINT_ERROR, "Image is not 24-bit or 32-bit.");
			return 0;
		}

		// Read the png data
		if ( colortype == PNG_COLOR_TYPE_RGB )
		{
			// Expand RGB -> RGBA
			png_set_add_alpha (png_ptr, 0xff, PNG_FILLER_AFTER);
		}

		png_read_update_info (png_ptr, info_ptr);

		// We always assume there are 4 channels. RGB channels are expanded to RGBA when read.
		byte *tempData = (byte *)ri.Z_Malloc (width_ * height_ * 4, TAG_TEMP_PNG, qfalse, 4);
		if ( !tempData )
		{
			ri.Printf (PRINT_ERROR, "Could not allocate enough memory to load the image.");
			return 0;
		}

		// Dynamic array of row pointers, with 'height' elements, initialized to NULL.
		byte **row_pointers = (byte **)ri.Hunk_AllocateTempMemory (sizeof (byte *) * height_);
		if ( !row_pointers )
		{
			ri.Printf (PRINT_ERROR, "Could not allocate enough memory to load the image.");

			ri.Z_Free (tempData);

			return 0;
		}

		// Re-set the jmp so that these new memory allocations can be reclaimed
		if ( setjmp (png_jmpbuf (png_ptr)) )
		{
			ri.Hunk_FreeTempMemory (row_pointers);
			ri.Z_Free (tempData);
			return 0;
		}

		for ( unsigned int i = 0, j = 0; i < height_; i++, j += 4 )
		{
			row_pointers[i] = tempData + j * width_;
		}

		png_read_image (png_ptr, row_pointers);

		// Finish reading
		png_read_end (png_ptr, NULL);

		ri.Hunk_FreeTempMemory (row_pointers);

		// Finally assign all the parameters
		*data = tempData;
		*width = width_;
		*height = height_;

		return 1;
	}

	void ReadBytes ( void *dest, size_t len )
	{
		memcpy (dest, buf + offset, len);
		offset += len;
	}

private:
	char *buf;
	size_t offset;
	png_structp png_ptr;
	png_infop info_ptr;
};

void user_read_data( png_structp png_ptr, png_bytep data, png_size_t length ) {
	png_voidp r = png_get_io_ptr (png_ptr);
	PNGFileReader *reader = (PNGFileReader *)r;
	reader->ReadBytes (data, length);
}

static void *PNGZoneAlloc( size_t bytes, void *ctx ) {
	return ri.Z_Malloc( (int)bytes, TAG_TEMP_PNG, qfalse, 4 );
}

static void PNGZoneRelease( void *p, void *ctx ) {
	ri.Z_Free( p );
}

// Loads a PNG image from file: R_DecodePNG (below), its messages printed here as before.
void LoadPNG ( const char *filename, byte **data, int *width, int *height )
{
	static const imgDecodeAlloc_t zone = { PNGZoneAlloc, PNGZoneRelease, NULL };
	char *buf = NULL;
	imgDecoded_t dec;
	const char *w, *nl;

	*data = NULL;
	*width = 0;
	*height = 0;
	int len = ri.FS_ReadFile (filename, (void **)&buf);
	if ( len < 0 || buf == NULL )
	{
		return;
	}
	R_DecodePNG( (const byte *)buf, (size_t)len, 0, &zone, &dec );
	ri.FS_FreeFile( buf );
	for ( w = dec.warnings; *w; w = nl + 1 ) {	// libpng's warnings, one a line
		nl = strchr( w, '\n' );
		ri.Printf( PRINT_WARNING, "%.*s\n", (int)( nl - w ), w );
	}
	if ( dec.status == IMGDEC_CORRUPT ) {
		ri.Printf( PRINT_ERROR, "%s\n", dec.error );
	} else if ( dec.status != IMGDEC_OK ) {
		ri.Printf( PRINT_ERROR, "%s", dec.error );
	}
	if ( dec.status != IMGDEC_OK ) {
		return;
	}
	*data = dec.pic;
	*width = dec.width;
	*height = dec.height;
}

// xenjk: a PNG already in memory (from FS_ReadFile or FS_ReadHomeFile; the buffer is freed here), any size; RGBA,
// top row first. *data is NULL on failure, else Z_Malloc'd.
void LoadPNGFromBuffer( char *buf, byte **data, int *width, int *height )
{
	*data = NULL;
	if ( !buf )
	{
		return;
	}
	PNGFileReader reader (buf);
	reader.Read (data, width, height, true);
}

// xenjk: R_DecodePNG, LoadPNG's decoding from memory for any thread (tr_common.h)
struct pngDecodeIn_t {
	const byte		*data;
	size_t			len, pos;
	imgDecoded_t	*out;
};

static void PNGDecodeRead( png_structp png_ptr, png_bytep dest, png_size_t length ) {
	pngDecodeIn_t *in = (pngDecodeIn_t *)png_get_io_ptr( png_ptr );
	if ( length > in->len - in->pos ) {
		png_error( png_ptr, "PNG data ends early" );
	}
	memcpy( dest, in->data + in->pos, length );
	in->pos += length;
}

static void PNGDecodeError( png_structp png_ptr, png_const_charp err ) {
	imgDecoded_t *out = (imgDecoded_t *)png_get_error_ptr( png_ptr );
	Q_strncpyz( out->error, err, sizeof( out->error ) );
	// libpng's own longjmp follows
}

static void PNGDecodeWarning( png_structp png_ptr, png_const_charp warning ) {
	R_DecodeWarn( (imgDecoded_t *)png_get_error_ptr( png_ptr ), warning );
}

static int PNGDecodeFail( imgDecoded_t *out, int status, const char *msg ) {
	out->status = status;
	Q_strncpyz( out->error, msg, sizeof( out->error ) );
	return status;
}

int R_DecodePNG( const byte *buf, size_t len, int flags, const imgDecodeAlloc_t *alloc, imgDecoded_t *out ) {
	const int SIGNATURE_LEN = 8;
	pngDecodeIn_t in = { buf, len, (size_t)SIGNATURE_LEN, out };
	png_structp png_ptr = NULL;
	png_infop info_ptr = NULL;
	byte *volatile pic = NULL;
	png_bytep *volatile rows = NULL;

	memset( out, 0, sizeof( *out ) );
	if ( !buf || len < (size_t)SIGNATURE_LEN || !png_check_sig( (png_bytep)buf, SIGNATURE_LEN ) ) {
		return PNGDecodeFail( out, IMGDEC_UNSUPPORTED, "PNG signature not found in given image." );
	}
	png_ptr = png_create_read_struct( PNG_LIBPNG_VER_STRING, out, PNGDecodeError, PNGDecodeWarning );
	if ( !png_ptr ) {
		return PNGDecodeFail( out, IMGDEC_NOMEM, "Could not allocate enough memory to load the image." );
	}
	info_ptr = png_create_info_struct( png_ptr );
	if ( !info_ptr ) {
		png_destroy_read_struct( &png_ptr, NULL, NULL );
		return PNGDecodeFail( out, IMGDEC_NOMEM, "Could not allocate enough memory to load the image." );
	}
	if ( setjmp( png_jmpbuf( png_ptr ) ) ) {	// libpng's error (PNGDecodeError has its message)
		png_destroy_read_struct( &png_ptr, &info_ptr, NULL );
		free( rows );
		R_DecodeRelease( alloc, pic );
		out->status = IMGDEC_CORRUPT;
		return IMGDEC_CORRUPT;
	}
	png_set_read_fn( png_ptr, &in, PNGDecodeRead );
#ifdef PNG_HANDLE_AS_UNKNOWN_SUPPORTED
	png_set_keep_unknown_chunks( png_ptr, PNG_HANDLE_CHUNK_NEVER, NULL, -1 );
#endif
	png_set_sig_bytes( png_ptr, SIGNATURE_LEN );
	png_read_info( png_ptr, info_ptr );

	png_uint_32 w, h;
	int depth, colortype;
	png_get_IHDR( png_ptr, info_ptr, &w, &h, &depth, &colortype, NULL, NULL, NULL );
	out->width = (int)w;
	out->height = (int)h;
	if ( !( flags & IMGDEC_ANYSIZE ) && ( !IsPowerOfTwo( w ) || !IsPowerOfTwo( h ) ) ) {
		png_destroy_read_struct( &png_ptr, &info_ptr, NULL );
		return PNGDecodeFail( out, IMGDEC_UNSUPPORTED, "Width or height is not a power-of-two.\n" );
	}
	if ( colortype != PNG_COLOR_TYPE_RGB && colortype != PNG_COLOR_TYPE_RGBA ) {
		png_destroy_read_struct( &png_ptr, &info_ptr, NULL );
		return PNGDecodeFail( out, IMGDEC_UNSUPPORTED, "Image is not 24-bit or 32-bit." );
	}
	if ( colortype == PNG_COLOR_TYPE_RGB ) {
		png_set_add_alpha( png_ptr, 0xff, PNG_FILLER_AFTER );	// RGB -> RGBA
	}
	png_read_update_info( png_ptr, info_ptr );
	// (16-bit channels: LoadPNG's rows were too short for them)
	if ( png_get_rowbytes( png_ptr, info_ptr ) != (size_t)w * 4 ) {
		png_destroy_read_struct( &png_ptr, &info_ptr, NULL );
		return PNGDecodeFail( out, IMGDEC_UNSUPPORTED, "Image is not 8 bits a channel." );
	}
	pic = (byte *)R_DecodeAlloc( alloc, (size_t)w * h * 4 );
	rows = (png_bytep *)malloc( sizeof( png_bytep ) * ( h ? h : 1 ) );
	if ( !pic || !rows ) {
		png_destroy_read_struct( &png_ptr, &info_ptr, NULL );
		free( rows );
		R_DecodeRelease( alloc, pic );
		return PNGDecodeFail( out, IMGDEC_NOMEM, "Could not allocate enough memory to load the image." );
	}
	for ( png_uint_32 y = 0; y < h; y++ ) {
		rows[y] = pic + (size_t)y * w * 4;
	}
	png_read_image( png_ptr, rows );
	png_read_end( png_ptr, NULL );
	png_destroy_read_struct( &png_ptr, &info_ptr, NULL );
	free( rows );
	out->pic = pic;
	out->status = IMGDEC_OK;
	return IMGDEC_OK;
}

// xenjk: an RGBA image, top row first, as a PNG with alpha (the stage portraits, rd-vulkan tr_portrait.cpp).
// 0 on success.
struct pngMemOut_t {
	byte	*data;
	size_t	len, cap;
	bool	failed;
};

static void PNGMemWrite( png_structp png_ptr, png_bytep data, png_size_t length ) {
	pngMemOut_t *o = (pngMemOut_t *)png_get_io_ptr( png_ptr );
	if ( o->failed ) return;
	if ( o->len + length > o->cap ) {
		size_t cap = o->cap ? o->cap * 2 : 65536;
		while ( cap < o->len + length ) cap *= 2;
		byte *d = (byte *)realloc( o->data, cap );
		if ( !d ) {
			o->failed = true;
			return;
		}
		o->data = d;
		o->cap = cap;
	}
	memcpy( o->data + o->len, data, length );
	o->len += length;
}

static void PNGMemFlush( png_structp png_ptr ) {
}

struct pngMemIn_t {
	const byte	*data;
	size_t		len, pos;
};

static void PNGMemRead( png_structp png_ptr, png_bytep out, png_size_t length ) {
	pngMemIn_t *in = (pngMemIn_t *)png_get_io_ptr( png_ptr );
	if ( in->pos + length > in->len ) {
		png_error( png_ptr, "read past the end" );
	}
	memcpy( out, in->data + in->pos, length );
	in->pos += length;
}

// xenjk: PNG bytes as RGBA (top row first), any size, from any thread (malloc'd: the caller frees it with free());
// NULL on failure
byte *RE_DecodePNGRGBA( const byte *data, int len, int *width, int *height ) {
	pngMemIn_t in = { data, (size_t)len, 0 };
	png_structp png_ptr = NULL;
	png_infop info_ptr = NULL;
	byte *volatile pic = NULL;
	png_bytep *volatile rows = NULL;
	*width = *height = 0;
	if ( len < 8 || png_sig_cmp( (png_const_bytep)data, 0, 8 ) ) {
		return NULL;
	}
	png_ptr = png_create_read_struct( PNG_LIBPNG_VER_STRING, NULL, NULL, NULL );
	info_ptr = png_ptr ? png_create_info_struct( png_ptr ) : NULL;
	if ( !png_ptr || !info_ptr ) {
		if ( png_ptr ) png_destroy_read_struct( &png_ptr, info_ptr ? &info_ptr : NULL, NULL );
		return NULL;
	}
	if ( setjmp( png_jmpbuf( png_ptr ) ) ) {
		png_destroy_read_struct( &png_ptr, &info_ptr, NULL );
		free( pic );
		free( rows );
		return NULL;
	}
	png_set_read_fn( png_ptr, &in, PNGMemRead );
	png_read_info( png_ptr, info_ptr );
	png_uint_32 w, h;
	int depth, colour;
	png_get_IHDR( png_ptr, info_ptr, &w, &h, &depth, &colour, NULL, NULL, NULL );
	if ( depth == 16 ) png_set_strip_16( png_ptr );
	if ( colour == PNG_COLOR_TYPE_PALETTE ) png_set_palette_to_rgb( png_ptr );
	if ( colour == PNG_COLOR_TYPE_GRAY && depth < 8 ) png_set_expand_gray_1_2_4_to_8( png_ptr );
	if ( png_get_valid( png_ptr, info_ptr, PNG_INFO_tRNS ) ) png_set_tRNS_to_alpha( png_ptr );
	if ( colour == PNG_COLOR_TYPE_GRAY || colour == PNG_COLOR_TYPE_GRAY_ALPHA ) png_set_gray_to_rgb( png_ptr );
	if ( !( colour & PNG_COLOR_MASK_ALPHA ) && !png_get_valid( png_ptr, info_ptr, PNG_INFO_tRNS ) ) png_set_add_alpha( png_ptr, 0xff, PNG_FILLER_AFTER );
	png_read_update_info( png_ptr, info_ptr );
	if ( w == 0 || h == 0 || w > 8192 || h > 8192 || png_get_rowbytes( png_ptr, info_ptr ) != w * 4 ) {
		png_destroy_read_struct( &png_ptr, &info_ptr, NULL );
		return NULL;
	}
	pic = (byte *)malloc( (size_t)w * h * 4 );
	rows = (png_bytep *)malloc( sizeof( png_bytep ) * h );
	if ( !pic || !rows ) {
		png_destroy_read_struct( &png_ptr, &info_ptr, NULL );
		free( pic );
		free( rows );
		return NULL;
	}
	for ( png_uint_32 y = 0; y < h; y++ ) {
		rows[y] = pic + (size_t)y * w * 4;
	}
	png_read_image( png_ptr, rows );
	png_read_end( png_ptr, NULL );
	png_destroy_read_struct( &png_ptr, &info_ptr, NULL );
	free( rows );
	*width = (int)w;
	*height = (int)h;
	return pic;
}

// xenjk: an RGBA image (top row first) as PNG bytes in memory, from any thread (malloc'd: the caller frees them with
// free()); NULL on failure
byte *RE_EncodePNGRGBA( const byte *buf, int width, int height, int level, int *outLen ) {
	pngMemOut_t o = { NULL, 0, 0, false };
	png_structp png_ptr = png_create_write_struct( PNG_LIBPNG_VER_STRING, NULL, NULL, NULL );
	png_infop info_ptr = png_ptr ? png_create_info_struct( png_ptr ) : NULL;
	png_bytep *rows = (png_bytep *)malloc( sizeof( png_bytep ) * height );
	bool ok = false;
	*outLen = 0;
	if ( png_ptr && info_ptr && rows ) {
		if ( !setjmp( png_jmpbuf( png_ptr ) ) ) {
			png_set_IHDR( png_ptr, info_ptr, width, height, 8, PNG_COLOR_TYPE_RGBA, PNG_INTERLACE_NONE,
				PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT );
			png_set_compression_level( png_ptr, level );
			for ( int y = 0; y < height; y++ ) {
				rows[y] = (png_bytep)( buf + (size_t)y * width * 4 );
			}
			png_set_write_fn( png_ptr, (png_voidp)&o, PNGMemWrite, PNGMemFlush );
			png_set_rows( png_ptr, info_ptr, rows );
			png_write_png( png_ptr, info_ptr, PNG_TRANSFORM_IDENTITY, NULL );
			ok = !o.failed;
		}
	}
	if ( png_ptr ) {
		png_destroy_write_struct( &png_ptr, info_ptr ? &info_ptr : NULL );
	}
	free( rows );
	if ( !ok ) {
		free( o.data );
		return NULL;
	}
	*outLen = (int)o.len;
	return o.data;
}

int RE_SavePNGRGBA( const char *filename, const byte *buf, int width, int height )
{
	fileHandle_t fp = ri.FS_FOpenFileWrite( filename, qtrue );
	if ( !fp ) {
		return -1;
	}
	png_structp png_ptr = png_create_write_struct (PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
	png_infop info_ptr = png_ptr ? png_create_info_struct (png_ptr) : NULL;
	png_bytep *rows = (png_bytep *)ri.Hunk_AllocateTempMemory( sizeof( png_bytep ) * height );
	int status = -1;
	if ( png_ptr && info_ptr && rows ) {
		if ( !setjmp (png_jmpbuf (png_ptr)) ) {
			png_set_IHDR (png_ptr, info_ptr, width, height, 8, PNG_COLOR_TYPE_RGBA, PNG_INTERLACE_NONE,
				PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
			png_set_compression_level (png_ptr, 9);
			for ( int y = 0; y < height; y++ ) {
				rows[y] = (png_bytep)( buf + (size_t)y * width * 4 );
			}
			png_set_write_fn( png_ptr, (png_voidp)&fp, user_write_data, user_flush_data );
			png_set_rows (png_ptr, info_ptr, rows);
			png_write_png (png_ptr, info_ptr, PNG_TRANSFORM_IDENTITY, NULL);
			status = 0;
		}
	}
	if ( png_ptr ) {
		png_destroy_write_struct (&png_ptr, info_ptr ? &info_ptr : NULL);
	}
	if ( rows ) {
		ri.Hunk_FreeTempMemory( rows );
	}
	ri.FS_FCloseFile( fp );
	return status;
}
