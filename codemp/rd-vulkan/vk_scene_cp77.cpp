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
vk_scene_cp77.cpp: the render scene's CP2077 side files (tools/levelport/cp2gltf.py and friends): maps/<map>.xfog
haze volumes, maps/<map>.signals traffic signals, maps/<map>.xrot rotating meshes (with their compute pass) and
maps/<map>.xscr screens. Moved from vk_scene.cpp.
*/
#include "vk_scene_local.h"

// the haze's local volumes, maps/<map>.xfog (cp2gltf.scene_fogs): "XFOG", version 1, count, pad; then per volume the
// 3x4 map from scene space to its [-1, 1] box and (density per metre, mode 0 a multiple of the haze's / 1 absolute,
// soft edge share, kind 0 box / 1 steam column). None: one zeroed record, so the set always has a buffer
typedef struct { char ident[4]; uint32_t version, count, pad; } xfogHeader_t;

// maps/<map>.signals (cp2gltf SceneSignals; docs/levelport-scene.md): "xsig 1 <count>", optional "sound <role> <path>"
// lines (the cgame's crossing sounds: skipped here, files with or without them read the same), then per slot "<slot>
// <crossing|car> <cycle> <offset> <x y z> <n> <G|Y|R> <seconds> ...". None: no signals (their lamps lit as built)
void Scene_LoadSignals( const char *scnName )
{
	char name[MAX_QPATH];
	char *buf = NULL;

	sc.numSignals = 0;
	COM_StripExtension( scnName, name, sizeof( name ) );
	Q_strcat( name, sizeof( name ), ".signals" );
	const int len = ri.FS_ReadFile( name, (void **)&buf );
	if ( len <= 0 || !buf )
		return;
	std::string text( buf, len );
	ri.FS_FreeFile( buf );
	const char *at = text.c_str();
	char kind[16], c[SCENE_SIGNAL_SEGS][4];
	int version = 0, count = 0, used = 0;
	if ( sscanf( at, "xsig %d %d", &version, &count ) != 2 || version != 1 ) {	// (count: the header's; the lines are read to the end)
		ri.Printf( PRINT_WARNING, "WARNING: %s: not a version 1 signal file, ignored\n", name );
		return;
	}
	for ( const char *line = strchr( at, '\n' ); line; line = strchr( line + 1, '\n' ) ) {
		int slot, n, k;
		float cycle, offset, x, y, z;
		if ( !Q_strncmp( line + 1, "sound ", 6 ) )
			continue;	// cg_signals.c's
		if ( sscanf( line + 1, "%d %15s %f %f %f %f %f %d%n", &slot, kind, &cycle, &offset, &x, &y, &z, &n, &used ) != 8
			|| slot < 1 || slot >= SCENE_MAX_SIGNALS || n < 1 || cycle <= 0.0f )
			continue;
		sceneSignal_t *S = &sc.signals[slot];
		Com_Memset( S, 0, sizeof( *S ) );
		S->crossing = !Q_stricmp( kind, "crossing" ) ? qtrue : qfalse;
		S->cycle = cycle;
		S->offset = offset;
		const char *seg = line + 1 + used;
		for ( k = 0; k < n && k < SCENE_SIGNAL_SEGS; k++ ) {
			float sec;
			if ( sscanf( seg, " %3s %f%n", c[k], &sec, &used ) != 2 )
				break;
			seg += used;
			S->colour[k] = c[k][0] == 'G' ? 0 : c[k][0] == 'Y' ? 1 : 2;
			S->seconds[k] = sec;
		}
		S->numSegs = k;
		sc.numSignals = MAX( sc.numSignals, slot + 1 );
	}
	ri.Printf( PRINT_ALL, "scene signals %s: %d\n", name, sc.numSignals ? sc.numSignals - 1 : 0 );
}

// the game's blink_01 curve (generic.curveset), a 1 s period: up over a quarter, held, down, off
static float Scene_Blink( float t )
{
	const float u = t - floorf( t );
	return u < 0.25f ? u * 4.0f : u < 0.5f ? 1.0f : u < 0.75f ? 1.0f - ( u - 0.5f ) * 4.0f : 0.0f;
}

// each signal's lamps at the eye view's game time: car lights one lamp of their group's colour; a crossing its walking
// figure on green, its hand blinking on yellow and steady on red; slot 0 (none) green
void Scene_SignalStates( float out[SCENE_MAX_SIGNALS][4] )
{
	Com_Memset( out, 0, sizeof( float ) * 4 * SCENE_MAX_SIGNALS );
	out[0][2] = 1.0f;
	const double now = sc.signalTime * 0.001 + r_sceneSignalShift->value;	// as cg_signals.c: a float of seconds steps
	for ( int i = 1; i < sc.numSignals; i++ ) {
		const sceneSignal_t *S = &sc.signals[i];
		if ( !r_sceneSignals->integer || !S->numSegs ) {
			out[i][0] = out[i][1] = out[i][2] = r_sceneSignals->integer ? 0.0f : 1.0f;
			if ( r_sceneSignals->integer )
				out[i][2] = 1.0f;
			continue;
		}
		float t = (float)fmod( r_sceneSignalAt->value >= 0.0f ? (double)r_sceneSignalAt->value : now + S->offset, S->cycle );
		if ( t < 0.0f )
			t += S->cycle;
		int k = 0;
		while ( k < S->numSegs - 1 && t >= S->seconds[k] ) {
			t -= S->seconds[k];
			k++;
		}
		const int colour = S->colour[k];
		if ( colour == 0 )
			out[i][2] = 1.0f;
		else if ( colour == 1 )
			out[i][S->crossing ? 0 : 1] = S->crossing ? Scene_Blink( t ) : 1.0f;
		else
			out[i][0] = 1.0f;
	}
}

