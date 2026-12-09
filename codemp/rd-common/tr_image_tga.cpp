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

// My TGA loader...
//
//---------------------------------------------------
#pragma pack(push,1)
typedef struct TGAHeader_s {
	byte	byIDFieldLength;	// must be 0
	byte	byColourmapType;	// 0 = truecolour, 1 = paletted, else bad
	byte	byImageType;		// 1 = colour mapped (palette), uncompressed, 2 = truecolour, uncompressed, else bad
	word	w1stColourMapEntry;	// must be 0
	word	wColourMapLength;	// 256 for 8-bit palettes, else 0 for true-colour
	byte	byColourMapEntrySize; // 24 for 8-bit palettes, else 0 for true-colour
	word	wImageXOrigin;		// ignored
	word	wImageYOrigin;		// ignored
	word	wImageWidth;		// in pixels
	word	wImageHeight;		// in pixels
	byte	byImagePlanes;		// bits per pixel	(8 for paletted, else 24 for true-colour)
	byte	byScanLineOrder;	// Image descriptor bytes
								// bits 0-3 = # attr bits (alpha chan)
								// bits 4-5 = pixel order/dir
								// bits 6-7 scan line interleave (00b=none,01b=2way interleave,10b=4way)
} TGAHeader_t;
#pragma pack(pop)


/*
xenjk: R_DecodeTGA, LoadTGA's decoding from memory for any thread (tr_common.h). The header checks, their messages
and the pixel order are LoadTGA's; reads are held to the buffer (a short file is IMGDEC_CORRUPT, where LoadTGA read
past its end).
*/
#define TGA_DECODE_FAIL( st, msg ) { out->status = ( st ); Q_strncpyz( out->error, ( msg ), sizeof( out->error ) ); goto TGADecodeDone; }
#define TGA_NEED( n ) if ( (size_t)( pEnd - pIn ) < (size_t)( n ) ) TGA_DECODE_FAIL( IMGDEC_CORRUPT, "LoadTGA: the file ends early\n" )

