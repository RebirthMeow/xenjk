/*
===========================================================================
Copyright (C) 2026, xenjk contributors

This file is part of xenjk, an OpenJK derivative.

This program is free software; you can redistribute it and/or modify it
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

/*
Stage portraits (docs/character-loading-plan.md, 5.3.1): stills of the character stage (the player screen's Character
section, the picker's own menu), shown while an outfit's live model loads.

The UI drives this through the console command `portrait` (executed at once, inside its paint) and reads the answer
from the cvar r_portraitResult, so it works with any engine; nothing here runs outside the picker.

Capture. With the live model posed and its textures streamed to what the stage wants (`portrait sharp`), the UI draws
the stage view twice more in the same frame, ahead of its menu (whose opaque backdrop then covers both): over a black
rectangle, then over a white one. After each, `portrait grab` ends the render pass (the main pass keeps its MSAA colour
in the frames around a capture, R_PortraitKeepsMain), copies the stage's rectangle of the frame's colour image
(resolved, before the output transform: the space 2D pictures are drawn in) into a host-visible buffer and resumes the
pass. `portrait save` names the still. Once that frame's fence has passed (vk_begin_frame) the grabs are copied out and
a worker makes the still: black and white give coverage and colour exactly, whatever the stage's blends (alpha = 1 -
(white - black), colour = black / alpha), cropped to the figure, at most PORTRAIT_SLOT_W wide and r_portraitHeight
tall. The render thread then writes cache/portraits/<name>.png (straight alpha) and its .dep (the crop's place in the
grab is in it: the UI draws the still there).

Key. The file name is the model, skin and the UI's stage key (framing, view aspect, pose, the player screen's fit line
and hilts). The .dep lists every file the look depends on: the model folder's files, the GLA, each skin shader's
images (as the loaders find them: <name>.dds first), the hilts' models and folders, with their lengths and (stored pk3
entries and loose files) a hash of their first and last 4 KB; a hash of the skin's shaders' definitions; and the rig:
the stage cvars and this renderer module's own build. `portrait find` (before any pack read) checks names, lengths and
the rig, and loads the still into one of PORTRAIT_SLOTS images (*portrait0..); without one of that name, the closest
still of the same model and skin stands in (another rig, saber or framing: a still is a stand-in while the model loads,
owner 2026-12-03), shown and then retaken or faded to the live model as a still of another build is. `portrait verify`
(the model loaded, its files in the OS cache) checks the content hashes too: a re-encoded texture of the same length
fails there.

Files are read from the home folder (FS_ReadHomeFile when the engine has it), so a pure server does not refuse them.
*/
#include "tr_local.h"

#include <string>
#include <vector>
#include <algorithm>
#include <map>
#include <thread>
#include <atomic>
#include <chrono>

#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#endif

#define PORTRAIT_VERSION	2	// 2: cropped to the figure (crop line); extra models (hilts)
#define PORTRAIT_SLOTS		4
#define PORTRAIT_SLOT_W		1024		// a still's widest; its slot image is this wide
#define PORTRAIT_SLOT_H		2048		// and the tallest r_portraitHeight allows (a figure at 2160 lines is about 1900 tall)
#define PORTRAIT_DIR		"cache/portraits"
#define PORTRAIT_HASH_BYTES	4096		// a file's head and tail hashed for the content check

static cvar_t *r_portraitResult;
static cvar_t *r_portraitWrites;
static cvar_t *r_portrait;
static cvar_t *r_portraitHeight;

/* ------------------------------------------------------------------ hashing */

static uint64_t P_Hash( uint64_t h, const void *data, size_t len ) {
	const byte *p = (const byte *)data;
	for ( size_t i = 0; i < len; i++ ) {
		h ^= p[i];
		h *= 0x100000001b3ULL;
	}
	return h;
}

static uint64_t P_HashStr( uint64_t h, const char *s ) {
	return P_Hash( h, s, strlen( s ) + 1 );
}

#define P_HASH_INIT	0xcbf29ce484222325ULL

// the rig: what lights and shades the stage besides the model's own files. Its cvars are in a still's name (a launcher
// that sets r_charLinear or r_cloth otherwise keeps its own stills beside the others', instead of the two retaking each
// other's); this renderer's build (its PE stamp and size) is checked after: another build's still is shown, then
// retaken once the model is live.
static uint64_t P_RigHash( std::string *desc = NULL, bool build = true ) {	// desc: the values hashed, name=value (.dep)
	// every character shading cvar but the debug views (Play_Tifa's self-shadow and soft-skin sets changed the figure
	// with the rig unchanged: swap diffs 6-11 against 4-5); one too many only splits the stills, one too few pops
	static const char *cvars[] = {
		"r_portraitRig", "r_portraitRigUnits", "r_portraitRigSide", "r_portraitRigLevel", "r_portraitRigDist",
		"r_stageRigLevel", "r_stageRigWorld", "r_hair", "r_cloth", "r_hdr", "r_ext_multisample", "r_toon", "r_pbr",
		"r_intensity", "r_mapOverBrightBits",
		"r_charAO", "r_charAOPower", "r_charAORadius", "r_charAORadiusCap", "r_charAOSlices", "r_charAOSteps",
		"r_charAmbientFloor", "r_charContactBlur", "r_charContactFine", "r_charContactGridShare", "r_charContactMask",
		"r_charContactRays", "r_charContactShadows", "r_charContactSoftness", "r_charContactSteps",
		"r_charContactThickness", "r_charFast", "r_charFill", "r_charHairCoverage", "r_charHairMap16", "r_charHairNorm",
		"r_charHairOcc", "r_charHairOccAmbient", "r_charHairOccElev", "r_charHairOpacity", "r_charLinear", "r_charOccHair",
		"r_charOccHairAlpha", "r_charOccHalfDepth", "r_charOccMask", "r_charOccRect", "r_charOccRectMargin", "r_charRim",
		"r_charSelfShadow", "r_charSelfShadowBias", "r_charSelfShadowDistance", "r_charSelfShadowHairDensity",
		"r_charSelfShadowHairGain", "r_charSelfShadowHairLod0", "r_charSelfShadowHairMap", "r_charSelfShadowHairStrandDepth",
		"r_charSelfShadowLightSize", "r_charSelfShadowOffset", "r_charSelfShadowRays", "r_charSelfShadowScreen",
		"r_charSelfShadowSlopeBias", "r_charSelfShadowSoftness", "r_charSelfShadowSteps", "r_charShadowCull",
		"r_charShadowDistance", "r_charShadowFloor", "r_charShadowLightSize", "r_charShadowMinElevation",
		"r_charShadowSoftness", "r_charShadowStrength", "r_charShadows", "r_charSkinSoftAlbedo", "r_charSkinSoftNormals",
		"r_charTerms", "r_charToe", "r_charToePivot",
	};
	uint64_t h = P_HASH_INIT;
	char value[MAX_CVAR_VALUE_STRING];
	h = P_Hash( h, "rig", 4 );
	for ( size_t i = 0; i < ARRAY_LEN( cvars ); i++ ) {
		ri.Cvar_VariableStringBuffer( cvars[i], value, sizeof( value ) );
		h = P_HashStr( h, cvars[i] );
		h = P_HashStr( h, value );
		if ( desc ) {
			*desc += cvars[i]; *desc += "="; *desc += value; *desc += " ";
		}
	}
	if ( desc ) *desc += "build=stamp";
#ifdef _WIN32
	if ( build ) {
		HMODULE self = NULL;
		if ( GetModuleHandleExA( GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				(LPCSTR)&P_RigHash, &self ) && self ) {
			const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)self;
			const IMAGE_NT_HEADERS *nt = (const IMAGE_NT_HEADERS *)( (const byte *)self + dos->e_lfanew );
			h = P_Hash( h, &nt->FileHeader.TimeDateStamp, sizeof( nt->FileHeader.TimeDateStamp ) );
			h = P_Hash( h, &nt->OptionalHeader.SizeOfImage, sizeof( nt->OptionalHeader.SizeOfImage ) );
			h = P_Hash( h, &nt->OptionalHeader.CheckSum, sizeof( nt->OptionalHeader.CheckSum ) );
		}
	}
#endif
	return h;
}

/* ------------------------------------------------------------------ names and dependencies */

struct portraitDep_t {
	std::string	path;
	long		length;		// -1 missing
	uint64_t	content;	// head and tail hash; 0 not hashed (a deflated pk3 entry)
};

