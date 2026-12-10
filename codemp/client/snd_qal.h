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

// snd_qal.h -- OpenAL Soft, loaded at run time (MOV-512, MOV-513)
//
// Nothing links against OpenAL. QAL_Init opens the library named by s_alDriver (default soft_oal.dll, never the
// OpenAL32.dll name, which Creative's old wrapper and the stock game ship) and fills these pointers; the stock AL
// code calls them through the macros below, unchanged. If the library or any entry point is missing, the sound
// system uses the software mixer instead.

#pragma once

#define AL_NO_PROTOTYPES
#define ALC_NO_PROTOTYPES
#include "AL/al.h"
#include "AL/alc.h"
#include "AL/alext.h"
#include "AL/efx.h"

#define QAL_FUNCTIONS \
	QAL( LPALENABLE, alEnable ) \
	QAL( LPALDISABLE, alDisable ) \
	QAL( LPALGETSTRING, alGetString ) \
	QAL( LPALGETINTEGERV, alGetIntegerv ) \
	QAL( LPALGETERROR, alGetError ) \
	QAL( LPALISEXTENSIONPRESENT, alIsExtensionPresent ) \
	QAL( LPALGETPROCADDRESS, alGetProcAddress ) \
	QAL( LPALDISTANCEMODEL, alDistanceModel ) \
	QAL( LPALDOPPLERFACTOR, alDopplerFactor ) \
	QAL( LPALLISTENERF, alListenerf ) \
	QAL( LPALLISTENERFV, alListenerfv ) \
	QAL( LPALGENSOURCES, alGenSources ) \
	QAL( LPALDELETESOURCES, alDeleteSources ) \
	QAL( LPALSOURCEF, alSourcef ) \
	QAL( LPALSOURCEFV, alSourcefv ) \
	QAL( LPALSOURCEI, alSourcei ) \
	QAL( LPALSOURCE3I, alSource3i ) \
	QAL( LPALGETSOURCEI, alGetSourcei ) \
	QAL( LPALSOURCEPLAY, alSourcePlay ) \
	QAL( LPALSOURCESTOP, alSourceStop ) \
	QAL( LPALSOURCEQUEUEBUFFERS, alSourceQueueBuffers ) \
	QAL( LPALSOURCEUNQUEUEBUFFERS, alSourceUnqueueBuffers ) \
	QAL( LPALGENBUFFERS, alGenBuffers ) \
	QAL( LPALDELETEBUFFERS, alDeleteBuffers ) \
	QAL( LPALBUFFERDATA, alBufferData ) \
	QAL( LPALGETBUFFERI, alGetBufferi ) \
	QAL( LPALCOPENDEVICE, alcOpenDevice ) \
	QAL( LPALCCLOSEDEVICE, alcCloseDevice ) \
	QAL( LPALCCREATECONTEXT, alcCreateContext ) \
	QAL( LPALCDESTROYCONTEXT, alcDestroyContext ) \
	QAL( LPALCMAKECONTEXTCURRENT, alcMakeContextCurrent ) \
	QAL( LPALCGETCURRENTCONTEXT, alcGetCurrentContext ) \
	QAL( LPALCGETCONTEXTSDEVICE, alcGetContextsDevice ) \
	QAL( LPALCGETERROR, alcGetError ) \
	QAL( LPALCGETSTRING, alcGetString ) \
	QAL( LPALCGETINTEGERV, alcGetIntegerv ) \
	QAL( LPALCISEXTENSIONPRESENT, alcIsExtensionPresent ) \
	QAL( LPALCGETPROCADDRESS, alcGetProcAddress )