int R_DecodeTGA( const byte *buf, size_t len, int flags, const imgDecodeAlloc_t *alloc, imgDecoded_t *out )
{
	TGAHeader_t hdr;
	byte *pRGBA = NULL;
	byte *pOut = NULL;
	const byte *pIn = NULL;
	const byte *pEnd = buf + len;
	int w, h, bpp;

	memset( out, 0, sizeof( *out ) );
	out->status = IMGDEC_OK;
	if ( !buf || len < sizeof( hdr ) )
		TGA_DECODE_FAIL( IMGDEC_CORRUPT, "LoadTGA: the file ends early\n" );
	memcpy( &hdr, buf, sizeof( hdr ) );
	hdr.wColourMapLength = LittleShort( hdr.wColourMapLength );
	hdr.wImageWidth = LittleShort( hdr.wImageWidth );
	hdr.wImageHeight = LittleShort( hdr.wImageHeight );

	if ( hdr.byColourmapType != 0 )
		TGA_DECODE_FAIL( IMGDEC_UNSUPPORTED, "LoadTGA: colourmaps not supported\n" );
	if ( hdr.byImageType != 2 && hdr.byImageType != 3 && hdr.byImageType != 10 )
		TGA_DECODE_FAIL( IMGDEC_UNSUPPORTED, "LoadTGA: Only type 2 (RGB), 3 (gray), and 10 (RLE-RGB) images supported\n" );
	if ( hdr.w1stColourMapEntry != 0 )
		TGA_DECODE_FAIL( IMGDEC_UNSUPPORTED, "LoadTGA: colourmaps not supported\n" );
	if ( hdr.wColourMapLength != 0 && hdr.wColourMapLength != 256 )
		TGA_DECODE_FAIL( IMGDEC_UNSUPPORTED, "LoadTGA: ColourMapLength must be either 0 or 256\n" );
	if ( hdr.byColourMapEntrySize != 0 && hdr.byColourMapEntrySize != 24 )
		TGA_DECODE_FAIL( IMGDEC_UNSUPPORTED, "LoadTGA: ColourMapEntrySize must be either 0 or 24\n" );
	if ( ( hdr.byImagePlanes != 24 && hdr.byImagePlanes != 32 ) && ( hdr.byImagePlanes != 8 && hdr.byImageType != 3 ) )
		TGA_DECODE_FAIL( IMGDEC_UNSUPPORTED, "LoadTGA: Only type 2 (RGB), 3 (gray), and 10 (RGB) TGA images supported\n" );
	// (LoadTGA's scan-line order check passes every value of those two bits)
	if ( hdr.byImageType == 10 ) {
		if ( ( hdr.byScanLineOrder & 0x30 ) != 0x00 )
			TGA_DECODE_FAIL( IMGDEC_UNSUPPORTED, "LoadTGA: RLE-RGB Images (type 10) must be in bottom-to-top format\n" );
		if ( hdr.byImagePlanes != 24 && hdr.byImagePlanes != 32 )
			TGA_DECODE_FAIL( IMGDEC_UNSUPPORTED, "LoadTGA: RLE-RGB Images (type 10) must be 24 or 32 bit\n" );
	}
	w = hdr.wImageWidth;
	h = hdr.wImageHeight;
	bpp = hdr.byImagePlanes / 8;
	if ( ( hdr.byImageType == 2 || hdr.byImageType == 3 ) && w && h && hdr.byImagePlanes != 8 && hdr.byImagePlanes != 24 && hdr.byImagePlanes != 32 )
		TGA_DECODE_FAIL( IMGDEC_UNSUPPORTED, "LoadTGA: Image can only have 8, 24 or 32 planes for RGB/greyscale\n" );

	int iYStart, iXStart, iYStep, iXStep;
	switch ( hdr.byScanLineOrder & 0x30 )
	{
		default:
		case 0x00:	iXStart = 0;		iXStep = 1;		iYStart = h - 1;	iYStep = -1;	break;	// left to right, bottom to top
		case 0x10:	iXStart = w - 1;	iXStep = -1;	iYStart = h - 1;	iYStep = -1;	break;	// right to left, bottom to top
		case 0x20:	iXStart = 0;		iXStep = 1;		iYStart = 0;		iYStep = 1;		break;	// left to right, top to bottom
		case 0x30:	iXStart = w - 1;	iXStep = -1;	iYStart = 0;		iYStep = 1;		break;	// right to left, top to bottom
	}
	out->width = w;
	out->height = h;

	pIn = buf + sizeof( hdr );
	TGA_NEED( hdr.byIDFieldLength );
	pIn += hdr.byIDFieldLength;	// the image comment

	pRGBA = (byte *)R_DecodeAlloc( alloc, (size_t)w * h * 4 );
	if ( !pRGBA )
		TGA_DECODE_FAIL( IMGDEC_NOMEM, "LoadTGA: out of memory\n" );

	if ( hdr.byImageType == 2 || hdr.byImageType == 3 )	// RGB or greyscale
	{
		TGA_NEED( (size_t)w * h * bpp );
		for ( int y = iYStart, iYCount = 0; iYCount < h; y += iYStep, iYCount++ )
		{
			pOut = pRGBA + y * w * 4;
			for ( int x = iXStart, iXCount = 0; iXCount < w; x += iXStep, iXCount++ )
			{
				switch ( hdr.byImagePlanes )
				{
					case 8:
						pOut[0] = pOut[1] = pOut[2] = pIn[0];
						pOut[3] = 255;
						pIn += 1;
						break;
					case 24:
						pOut[0] = pIn[2];
						pOut[1] = pIn[1];
						pOut[2] = pIn[0];
						pOut[3] = 255;
						pIn += 3;
						break;
					default:	// 32
						pOut[0] = pIn[2];
						pOut[1] = pIn[1];
						pOut[2] = pIn[0];
						pOut[3] = pIn[3];
						pIn += 4;
						break;
				}
				pOut += 4;
			}
		}
	}
	else	// type 10, RLE-RGB (id's code)
	{
		byte packetHeader, packetSize, j;
		byte red = 0, green = 0, blue = 0, alpha = 255;

		for ( int y = h - 1; y >= 0; y-- )
		{
			pOut = pRGBA + y * w * 4;
			for ( int x = 0; x < w; )
			{
				TGA_NEED( 1 );
				packetHeader = *pIn++;
				packetSize = 1 + ( packetHeader & 0x7f );
				if ( packetHeader & 0x80 )	// run-length packet
				{
					TGA_NEED( bpp );
					blue = pIn[0];
					green = pIn[1];
					red = pIn[2];
					alpha = bpp == 4 ? pIn[3] : 255;
					pIn += bpp;
					for ( j = 0; j < packetSize; j++ )
					{
						*pOut++ = red;
						*pOut++ = green;
						*pOut++ = blue;
						*pOut++ = alpha;
						x++;
						if ( x == w )	// the run spans rows
						{
							x = 0;
							if ( y > 0 )
								y--;
							else
								goto breakOut;
							pOut = pRGBA + y * w * 4;
						}
					}
				}
				else	// raw packet
				{
					for ( j = 0; j < packetSize; j++ )
					{
						TGA_NEED( bpp );
						*pOut++ = pIn[2];
						*pOut++ = pIn[1];
						*pOut++ = pIn[0];
						*pOut++ = bpp == 4 ? pIn[3] : 255;
						pIn += bpp;
						x++;
						if ( x == w )	// the packet spans rows
						{
							x = 0;
							if ( y > 0 )
								y--;
							else
								goto breakOut;
							pOut = pRGBA + y * w * 4;
						}
					}
				}
			}
		breakOut:;
		}
	}

TGADecodeDone:
	if ( out->status != IMGDEC_OK ) {
		R_DecodeRelease( alloc, pRGBA );
		return out->status;
	}
	out->pic = pRGBA;
	return IMGDEC_OK;
}