qboolean Scene_LoadFogVolumes( const char *scnName )
{
	char name[MAX_QPATH];
	void *buf = NULL;
	std::vector<float> recs( 16, 0.0f );

	sc.numFogVolumes = 0;
	COM_StripExtension( scnName, name, sizeof( name ) );
	Q_strcat( name, sizeof( name ), ".xfog" );
	const int len = ri.FS_ReadFile( name, &buf );
	if ( len >= (int)sizeof( xfogHeader_t ) ) {
		const xfogHeader_t *h = (const xfogHeader_t *)buf;
		if ( !memcmp( h->ident, "XFOG", 4 ) && h->version == 1 && h->count <= 4096
			&& (uint64_t)len >= sizeof( xfogHeader_t ) + (uint64_t)h->count * 64u ) {
			sc.numFogVolumes = h->count;
			if ( h->count ) {
				recs.resize( h->count * 16u );
				Com_Memcpy( recs.data(), (const byte *)buf + sizeof( xfogHeader_t ), h->count * 64u );
			}
		} else {
			ri.Printf( PRINT_WARNING, "WARNING: %s: not a version 1 haze volume file, ignored\n", name );
		}
	}
	if ( buf )
		ri.FS_FreeFile( buf );
	{	// r_sceneFx: with the .xfx's particles the steam columns (kind 1, the converter's stand-ins) are left out
		char fxName[MAX_QPATH];
		COM_StripExtension( scnName, fxName, sizeof( fxName ) );
		Q_strcat( fxName, sizeof( fxName ), ".xfx" );
		if ( sc.numFogVolumes && r_sceneFx->integer && !r_sceneFxColumns->integer && ri.FS_ReadFile( fxName, NULL ) > 0 ) {
			uint32_t kept = 0;
			for ( uint32_t i = 0; i < sc.numFogVolumes; i++ ) {
				if ( recs[i * 16u + 15u] == 1.0f )
					continue;
				if ( kept != i )
					Com_Memcpy( &recs[kept * 16u], &recs[i * 16u], 64 );
				kept++;
			}
			if ( kept != sc.numFogVolumes )
				ri.Printf( PRINT_ALL, "scene haze volumes: %u steam columns left out for %s's particles (r_sceneFxColumns 0)\n", sc.numFogVolumes - kept, fxName );
			sc.numFogVolumes = kept;
			recs.resize( MAX( kept, 1u ) * 16u );
			if ( !kept )
				Com_Memset( recs.data(), 0, 64 );
		}
	}
	if ( sc.numFogVolumes )
		ri.Printf( PRINT_ALL, "scene haze volumes %s: %u\n", name, sc.numFogVolumes );
	// each volume's bounding sphere in scene space (scene_viewcull.comp): its box's centre p = M^-1 (0 - t) and the
	// farthest of its corners M^-1 (q - t), q in {-1, 1}^3; a map that cannot be inverted is kept everywhere
	std::vector<float> spheres( 4 * MAX( sc.numFogVolumes, 1u ), 0.0f );
	for ( uint32_t i = 0; i < sc.numFogVolumes; i++ ) {
		const float *r = &recs[i * 16];
		const float m[3][3] = { { r[0], r[1], r[2] }, { r[4], r[5], r[6] }, { r[8], r[9], r[10] } }, t[3] = { r[3], r[7], r[11] };
		const float det = m[0][0] * ( m[1][1] * m[2][2] - m[1][2] * m[2][1] ) - m[0][1] * ( m[1][0] * m[2][2] - m[1][2] * m[2][0] )
			+ m[0][2] * ( m[1][0] * m[2][1] - m[1][1] * m[2][0] );
		float *o = &spheres[i * 4];
		if ( fabsf( det ) < 1e-30f ) {
			o[3] = 1e30f;
			continue;
		}
		const float inv[3][3] = {
			{ ( m[1][1] * m[2][2] - m[1][2] * m[2][1] ) / det, ( m[0][2] * m[2][1] - m[0][1] * m[2][2] ) / det, ( m[0][1] * m[1][2] - m[0][2] * m[1][1] ) / det },
			{ ( m[1][2] * m[2][0] - m[1][0] * m[2][2] ) / det, ( m[0][0] * m[2][2] - m[0][2] * m[2][0] ) / det, ( m[0][2] * m[1][0] - m[0][0] * m[1][2] ) / det },
			{ ( m[1][0] * m[2][1] - m[1][1] * m[2][0] ) / det, ( m[0][1] * m[2][0] - m[0][0] * m[2][1] ) / det, ( m[0][0] * m[1][1] - m[0][1] * m[1][0] ) / det } };
		for ( int a = 0; a < 3; a++ )
			o[a] = -( inv[a][0] * t[0] + inv[a][1] * t[1] + inv[a][2] * t[2] );
		float r2 = 0.0f;
		for ( int k = 0; k < 8; k++ ) {
			const float q[3] = { ( k & 1 ) ? 1.0f : -1.0f, ( k & 2 ) ? 1.0f : -1.0f, ( k & 4 ) ? 1.0f : -1.0f };
			float d2 = 0.0f;
			for ( int a = 0; a < 3; a++ ) {
				const float d = inv[a][0] * q[0] + inv[a][1] * q[1] + inv[a][2] * q[2];
				d2 += d * d;
			}
			r2 = MAX( r2, d2 );
		}
		o[3] = sqrtf( r2 ) * 1.001f + 1.0f;
	}
	return ( Scene_StaticBuffer( &sc.fogVolumes, recs.data(), (VkDeviceSize)recs.size() * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
		"scene haze volumes" ) && Scene_StaticBuffer( &sc.volumeSpheres, spheres.data(), (VkDeviceSize)spheres.size() * 4,
		VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "scene haze volume spheres" ) ) ? qtrue : qfalse;
}

// maps/<name>.xrot (tools/levelport): CP2077's rotating meshes (worldRotatingMeshNode: fans, propellers, the ad rings).
// This header, then count records of 36 bytes: the instance's index, then f32 its axis (the mesh's own frame, unit), its
// signed angular speed (rad/s), its pivot (the mesh's own frame, before the instance's scale) and a start phase (rad).
// Each frame the instance's matrix is its placement times the turn about the pivot (Scene_RotateFrame), copied into the
// instance buffer before the culls: every pass sees it turned, and its bounds turn with it
typedef struct { char ident[4]; uint32_t version, count, pad; } xrotHeader_t;
typedef struct { uint32_t inst; float m[12], axis[3], speed, pivot[3], phase; } sceneRot_t;
static std::vector<sceneRot_t> sceneRots;