// cache/portraits/<folder>__<skin>__<stage hash>: the folder and skin from the paths, the rest a hash
static void P_Name( const char *glm, const char *skin, const char *stage, char *out, int size ) {
	char folder[MAX_QPATH], skinName[MAX_QPATH];
	const char *s, *e;

	// models/players/<folder>/model.glm
	s = strstr( glm, "players/" );
	s = s ? s + 8 : glm;
	e = strchr( s, '/' );
	Q_strncpyz( folder, s, e && e - s + 1 < (int)sizeof( folder ) ? (int)( e - s + 1 ) : (int)sizeof( folder ) );
	// .../model_<skin>.skin
	s = strrchr( skin, '/' );
	s = s ? s + 1 : skin;
	if ( !Q_stricmpn( s, "model_", 6 ) ) s += 6;
	Q_strncpyz( skinName, s, sizeof( skinName ) );
	COM_StripExtension( skinName, skinName, sizeof( skinName ) );
	for ( char *p = folder; *p; p++ ) if ( !isalnum( (unsigned char)*p ) && *p != '_' && *p != '-' ) *p = '_';
	for ( char *p = skinName; *p; p++ ) if ( !isalnum( (unsigned char)*p ) && *p != '_' && *p != '-' ) *p = '_';
	uint64_t h = P_HashStr( P_HashStr( P_HashStr( P_HASH_INIT, glm ), skin ), stage );
	h ^= P_RigHash( NULL, false );
	h = P_Hash( h, "v", 1 ) ^ PORTRAIT_VERSION;
	Com_sprintf( out, size, "%s/%s__%s__%08x", PORTRAIT_DIR, folder, skinName, (unsigned)( h ^ ( h >> 32 ) ) );
}

static long P_Length( const char *path ) {
	return ri.FS_ReadFile( path, NULL );
}

// a file's first and last PORTRAIT_HASH_BYTES with its length; 0 when it cannot be read in range (a deflated entry)
static uint64_t P_Content( const char *path, long length ) {
	if ( length < 0 ) {
		return 0;
	}
	byte buf[PORTRAIT_HASH_BYTES];
	uint64_t h = P_Hash( P_HASH_INIT, &length, sizeof( length ) );
	if ( ri.FS_RangeOpen && ri.FS_RangeRead ) {
		int len = 0;
		const int f = ri.FS_RangeOpen( path, &len );
		if ( f ) {
			const int head = MIN( len, PORTRAIT_HASH_BYTES );
			int got = ri.FS_RangeRead( f, 0, head, buf );
			if ( got > 0 ) h = P_Hash( h, buf, got );
			if ( len > head ) {
				const int tail = MIN( len - head, PORTRAIT_HASH_BYTES );
				got = ri.FS_RangeRead( f, len - tail, tail, buf );
				if ( got > 0 ) h = P_Hash( h, buf, got );
			}
			ri.FS_RangeClose( f );
			return h ? h : 1;
		}
	}
	if ( length <= 256 * 1024 ) {	// a small file (skin, cfg, sidecar) read whole
		void *data = NULL;
		const long n = ri.FS_ReadFile( path, &data );
		if ( n >= 0 && data ) {
			h = P_Hash( h, data, n );
			ri.FS_FreeFile( data );
			return h ? h : 1;
		}
	}
	return 0;
}

static void P_AddUnique( std::vector<std::string> &list, const char *path ) {
	if ( !path || !path[0] ) return;
	for ( size_t i = 0; i < list.size(); i++ ) {
		if ( !Q_stricmp( list[i].c_str(), path ) ) return;
	}
	list.push_back( path );
}

// an image's file as the loaders find it (image names carry no extension): <name>.dds first (vk_dds.cpp), then the
// name as written, then the jpg, png and tga loaders' (tr_image_load.cpp); the name itself when none is there
static void P_AddImage( std::vector<std::string> &list, const char *imgName ) {
	char base[MAX_QPATH];
	const char *ext = COM_GetExtension( imgName );
	COM_StripExtension( imgName, base, sizeof( base ) );
	static const char *exts[] = { "dds", NULL, "jpg", "png", "tga" };	// NULL: the name as written
	char found[MAX_QPATH * 2], path[MAX_QPATH * 2];
	found[0] = 0;
	for ( size_t i = 0; i < ARRAY_LEN( exts ) && !found[0]; i++ ) {
		if ( exts[i] ) Com_sprintf( path, sizeof( path ), "%s.%s", base, exts[i] );
		else if ( ext && ext[0] ) Q_strncpyz( path, imgName, sizeof( path ) );
		else continue;
		if ( ri.FS_ReadFile( path, NULL ) >= 0 ) Q_strncpyz( found, path, sizeof( found ) );
	}
	P_AddUnique( list, found[0] ? found : imgName );
}

static void P_AddShaderImages( std::vector<std::string> &list, const shader_t *sh ) {
	if ( !sh ) return;
	if ( sh->remappedShader ) sh = sh->remappedShader;
	for ( int s = 0; s < MAX_SHADER_STAGES; s++ ) {
		const shaderStage_t *stage = sh->stages[s];
		if ( !stage || !stage->active ) break;
		for ( int b = 0; b < NUM_TEXTURE_BUNDLES; b++ ) {
			const int n = MAX( (int)stage->bundle[b].numImageAnimations, 1 );
			for ( int i = 0; i < n && i < MAX_IMAGE_ANIMATIONS; i++ ) {
				const image_t *img = stage->bundle[b].image[i];
				if ( img && img->imgName && img->imgName[0] != '*' && img->imgName[0] != '$' ) P_AddImage( list, img->imgName );
			}
		}
		const image_t *extra[] = { stage->normalMap, stage->physicalMap
#ifdef USE_VK_PBR
			, stage->mat.detailNormalMap, stage->mat.maskMap, stage->mat.detailMap, stage->mat.emissiveMap, stage->mat.tintMap,
			stage->mat.toonShadeMap, stage->mat.fmaMaskMap, stage->mat.fmaVertexMap, stage->mat.fmaDetailMap,
			stage->mat.fmaFaceMap, stage->mat.fmaRampMap, stage->mat.fmaRimRampMap, stage->mat.fmaSSSRampMap,
			stage->mat.layerMask, stage->mat.layerAlbedo, stage->mat.layerNormal
#endif
		};
		for ( size_t i = 0; i < ARRAY_LEN( extra ); i++ ) {
			if ( extra[i] && extra[i]->imgName && extra[i]->imgName[0] != '*' && extra[i]->imgName[0] != '$' ) {
				P_AddImage( list, extra[i]->imgName );
			}
		}
	}
}

// the loaded model's and skin's dependencies (names only) and the hash of what is in memory: the skin's surfaces, their
// shaders' names and definitions. qfalse when either is not loaded.
static void P_AddFolder( std::vector<std::string> &files, const char *path ) {
	char dir[MAX_QPATH];
	Q_strncpyz( dir, path, sizeof( dir ) );
	char *slash = strrchr( dir, '/' );
	if ( !slash ) return;
	*slash = 0;
	int n = 0;
	char **list = ri.FS_ListFiles( dir, "", &n );
	for ( int i = 0; list && i < n; i++ ) {
		if ( list[i][0] && list[i][strlen( list[i] ) - 1] != '/' ) {
			P_AddUnique( files, va( "%s/%s", dir, list[i] ) );
		}
	}
	if ( list ) ri.FS_FreeFileList( list );
}

// extra models drawn with the figure (the player screen's hilts): each GLM and its folder's files
static void P_ExtraDeps( const std::vector<std::string> &extras, std::vector<std::string> &files, uint64_t *memHash ) {
	for ( size_t i = 0; i < extras.size(); i++ ) {
		P_AddFolder( files, extras[i].c_str() );
		P_AddUnique( files, extras[i].c_str() );
		*memHash = P_HashStr( *memHash, extras[i].c_str() );
	}
}

static qboolean P_LoadedDeps( const char *glm, const char *skinPath, std::vector<std::string> &files, uint64_t *memHash ) {
	const qhandle_t hModel = RE_RegisterModel( glm );	// loaded: a lookup
	const model_t *mod = hModel ? R_GetModelByHandle( hModel ) : NULL;
	const qhandle_t hSkin = RE_RegisterSkin( skinPath );
	const skin_t *skin = hSkin ? R_GetSkinByHandle( hSkin ) : NULL;
	char dir[MAX_QPATH];
	uint64_t h = P_HASH_INIT;

	if ( !mod || mod->type != MOD_MDXM || !mod->data.glm || !skin ) {
		return qfalse;
	}
	// the model folder's files (its textures, sidecars, skins and cfgs: over-invalidating is cheap)
	Q_strncpyz( dir, glm, sizeof( dir ) );
	char *slash = strrchr( dir, '/' );
	if ( slash ) {
		*slash = 0;
		int n = 0;
		char **list = ri.FS_ListFiles( dir, "", &n );
		for ( int i = 0; list && i < n; i++ ) {
			if ( list[i][0] && list[i][strlen( list[i] ) - 1] != '/' ) {
				P_AddUnique( files, va( "%s/%s", dir, list[i] ) );
			}
		}
		if ( list ) ri.FS_FreeFileList( list );
	}
	P_AddUnique( files, glm );
	if ( mod->data.glm->header && mod->data.glm->header->animName[0] ) {
		P_AddUnique( files, va( "%s.gla", mod->data.glm->header->animName ) );
	}
	P_AddUnique( files, skinPath );
	for ( int i = 0; i < skin->numSurfaces; i++ ) {
		const skinSurface_t *surf = skin->surfaces[i];
		const shader_t *sh = surf ? (const shader_t *)surf->shader : NULL;
		if ( !surf ) continue;
		h = P_HashStr( h, surf->name );
		if ( sh ) {
			h = P_HashStr( h, sh->name );
			h ^= R_ShaderSourceHash( sh->name );
			h *= 0x100000001b3ULL;
			P_AddShaderImages( files, sh );
		}
	}
	*memHash = h;
	return qtrue;
}