// EFX entry points come from alGetProcAddress once a context is current; they may be missing (no rooms then).
#define QAL_EFX_FUNCTIONS \
	QAL( LPALGENEFFECTS, alGenEffects ) \
	QAL( LPALDELETEEFFECTS, alDeleteEffects ) \
	QAL( LPALEFFECTI, alEffecti ) \
	QAL( LPALEFFECTF, alEffectf ) \
	QAL( LPALEFFECTFV, alEffectfv ) \
	QAL( LPALGENFILTERS, alGenFilters ) \
	QAL( LPALDELETEFILTERS, alDeleteFilters ) \
	QAL( LPALFILTERI, alFilteri ) \
	QAL( LPALFILTERF, alFilterf ) \
	QAL( LPALGENAUXILIARYEFFECTSLOTS, alGenAuxiliaryEffectSlots ) \
	QAL( LPALDELETEAUXILIARYEFFECTSLOTS, alDeleteAuxiliaryEffectSlots ) \
	QAL( LPALAUXILIARYEFFECTSLOTI, alAuxiliaryEffectSloti ) \
	QAL( LPALAUXILIARYEFFECTSLOTF, alAuxiliaryEffectSlotf )

#define QAL( type, name ) extern type q##name;
QAL_FUNCTIONS
QAL_EFX_FUNCTIONS
#undef QAL

// The stock code keeps its al*/alc* spelling.
#define alEnable qalEnable
#define alDisable qalDisable
#define alGetString qalGetString
#define alGetIntegerv qalGetIntegerv
#define alGetError qalGetError
#define alIsExtensionPresent qalIsExtensionPresent
#define alGetProcAddress qalGetProcAddress
#define alDistanceModel qalDistanceModel
#define alDopplerFactor qalDopplerFactor
#define alListenerf qalListenerf
#define alListenerfv qalListenerfv
#define alGenSources qalGenSources
#define alDeleteSources qalDeleteSources
#define alSourcef qalSourcef
#define alSourcefv qalSourcefv
#define alSourcei qalSourcei
#define alSource3i qalSource3i
#define alGetSourcei qalGetSourcei
#define alSourcePlay qalSourcePlay
#define alSourceStop qalSourceStop
#define alSourceQueueBuffers qalSourceQueueBuffers
#define alSourceUnqueueBuffers qalSourceUnqueueBuffers
#define alGenBuffers qalGenBuffers
#define alDeleteBuffers qalDeleteBuffers
#define alBufferData qalBufferData
#define alGetBufferi qalGetBufferi
#define alcOpenDevice qalcOpenDevice
#define alcCloseDevice qalcCloseDevice
#define alcCreateContext qalcCreateContext
#define alcDestroyContext qalcDestroyContext
#define alcMakeContextCurrent qalcMakeContextCurrent
#define alcGetCurrentContext qalcGetCurrentContext
#define alcGetContextsDevice qalcGetContextsDevice
#define alcGetError qalcGetError
#define alcGetString qalcGetString
#define alcGetIntegerv qalcGetIntegerv
#define alcIsExtensionPresent qalcIsExtensionPresent
#define alcGetProcAddress qalcGetProcAddress
#define alGenEffects qalGenEffects
#define alDeleteEffects qalDeleteEffects
#define alEffecti qalEffecti
#define alEffectf qalEffectf
#define alEffectfv qalEffectfv
#define alGenFilters qalGenFilters
#define alDeleteFilters qalDeleteFilters
#define alFilteri qalFilteri
#define alFilterf qalFilterf
#define alGenAuxiliaryEffectSlots qalGenAuxiliaryEffectSlots
#define alDeleteAuxiliaryEffectSlots qalDeleteAuxiliaryEffectSlots
#define alAuxiliaryEffectSloti qalAuxiliaryEffectSloti
#define alAuxiliaryEffectSlotf qalAuxiliaryEffectSlotf

// Opens the library and fills QAL_FUNCTIONS; qfalse (and nothing loaded) if anything is missing.
qboolean QAL_Init( const char *libraryName );
// Fills QAL_EFX_FUNCTIONS from the current context; qfalse if EFX is not usable.
qboolean QAL_InitEFX( void );
void QAL_Shutdown( void );