// *pic == pic, else NULL for failed.
//
//  returns false if found but had a format error, else true for either OK or not-found (there's a reason for this)
//

static void *TGAZoneAlloc( size_t bytes, void *ctx ) {
	return Z_Malloc( (int)bytes, TAG_TEMP_WORKSPACE, qfalse );
}

static void TGAZoneRelease( void *p, void *ctx ) {
	Z_Free( p );
}

// the file through R_DecodeTGA (above): a header it refuses ends the map as before (ERR_DROP); a file too short for
// its pixels (read past its end before) is refused with a warning
void LoadTGA ( const char *name, byte **pic, int *width, int *height)
{
	static const imgDecodeAlloc_t zone = { TGAZoneAlloc, TGAZoneRelease, NULL };
	byte *pTempLoadedBuffer = 0;
	imgDecoded_t dec;

	*pic = NULL;
	const long len = ri.FS_ReadFile ( ( char * ) name, (void **)&pTempLoadedBuffer);
	if (!pTempLoadedBuffer) {
		return;
	}
	R_DecodeTGA( pTempLoadedBuffer, len > 0 ? (size_t)len : 0, 0, &zone, &dec );
	ri.FS_FreeFile (pTempLoadedBuffer);

	if ( dec.status == IMGDEC_UNSUPPORTED ) {
		Com_Error( ERR_DROP, "%s( File: \"%s\" )\n", dec.error, name );
	}
	if ( dec.status != IMGDEC_OK ) {
		ri.Printf( PRINT_WARNING, "%s( File: \"%s\" )\n", dec.error, name );
		return;
	}
	if (width)
		*width = dec.width;
	if (height)
		*height = dec.height;
	*pic = dec.pic;
}