static uint64_t P_ContentKey( const std::vector<portraitDep_t> &deps, uint64_t memHash ) {
	uint64_t h = P_Hash( P_HASH_INIT, &memHash, sizeof( memHash ) );
	for ( size_t i = 0; i < deps.size(); i++ ) {
		h = P_HashStr( h, deps[i].path.c_str() );
		h = P_Hash( h, &deps[i].length, sizeof( deps[i].length ) );
		h = P_Hash( h, &deps[i].content, sizeof( deps[i].content ) );
	}
	return h;
}

/* ------------------------------------------------------------------ the .dep file */

struct portraitDepFile_t {
	char		stage[MAX_STRING_CHARS];
	uint64_t	rig, ckey;
	std::string	rigDesc;			// the rig's values (diagnostics: what changed)
	int			width, height;
	int			crop[4], grabW, grabH;	// the figure's box in the grab (pixels) and the grab's size: where the still is drawn
	std::vector<portraitDep_t>	deps;
};

static long P_ReadHome( const char *path, void **buf ) {
	if ( ri.FS_ReadHomeFile ) {
		return ri.FS_ReadHomeFile( path, buf );
	}
	return ri.FS_ReadFile( path, buf );
}

static qboolean P_ReadDep( const char *name, portraitDepFile_t *d ) {
	char *text = NULL;
	const long len = P_ReadHome( va( "%s.dep", name ), (void **)&text );
	if ( len <= 0 || !text ) {
		return qfalse;
	}
	std::string s( text, len );
	ri.FS_FreeFile( text );
	size_t pos = 0;
	int version = 0;
	d->deps.clear();
	d->rigDesc.clear();
	d->stage[0] = 0;
	d->width = d->height = d->grabW = d->grabH = d->crop[2] = d->crop[3] = 0;
	while ( pos < s.size() ) {
		size_t end = s.find( '\n', pos );
		if ( end == std::string::npos ) end = s.size();
		std::string line = s.substr( pos, end - pos );
		pos = end + 1;
		if ( !line.empty() && line[line.size() - 1] == '\r' ) line.erase( line.size() - 1 );
		unsigned long long a = 0, b = 0;
		long length = 0;
		char path[MAX_QPATH * 2];
		if ( sscanf( line.c_str(), "xenjk-portrait %d", &version ) == 1 ) {
			continue;
		}
		if ( !line.compare( 0, 6, "stage " ) ) {
			Q_strncpyz( d->stage, line.c_str() + 6, sizeof( d->stage ) );
		} else if ( !line.compare( 0, 5, "rigv " ) ) {
			d->rigDesc = line.substr( 5 );
		} else if ( sscanf( line.c_str(), "rig %llx", &a ) == 1 ) {
			d->rig = a;
		} else if ( sscanf( line.c_str(), "ckey %llx", &a ) == 1 ) {
			d->ckey = a;
		} else if ( sscanf( line.c_str(), "size %d %d", &d->width, &d->height ) == 2 ) {
		} else if ( sscanf( line.c_str(), "crop %d %d %d %d %d %d", &d->crop[0], &d->crop[1], &d->crop[2], &d->crop[3], &d->grabW, &d->grabH ) == 6 ) {
		} else if ( sscanf( line.c_str(), "f %ld %llx %255[^\n]", &length, &b, path ) == 3 ) {
			portraitDep_t dep;
			dep.path = path;
			dep.length = length;
			dep.content = b;
			d->deps.push_back( dep );
		}
	}
	return (qboolean)( version == PORTRAIT_VERSION && d->width > 0 && d->height > 0 && d->grabW > 0 && d->grabH > 0 && d->crop[2] > 0
		&& d->crop[3] > 0 && !d->deps.empty() );
}

static void P_WriteDep( const char *name, const portraitDepFile_t *d ) {
	std::string s = va( "xenjk-portrait %d\n", PORTRAIT_VERSION );
	s += "stage "; s += d->stage; s += "\n";
	s += va( "rig %llx\nckey %llx\nsize %d %d\ncrop %d %d %d %d %d %d\n", (unsigned long long)d->rig, (unsigned long long)d->ckey,
		d->width, d->height, d->crop[0], d->crop[1], d->crop[2], d->crop[3], d->grabW, d->grabH );
	s += "rigv "; s += d->rigDesc; s += "\n";
	for ( size_t i = 0; i < d->deps.size(); i++ ) {
		s += va( "f %ld %llx %s\n", d->deps[i].length, (unsigned long long)d->deps[i].content, d->deps[i].path.c_str() );
	}
	ri.FS_WriteFile( va( "%s.dep", name ), s.c_str(), (int)s.size() );
}

/* ------------------------------------------------------------------ slots: the stills on screen */

static struct {
	image_t		*image;
	char		name[MAX_QPATH];
	int			width, height;
	int			crop[4], grabW, grabH;
	qboolean	rigOk;			// this still's own, taken by this renderer and these stage cvars
	char		from[MAX_QPATH];	// the still loaded: the name itself, or the closest of the outfit's others
	qboolean	own;			// the name's own still, current (its files' lengths)
	qboolean	framed;			// taken with this framing (else the UI centres it in the stage)
	int			used;			// tr.frameCount when found
} p_slot[PORTRAIT_SLOTS];

static void P_InitSlots( void ) {
	for ( int i = 0; i < PORTRAIT_SLOTS; i++ ) {
		if ( p_slot[i].image ) continue;
		byte *blank = (byte *)ri.Hunk_AllocateTempMemory( PORTRAIT_SLOT_W * PORTRAIT_SLOT_H * 4 );
		Com_Memset( blank, 0, PORTRAIT_SLOT_W * PORTRAIT_SLOT_H * 4 );
		p_slot[i].image = R_CreateImage( va( "*portrait%d", i ), blank, PORTRAIT_SLOT_W, PORTRAIT_SLOT_H,
			(imgFlags_t)( IMGFLAG_CLAMPTOEDGE | IMGFLAG_NOSCALE | IMGFLAG_NO_COMPRESSION | IMGFLAG_NOLIGHTSCALE ), 0, 0 );
		ri.Hunk_FreeTempMemory( blank );
		p_slot[i].name[0] = 0;
		p_slot[i].used = -1000;
	}
}

// a slot to load into: the still already there, else the least recently found that no frame in flight draws
static int P_PickSlot( const char *name, qboolean *have ) {
	int best = -1;
	*have = qfalse;
	for ( int i = 0; i < PORTRAIT_SLOTS; i++ ) {
		if ( p_slot[i].name[0] && !Q_stricmp( p_slot[i].name, name ) ) {
			*have = qtrue;
			return i;
		}
	}
	for ( int i = 0; i < PORTRAIT_SLOTS; i++ ) {
		if ( p_slot[i].image && p_slot[i].image->frameUsed >= tr.frameCount - NUM_COMMAND_BUFFERS - 1 ) continue;
		if ( best < 0 || p_slot[i].used < p_slot[best].used ) best = i;
	}
	return best;
}

/* ------------------------------------------------------------------ capture (back end) */

typedef struct {
	int		commandId;	// RC_PORTRAIT_GRAB
	int		which;		// 0 black, 1 white
	int		x, y, w, h;
} portraitGrabCommand_t;

static struct {
	// armed by the first grab, filled by the back end, delivered at vk_begin_frame after the frame's fence
	qboolean		armed, recorded[2], failed, pending;
	int				cmdIndex;
	int				x, y, w, h;
	VkFormat		format;
	uint32_t		pixelBytes;
	VkBuffer		buffer;
	VkDeviceMemory	memory;
	byte			*mapped;
	qboolean		coherent;
	VkDeviceSize	bufferBytes;
	char			name[MAX_QPATH];
	portraitDepFile_t	dep;
	int				saves, failures;
	double			msLast, msCopy;
} p_cap;

qboolean Scene_FrameLight( void );	// vk_scene_post.cpp

// a frame a still can be taken from: not one that holds light (r_sceneLinear: a map's render scene, graded after the
// menus; its copy would be the light before the grade, dark). A still taken at the menu shows right there: the grade
// takes it as it takes the live model.
static qboolean P_CanTake( void ) {
	return (qboolean)!Scene_FrameLight();
}

static uint32_t P_PixelBytes( VkFormat f ) {
	switch ( f ) {
	case VK_FORMAT_B8G8R8A8_UNORM: case VK_FORMAT_R8G8B8A8_UNORM:
	case VK_FORMAT_A2B10G10R10_UNORM_PACK32: case VK_FORMAT_A2R10G10B10_UNORM_PACK32:
		return 4;
	case VK_FORMAT_R16G16B16A16_UNORM: case VK_FORMAT_R16G16B16A16_SFLOAT:
		return 8;
	default:
		return 0;	// (an sRGB or 4-bit target: no stills)
	}
}