qboolean Scene_LoadRotations( const char *scnName, const xscnInstance_t *inst, uint32_t numInst )
{
	char name[MAX_QPATH];
	void *buf = NULL;
	float slowest = 0.0f, fastest = 0.0f;

	sceneRots.clear();
	COM_StripExtension( scnName, name, sizeof( name ) );
	Q_strcat( name, sizeof( name ), ".xrot" );
	const int len = ri.FS_ReadFile( name, &buf );
	if ( len < (int)sizeof( xrotHeader_t ) ) {
		if ( buf )
			ri.FS_FreeFile( buf );
		return qtrue;
	}
	const xrotHeader_t *h = (const xrotHeader_t *)buf;
	if ( memcmp( h->ident, "XROT", 4 ) || h->version != 1 || (uint64_t)len < sizeof( xrotHeader_t ) + (uint64_t)h->count * 36u ) {
		ri.Printf( PRINT_WARNING, "WARNING: %s: not a version 1 rotation file, ignored\n", name );
		ri.FS_FreeFile( buf );
		return qtrue;
	}
	for ( uint32_t r = 0; r < h->count; r++ ) {
		const byte *rec = (const byte *)buf + sizeof( xrotHeader_t ) + r * 36u;
		sceneRot_t q;
		float f[8];
		Com_Memcpy( &q.inst, rec, 4 );
		Com_Memcpy( f, rec + 4, sizeof( f ) );
		const float n = sqrtf( f[0] * f[0] + f[1] * f[1] + f[2] * f[2] );
		if ( q.inst >= numInst || !( n >= 1e-6f ) )	// (a NaN axis too)
			continue;
		Com_Memcpy( q.m, inst[q.inst].m, sizeof( q.m ) );
		for ( int k = 0; k < 3; k++ ) {
			q.axis[k] = f[k] / n;
			q.pivot[k] = f[4 + k];
		}
		q.speed = f[3];
		q.phase = f[7];
		const float period = fabsf( q.speed ) > 1e-6f ? 2.0f * (float)M_PI / fabsf( q.speed ) : 0.0f;
		if ( period > 0.0f ) {
			slowest = MAX( slowest, period );
			fastest = fastest > 0.0f ? MIN( fastest, period ) : period;
		}
		sceneRots.push_back( q );
	}
	const uint32_t count = h->count;	// h lies in buf
	ri.FS_FreeFile( buf );
	ri.Printf( PRINT_ALL, "scene rotations %s: %u of %u records, turns of %.2g to %.3g s\n", name, (uint32_t)sceneRots.size(), count,
		fastest, slowest );
	if ( sceneRots.empty() )
		return qtrue;
	{	// scene_rotate.comp's records: M's rows, pivot and speed, axis and the instance (its bits)
		std::vector<float> params( sceneRots.size() * 20 );
		for ( size_t k = 0; k < sceneRots.size(); k++ ) {
			const sceneRot_t *q = &sceneRots[k];
			float *o = &params[k * 20];
			Com_Memcpy( o, q->m, 12 * sizeof( float ) );
			VectorCopy( q->pivot, o + 12 );
			o[15] = q->speed;
			VectorCopy( q->axis, o + 16 );
			Com_Memcpy( o + 19, &q->inst, 4 );
		}
		if ( !Scene_StaticBuffer( &sc.rotParams, params.data(), (VkDeviceSize)params.size() * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "scene rotation records" ) )
			return qfalse;
	}
	for ( int f = 0; f < NUM_COMMAND_BUFFERS; f++ ) {
		if ( !Scene_CreateBuffer( &sc.rotPatch[f], (VkDeviceSize)sceneRots.size() * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
				VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, "scene rotations" ) )
			return qfalse;
		VK_CHECK( qvkMapMemory( vk.device, sc.rotPatch[f].mem, 0, VK_WHOLE_SIZE, 0, (void **)&sc.rotPtr[f] ) );
		sc.rotBased[f] = qfalse;
	}
	return qtrue;
}

// scene_rotate.comp's set layout, pipeline and sets (Scene_RotatePass, once)
static qboolean Scene_RotateCreate( void )
{
	static const VkDescriptorType types[3] = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER };
	static const VkShaderStageFlags stages[3] = { VK_SHADER_STAGE_COMPUTE_BIT, VK_SHADER_STAGE_COMPUTE_BIT, VK_SHADER_STAGE_COMPUTE_BIT };
	sc.rotLayout = Scene_SetLayout( types, stages, 3 );
	if ( !sc.rotLayout )
		return qfalse;
	VkPushConstantRange push = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 32 };
	VkPipelineLayoutCreateInfo pl;
	Com_Memset( &pl, 0, sizeof( pl ) );
	pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	pl.setLayoutCount = 1;
	pl.pSetLayouts = &sc.rotLayout;
	pl.pushConstantRangeCount = 1;
	pl.pPushConstantRanges = &push;
	if ( qvkCreatePipelineLayout( vk.device, &pl, NULL, &sc.rotPipeLayout ) != VK_SUCCESS )
		return qfalse;
	VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3 * NUM_COMMAND_BUFFERS };
	VkDescriptorPoolCreateInfo dp;
	Com_Memset( &dp, 0, sizeof( dp ) );
	dp.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	dp.maxSets = NUM_COMMAND_BUFFERS;
	dp.poolSizeCount = 1;
	dp.pPoolSizes = &ps;
	if ( qvkCreateDescriptorPool( vk.device, &dp, NULL, &sc.rotPool ) != VK_SUCCESS )
		return qfalse;
	for ( int f = 0; f < NUM_COMMAND_BUFFERS; f++ ) {
		VkDescriptorSetAllocateInfo da;
		Com_Memset( &da, 0, sizeof( da ) );
		da.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
		da.descriptorPool = sc.rotPool;
		da.descriptorSetCount = 1;
		da.pSetLayouts = &sc.rotLayout;
		if ( qvkAllocateDescriptorSets( vk.device, &da, &sc.rotSet[f] ) != VK_SUCCESS )
			return qfalse;
		const sceneBuffer_t *bufs[3] = { &sc.rotParams, &sc.rotPatch[f], &sc.instances };
		Scene_WriteSet( sc.rotSet[f], bufs, types, 3 );
	}
	VkShaderModule cs = Scene_Shader( scene_rotate_comp_spv, scene_rotate_comp_spv_size );
	if ( !cs )
		return qfalse;
	VkComputePipelineCreateInfo ci;
	Com_Memset( &ci, 0, sizeof( ci ) );
	ci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
	ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
	ci.stage.module = cs;
	ci.stage.pName = "main";
	ci.layout = sc.rotPipeLayout;
	const VkResult r = qvkCreateComputePipelines( vk.device, VK_NULL_HANDLE, 1, &ci, NULL, &sc.rotPipe );
	qvkDestroyShaderModule( vk.device, cs, NULL );
	return r == VK_SUCCESS ? qtrue : qfalse;
}

