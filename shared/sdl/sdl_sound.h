/*
===========================================================================
Copyright (C) 2013 - 2018, OpenJK contributors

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
#pragma once

#include "qcommon/q_shared.h"

// initializes cycling through a DMA buffer and returns information on it
qboolean SNDDMA_Init(int sampleFrequencyInKHz);

// gets the current DMA position
int		SNDDMA_GetDMAPos(void);

// xenjk (MOV-575): samples (interleaved) the device has consumed since SNDDMA_Init, counted by the callback
long long	SNDDMA_GetDMATotal(void);

// xenjk (MOV-600): the mixer reports how far it has painted (same count as SNDDMA_GetDMATotal); the callback counts
// the copies that reached past it, which play stale ring contents
void		SNDDMA_SetPaintedTotal(long long paintedTotal);
int			SNDDMA_GetUnderruns(void);

// shutdown the DMA xfer.
void	SNDDMA_Shutdown(void);

void	SNDDMA_BeginPainting (void);

void	SNDDMA_Submit(void);