static void P_FreeBuffer( void ) {
	if ( p_cap.mapped ) qvkUnmapMemory( vk.device, p_cap.memory );
	if ( p_cap.buffer != VK_NULL_HANDLE ) qvkDestroyBuffer( vk.device, p_cap.buffer, NULL );
	if ( p_cap.memory != VK_NULL_HANDLE ) VK_FREE_MEMORY( vk.device, p_cap.memory );
	p_cap.mapped = NULL;
	p_cap.buffer = VK_NULL_HANDLE;
	p_cap.memory = VK_NULL_HANDLE;
	p_cap.bufferBytes = 0;
}

static qboolean P_AllocBuffer( VkDeviceSize bytes ) {
	if ( p_cap.buffer != VK_NULL_HANDLE && p_cap.bufferBytes >= bytes ) {
		return qtrue;
	}
	P_FreeBuffer();
	VkBufferCreateInfo desc;
	Com_Memset( &desc, 0, sizeof( desc ) );
	desc.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
	desc.size = bytes;
	desc.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
	desc.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
	if ( qvkCreateBuffer( vk.device, &desc, NULL, &p_cap.buffer ) != VK_SUCCESS ) {
		p_cap.buffer = VK_NULL_HANDLE;
		return qfalse;
	}
	VkMemoryRequirements req;
	VkMemoryPropertyFlags flags = 0;
	VkMemoryAllocateInfo alloc;
	qvkGetBufferMemoryRequirements( vk.device, p_cap.buffer, &req );
	alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	alloc.pNext = NULL;
	alloc.allocationSize = req.size;
	alloc.memoryTypeIndex = vk_find_memory_type_lazy( req.memoryTypeBits,
		VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, &flags );
	if ( alloc.memoryTypeIndex == ~0U )
		alloc.memoryTypeIndex = vk_find_memory_type_lazy( req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, &flags );
	if ( alloc.memoryTypeIndex == ~0U )
		alloc.memoryTypeIndex = vk_find_memory_type_lazy( req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &flags );
	if ( alloc.memoryTypeIndex == ~0U || vk_vram_allocate_named( vk.device, &alloc, &p_cap.memory, "portrait capture" ) != VK_SUCCESS ) {
		qvkDestroyBuffer( vk.device, p_cap.buffer, NULL );
		p_cap.buffer = VK_NULL_HANDLE;
		p_cap.memory = VK_NULL_HANDLE;
		return qfalse;
	}
	p_cap.coherent = ( flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT ) ? qtrue : qfalse;
	VK_CHECK( qvkBindBufferMemory( vk.device, p_cap.buffer, p_cap.memory, 0 ) );
	VK_CHECK( qvkMapMemory( vk.device, p_cap.memory, 0, VK_WHOLE_SIZE, 0, (void **)&p_cap.mapped ) );
	p_cap.bufferBytes = bytes;
	return qtrue;
}

static void P_ImageBarrier( VkCommandBuffer cb, VkImage image, VkImageLayout from, VkImageLayout to, VkAccessFlags srcAccess,
	VkAccessFlags dstAccess, VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage ) {
	VkImageMemoryBarrier b;
	Com_Memset( &b, 0, sizeof( b ) );
	b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	b.srcAccessMask = srcAccess;
	b.dstAccessMask = dstAccess;
	b.oldLayout = from;
	b.newLayout = to;
	b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	b.image = image;
	b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	b.subresourceRange.levelCount = 1;
	b.subresourceRange.layerCount = 1;
	qvkCmdPipelineBarrier( cb, srcStage, dstStage, 0, 0, NULL, 0, NULL, 1, &b );
}

const void *RB_PortraitGrab( const void *data ) {
	const portraitGrabCommand_t *cmd = (const portraitGrabCommand_t *)data;
	const int pass = vk.renderPassIndex;

	if ( !( p_cap.armed || p_cap.pending ) || p_cap.failed || p_cap.buffer == VK_NULL_HANDLE ) {	// (saved: pending)
		return (const void *)( cmd + 1 );
	}
	// the pass must survive ending here: the main pass only when it stores its MSAA colour, or the 1x pass after a
	// world view's resolve
	if ( !( ( pass == RENDER_PASS_MAIN && vk.mainPassKeeps ) || pass == RENDER_PASS_POST_1X ) ) {
		p_cap.failed = qtrue;
		if ( r_portrait->integer >= 2 ) ri.Printf( PRINT_ALL, "portrait: grab %d in pass %d (keeps %d)\n", cmd->which, pass, vk.mainPassKeeps );
		return (const void *)( cmd + 1 );
	}
	if ( r_portrait->integer >= 3 ) ri.Printf( PRINT_ALL, "portrait: grab %d in pass %d (keeps %d, msaa %d, frame %d)\n", cmd->which, pass, vk.mainPassKeeps, vk.msaaActive, tr.frameCount );
	RB_EndSurface();
	vk_end_render_pass();

	VkCommandBuffer cb = vk.cmd->command_buffer;
	P_ImageBarrier( cb, vk.color_image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
		VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
		VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
		VK_PIPELINE_STAGE_TRANSFER_BIT );
	VkBufferImageCopy region;
	Com_Memset( &region, 0, sizeof( region ) );
	region.bufferOffset = (VkDeviceSize)cmd->which * p_cap.w * p_cap.h * p_cap.pixelBytes;
	region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	region.imageSubresource.layerCount = 1;
	region.imageOffset.x = cmd->x;
	region.imageOffset.y = cmd->y;
	region.imageExtent.width = cmd->w;
	region.imageExtent.height = cmd->h;
	region.imageExtent.depth = 1;
	qvkCmdCopyImageToBuffer( cb, vk.color_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, p_cap.buffer, 1, &region );
	P_ImageBarrier( cb, vk.color_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
		VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT,
		VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT );
	{	// the buffer is read on the host once the frame's fence has signalled
		VkBufferMemoryBarrier bb;
		Com_Memset( &bb, 0, sizeof( bb ) );
		bb.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
		bb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		bb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
		bb.srcQueueFamilyIndex = bb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		bb.buffer = p_cap.buffer;
		bb.size = VK_WHOLE_SIZE;
		qvkCmdPipelineBarrier( cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, NULL, 1, &bb, 0, NULL );
	}
	if ( pass == RENDER_PASS_MAIN ) vk_begin_main_reload_render_pass();
	else vk_begin_post1x_render_pass();
	vk_restore_draw_state( qfalse );

	p_cap.recorded[cmd->which & 1] = qtrue;
	p_cap.cmdIndex = vk.cmd_index;
	return (const void *)( cmd + 1 );
}

/* ------------------------------------------------------------------ delivery: the matte, the file */

static inline float P_Half( uint16_t h ) {
	const uint32_t s = ( h >> 15 ) & 1, e = ( h >> 10 ) & 31, m = h & 1023;
	if ( e == 0 ) return ( s ? -1.0f : 1.0f ) * ldexpf( (float)m, -24 );
	if ( e == 31 ) return m ? 0.0f : ( s ? -65504.0f : 65504.0f );
	return ( s ? -1.0f : 1.0f ) * ldexpf( (float)( m | 1024 ), (int)e - 25 );
}

// a texel of the colour image as linear values of the 2D space (rgb)
static void P_Texel( const byte *p, VkFormat f, float *rgb ) {
	switch ( f ) {
	case VK_FORMAT_B8G8R8A8_UNORM:
		rgb[0] = p[2] / 255.0f; rgb[1] = p[1] / 255.0f; rgb[2] = p[0] / 255.0f; break;
	case VK_FORMAT_R8G8B8A8_UNORM:
		rgb[0] = p[0] / 255.0f; rgb[1] = p[1] / 255.0f; rgb[2] = p[2] / 255.0f; break;
	case VK_FORMAT_A2B10G10R10_UNORM_PACK32: {
		const uint32_t v = *(const uint32_t *)p;
		rgb[0] = ( v & 1023 ) / 1023.0f; rgb[1] = ( ( v >> 10 ) & 1023 ) / 1023.0f; rgb[2] = ( ( v >> 20 ) & 1023 ) / 1023.0f; break;
	}
	case VK_FORMAT_A2R10G10B10_UNORM_PACK32: {
		const uint32_t v = *(const uint32_t *)p;
		rgb[2] = ( v & 1023 ) / 1023.0f; rgb[1] = ( ( v >> 10 ) & 1023 ) / 1023.0f; rgb[0] = ( ( v >> 20 ) & 1023 ) / 1023.0f; break;
	}
	case VK_FORMAT_R16G16B16A16_UNORM: {
		const uint16_t *q = (const uint16_t *)p;
		rgb[0] = q[0] / 65535.0f; rgb[1] = q[1] / 65535.0f; rgb[2] = q[2] / 65535.0f; break;
	}
	case VK_FORMAT_R16G16B16A16_SFLOAT: {
		const uint16_t *q = (const uint16_t *)p;
		rgb[0] = P_Half( q[0] ); rgb[1] = P_Half( q[1] ); rgb[2] = P_Half( q[2] ); break;
	}
	default:
		rgb[0] = rgb[1] = rgb[2] = 0.0f; break;
	}
}