void Scene_RotateFree( void )
{
	if ( sc.rotPipe ) qvkDestroyPipeline( vk.device, sc.rotPipe, NULL );
	if ( sc.rotPipeLayout ) qvkDestroyPipelineLayout( vk.device, sc.rotPipeLayout, NULL );
	if ( sc.rotPool ) qvkDestroyDescriptorPool( vk.device, sc.rotPool, NULL );
	if ( sc.rotLayout ) qvkDestroyDescriptorSetLayout( vk.device, sc.rotLayout, NULL );
	sc.rotPipe = VK_NULL_HANDLE;
	sc.rotPipeLayout = VK_NULL_HANDLE;
	sc.rotPool = VK_NULL_HANDLE;
	sc.rotLayout = VK_NULL_HANDLE;
	Scene_DestroyBuffer( &sc.rotParams );
	sceneRots.clear();
}

// the pass, made on the first frame with rotating meshes; if any part fails, what was made is freed and the meshes stay
// as placed (not tried again every frame)
static qboolean Scene_RotatePass( void )
{
	if ( sc.rotPipe )
		return qtrue;
	if ( Scene_RotateCreate() )
		return qtrue;
	ri.Printf( PRINT_WARNING, "WARNING: scene rotations: their compute pass could not be made; the meshes stay as placed\n" );
	Scene_RotateFree();
	sceneRots.clear();
	return qfalse;
}

