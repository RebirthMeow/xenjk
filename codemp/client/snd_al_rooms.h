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

// snd_al_rooms.h -- room reverb for the OpenAL path, in EFX (see snd_al_rooms.cpp)

#pragma once

struct channel_s;

void S_AL_RegisterCvars( void );
void S_AL_SoundInfo( void );

void S_AL_Rooms_Init( void );		// after the context is current
void S_AL_Rooms_Shutdown( void );	// before the context is destroyed
void S_AL_Rooms_LoadMap( const char *mapname );
void S_AL_Rooms_UpdateListener( const vec3_t head, matrix3_t axis, int inwater );
void S_AL_Rooms_UpdateSource( struct channel_s *ch );
void S_AL_Rooms_UpdateSpatialize( struct channel_s *ch );	// s_alHRTFSelf only; cheap, the source changes when it must
void S_AL_Rooms_SetZonePreset( const char *preset );	// cgame .amb zones (empty: none)

// A video recording runs the software mixer, which writes the capture's sound: cl_avi calls these around it.
void S_AL_CaptureBegin( void );
void S_AL_CaptureEnd( void );
qboolean S_AL_CaptureForcesSoftware( void );

// snd_dma.cpp
void S_AL_SetFalloff( ALuint source, int entchannel );