// a delivered capture, made into its still off the render thread: the two grabs in, the PNG's bytes out
static struct {
	std::thread			thread;
	std::atomic<bool>	done;
	bool				running;
	std::vector<byte>	raw;			// the black grab, then the white
	int					w0, h0, maxH;
	VkFormat			format;
	uint32_t			pixelBytes;
	// out
	byte				*png;
	int					pngLen, ow, oh, crop[4];
	double				msWork;
} p_job;

// the worker: the matte (coverage and premultiplied colour from the black and white grabs), the crop to the figure,
// the size cap, straight alpha with its colour carried out, the PNG
static void P_Process( void ) {
	const auto t0 = std::chrono::steady_clock::now();
	const int w0 = p_job.w0, h0 = p_job.h0;
	const uint32_t pb = p_job.pixelBytes;
	// premultiplied colour and coverage at the captured size
	std::vector<float> pm( (size_t)w0 * h0 * 4 );
	const byte *black = p_job.raw.data(), *white = p_job.raw.data() + (size_t)w0 * h0 * pb;
	for ( int i = 0; i < w0 * h0; i++ ) {
		float b[3], wh[3];
		P_Texel( black + (size_t)i * pb, p_job.format, b );
		P_Texel( white + (size_t)i * pb, p_job.format, wh );
		float a = 1.0f - ( ( wh[0] - b[0] ) + ( wh[1] - b[1] ) + ( wh[2] - b[2] ) ) / 3.0f;
		a = a < 0.0f ? 0.0f : a > 1.0f ? 1.0f : a;
		for ( int c = 0; c < 3; c++ ) {
			float v = b[c] < 0.0f ? 0.0f : b[c];
			pm[(size_t)i * 4 + c] = v > a ? a : v;	// (premultiplied colour cannot pass its coverage in a 2D draw)
		}
		pm[(size_t)i * 4 + 3] = a;
	}
	// cropped to the figure (its coverage's box, 2 pixels out): a full-screen stage's still is the figure alone
	int cx0 = w0, cy0 = h0, cx1 = -1, cy1 = -1;
	for ( int y = 0; y < h0; y++ ) for ( int x = 0; x < w0; x++ ) {
		if ( pm[( (size_t)y * w0 + x ) * 4 + 3] > 0.5f / 255.0f ) {
			cx0 = MIN( cx0, x ); cx1 = MAX( cx1, x ); cy0 = MIN( cy0, y ); cy1 = MAX( cy1, y );
		}
	}
	if ( cx1 < 0 ) {
		cx0 = cy0 = 0; cx1 = w0 - 1; cy1 = h0 - 1;
	}
	cx0 = MAX( cx0 - 2, 0 ); cy0 = MAX( cy0 - 2, 0 ); cx1 = MIN( cx1 + 2, w0 - 1 ); cy1 = MIN( cy1 + 2, h0 - 1 );
	const int w = cx1 - cx0 + 1, h = cy1 - cy0 + 1;
	{
		std::vector<float> c( (size_t)w * h * 4 );
		for ( int y = 0; y < h; y++ ) {
			memcpy( &c[(size_t)y * w * 4], &pm[( (size_t)( y + cy0 ) * w0 + cx0 ) * 4], (size_t)w * 4 * sizeof( float ) );
		}
		pm.swap( c );
	}
	p_job.crop[0] = cx0; p_job.crop[1] = cy0; p_job.crop[2] = w; p_job.crop[3] = h;
	// to at most PORTRAIT_SLOT_W wide and maxH tall: an area average of premultiplied texels
	int ow = w, oh = h;
	if ( ow > PORTRAIT_SLOT_W || oh > p_job.maxH ) {
		const float sc = MIN( (float)PORTRAIT_SLOT_W / w, (float)p_job.maxH / h );
		ow = MAX( 1, (int)( w * sc + 0.5f ) );
		oh = MAX( 1, (int)( h * sc + 0.5f ) );
		std::vector<float> out( (size_t)ow * oh * 4, 0.0f );
		for ( int y = 0; y < oh; y++ ) {
			const int y0 = y * h / oh, y1 = MAX( y0 + 1, ( y + 1 ) * h / oh );
			for ( int x = 0; x < ow; x++ ) {
				const int x0 = x * w / ow, x1 = MAX( x0 + 1, ( x + 1 ) * w / ow );
				float acc[4] = { 0, 0, 0, 0 };
				for ( int yy = y0; yy < y1; yy++ ) for ( int xx = x0; xx < x1; xx++ ) for ( int c = 0; c < 4; c++ ) acc[c] += pm[( (size_t)yy * w + xx ) * 4 + c];
				const float n = (float)( ( y1 - y0 ) * ( x1 - x0 ) );
				for ( int c = 0; c < 4; c++ ) out[( (size_t)y * ow + x ) * 4 + c] = acc[c] / n;
			}
		}
		pm.swap( out );
	}
	// straight alpha, the colour carried into empty texels next to covered ones (no dark fringe where filtering
	// reaches them)
	std::vector<byte> rgba( (size_t)ow * oh * 4, 0 );
	std::vector<float> straight( (size_t)ow * oh * 3, 0.0f );
	std::vector<byte> have( (size_t)ow * oh, 0 );
	for ( int i = 0; i < ow * oh; i++ ) {
		const float a = pm[(size_t)i * 4 + 3];
		if ( a > 0.5f / 255.0f ) {
			for ( int c = 0; c < 3; c++ ) straight[(size_t)i * 3 + c] = MIN( pm[(size_t)i * 4 + c] / a, 1.0f );
			have[i] = 1;
		}
	}
	for ( int pass = 0; pass < 2; pass++ ) {
		std::vector<byte> next = have;
		for ( int y = 0; y < oh; y++ ) for ( int x = 0; x < ow; x++ ) {
			const int i = y * ow + x;
			if ( have[i] ) continue;
			float acc[3] = { 0, 0, 0 };
			int n = 0;
			for ( int dy = -1; dy <= 1; dy++ ) for ( int dx = -1; dx <= 1; dx++ ) {
				const int xx = x + dx, yy = y + dy;
				if ( xx < 0 || yy < 0 || xx >= ow || yy >= oh || !have[yy * ow + xx] ) continue;
				for ( int c = 0; c < 3; c++ ) acc[c] += straight[( (size_t)yy * ow + xx ) * 3 + c];
				n++;
			}
			if ( n ) {
				for ( int c = 0; c < 3; c++ ) straight[(size_t)i * 3 + c] = acc[c] / n;
				next[i] = 1;
			}
		}
		have.swap( next );
	}
	for ( int i = 0; i < ow * oh; i++ ) {
		for ( int c = 0; c < 3; c++ ) rgba[(size_t)i * 4 + c] = (byte)( straight[(size_t)i * 3 + c] * 255.0f + 0.5f );
		rgba[(size_t)i * 4 + 3] = (byte)( pm[(size_t)i * 4 + 3] * 255.0f + 0.5f );
	}
	p_job.ow = ow;
	p_job.oh = oh;
	p_job.png = RE_EncodePNGRGBA( rgba.data(), ow, oh, 9, &p_job.pngLen );
	p_job.msWork = std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now() - t0 ).count();
	p_job.done.store( true );
}

// vk_begin_frame, the capture's frame complete: its grabs copied out, the still made on a worker
static int P_MaxHeight( void ) {
	return MAX( 256, MIN( r_portraitHeight->integer, PORTRAIT_SLOT_H ) );
}

static void P_Deliver( void ) {
	const double t0 = ri.Milliseconds();
	const int w0 = p_cap.w, h0 = p_cap.h;

	if ( !p_cap.coherent ) {
		VkMappedMemoryRange range;
		range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
		range.pNext = NULL;
		range.memory = p_cap.memory;
		range.offset = 0;
		range.size = VK_WHOLE_SIZE;
		qvkInvalidateMappedMemoryRanges( vk.device, 1, &range );
	}
	if ( r_portrait->integer >= 3 ) {	// the raw grabs, for checks: <name>_black.png, <name>_white.png
		for ( int k = 0; k < 2; k++ ) {
			std::vector<byte> raw( (size_t)w0 * h0 * 4 );
			for ( int i = 0; i < w0 * h0; i++ ) {
				float t[3];
				P_Texel( p_cap.mapped + ( (size_t)k * w0 * h0 + i ) * p_cap.pixelBytes, p_cap.format, t );
				for ( int c = 0; c < 3; c++ ) raw[(size_t)i * 4 + c] = (byte)( MIN( MAX( t[c], 0.0f ), 1.0f ) * 255.0f + 0.5f );
				raw[(size_t)i * 4 + 3] = 255;
			}
			RE_SavePNGRGBA( va( "%s_%s.png", p_cap.name, k ? "white" : "black" ), raw.data(), w0, h0 );
		}
	}
	p_job.raw.assign( p_cap.mapped, p_cap.mapped + (size_t)w0 * h0 * p_cap.pixelBytes * 2 );
	p_job.w0 = w0;
	p_job.h0 = h0;
	p_job.maxH = P_MaxHeight();
	p_job.format = p_cap.format;
	p_job.pixelBytes = p_cap.pixelBytes;
	p_job.png = NULL;
	p_job.pngLen = 0;
	p_job.done.store( false );
	p_job.running = true;
	p_job.thread = std::thread( P_Process );
	p_cap.msCopy = ri.Milliseconds() - t0;
}

