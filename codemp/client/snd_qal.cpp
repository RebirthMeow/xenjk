/*
===========================================================================
Copyright (C) 2026 xenjk contributors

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

// snd_qal.cpp -- OpenAL Soft entry points, loaded at run time (see snd_qal.h)

#include "qcommon/q_shared.h"
#include "qcommon/qcommon.h"
#include "sys/sys_loadlib.h"
#include "snd_qal.h"

#define QAL( type, name ) type q##name;
QAL_FUNCTIONS
QAL_EFX_FUNCTIONS
#undef QAL

static void *qalLibrary;

static void QAL_Clear( void )
{
#define QAL( type, name ) q##name = NULL;
	QAL_FUNCTIONS
	QAL_EFX_FUNCTIONS
#undef QAL
}

qboolean QAL_Init( const char *libraryName )
{
	if ( qalLibrary ) {
		return qtrue;
	}
	if ( !libraryName || !libraryName[0] ) {
		return qfalse;
	}
	// Refuse the name of Creative's wrapper: the stock game ships one, and mixing it with OpenAL Soft crashes.
	if ( !Q_stricmp( COM_SkipPath( (char *)libraryName ), "OpenAL32.dll" ) ) {
		Com_Printf( S_COLOR_YELLOW "s_alDriver: OpenAL32.dll is Creative's wrapper in a stock install; use OpenAL Soft's soft_oal.dll\n" );
		return qfalse;
	}

	qalLibrary = Sys_LoadLibrary( libraryName );
	if ( !qalLibrary ) {
		Com_Printf( "OpenAL: cannot load %s\n", libraryName );
		return qfalse;
	}

	qboolean ok = qtrue;
#define QAL( type, name ) \
	q##name = (type)Sys_LoadFunction( qalLibrary, #name ); \
	if ( !q##name ) { Com_Printf( "OpenAL: %s has no %s\n", libraryName, #name ); ok = qfalse; }
	QAL_FUNCTIONS
#undef QAL

	if ( !ok ) {
		QAL_Shutdown();
		return qfalse;
	}
	Com_Printf( "OpenAL: loaded %s\n", libraryName );
	return qtrue;
}

qboolean QAL_InitEFX( void )
{
	if ( !qalLibrary || !qalcGetCurrentContext || !qalcGetCurrentContext() ) {
		return qfalse;
	}
	ALCdevice *device = qalcGetContextsDevice( qalcGetCurrentContext() );
	if ( !device || !qalcIsExtensionPresent( device, "ALC_EXT_EFX" ) ) {
		return qfalse;
	}
	qboolean ok = qtrue;
#define QAL( type, name ) \
	q##name = (type)qalGetProcAddress( #name ); \
	if ( !q##name ) ok = qfalse;
	QAL_EFX_FUNCTIONS
#undef QAL
	if ( !ok ) {
#define QAL( type, name ) q##name = NULL;
		QAL_EFX_FUNCTIONS
#undef QAL
	}
	return ok;
}

void QAL_Shutdown( void )
{
	if ( qalLibrary ) {
		Sys_UnloadLibrary( qalLibrary );
		qalLibrary = NULL;
	}
	QAL_Clear();
}