// each rotating instance's matrix now: its placement M times the turn about its pivot p (axis a, angle t * speed +
// phase): M [R | p - R p], turned in the instance buffer by scene_rotate.comp. This slot's phases are each instance's
// angle at the slot's time base, in double precision (fmod( t0 * speed, 2 pi ) + phase), written when the base is more
// than 20 s old or r_sceneRotate changed; the pass adds the seconds since. The slot's last frame is done: its phases are free
void Scene_RotateFrame( VkCommandBuffer cb, int f )
{
	if ( sceneRots.empty() || !sc.rotPtr[f] || !Scene_RotatePass() )
		return;
	const double t = (double)(uint32_t)sc.signalTime * 0.001;
	const int turn = r_sceneRotate->integer ? 1 : 0;
	if ( !sc.rotBased[f] || turn != sc.rotTurn[f] || t < sc.rotT0[f] || t - sc.rotT0[f] > 20.0 ) {
		for ( size_t k = 0; k < sceneRots.size(); k++ ) {
			const sceneRot_t *q = &sceneRots[k];
			sc.rotPtr[f][k] = (float)( ( turn ? fmod( t * q->speed, 2.0 * M_PI ) : 0.0 ) + q->phase );
		}
		sc.rotT0[f] = t;
		sc.rotTurn[f] = turn;
		sc.rotBased[f] = qtrue;
	}
	struct { uint32_t p[4]; float t[4]; } push = { { (uint32_t)sceneRots.size(), 0, 0, 0 }, { turn ? (float)( t - sc.rotT0[f] ) : 0.0f, 0, 0, 0 } };
	VkMemoryBarrier mb;
	Com_Memset( &mb, 0, sizeof( mb ) );
	mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
	mb.srcAccessMask = 0;	// every earlier command's reads of the instances (the other slot's frame) before the writes
	mb.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
	qvkCmdPipelineBarrier( cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
	qvkCmdBindPipeline( cb, VK_PIPELINE_BIND_POINT_COMPUTE, sc.rotPipe );
	qvkCmdBindDescriptorSets( cb, VK_PIPELINE_BIND_POINT_COMPUTE, sc.rotPipeLayout, 0, 1, &sc.rotSet[f], 0, NULL );
	qvkCmdPushConstants( cb, sc.rotPipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof( push ), &push );
	qvkCmdDispatch( cb, ( (uint32_t)sceneRots.size() + 63 ) / 64, 1, 1 );
	mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
	mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
	qvkCmdPipelineBarrier( cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
		0, 1, &mb, 0, NULL, 0, NULL );
}

// maps/<name>.xdrf (tools/levelport rt_waterfall.py): floating things that drift on the water (the waterfall garden's
// toro nagashi). Text: "xdrf 1", then one line a drifting instance: "x y z wander period bob spin phase" (its placement's
// origin, matched within 2 units; how far it wanders, units; the slow loop's period, s; its bob, units; its slow turn,
// rad/s; a phase, rad). Each frame its matrix is its placement turned about its own origin (yaw, a small rock) and moved
// along a closed wander (two sines an axis at unrelated rates: it never leaves its pool), on the game's clock, so the
// raster's instance buffer (Scene_DriftFrame), the trace's TLAS (vk_rt.cpp, a dynamic instance) and the lights on it
// (tr_scene.cpp r_rtTestCandles) all see the same place. Its bounds take the wander (Scene_DriftReach)
// Optional "swim x y z rx signedRy period phase part jx jy jz" lines use the same
// instance stream. Each part is placed at its joint in a +X rest pose. Signed
// Ry selects circulation, joint is relative to the route centre in world units.
enum { DRIFT_FLOAT, SWIM_BODY, SWIM_TAIL, SWIM_LEFT, SWIM_RIGHT, DRIFT_PAD, DRIFT_LEAF };
// Optional courses are periodic, uniformly sampled in seconds. One course
// drives every joint of a fish. Each following ride binds a placement.
// A key holds offset xyz, yaw, then roll and pitch (bank and effort for koi).
struct driftKey_t { float a[6]; };
struct driftCourse_t {
	float period, reach;
	std::vector<driftKey_t> keys;
};
static std::vector<driftCourse_t> driftCourses;
static float driftGrid[4];

static bool Scene_ReadCourse( const char *s )
{
	char *end;
	driftCourse_t c = {};
	c.period = strtof( s, &end );
	if ( !( c.period >= 1 && c.period <= 600 ) )
		return false;
	const long count = strtol( end, &end, 10 );
	if ( count < 4 || count > 4096 )
		return false;
	for ( long i = 0; i < count; ++i ) {
		driftKey_t k;
		for ( int j = 0; j < 6; ++j ) {
			while ( *end == ' ' || *end == '\t' )
				++end;
			s = end;
			if ( !*s || *s == '\n' || *s == '\r' )
				return false;
			k.a[j] = strtof( s, &end );
			if ( s == end || !( fabsf( k.a[j] ) <= ( j < 3 ? 512.f : 16.f ) ) )
				return false;
		}
		const float r = VectorLength( k.a );
		c.reach = MAX( c.reach, r );
		c.keys.push_back( k );
	}
	while ( *end == ' ' || *end == '\t' )
		++end;
	if ( *end )
		return false;
	driftCourses.push_back( std::move( c ) );
	return true;
}

typedef struct {
	uint32_t inst, mesh;
	float m[12], wander, period, bob, spin, phase;
	int part;
	float ry, joint[3];
	int course;	// one-based, zero retains the original analytic motion
} sceneDrift_t;
static std::vector<sceneDrift_t> sceneDrifts;
static std::vector<float> sceneDriftReach;	// per instance (empty: none drift)

void Scene_DriftFree( void )
{
	sceneDrifts.clear();
	driftCourses.clear();
	Com_Memset( driftGrid, 0, sizeof( driftGrid ) );
	sceneDriftReach.clear();
}

qboolean Scene_LoadDrifts( const char *scnName, const xscnInstance_t *inst, uint32_t numInst )
{
	char name[MAX_QPATH];
	char *buf = NULL;

	Scene_DriftFree();
	COM_StripExtension( scnName, name, sizeof( name ) );
	Q_strcat( name, sizeof( name ), ".xdrf" );
	const int len = ri.FS_ReadFile( name, (void **)&buf );
	if ( len <= 0 || !buf ) {
		if ( buf )
			ri.FS_FreeFile( buf );
		return qfalse;
	}
	std::string text( buf, (size_t)len );
	ri.FS_FreeFile( buf );
	// one record a line, each line parsed alone: the header exactly "xdrf 1", then records (blank lines and # comments
	// skipped). A float is eight finite numbers; "pond x y width z" places the wake grid; "course period count keys..."
	// starts a course its following "ride" lines follow; "swim" places a fish part on an analytic loop. A malformed line,
	// or a second record for an instance, is ignored and counted
	const char *s = text.c_str();
	const char *eol = strchr( s, '\n' );
	size_t n = eol ? (size_t)( eol - s ) : strlen( s );
	while ( n && ( s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t' ) )
		n--;
	if ( n != 6 || strncmp( s, "xdrf 1", 6 ) ) {
		ri.Printf( PRINT_WARNING, "WARNING: %s: not a version 1 drift file, ignored\n", name );
		return qfalse;
	}
	s = eol;
	uint32_t lines = 0, bad = 0, repeats = 0;
	std::vector<char> taken( numInst, 0 );
	std::string line;
	int course = 0;	// one-based index of the course the following rides follow (0: none, or it was malformed)
	while ( s && *s ) {
		s++;
		eol = strchr( s, '\n' );
		line.assign( s, eol ? (size_t)( eol - s ) : strlen( s ) );
		s = eol;
		while ( !line.empty() && ( line.back() == '\r' || line.back() == ' ' || line.back() == '\t' ) )
			line.pop_back();
		const char *c = line.c_str();
		while ( *c == ' ' || *c == '\t' )
			c++;
		if ( !*c || *c == '#' )
			continue;
		float v[8];
		int used = 0;
		sceneDrift_t d = {};
		if ( !strncmp( c, "pond ", 5 ) ) {
			float x, y, width, z;
			if ( sscanf( c + 5, "%f %f %f %f%n", &x, &y, &width, &z, &used ) == 4 && !c[5 + used] && width >= 1 && width <= 8192 &&
				fabsf( x ) < 1e6f && fabsf( y ) < 1e6f && fabsf( z ) < 1e6f ) {
				driftGrid[0] = x; driftGrid[1] = y; driftGrid[2] = 1 / width; driftGrid[3] = z;
			} else
				bad++;
			continue;
		}
		if ( !strncmp( c, "course ", 7 ) ) {
			course = Scene_ReadCourse( c + 7 ) ? (int)driftCourses.size() : 0;
			if ( !course )
				bad++;
			continue;
		}
		const bool ride = !strncmp( c, "ride ", 5 ), swim = !strncmp( c, "swim ", 5 );
		if ( ride ) {
			if ( !course || sscanf( c + 5, "%f %f %f %d %f %f %f %f%n", &v[0], &v[1], &v[2], &d.part,
					&d.joint[0], &d.joint[1], &d.joint[2], &d.phase, &used ) != 8 || c[5 + used] || d.part < DRIFT_FLOAT || d.part > DRIFT_LEAF ||
					!( DotProduct( d.joint, d.joint ) <= 4096 && fabsf( d.phase ) <= 100 ) ) {
				bad++;
				continue;
			}
			d.course = course;
			const driftCourse_t &dc = driftCourses[course - 1];
			d.period = dc.period;
			d.wander = dc.reach;
		} else if ( swim ) {
			if ( sscanf( c + 5, "%f %f %f %f %f %f %f %d %f %f %f%n", &v[0], &v[1], &v[2], &d.wander, &d.ry,
					&d.period, &d.phase, &d.part, &d.joint[0], &d.joint[1], &d.joint[2], &used ) != 11 || c[5 + used] ||
					d.part < SWIM_BODY || d.part > SWIM_RIGHT || !( d.period >= 1 && d.period <= 600 ) ||
					!( d.wander >= 1 && d.wander <= 512 && fabsf( d.ry ) >= 1 && fabsf( d.ry ) <= 512 ) ||
					!( DotProduct( d.joint, d.joint ) <= 4096 && fabsf( d.phase ) <= 100 ) ) {
				bad++;
				continue;
			}
		} else {
			if ( sscanf( c, "%f %f %f %f %f %f %f %f%n", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &used ) != 8 || c[used] ) {
				bad++;
				continue;
			}
			qboolean finite = qtrue;
			for ( int k = 3; k < 8; k++ )
				if ( !isfinite( v[k] ) )
					finite = qfalse;
			if ( !finite ) {
				bad++;
				continue;
			}
			d.wander = Com_Clamp( 0.0f, 512.0f, v[3] );
			d.period = MAX( v[4], 1.0f );
			d.bob = Com_Clamp( 0.0f, 8.0f, v[5] );
			d.spin = v[6];
			d.phase = v[7];
		}
		if ( !isfinite( v[0] ) || !isfinite( v[1] ) || !isfinite( v[2] ) ) {
			bad++;
			continue;
		}
		lines++;
		// a swimming or riding part sits exactly on its instance (fish parts are close together); a float within 2 units
		const float tolerance = ( ride || swim ) ? 0.04f : 2.0f;
		for ( uint32_t i = 0; i < numInst; i++ ) {
			const float *m = inst[i].m;
			if ( fabsf( m[3] - v[0] ) < tolerance && fabsf( m[7] - v[1] ) < tolerance && fabsf( m[11] - v[2] ) < tolerance ) {
				if ( taken[i] ) {	// (one drift an instance: a repeat would move it twice a frame)
					repeats++;
					break;
				}
				taken[i] = 1;
				d.inst = i;
				d.mesh = inst[i].mesh;
				Com_Memcpy( d.m, m, sizeof( d.m ) );
				sceneDrifts.push_back( d );
				break;
			}
		}
	}
	if ( bad || repeats )
		ri.Printf( PRINT_WARNING, "WARNING: %s: %u malformed lines and %u repeated instances ignored\n", name, bad, repeats );
	if ( !sceneDrifts.empty() ) {
		sceneDriftReach.assign( numInst, 0.0f );
		for ( const sceneDrift_t &d : sceneDrifts )
			sceneDriftReach[d.inst] = d.course || d.part ? MAX( d.wander, fabsf( d.ry ) ) + 2 * VectorLength( d.joint ) + 24 :
				d.wander * 1.42f + d.bob + 2.0f;
	}
	ri.Printf( PRINT_ALL, "scene drifts %s: %u of %u records matched an instance\n", name, (uint32_t)sceneDrifts.size(), lines );
	return sceneDrifts.empty() ? qfalse : qtrue;
}

float Scene_DriftReach( uint32_t i )
{
	return i < sceneDriftReach.size() ? sceneDriftReach[i] : 0.0f;
}

qboolean R_SceneDrifting( uint32_t i )
{
	return ( i < sceneDriftReach.size() && sceneDriftReach[i] > 0.0f ) ? qtrue : qfalse;
}

int R_SceneDriftCount( void )
{
	return (int)sceneDrifts.size();
}

// Linear interpolation keeps positions within the baked bounds, including
// across the seam. Choose the short arc when yaw wraps at +/- pi.
static driftKey_t Scene_CourseKey( const sceneDrift_t &d, double t )
{
	const auto &keys = driftCourses[d.course-1].keys;
	const double u = ( t / d.period - floor( t / d.period ) ) * keys.size();
	const size_t i = (size_t)u;
	const float f = (float)( u - i );
	const float *a = keys[i % keys.size()].a, *b = keys[(i+1) % keys.size()].a;
	driftKey_t k;
	for ( int j = 0; j < 6; ++j ) {
		float delta = b[j] - a[j];
		if ( j == 3 && fabsf( delta ) > M_PI )
			delta += (float)( delta > 0 ? -2*M_PI : 2*M_PI );
		k.a[j] = a[j] + f*delta;
	}
	return k;
}

// Evaluate in absolute game time so the primary view, mirror and TLAS agree.
// A speed pulse changes the rate of progress but never reverses the tangent.
static void Scene_SwimMotion( const sceneDrift_t &d, double t, float R[9], vec3_t off )
{
	const double u = 2.0 * M_PI * t / d.period + d.phase;
	const double a = u + 0.12 * sin( 2*u + d.phase ) + 0.06 * sin( 3*u );
	const float ca = (float)cos( a ), sa = (float)sin( a );
	const float beat = (float)fmod( ( 5.6 + 0.85 * cos( d.phase ) ) * t + 0.43*sin( 4*u ) + d.phase, 2*M_PI );
	const driftKey_t k = d.course ? Scene_CourseKey( d, t ) : driftKey_t{};
	const float effort = d.course ? k.a[5] : 0.63f + 0.37f * (float)cos( 2*u + d.phase );
	const float yaw = ( d.course ? k.a[3] : atan2f( d.ry * ca, -d.wander * sa ) ) + 0.062f * effort * sinf( beat );
	const float bank = ( d.course ? k.a[4] : 0.f ) + 0.065f * sinf( beat - 0.6f );
	const float cy = cosf( yaw ), sy = sinf( yaw ), cb = cosf( bank ), sb = sinf( bank );
	const float body[9] = { cy, -sy*cb, sy*sb, sy, cy*cb, -cy*sb, 0, sb, cb };
	off[0] = d.course ? k.a[0] : d.wander * ca;
	off[1] = d.course ? k.a[1] : d.ry * sa;
	off[2] = d.course ? k.a[2] : 1.25f * (float)sin( 2*a + d.phase );
	// Carry each joint with the torso, then hinge the fin about that joint.
	float turn = 0, flap = 0;
	if ( d.part == SWIM_TAIL )
		turn = 0.56f * effort * sinf( beat - 1.2f ) - 0.09f * ( d.ry < 0 ? -1 : 1 );
	else if ( d.part == SWIM_LEFT || d.part == SWIM_RIGHT ) {
		const float side = d.part == SWIM_LEFT ? 1.0f : -1.0f;
		flap = side * 0.33f * sinf( beat + side*0.32f );
		turn = side * 0.15f * cosf( beat );
	}
	const float c = cosf( turn ), s = sinf( turn ), cf = cosf( flap ), sf = sinf( flap );
	for ( int r = 0; r < 3; r++ ) {
		const float *b = body + r*3;
		off[r] += DotProduct( b, d.joint ) - d.joint[r];
		const float lateral = -s*b[0] + c*b[1];
		R[3*r] = c*b[0] + s*b[1];
		R[3*r+1] = cf*lateral + sf*b[2];
		R[3*r+2] = -sf*lateral + cf*b[2];
	}
}

// drift k's matrix at the game's time (ms): its placement turned by R about its origin and moved by its wander
static void Scene_DriftMotion( const sceneDrift_t &d, int timeMs, float R[9], vec3_t off )
{
	const double t = (double)(uint32_t)timeMs * 0.001;
	if ( d.part >= SWIM_BODY && d.part <= SWIM_RIGHT ) {
		Scene_SwimMotion( d, t, R, off );
		return;
	}
	const double w = 2.0 * M_PI / d.period, p = d.phase;
	// a closed wander: two sines an axis at rates 1 and 2.3 (x), 0.8 and 1.9 (y) of the loop's
	off[0] = d.wander * (float)( 0.72 * sin( w * t + p ) + 0.28 * sin( 2.3 * w * t + 1.7 * p + 0.4 ) );
	off[1] = d.wander * (float)( 0.72 * sin( 0.8 * w * t + 2.1 * p + 1.3 ) + 0.28 * sin( 1.9 * w * t + 0.6 * p ) );
	off[2] = d.bob * (float)sin( 2.0 * M_PI * t / 2.7 + 3.0 * p );
	float yaw = (float)fmod( d.spin * t + 0.35 * sin( 0.5 * w * t + p ), 2.0 * M_PI );
	// a little rock on the ripples (about 2 degrees), its own rates
	float rx = 0.035f * (float)sin( 2.0 * M_PI * t / 3.1 + p ), ry = 0.03f * (float)sin( 2.0 * M_PI * t / 3.7 + 2.0 * p );
	if ( d.course ) {
		const driftKey_t k = Scene_CourseKey( d, t );
		VectorCopy( k.a, off );
		yaw = k.a[3]; rx = k.a[4]; ry = k.a[5];
	}
	const float cy = cosf( yaw ), sy = sinf( yaw ), cx = cosf( rx ), sx = sinf( rx ), cr = cosf( ry ), sr = sinf( ry );
	// R = Rz(yaw) Ry(ry) Rx(rx)
	R[0] = cy * cr;	R[1] = cy * sr * sx - sy * cx;	R[2] = cy * sr * cx + sy * sx;
	R[3] = sy * cr;	R[4] = sy * sr * sx + cy * cx;	R[5] = sy * sr * cx - cy * sx;
	R[6] = -sr;		R[7] = cr * sx;					R[8] = cr * cx;
}

qboolean R_SceneDriftAt( int k, int timeMs, uint32_t *inst, uint32_t *mesh, float out[12] )
{
	if ( k < 0 || k >= (int)sceneDrifts.size() )
		return qfalse;
	const sceneDrift_t &d = sceneDrifts[k];
	float R[9];
	vec3_t off;
	Scene_DriftMotion( d, timeMs, R, off );
	for ( int r = 0; r < 3; r++ ) {	// [R A | o + off]
		for ( int c = 0; c < 3; c++ )
			out[r * 4 + c] = R[r * 3] * d.m[c] + R[r * 3 + 1] * d.m[4 + c] + R[r * 3 + 2] * d.m[8 + c];
		out[r * 4 + 3] = d.m[r * 4 + 3] + off[r];
	}
	if ( inst )
		*inst = d.inst;
	if ( mesh )
		*mesh = d.mesh;
	return qtrue;
}

// a point carried by whatever drifts under it: the nearest drift whose placement lies within `near` units across (its
// origin's x and y), R (p - o) + o + off; qfalse (out = p): none
qboolean R_SceneDriftPoint( const vec3_t p, float nearDist, int timeMs, vec3_t out )
{
	int best = -1;
	float bestD = nearDist * nearDist;
	for ( int k = 0; k < (int)sceneDrifts.size(); k++ ) {
		if ( sceneDrifts[k].part )
			continue;	// only lanterns carry floating lights
		const float *m = sceneDrifts[k].m;
		const float dx = p[0] - m[3], dy = p[1] - m[7], d2 = dx * dx + dy * dy;
		if ( d2 < bestD ) {
			bestD = d2;
			best = k;
		}
	}
	VectorCopy( p, out );
	if ( best < 0 )
		return qfalse;
	const sceneDrift_t &d = sceneDrifts[best];
	float R[9];
	vec3_t off, q;
	Scene_DriftMotion( d, timeMs, R, off );
	const vec3_t o = { d.m[3], d.m[7], d.m[11] };
	VectorSubtract( p, o, q );
	for ( int r = 0; r < 3; r++ )
		out[r] = R[r * 3] * q[0] + R[r * 3 + 1] * q[1] + R[r * 3 + 2] * q[2] + o[r] + off[r];
	return qtrue;
}

// Restrict each wave packet to the tiles it touches. Use the actual sampled
// trajectory for velocity, including on replay seeks and across loop seams.
void Scene_WakeFrame( sceneFrame_t *fr, int timeMs )
{
	if ( !driftGrid[2] )
		return;
	Com_Memcpy( fr->wakeGrid, driftGrid, sizeof( driftGrid ) );
	const double t = (double)(uint32_t)timeMs * .001;
	int id = 0;
	for ( const sceneDrift_t &d : sceneDrifts ) {
		if ( !d.course || ( d.part != DRIFT_FLOAT && d.part != DRIFT_LEAF && d.part != SWIM_BODY ) )
			continue;
		if ( id >= 128 )
			break;
		const driftKey_t k = Scene_CourseKey( d, t ), prev = Scene_CourseKey( d, t - .12 );
		const bool fish = d.part == SWIM_BODY, leaf = d.part == DRIFT_LEAF;
		float *p = fr->wakeSource[id][0], *shape = fr->wakeSource[id][1];
		p[0] = d.m[3] + k.a[0]; p[1] = d.m[7] + k.a[1];
		p[2] = ( k.a[0] - prev.a[0] ) / .12f; p[3] = ( k.a[1] - prev.a[1] ) / .12f;
		const float speed = sqrtf( p[2]*p[2] + p[3]*p[3] );
		const float depth = driftGrid[3] - d.m[11] - k.a[2];
		const float radius = fish ? 32.f : leaf ? 12.f : 35.f;
		shape[0] = radius;
		shape[1] = fish ? .066f * Com_Clamp( 0, 1, ( 17.f-depth ) / 9.f ) :
			leaf ? .015f * MIN( 1.f, speed / 6.f ) : .050f + .027f * MIN( 1.f, speed / 12.f );
		shape[2] = d.phase;
		shape[3] = fish ? 3.f : leaf ? 2.f : 8.f;
		if ( shape[1] < .001f )
			continue;
		int lo[2], hi[2];
		for ( int j = 0; j < 2; ++j ) {
			const float u = ( p[j] - driftGrid[j] ) * driftGrid[2], r = radius * driftGrid[2];
			lo[j] = (int)Com_Clamp( 0.f, 12.f, u - r );
			hi[j] = (int)Com_Clamp( -1.f, 11.f, floorf( u + r ) );
		}
		for ( int y = lo[1]; y <= hi[1]; ++y )
			for ( int x = lo[0]; x <= hi[0]; ++x )
				fr->wakeMask[y*12+x][id/32] |= 1u << ( id%32 );
		++id;
	}
}

// the drifting instances' matrices now, written into the instance buffer before the culls (outside a render pass)
void Scene_DriftFrame( VkCommandBuffer cb )
{
	if ( sceneDrifts.empty() || !sc.instances.buf || !sc.cmdUpdateBuffer )
		return;
	VkMemoryBarrier mb;
	Com_Memset( &mb, 0, sizeof( mb ) );
	mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
	mb.srcAccessMask = 0;	// every earlier command's reads of the instances before the writes
	mb.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	qvkCmdPipelineBarrier( cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
	for ( int k = 0; k < (int)sceneDrifts.size(); k++ ) {
		float m[12];
		uint32_t i;
		R_SceneDriftAt( k, sc.signalTime, &i, NULL, m );
		sc.cmdUpdateBuffer( cb, sc.instances.buf, (VkDeviceSize)i * 64u, sizeof( m ), m );
	}
	mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
	qvkCmdPipelineBarrier( cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
		0, 1, &mb, 0, NULL, 0, NULL );
}

// maps/<name>.xscr (tools/levelport, scene_map_files): this header, then count records of 68 bytes, one per screen
// material (an ad, a UI, a television, a parallax screen, a hologram): its index in the scene's materials, then 16 f32 as
// CP2077's material says them: template (1 television_ad, 2 metal_base_ui, 3 parallaxscreen, 4 its transparent kinds,
// 5 hologram), its flipbook's tiles across and down and frames per second; its pixel grid's rows, darkness, lines (0) or
// dots (1) and fade distance (m); its layers' separation (UV) and the second to fourth layers' strengths; its blink
// speed, hue cycle speed, broken share and additive share. Each record goes to the end of the detail buffer and its
// offset (floats) into the material's emissive.w, which scene.frag reads for a screen (info.w 1)
typedef struct { char ident[4]; uint32_t version, count, pad; } xscrHeader_t;

void Scene_LoadScreens( const char *scnName, std::vector<float> &params )
{
	char name[MAX_QPATH];
	void *buf = NULL;
	uint32_t kept = 0, flipbooks = 0, templates[6] = { 0 };

	COM_StripExtension( scnName, name, sizeof( name ) );
	Q_strcat( name, sizeof( name ), ".xscr" );
	const int len = ri.FS_ReadFile( name, &buf );
	if ( len < (int)sizeof( xscrHeader_t ) ) {
		if ( buf )
			ri.FS_FreeFile( buf );
		return;
	}
	const xscrHeader_t *h = (const xscrHeader_t *)buf;
	if ( memcmp( h->ident, "XSCR", 4 ) || h->version != 1 || (uint64_t)len < sizeof( xscrHeader_t ) + (uint64_t)h->count * 68u ) {
		ri.Printf( PRINT_WARNING, "WARNING: %s: not a version 1 screen file, ignored\n", name );
		ri.FS_FreeFile( buf );
		return;
	}
	for ( uint32_t r = 0; r < h->count; r++ ) {
		const byte *rec = (const byte *)buf + sizeof( xscrHeader_t ) + r * 68u;
		uint32_t i;
		float f[16];
		Com_Memcpy( &i, rec, 4 );
		Com_Memcpy( f, rec + 4, sizeof( f ) );
		if ( i >= sc.numMaterials || Q_isnan( f[0] ) )	// (its template indexes the counts)
			continue;
		sceneMaterial_t *m = &sc.materials[i];
		// a hologram's dots (template 5, dots on, a grid): a masked glow keeps its glow under info.w 64 (scene.frag)
		const qboolean holoDots = ( m->window == 4u && (int)( f[0] + 0.5f ) == 5 && f[6] > 0.5f && f[4] > 0.0f ) ? qtrue : qfalse;
		if ( ( m->kind != SCENE_KIND_EMISSIVE && m->kind != SCENE_KIND_BLEND ) || ( m->window != 0u && m->window != 1u && !holoDots ) )
			continue;	// a window, a masked glow or a signal's lamp: info.w is theirs
		if ( params.size() % 4u )
			params.resize( ( params.size() + 3u ) & ~(size_t)3u, 0.0f );
		m->window = holoDots ? 64u : 1u;
		if ( holoDots )
			sc.numHoloDots++;
		m->emissive[3] = (float)params.size();	// its record (scene.frag's screenParam); exact below 2^24 floats
		params.insert( params.end(), f, f + 16 );
		templates[(uint32_t)Com_Clamp( 0.0f, 5.0f, f[0] )]++;
		if ( MAX( floorf( f[1] + 0.5f ), 1.0f ) * MAX( floorf( f[2] + 0.5f ), 1.0f ) > 1.0f )
			flipbooks++;
		kept++;
	}
	const uint32_t count = h->count;	// h lies in buf
	ri.FS_FreeFile( buf );
	ri.Printf( PRINT_ALL, "scene screens %s: %u of %u records (television %u, ui %u, parallax %u, transparent %u, hologram %u), "
		"%u flipbooks\n", name, kept, count, templates[1], templates[2], templates[3], templates[4], templates[5], flipbooks );
}