static void P_ListAdd( const char *name );

// the worker's still written (render thread: the file system), its slot refreshed
static void P_Finish( void ) {
	const double t0 = ri.Milliseconds();
	p_job.thread.join();
	p_job.running = false;
	p_job.raw.clear();
	p_job.raw.shrink_to_fit();
	p_cap.pending = qfalse;
	memcpy( p_cap.dep.crop, p_job.crop, sizeof( p_job.crop ) );
	p_cap.dep.grabW = p_job.w0;
	p_cap.dep.grabH = p_job.h0;
	p_cap.dep.width = p_job.ow;
	p_cap.dep.height = p_job.oh;
	if ( p_job.png && p_job.pngLen > 0 ) {
		ri.FS_WriteFile( va( "%s.png", p_cap.name ), p_job.png, p_job.pngLen );
		P_WriteDep( p_cap.name, &p_cap.dep );
		P_ListAdd( p_cap.name );
		p_cap.saves++;
		ri.Cvar_Set( "r_portraitWrites", va( "%d", p_cap.saves ) );
		// a slot showing an older still of this name shows the new one from the next find
		for ( int i = 0; i < PORTRAIT_SLOTS; i++ ) if ( !Q_stricmp( p_slot[i].name, p_cap.name ) ) p_slot[i].name[0] = 0;
	} else {
		p_cap.failures++;
	}
	free( p_job.png );
	p_job.png = NULL;
	p_cap.msLast = p_job.msWork;
	if ( r_portrait->integer >= 2 ) {
		ri.Printf( PRINT_ALL, "portrait: wrote %s.png %dx%d (from %dx%d of %dx%d) %d bytes; render thread %.1f + %.1f ms, worker %.0f ms\n",
			p_cap.name, p_job.ow, p_job.oh, p_job.crop[2], p_job.crop[3], p_job.w0, p_job.h0, p_job.pngLen, p_cap.msCopy,
			ri.Milliseconds() - t0, p_job.msWork );
	}
}

// vk_begin_frame, after the slot's fence: a capture recorded in that slot's frame is complete
void R_PortraitBeginFrame( void ) {
	if ( p_job.running ) {
		if ( p_job.done.load() ) {
			P_Finish();
		}
	} else if ( p_cap.pending && p_cap.cmdIndex == vk.cmd_index ) {
		P_Deliver();
	}
}

/* ------------------------------------------------------------------ the command */

static void P_Result( const char *s ) {
	ri.Cvar_Set( "r_portraitResult", s );
}

// a still being read for `find`: its PNG decoded on a worker, uploaded into a slot by the next find of it
static struct {
	std::thread			thread;
	std::atomic<bool>	done;
	bool				running;
	char				name[MAX_QPATH];	// the name asked for
	char				from[MAX_QPATH];	// the still read for it (P_Choose)
	qboolean			own, framed;
	portraitDepFile_t	dep;
	qboolean			rigOk;
	std::vector<byte>	file;
	byte				*pic;
	int					w, h;
} p_load;

static void P_LoadWork( void ) {
	p_load.pic = RE_DecodePNGRGBA( p_load.file.data(), (int)p_load.file.size(), &p_load.w, &p_load.h );
	p_load.done.store( true );
}

static void P_LoadJoin( void ) {
	if ( p_load.running ) {
		p_load.thread.join();
		p_load.running = false;
	}
	free( p_load.pic );
	p_load.pic = NULL;
	p_load.file.clear();
	p_load.name[0] = 0;
}

static void P_SlotResult( int slot ) {
	P_Result( va( "%d %d %d %d %d %d %d %d %d %d %d", slot, p_slot[slot].width, p_slot[slot].height, p_slot[slot].crop[0],
		p_slot[slot].crop[1], p_slot[slot].crop[2], p_slot[slot].crop[3], p_slot[slot].grabW, p_slot[slot].grabH, p_slot[slot].rigOk,
		p_slot[slot].framed ) );
	if ( r_portrait->integer >= 2 ) {
		const qboolean own = p_slot[slot].own;
		ri.Printf( PRINT_ALL, "portrait: found %s (slot %d, rig %s)%s%s\n", p_slot[slot].name, slot, p_slot[slot].rigOk ? "ok" : "other",
			own ? "" : " closest ", own ? "" : p_slot[slot].from );
	}
}

// the stills in the home's cache/portraits (names without .dep): listed from the folder once (not FS_ListFiles, which
// walks every pack's file list), then each still written added
static std::vector<std::string> p_list;
static bool p_listed;

static void P_ListAdd( const char *name ) {
	for ( size_t i = 0; i < p_list.size(); i++ ) {
		if ( !Q_stricmp( p_list[i].c_str(), name ) ) return;
	}
	p_list.push_back( name );
}

static void P_ListStills( void ) {
	if ( p_listed ) {
		return;
	}
	p_listed = true;
	const double t0 = ri.Milliseconds();
	char home[MAX_OSPATH], game[MAX_QPATH];
	ri.Cvar_VariableStringBuffer( "fs_homepath", home, sizeof( home ) );
	ri.Cvar_VariableStringBuffer( "fs_game", game, sizeof( game ) );
	const std::string dir = std::string( home ) + "/" + ( game[0] ? game : BASEGAME ) + "/" PORTRAIT_DIR;
#ifdef _WIN32
	WIN32_FIND_DATAA fd;
	HANDLE h = FindFirstFileA( ( dir + "/*.dep" ).c_str(), &fd );
	if ( h != INVALID_HANDLE_VALUE ) {
		do {
			const size_t n = strlen( fd.cFileName );
			if ( n > 4 ) p_list.push_back( std::string( PORTRAIT_DIR "/" ) + std::string( fd.cFileName, n - 4 ) );
		} while ( FindNextFileA( h, &fd ) );
		FindClose( h );
	}
#else
	DIR *d = opendir( dir.c_str() );
	if ( d ) {
		while ( const struct dirent *e = readdir( d ) ) {
			const size_t n = strlen( e->d_name );
			if ( n > 4 && !Q_stricmp( e->d_name + n - 4, ".dep" ) ) p_list.push_back( std::string( PORTRAIT_DIR "/" ) + std::string( e->d_name, n - 4 ) );
		}
		closedir( d );
	}
#endif
	if ( r_portrait->integer >= 2 ) ri.Printf( PRINT_ALL, "portrait: %d stills listed in %.1f ms\n", (int)p_list.size(), ri.Milliseconds() - t0 );
}

// a stage key's framing (all but the player screen's hilts) and its hilts ("_s<left>+<right>")
static void P_StageParts( const char *stage, std::string *framing, std::string *hilts ) {
	const char *v = strstr( stage, "_v1_" );
	const char *h = v ? strstr( v, "_s" ) : NULL;
	*framing = h ? std::string( stage, h - stage ) : std::string( stage );
	*hilts = h ? std::string( h ) : std::string();
}

// the closest choice for each name asked (none: ""), until a still is written
static std::map<std::string, std::string> p_closest;
static int p_closestSaves = -1;

// the still shown for a find: the name's own (its stage, its files' lengths), else the closest of the same model and
// skin: the same framing first, then the same rig cvars, then the same hilts (plan 5.3.1: a stand-in while the model
// loads, whatever it was taken under; the live model then retakes or replaces it)
static bool P_Choose( const char *name, const char *stage, portraitDepFile_t *d, std::string *file, bool *own ) {
	*own = false;
	if ( P_ReadDep( name, d ) && !Q_stricmp( d->stage, stage ) && P_ReadHome( va( "%s.png", name ), NULL ) > 0 ) {
		size_t i;
		for ( i = 0; i < d->deps.size() && P_Length( d->deps[i].path.c_str() ) == d->deps[i].length; i++ ) {	// (no pack read)
		}
		if ( i == d->deps.size() ) {
			*file = name;
			*own = true;
			return true;
		}
		if ( r_portrait->integer >= 2 ) ri.Printf( PRINT_ALL, "portrait: %s stale (%s)\n", name, d->deps[i].path.c_str() );
	}
	if ( p_closestSaves != p_cap.saves ) {
		p_closest.clear();
		p_closestSaves = p_cap.saves;
	}
	std::map<std::string, std::string>::iterator it = p_closest.find( name );
	if ( it == p_closest.end() ) {
		std::string framing, hilts, rigNow, f, h;
		const char *tail = strrchr( name, '_' );	// <folder>__<skin>__<hash>: the same model and skin share all but the hash
		const size_t prefix = tail ? tail - name + 1 : strlen( name );
		portraitDepFile_t c;
		int best = -1;
		P_StageParts( stage, &framing, &hilts );
		P_RigHash( &rigNow, false );
		P_ListStills();
		it = p_closest.insert( std::make_pair( std::string( name ), std::string() ) ).first;
		for ( size_t i = 0; i < p_list.size(); i++ ) {
			if ( p_list[i].size() <= prefix || Q_stricmpn( p_list[i].c_str(), name, (int)prefix ) || !P_ReadDep( p_list[i].c_str(), &c )
				|| c.width > PORTRAIT_SLOT_W || c.height > PORTRAIT_SLOT_H || P_ReadHome( va( "%s.png", p_list[i].c_str() ), NULL ) <= 0 ) {
				continue;
			}
			P_StageParts( c.stage, &f, &h );
			const int score = ( f == framing ? 4 : 0 ) + ( c.rigDesc == rigNow ? 2 : 0 ) + ( h == hilts ? 1 : 0 );
			if ( score > best ) {
				best = score;
				it->second = p_list[i];
			}
		}
	}
	if ( it->second.empty() ) {
		return false;
	}
	*file = it->second;
	return P_ReadDep( file->c_str(), d );
}

// portrait find <glm> <skin> <stage> [model ...]: "slot width height cropX cropY cropW cropH grabW grabH rigOk framed" of the
// still loaded into *portrait<slot>; "-2" while it is being read (ask again next frame); "-1" none. Names and lengths
// decide (no pack read). The still's own name is the slot's (a still written under it replaces it, `verify` checks
// it); without it the closest of the same model and skin is shown (P_Choose) with rigOk 0, as is a still of another
// renderer build: shown, then retaken once its model is live, or, where none can be taken, faded to the live model.
static void P_Find( const char *glm, const char *skin, const char *stage ) {
	char name[MAX_QPATH];
	portraitDepFile_t d;
	std::string file;
	qboolean have;

	P_Name( glm, skin, stage, name, sizeof( name ) );
	P_InitSlots();
	int slot = P_PickSlot( name, &have );
	if ( have ) {
		p_slot[slot].used = tr.frameCount;
		P_SlotResult( slot );
		return;
	}
	if ( p_load.running && !Q_stricmp( p_load.name, name ) ) {
		if ( !p_load.done.load() ) {
			P_Result( "-2" );
			return;
		}
		p_load.thread.join();
		p_load.running = false;
		const portraitDepFile_t &ld = p_load.dep;
		if ( slot < 0 || !p_load.pic || p_load.w != ld.width || p_load.h != ld.height || p_load.w > PORTRAIT_SLOT_W
			|| p_load.h > PORTRAIT_SLOT_H ) {
			P_LoadJoin();
			P_Result( "-1" );
			return;
		}
		vk_upload_image_data( p_slot[slot].image, 0, 0, p_load.w, p_load.h, 1, p_load.pic, p_load.w * p_load.h * 4, qtrue );
		Q_strncpyz( p_slot[slot].name, name, sizeof( p_slot[slot].name ) );
		Q_strncpyz( p_slot[slot].from, p_load.from, sizeof( p_slot[slot].from ) );
		p_slot[slot].own = p_load.own;
		p_slot[slot].framed = p_load.framed;
		p_slot[slot].width = p_load.w;
		p_slot[slot].height = p_load.h;
		p_slot[slot].used = tr.frameCount;
		memcpy( p_slot[slot].crop, ld.crop, sizeof( ld.crop ) );
		p_slot[slot].grabW = ld.grabW;
		p_slot[slot].grabH = ld.grabH;
		p_slot[slot].rigOk = p_load.rigOk;
		P_LoadJoin();
		P_SlotResult( slot );
		return;
	}
	bool own = false;
	if ( slot < 0 || !P_Choose( name, stage, &d, &file, &own ) ) {
		P_Result( "-1" );	// (a read under way for another name is left to it: the UI may ask for that one next)
		return;
	}
	if ( p_load.running ) {
		if ( !p_load.done.load() ) {
			P_Result( "-2" );	// (one read at a time)
			return;
		}
		P_LoadJoin();	// another still's read, no longer wanted
	}
	char *buf = NULL;
	const long len = P_ReadHome( va( "%s.png", file.c_str() ), (void **)&buf );
	if ( len <= 0 || !buf ) {
		P_Result( "-1" );
		return;
	}
	p_load.file.assign( (byte *)buf, (byte *)buf + len );
	ri.FS_FreeFile( buf );
	Q_strncpyz( p_load.name, name, sizeof( p_load.name ) );
	Q_strncpyz( p_load.from, file.c_str(), sizeof( p_load.from ) );
	p_load.dep = d;
	p_load.own = (qboolean)own;
	{
		std::string f0, h0, f1, h1;
		P_StageParts( stage, &f0, &h0 );
		P_StageParts( d.stage, &f1, &h1 );
		p_load.framed = (qboolean)( f0 == f1 );
	}
	p_load.rigOk = (qboolean)( own && d.rig == P_RigHash() );	// (a stale still of this name stands in as the closest: rigOk 0)
	p_load.pic = NULL;
	p_load.done.store( false );
	p_load.running = true;
	p_load.thread = std::thread( P_LoadWork );
	P_Result( "-2" );
}

// portrait verify <glm> <skin> <stage>: with the model loaded, its files' content against the still's ("1" valid, "0"
// stale or none)
static void P_Verify( const char *glm, const char *skin, const char *stage, const std::vector<std::string> &extras ) {
	char name[MAX_QPATH];
	portraitDepFile_t d;
	std::vector<std::string> files;
	uint64_t memHash = 0;

	P_Name( glm, skin, stage, name, sizeof( name ) );
	if ( !P_ReadDep( name, &d ) || !P_LoadedDeps( glm, skin, files, &memHash ) ) {
		P_Result( "0" );
		return;
	}
	P_ExtraDeps( extras, files, &memHash );
	std::vector<portraitDep_t> deps;
	for ( size_t i = 0; i < files.size(); i++ ) {
		portraitDep_t dep;
		dep.path = files[i];
		dep.length = P_Length( files[i].c_str() );
		dep.content = P_Content( files[i].c_str(), dep.length );
		deps.push_back( dep );
	}
	std::string rigNow;
	const qboolean sameRig = (qboolean)( d.rig == P_RigHash( &rigNow ) );
	const qboolean ok = (qboolean)( P_ContentKey( deps, memHash ) == d.ckey && sameRig );
	if ( !ok && r_portrait->integer >= 1 ) {	// what changed: the rig's values, or the files
		if ( !sameRig ) {
			ri.Printf( PRINT_ALL, "portrait: %s rig now %s; was %s\n", name, rigNow.c_str(), d.rigDesc.empty() ? "(not recorded)" : d.rigDesc.c_str() );
		} else {
			for ( size_t i = 0, j; i < deps.size(); i++ ) {
				for ( j = 0; j < d.deps.size() && Q_stricmp( d.deps[j].path.c_str(), deps[i].path.c_str() ); j++ ) {
				}
				if ( j == d.deps.size() || d.deps[j].length != deps[i].length || d.deps[j].content != deps[i].content ) {
					ri.Printf( PRINT_ALL, "portrait: %s file %s %s\n", name, deps[i].path.c_str(), j == d.deps.size() ? "new" : "differs" );
				}
			}
			if ( deps.size() != d.deps.size() ) ri.Printf( PRINT_ALL, "portrait: %s %d files, was %d\n", name, (int)deps.size(), (int)d.deps.size() );
		}
	}
	if ( !ok ) {
		for ( int i = 0; i < PORTRAIT_SLOTS; i++ ) if ( !Q_stricmp( p_slot[i].name, name ) ) p_slot[i].name[0] = 0;
		if ( r_portrait->integer >= 1 ) ri.Printf( PRINT_ALL, "portrait: %s changed since its still; a new one is taken\n", name );
	}
	P_Result( ok ? "1" : "0" );
}

// portrait sharp <skin>: "1" when every streamed texture of the skin's shaders has the level the stage asks of it
static void P_Sharp( const char *skinPath ) {
	const qhandle_t hSkin = RE_RegisterSkin( skinPath );
	const skin_t *skin = hSkin ? R_GetSkinByHandle( hSkin ) : NULL;
	if ( !skin ) {
		P_Result( "0" );
		return;
	}
	for ( int i = 0; i < skin->numSurfaces; i++ ) {
		const shader_t *sh = skin->surfaces[i] ? (const shader_t *)skin->surfaces[i]->shader : NULL;
		if ( sh && !R_StreamShaderSharp( sh ) ) {
			P_Result( "0" );
			return;
		}
	}
	P_Result( "1" );
}

// portrait grab <0|1> <x> <y> <w> <h>: the view's rectangle (window pixels, top left) after the black (0) or white (1)
// draw. The first grab arms a capture.
static void P_Grab( int which, int x, int y, int w, int h ) {
	if ( p_cap.pending ) {
		P_Result( "0" );	// the last one is not delivered yet
		return;
	}
	if ( x < 0 ) { w += x; x = 0; }
	if ( y < 0 ) { h += y; y = 0; }
	w = MIN( w, glConfig.vidWidth - x );
	h = MIN( h, glConfig.vidHeight - y );
	if ( which == 0 ) {
		if ( !P_CanTake() ) {
			P_Result( "0" );
			return;
		}
		Com_Memset( p_cap.recorded, 0, sizeof( p_cap.recorded ) );
		p_cap.failed = qfalse;
		p_cap.armed = qfalse;
		p_cap.cmdIndex = -1;	// set by the back end when it records the copies
		p_cap.format = vk.color_format;
		p_cap.pixelBytes = P_PixelBytes( vk.color_format );
		if ( w <= 0 || h <= 0 || !p_cap.pixelBytes || !P_AllocBuffer( (VkDeviceSize)w * h * p_cap.pixelBytes * 2 ) ) {
			P_Result( "0" );
			return;
		}
		p_cap.x = x; p_cap.y = y; p_cap.w = w; p_cap.h = h;
		p_cap.armed = qtrue;
	} else if ( !p_cap.armed || x != p_cap.x || y != p_cap.y || w != p_cap.w || h != p_cap.h ) {
		p_cap.armed = qfalse;
		P_Result( "0" );
		return;
	}
	portraitGrabCommand_t *cmd = (portraitGrabCommand_t *)R_GetCommandBuffer( sizeof( *cmd ) );
	if ( !cmd ) {
		p_cap.armed = qfalse;
		P_Result( "0" );
		return;
	}
	cmd->commandId = RC_PORTRAIT_GRAB;
	cmd->which = which & 1;
	cmd->x = x; cmd->y = y; cmd->w = w; cmd->h = h;
	P_Result( "1" );
}

// portrait save <glm> <skin> <stage>: the two grabs of this frame become that still, written after the frame
static void P_Save( const char *glm, const char *skin, const char *stage, const std::vector<std::string> &extras ) {
	std::vector<std::string> files;
	uint64_t memHash = 0;

	if ( !p_cap.armed || p_cap.pending || !P_LoadedDeps( glm, skin, files, &memHash ) ) {
		p_cap.armed = qfalse;
		P_Result( "0" );
		return;
	}
	P_ExtraDeps( extras, files, &memHash );
	P_Name( glm, skin, stage, p_cap.name, sizeof( p_cap.name ) );
	p_cap.dep.deps.clear();
	for ( size_t i = 0; i < files.size(); i++ ) {
		portraitDep_t dep;
		dep.path = files[i];
		dep.length = P_Length( files[i].c_str() );
		dep.content = P_Content( files[i].c_str(), dep.length );
		p_cap.dep.deps.push_back( dep );
	}
	Q_strncpyz( p_cap.dep.stage, stage, sizeof( p_cap.dep.stage ) );
	p_cap.dep.rigDesc.clear();
	p_cap.dep.rig = P_RigHash( &p_cap.dep.rigDesc );
	p_cap.dep.ckey = P_ContentKey( p_cap.dep.deps, memHash );
	p_cap.armed = qfalse;
	p_cap.pending = qtrue;	// the back end runs this frame's grabs; delivered once its fence is past
	P_Result( "1" );
}

// the back end ran the frame's commands: a capture whose grabs failed is dropped
void R_PortraitEndFrame( void ) {
	if ( p_cap.pending && !p_job.running && ( p_cap.failed || !p_cap.recorded[0] || !p_cap.recorded[1] ) ) {
		p_cap.pending = qfalse;
		p_cap.failures++;
		if ( r_portrait->integer >= 1 ) ri.Printf( PRINT_ALL, "portrait: capture of %s failed (render pass)\n", p_cap.name );
	}
}

// the frame's main pass keeps its MSAA colour so a grab may end and reload it: from a stage's sharpness check (the frames
// before a capture) through the capture itself
static int p_keepFrame = -1000;
qboolean R_PortraitKeepsMain( void ) {
	return ( p_cap.armed || tr.frameCount - p_keepFrame <= 2 ) ? qtrue : qfalse;
}

static void R_Portrait_f( void ) {
	const char *sub = ri.Cmd_Argv( 1 );

	if ( !Q_stricmp( sub, "sharp" ) || !Q_stricmp( sub, "grab" ) ) {
		p_keepFrame = tr.frameCount;
	}

	if ( !r_portrait->integer ) {
		P_Result( "-1" );
		return;
	}
	std::vector<std::string> extras;	// find|verify|save ... [model ...]: extra models drawn with the figure
	for ( int i = 5; i < ri.Cmd_Argc(); i++ ) if ( ri.Cmd_Argv( i )[0] ) extras.push_back( ri.Cmd_Argv( i ) );
	if ( !Q_stricmp( sub, "find" ) && ri.Cmd_Argc() >= 5 ) {
		P_Find( ri.Cmd_Argv( 2 ), ri.Cmd_Argv( 3 ), ri.Cmd_Argv( 4 ) );
	} else if ( !Q_stricmp( sub, "verify" ) && ri.Cmd_Argc() >= 5 ) {
		P_Verify( ri.Cmd_Argv( 2 ), ri.Cmd_Argv( 3 ), ri.Cmd_Argv( 4 ), extras );
	} else if ( !Q_stricmp( sub, "sharp" ) && ri.Cmd_Argc() >= 3 ) {
		P_Sharp( ri.Cmd_Argv( 2 ) );
	} else if ( !Q_stricmp( sub, "grab" ) && ri.Cmd_Argc() >= 7 ) {
		P_Grab( atoi( ri.Cmd_Argv( 2 ) ), atoi( ri.Cmd_Argv( 3 ) ), atoi( ri.Cmd_Argv( 4 ) ), atoi( ri.Cmd_Argv( 5 ) ), atoi( ri.Cmd_Argv( 6 ) ) );
	} else if ( !Q_stricmp( sub, "save" ) && ri.Cmd_Argc() >= 5 ) {
		P_Save( ri.Cmd_Argv( 2 ), ri.Cmd_Argv( 3 ), ri.Cmd_Argv( 4 ), extras );
	} else if ( !Q_stricmp( sub, "cantake" ) ) {	// "1": this frame can be taken (the UI arms a capture only then)
		P_Result( P_CanTake() ? "1" : "0" );
	} else if ( !Q_stricmp( sub, "busy" ) ) {	// a still still being made (the cook waits for it before quitting)
		P_Result( ( p_cap.pending || p_job.running ) ? "1" : "0" );
	} else if ( !Q_stricmp( sub, "status" ) ) {
		ri.Printf( PRINT_ALL, "portrait: %d written, %d failed, last %.0f ms; colour format %d (%u bytes)\n", p_cap.saves,
			p_cap.failures, p_cap.msLast, (int)vk.color_format, P_PixelBytes( vk.color_format ) );
		for ( int i = 0; i < PORTRAIT_SLOTS; i++ ) {
			ri.Printf( PRINT_ALL, "  slot %d: %s %dx%d\n", i, p_slot[i].name[0] ? p_slot[i].name : "-", p_slot[i].width, p_slot[i].height );
		}
		P_Result( "1" );
	} else {
		ri.Printf( PRINT_ALL, "usage: portrait find|verify <glm> <skin> <stage> [model ...] | sharp <skin> | grab <0|1> <x> <y> <w> <h> | save <glm> <skin> <stage> [model ...] | cantake | busy | status\n" );
		P_Result( "-1" );
	}
}

void R_PortraitInit( void ) {
	r_portrait = ri.Cvar_Get( "r_portrait", "1", CVAR_ARCHIVE_ND, "Character picker stills (cache/portraits): 0 off, 1 on, 2 logs each one" );
	r_portraitHeight = ri.Cvar_Get( "r_portraitHeight", "1024", CVAR_ARCHIVE_ND, "Character picker stills: the tallest a still is kept (256 to 2048 pixels; owner 2026-12-03: 1024, half a 4K figure, for the files' size); a still shorter than the stage shows it, up to this, is taken again" );
	r_portraitResult = ri.Cvar_Get( "r_portraitResult", "", CVAR_TEMP, "The portrait command's answer (read by the UI)" );
	r_portraitWrites = ri.Cvar_Get( "r_portraitWrites", "0", CVAR_TEMP, "Stills written this session" );
	ri.Cvar_Get( "r_portraitApi", "3", CVAR_ROM, "This renderer has the portrait command (the picker's stage stills)" );
	ri.Cmd_AddCommand( "portrait", R_Portrait_f, "The character picker's stage stills (driven by the UI)" );
	Com_Memset( p_slot, 0, sizeof( p_slot ) );	// (images are gone after a restart)
	p_cap.armed = p_cap.pending = qfalse;
}

void R_PortraitShutdown( void ) {
	ri.Cmd_RemoveCommand( "portrait" );
	P_LoadJoin();
	if ( p_job.running ) {
		p_job.thread.join();	// (its still is dropped)
		p_job.running = false;
		free( p_job.png );
		p_job.png = NULL;
	}
	if ( vk.device ) {
		P_FreeBuffer();
	}
	Com_Memset( p_slot, 0, sizeof( p_slot ) );
	p_cap.armed = p_cap.pending = qfalse;
}
