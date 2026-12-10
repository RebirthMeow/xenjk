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

/*
vk_scene_tvt.cpp: r_sceneTerrainVt, the Witcher 3 terrain's material as a virtual texture. The terrain shader (scene.frag's
w3TerrainMaterial) reads 4 to 48 texels a pixel; its result depends on the ground alone, not on the eye. So it is baked
from above into pages of a texture over the map, and the lit pass reads one page a pixel (scene.frag tvtLookup), the
full shader standing in where no page is baked yet or the footprint is finer than the finest level.

The texture: level l has a texel of r_sceneTerrainVtTexel x 2^l metres, in pages of 112 x 112 texels (each baked with 8
texels of its neighbours around it, the filter's reach, and one mip); the levels down to one page over the map. The
page table (draw set binding 38) holds an entry per page, 0 or the pool page that holds it. Of the pixels' wants (1 in 16
2 x 2 blocks a frame set a bit per page, binding 39) the frame's are copied out in the next frame's commands and read
when that slot comes round; the pages wanted and not baked are baked, the coarsest first, r_sceneTerrainVtBakes a frame,
into free pool pages or the ones wanted longest ago (never one wanted in the last SCENE_TVT_KEEP frames).

A bake: the page's world square seen from above (orthographic, the pool page's 128 x 128 texels), the terrain chunks over
it drawn with scene.vert and scene.frag's TVT_BAKE variants (each texel the material at its point, its gradients the
texel's), at the chunk's LOD whose cells are no coarser than two texels. Then the page's mip by a blit.
*/
#include "vk_scene_local.h"
#include <algorithm>
#include <vector>

#define SCENE_TVT_PAGE		128		// a pool page's texels a side
#define SCENE_TVT_BORDER	8		// of them, its neighbours' around it
#define SCENE_TVT_USE		( SCENE_TVT_PAGE - 2 * SCENE_TVT_BORDER )
#define SCENE_TVT_LEVELS	16
#define SCENE_TVT_KEEP		32		// frames a wanted page is kept for at the least (the feedback visits a block once in 16)
#define SCENE_TVT_HEADER	( 2 * 16 + SCENE_TVT_LEVELS * 16 )	// bytes before the entries (scene.frag's TerrainVt)

typedef struct {
	uint32_t	inst, material, numLods;
	uint32_t	firstIndex[8], numIndices[8];
	int32_t		vertexOffset[8];
	float		cell[8];			// metres
	float		box[4];				// units: x0, y0, x1, y1
} tvtChunk_t;

static struct {
	std::vector<tvtChunk_t>	chunks;
	float		origin[2], texel, extent;	// metres
	int			levels;
	uint32_t	n[SCENE_TVT_LEVELS], ofs[SCENE_TVT_LEVELS], entries;
	qboolean	created, cleared;
	int			poolSide;			// pages a side
	sceneBuffer_t	table, want, read[NUM_COMMAND_BUFFERS];
	uint32_t	*readPtr[NUM_COMMAND_BUFFERS];
	qboolean	readValid[NUM_COMMAND_BUFFERS];
	VkImage		image[2];
	VkDeviceMemory	mem[2];
	VkImageView	view[2], target[2];
	VkSampler	sampler;
	VkRenderPass	pass;
	VkFramebuffer	fb;
	VkPipeline	pipe;
	qboolean	pipeTried;
	// residency
	std::vector<uint32_t>	pageOf;		// per pool page its entry, or ~0u
	std::vector<uint32_t>	lastWant;	// per pool page the frame it was last wanted
	std::vector<uint32_t>	physOf;		// per entry its pool page + 1, or 0
	std::vector<uint32_t>	freeList;
	uint32_t	frame;
	int			wasOn;
	// counters (r_sceneTerrainVtStats)
	uint32_t	statWanted, statBaked, statEvicted, statMissing;
	double		statAt;
	PFN_vkCmdUpdateBuffer	update;
	PFN_vkCmdFillBuffer		fill;
	// r_sceneTerrainVb: the far terrain's 2 x 2 blocks recorded by the lit pass, lit once each by the resolve
	sceneBuffer_t	vb;
	uint32_t	vbW, vbH, vbBlocks;	// blocks a side, all (the coverage words; 8 a block after them)
	int			vbScreen[2];		// the screen they were made for
	VkPipeline	vbPipe;
	qboolean	vbTried, vbNow;
} tvt;

static cvar_t *r_sceneTerrainVt;
static cvar_t *r_sceneTerrainVtTexel;
static cvar_t *r_sceneTerrainVtPool;
static cvar_t *r_sceneTerrainVtBakes;
static cvar_t *r_sceneTerrainVtSharp;
static cvar_t *r_sceneTerrainVtStats;
static cvar_t *r_sceneTerrainVb;

void Scene_TvtRegister( void )
{
	r_sceneTerrainVt		= ri.Cvar_Get( "r_sceneTerrainVt",		"0",	CVAR_ARCHIVE_ND, "Render scene: Witcher 3 terrain read from a virtual texture of its material baked from above (vk_scene_tvt.cpp), one page read a pixel in place of its layers' 4 to 48; the full shader where no page is baked yet or nearer than the finest level. On at the map's load makes its pool; then 0 and 1 switch it (benches: 2 drops a baked pixel after its page lookup, 3 drops every terrain pixel)" );
	r_sceneTerrainVtTexel	= ri.Cvar_Get( "r_sceneTerrainVtTexel",	"0.04",	CVAR_ARCHIVE_ND | CVAR_LATCH, "Render scene: r_sceneTerrainVt's finest texel, metres (the map's next load)" );
	r_sceneTerrainVtPool	= ri.Cvar_Get( "r_sceneTerrainVtPool",	"64",	CVAR_ARCHIVE_ND | CVAR_LATCH, "Render scene: r_sceneTerrainVt's pool, pages a side (128 texels each, two RGBA8 images with a mip: 64 is 4096 pages, 640 MB; made only when r_sceneTerrainVt is on at the load); the map's next load" );
	r_sceneTerrainVtBakes	= ri.Cvar_Get( "r_sceneTerrainVtBakes",	"64",	CVAR_ARCHIVE_ND, "Render scene: r_sceneTerrainVt's pages baked a frame at the most" );
	r_sceneTerrainVtSharp	= ri.Cvar_Get( "r_sceneTerrainVtSharp",	"1.3",	CVAR_ARCHIVE_ND, "Render scene: r_sceneTerrainVt's level by the footprint times this (lower sharper, more pages: Beauclair's aerial at 4K wants about 2,000 pool pages at 2, 4,000 at 1.3 and more than 4,096 at 1)" );
	r_sceneTerrainVtStats	= ri.Cvar_Get( "r_sceneTerrainVtStats",	"0",	CVAR_TEMP, "Render scene: r_sceneTerrainVt's pages wanted, baked and evicted, printed every 2 s" );
	r_sceneTerrainVb		= ri.Cvar_Get( "r_sceneTerrainVb",		"0",	CVAR_ARCHIVE_ND, "Render scene: with r_sceneTerrainVt, the far (r_sceneVrs 2 x 2) terrain lit once a 2 x 2 block: the lit pass records the blocks whose page is baked (their samples, material, normal, point) and drops them; a full-screen pass after the opaque draws lights each recorded block once (its triangles each did before: 3.4 times a block on Beauclair's aerial). Needs MSAA, VK_EXT_post_depth_coverage and the pass split (r_sceneOcclusion); on at the map's load makes its records (about 110 MB at 4K)" );
}

// at the load, before the file's buffer goes: the terrain chunks (a material with detail -3 is known only later, so the
// flag 0x1000's opaque materials; the bake discards any other), their LODs and boxes
void Scene_TvtCollect( const byte *verts, const uint32_t *indices, const xscnMesh_t *meshes, const xscnLod_t *lods,
	const xscnPart_t *parts, const xscnInstance_t *inst, uint32_t numInst )
{
	tvt.chunks.clear();
	for ( uint32_t i = 0; i < numInst; i++ ) {
		const xscnMesh_t *m = &meshes[inst[i].mesh];
		if ( !m->numLods )
			continue;
		const xscnLod_t *l0 = &lods[m->firstLod];
		if ( l0->numParts != 1 )
			continue;
		const xscnPart_t *p0 = &parts[l0->firstPart];
		if ( p0->material >= sc.numMaterials || !( sc.materials[p0->material].srcFlags & 0x1000u )
			|| sc.materials[p0->material].kind != SCENE_KIND_OPAQUE )
			continue;
		tvtChunk_t c;
		Com_Memset( &c, 0, sizeof( c ) );
		c.inst = i;
		c.material = p0->material;
		float lo[2] = { 1e30f, 1e30f }, hi[2] = { -1e30f, -1e30f };
		const float *M = inst[i].m;
		for ( uint32_t k = 0; k < p0->numIndices; k++ ) {
			const float *v = (const float *)( verts + 28 * (size_t)( (int64_t)p0->vertexOffset + indices[p0->firstIndex + k] ) );
			for ( int a = 0; a < 2; a++ ) {
				const float w = M[a * 4] * v[0] + M[a * 4 + 1] * v[1] + M[a * 4 + 2] * v[2] + M[a * 4 + 3];
				lo[a] = MIN( lo[a], w );
				hi[a] = MAX( hi[a], w );
			}
		}
		c.box[0] = lo[0], c.box[1] = lo[1], c.box[2] = hi[0], c.box[3] = hi[1];
		const float side = MAX( hi[0] - lo[0], hi[1] - lo[1] ) / 37.5f;
		for ( uint32_t k = 0; k < m->numLods && c.numLods < 8; k++ ) {
			const xscnLod_t *l = &lods[m->firstLod + k];
			if ( l->numParts != 1 )
				break;
			const xscnPart_t *p = &parts[l->firstPart];
			c.firstIndex[c.numLods] = p->firstIndex;
			c.numIndices[c.numLods] = p->numIndices;
			c.vertexOffset[c.numLods] = p->vertexOffset;
			c.cell[c.numLods] = side / MAX( sqrtf( (float)p->numIndices / 6.0f ), 1.0f );	// (a grid of n x n cells: 6 n^2 indices)
			c.numLods++;
		}
		tvt.chunks.push_back( c );
	}
}

static VkMemoryBarrier Tvt_Mb( VkAccessFlags src, VkAccessFlags dst )
{
	VkMemoryBarrier mb;
	Com_Memset( &mb, 0, sizeof( mb ) );
	mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
	mb.srcAccessMask = src;
	mb.dstAccessMask = dst;
	return mb;
}

static void Tvt_ImageBarrier( VkCommandBuffer cb, VkImage image, uint32_t mip, uint32_t mips, VkImageLayout from, VkImageLayout to,
	VkAccessFlags srcAccess, VkAccessFlags dstAccess, VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage )
{
	VkImageMemoryBarrier ib;
	Com_Memset( &ib, 0, sizeof( ib ) );
	ib.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
	ib.srcAccessMask = srcAccess;
	ib.dstAccessMask = dstAccess;
	ib.oldLayout = from;
	ib.newLayout = to;
	ib.srcQueueFamilyIndex = ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	ib.image = image;
	ib.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	ib.subresourceRange.baseMipLevel = mip;
	ib.subresourceRange.levelCount = mips;
	ib.subresourceRange.layerCount = 1;
	qvkCmdPipelineBarrier( cb, srcStage, dstStage, 0, 0, NULL, 0, NULL, 1, &ib );
}

// the pool's two images (the blend and roughness; the normal, F0 and coverage), their views and the bake's pass
static qboolean Tvt_CreatePool( void )
{
	const uint32_t side = (uint32_t)tvt.poolSide * SCENE_TVT_PAGE;
	for ( int i = 0; i < 2; i++ ) {
		VkImageCreateInfo ic;
		Com_Memset( &ic, 0, sizeof( ic ) );
		ic.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
		ic.imageType = VK_IMAGE_TYPE_2D;
		ic.format = VK_FORMAT_R8G8B8A8_UNORM;
		ic.extent.width = ic.extent.height = side;
		ic.extent.depth = 1;
		ic.mipLevels = 2;
		ic.arrayLayers = 1;
		ic.samples = VK_SAMPLE_COUNT_1_BIT;
		ic.tiling = VK_IMAGE_TILING_OPTIMAL;
		ic.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
		ic.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
		ic.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		if ( qvkCreateImage( vk.device, &ic, NULL, &tvt.image[i] ) != VK_SUCCESS )
			return qfalse;
		VkMemoryRequirements req;
		qvkGetImageMemoryRequirements( vk.device, tvt.image[i], &req );
		VkMemoryAllocateInfo alloc;
		Com_Memset( &alloc, 0, sizeof( alloc ) );
		alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
		alloc.allocationSize = req.size;
		alloc.memoryTypeIndex = vk_find_memory_type( req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT );
		if ( vk_vram_allocate_named( vk.device, &alloc, &tvt.mem[i], "scene terrain vt pool" ) != VK_SUCCESS )
			return qfalse;
		VK_CHECK( qvkBindImageMemory( vk.device, tvt.image[i], tvt.mem[i], 0 ) );
		VkImageViewCreateInfo vc;
		Com_Memset( &vc, 0, sizeof( vc ) );
		vc.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
		vc.image = tvt.image[i];
		vc.viewType = VK_IMAGE_VIEW_TYPE_2D;
		vc.format = ic.format;
		vc.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		vc.subresourceRange.levelCount = 2;
		vc.subresourceRange.layerCount = 1;
		if ( qvkCreateImageView( vk.device, &vc, NULL, &tvt.view[i] ) != VK_SUCCESS )
			return qfalse;
		vc.subresourceRange.levelCount = 1;
		if ( qvkCreateImageView( vk.device, &vc, NULL, &tvt.target[i] ) != VK_SUCCESS )
			return qfalse;
	}
	VkSamplerCreateInfo si;
	Com_Memset( &si, 0, sizeof( si ) );
	si.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
	si.magFilter = si.minFilter = VK_FILTER_LINEAR;
	si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
	si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
	si.anisotropyEnable = vk.samplerAnisotropy ? VK_TRUE : VK_FALSE;
	si.maxAnisotropy = vk.samplerAnisotropy ? MIN( 16.0f, vk.maxAnisotropy ) : 1.0f;
	si.maxLod = 1.0f;
	si.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
	if ( qvkCreateSampler( vk.device, &si, NULL, &tvt.sampler ) != VK_SUCCESS )
		return qfalse;

	VkAttachmentDescription at[2];
	VkAttachmentReference ref[2];
	for ( int i = 0; i < 2; i++ ) {
		Com_Memset( &at[i], 0, sizeof( at[i] ) );
		at[i].format = VK_FORMAT_R8G8B8A8_UNORM;
		at[i].samples = VK_SAMPLE_COUNT_1_BIT;
		at[i].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
		at[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		at[i].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		at[i].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		at[i].initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		at[i].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
		ref[i].attachment = i;
		ref[i].layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	}
	VkSubpassDescription sub;
	Com_Memset( &sub, 0, sizeof( sub ) );
	sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
	sub.colorAttachmentCount = 2;
	sub.pColorAttachments = ref;
	VkRenderPassCreateInfo rp;
	Com_Memset( &rp, 0, sizeof( rp ) );
	rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
	rp.attachmentCount = 2;
	rp.pAttachments = at;
	rp.subpassCount = 1;
	rp.pSubpasses = &sub;
	if ( qvkCreateRenderPass( vk.device, &rp, NULL, &tvt.pass ) != VK_SUCCESS )
		return qfalse;
	VkFramebufferCreateInfo fc;
	Com_Memset( &fc, 0, sizeof( fc ) );
	fc.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
	fc.renderPass = tvt.pass;
	fc.attachmentCount = 2;
	fc.pAttachments = tvt.target;
	fc.width = fc.height = side;
	fc.layers = 1;
	return qvkCreateFramebuffer( vk.device, &fc, NULL, &tvt.fb ) == VK_SUCCESS ? qtrue : qfalse;
}

// the buffers and the pool; with no terrain, the smallest of each (the draw sets bind them all the same)
qboolean Scene_TvtCreate( void )
{
	if ( tvt.created )
		return qtrue;
	Com_Memset( tvt.n, 0, sizeof( tvt.n ) );
	Com_Memset( tvt.ofs, 0, sizeof( tvt.ofs ) );
	tvt.levels = 0;
	tvt.entries = 1;
	tvt.texel = MAX( r_sceneTerrainVtTexel->value, 0.005f );
	tvt.poolSide = 1;
	const qboolean have = ( !tvt.chunks.empty() && sc.vertices.buf && sc.indices.buf && r_sceneTerrainVt->integer ) ? qtrue : qfalse;
	if ( have ) {
		float lo[2] = { 1e30f, 1e30f }, hi[2] = { -1e30f, -1e30f };
		for ( const tvtChunk_t &c : tvt.chunks ) {
			lo[0] = MIN( lo[0], c.box[0] ), lo[1] = MIN( lo[1], c.box[1] );
			hi[0] = MAX( hi[0], c.box[2] ), hi[1] = MAX( hi[1], c.box[3] );
		}
		tvt.origin[0] = floorf( lo[0] / 37.5f ) - 1.0f;
		tvt.origin[1] = floorf( lo[1] / 37.5f ) - 1.0f;
		tvt.extent = MAX( hi[0] - lo[0], hi[1] - lo[1] ) / 37.5f + 2.0f;
		uint32_t total = 0;
		for ( int l = 0; l < SCENE_TVT_LEVELS; l++ ) {
			const float S = SCENE_TVT_USE * tvt.texel * (float)( 1u << l );
			tvt.n[l] = (uint32_t)ceilf( tvt.extent / S );
			tvt.ofs[l] = total;
			total += tvt.n[l] * tvt.n[l];
			tvt.levels = l + 1;
			if ( tvt.n[l] <= 1 )
				break;
		}
		tvt.entries = total;
		tvt.poolSide = (int)Com_Clamp( 4.0f, 128.0f, r_sceneTerrainVtPool->value );
	}
	// r_sceneTerrainVb's records: the screen's 2 x 2 blocks (made when on at the load)
	tvt.vbW = tvt.vbH = tvt.vbBlocks = 0;
	if ( have && r_sceneTerrainVb->integer && vk.postDepthCoverage && vk.shadingRate && vk.msaaActive ) {
		tvt.vbW = ( (uint32_t)glConfig.vidWidth + 1 ) / 2;
		tvt.vbH = ( (uint32_t)glConfig.vidHeight + 1 ) / 2;
		tvt.vbBlocks = tvt.vbW * tvt.vbH;
		tvt.vbScreen[0] = glConfig.vidWidth;
		tvt.vbScreen[1] = glConfig.vidHeight;
	}
	// the table: the header, the levels, the entries (none baked)
	std::vector<uint32_t> t( SCENE_TVT_HEADER / 4 + tvt.entries, 0u );
	float *h = (float *)t.data();
	h[0] = tvt.origin[0], h[1] = tvt.origin[1], h[2] = tvt.texel, h[3] = (float)tvt.levels;
	h[4] = 0.0f, h[5] = 0.0f, h[6] = (float)( tvt.poolSide * SCENE_TVT_PAGE ), h[7] = 1.0f;
	for ( int l = 0; l < SCENE_TVT_LEVELS; l++ ) {
		t[8 + l * 4] = tvt.ofs[l];
		t[8 + l * 4 + 1] = tvt.n[l];
	}
	t[8 + 15 * 4] = tvt.vbW, t[8 + 15 * 4 + 1] = tvt.vbH, t[8 + 15 * 4 + 2] = 2 * tvt.vbBlocks;	// (level 15: r_sceneTerrainVb's)
	const VkBufferUsageFlags ssbo = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
	const VkDeviceSize words = 4 * (VkDeviceSize)( ( tvt.entries + 31 ) / 32 );
	if ( !Scene_StaticBuffer( &tvt.table, t.data(), (VkDeviceSize)t.size() * 4, ssbo, "scene terrain vt table" )
		|| !Scene_CreateBuffer( &tvt.want, words, ssbo | VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, "scene terrain vt want" ) )
		return qfalse;
	for ( int f = 0; f < NUM_COMMAND_BUFFERS; f++ ) {
		// (host cached: the frame scans it on the CPU, and from write-combined memory that scan took about 2.5 ms a frame)
		VkMemoryPropertyFlags readProps = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
		if ( vk_find_memory_type_lazy( ~0u, readProps | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, NULL ) != ~0u )
			readProps |= VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
		if ( !Scene_CreateBuffer( &tvt.read[f], words, VK_BUFFER_USAGE_TRANSFER_DST_BIT, readProps, "scene terrain vt want read" ) )
			return qfalse;
		VK_CHECK( qvkMapMemory( vk.device, tvt.read[f].mem, 0, VK_WHOLE_SIZE, 0, (void **)&tvt.readPtr[f] ) );
		tvt.readValid[f] = qfalse;
	}
	if ( !Tvt_CreatePool() )
		return qfalse;
	if ( tvt.vbBlocks && !Scene_CreateBuffer( &tvt.vb, 4 * (VkDeviceSize)tvt.vbBlocks * 13, ssbo, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, "scene terrain vb records" ) )
		tvt.vbBlocks = 0;
	tvt.vbPipe = VK_NULL_HANDLE;
	tvt.vbTried = tvt.vbNow = qfalse;
	const uint32_t pages = (uint32_t)( tvt.poolSide * tvt.poolSide );
	tvt.pageOf.assign( pages, ~0u );
	tvt.lastWant.assign( pages, 0u );
	tvt.physOf.assign( tvt.entries, 0u );
	tvt.freeList.clear();
	for ( uint32_t p = pages; p-- > 0; )
		tvt.freeList.push_back( p );
	tvt.frame = 0;
	tvt.wasOn = -1;
	tvt.cleared = qfalse;
	tvt.pipeTried = qfalse;
	tvt.update = (PFN_vkCmdUpdateBuffer)qvkGetDeviceProcAddr( vk.device, "vkCmdUpdateBuffer" );
	tvt.fill = (PFN_vkCmdFillBuffer)qvkGetDeviceProcAddr( vk.device, "vkCmdFillBuffer" );
	tvt.created = qtrue;
	if ( have )
		ri.Printf( PRINT_ALL, "scene terrain vt: %u chunks, %.0f m from (%.0f, %.0f), %d levels from %.3f m, %u pages; pool %d x %d pages (%.0f MB)\n",
			(uint32_t)tvt.chunks.size(), tvt.extent, tvt.origin[0], tvt.origin[1], tvt.levels, tvt.texel, tvt.entries, tvt.poolSide, tvt.poolSide,
			2.0 * 1.25 * 4.0 * (double)( tvt.poolSide * SCENE_TVT_PAGE ) * (double)( tvt.poolSide * SCENE_TVT_PAGE ) / 1048576.0 );
	if ( tvt.vbBlocks )
		ri.Printf( PRINT_ALL, "scene terrain vb: %u x %u blocks (%.0f MB)\n", tvt.vbW, tvt.vbH, 52.0 * tvt.vbBlocks / 1048576.0 );
	return qtrue;
}

// draw set bindings 38..42: the table, the wants, the pool's two images, r_sceneTerrainVb's records (the wants without)
void Scene_TvtWriteSet( VkDescriptorSet set )
{
	VkDescriptorBufferInfo bi[2] = { { tvt.table.buf, 0, VK_WHOLE_SIZE }, { tvt.want.buf, 0, VK_WHOLE_SIZE } };
	VkDescriptorBufferInfo vbi = { tvt.vb.buf ? tvt.vb.buf : tvt.want.buf, 0, VK_WHOLE_SIZE };
	VkDescriptorImageInfo ii[2];
	VkWriteDescriptorSet w[5];
	for ( int i = 0; i < 2; i++ ) {
		ii[i].sampler = tvt.sampler;
		ii[i].imageView = tvt.view[i];
		ii[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	}
	for ( int i = 0; i < 4; i++ ) {
		Com_Memset( &w[i], 0, sizeof( w[i] ) );
		w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		w[i].dstSet = set;
		w[i].dstBinding = 38 + i;
		w[i].descriptorCount = 1;
		w[i].descriptorType = i < 2 ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		if ( i < 2 )
			w[i].pBufferInfo = &bi[i];
		else
			w[i].pImageInfo = &ii[i - 2];
	}
	w[4] = w[0];
	w[4].dstBinding = 42;
	w[4].pBufferInfo = &vbi;
	qvkUpdateDescriptorSets( vk.device, 5, w, 0, NULL );
}

static qboolean Tvt_Pipeline( void )
{
	if ( tvt.pipe || tvt.pipeTried )
		return tvt.pipe ? qtrue : qfalse;
	tvt.pipeTried = qtrue;
	if ( !sc.gdPipeLayout )
		return qfalse;
	VkShaderModule vs = Scene_Shader( scene_vert_tvt_spv, scene_vert_tvt_spv_size );
	VkShaderModule fs = Scene_Shader( scene_frag_tvt_spv, scene_frag_tvt_spv_size );
	if ( !vs || !fs )
		return qfalse;
	VkVertexInputBindingDescription binding = { 0, 28, VK_VERTEX_INPUT_RATE_VERTEX };
	VkVertexInputAttributeDescription attrs[4] = { { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0 }, { 1, 0, VK_FORMAT_R8G8B8A8_SNORM, 12 },
		{ 2, 0, VK_FORMAT_R8G8B8A8_SNORM, 16 }, { 3, 0, VK_FORMAT_R32G32_SFLOAT, 20 } };
	VkPipelineVertexInputStateCreateInfo vi;
	Com_Memset( &vi, 0, sizeof( vi ) );
	vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
	vi.vertexBindingDescriptionCount = 1;
	vi.pVertexBindingDescriptions = &binding;
	vi.vertexAttributeDescriptionCount = 4;
	vi.pVertexAttributeDescriptions = attrs;
	VkPipelineInputAssemblyStateCreateInfo ia;
	Com_Memset( &ia, 0, sizeof( ia ) );
	ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
	ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	VkPipelineViewportStateCreateInfo vp;
	Com_Memset( &vp, 0, sizeof( vp ) );
	vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
	vp.viewportCount = vp.scissorCount = 1;
	VkPipelineRasterizationStateCreateInfo rs;
	Com_Memset( &rs, 0, sizeof( rs ) );
	rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
	rs.polygonMode = VK_POLYGON_MODE_FILL;
	rs.cullMode = VK_CULL_MODE_NONE;
	rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
	rs.lineWidth = 1.0f;
	VkPipelineMultisampleStateCreateInfo ms;
	Com_Memset( &ms, 0, sizeof( ms ) );
	ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
	ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
	VkPipelineColorBlendAttachmentState ba[2];
	Com_Memset( ba, 0, sizeof( ba ) );
	ba[0].colorWriteMask = ba[1].colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
	VkPipelineColorBlendStateCreateInfo cb;
	Com_Memset( &cb, 0, sizeof( cb ) );
	cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
	cb.attachmentCount = 2;
	cb.pAttachments = ba;
	VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
	VkPipelineDynamicStateCreateInfo ds;
	Com_Memset( &ds, 0, sizeof( ds ) );
	ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
	ds.dynamicStateCount = 2;
	ds.pDynamicStates = dyn;
	// (scene.frag's spec constants: kMode 0, kSun 0)
	const int32_t specData[2] = { 0, 0 };
	VkSpecializationMapEntry se[2] = { { 0, 0, 4 }, { 1, 4, 4 } };
	VkSpecializationInfo spec = { 2, se, sizeof( specData ), specData };
	VkPipelineShaderStageCreateInfo st[2];
	Com_Memset( st, 0, sizeof( st ) );
	st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
	st[0].module = vs;
	st[0].pName = "main";
	st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
	st[1].module = fs;
	st[1].pName = "main";
	st[1].pSpecializationInfo = &spec;
	VkGraphicsPipelineCreateInfo pi;
	Com_Memset( &pi, 0, sizeof( pi ) );
	pi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
	pi.stageCount = 2;
	pi.pStages = st;
	pi.pVertexInputState = &vi;
	pi.pInputAssemblyState = &ia;
	pi.pViewportState = &vp;
	pi.pRasterizationState = &rs;
	pi.pMultisampleState = &ms;
	pi.pColorBlendState = &cb;
	pi.pDynamicState = &ds;
	pi.layout = sc.gdPipeLayout;
	pi.renderPass = tvt.pass;
	const VkResult r = qvkCreateGraphicsPipelines( vk.device, VK_NULL_HANDLE, 1, &pi, NULL, &tvt.pipe );
	qvkDestroyShaderModule( vk.device, vs, NULL );
	qvkDestroyShaderModule( vk.device, fs, NULL );
	if ( r != VK_SUCCESS ) {
		tvt.pipe = VK_NULL_HANDLE;
		ri.Printf( PRINT_WARNING, "WARNING: scene terrain vt: no bake pipeline; r_sceneTerrainVt off\n" );
		return qfalse;
	}
	return qtrue;
}

static uint32_t Tvt_Ctz( uint32_t v )
{
	uint32_t n = 0;
	while ( !( v & 1u ) ) {
		v >>= 1;
		n++;
	}
	return n;
}

// an entry's level, and its page's column and row
static int Tvt_Level( uint32_t e, uint32_t *px, uint32_t *py )
{
	int l = tvt.levels - 1;
	while ( l > 0 && e < tvt.ofs[l] )
		l--;
	const uint32_t i = e - tvt.ofs[l];
	*px = i % tvt.n[l];
	*py = i / tvt.n[l];
	return l;
}

// the bakes of the entries given (each with its pool page), in the frame's commands, outside a render pass
static void Tvt_Bake( VkCommandBuffer cb, int f, const std::vector<std::pair<uint32_t, uint32_t> > &bakes )
{
	const VkPipelineStageFlags frag = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
	for ( int i = 0; i < 2; i++ )
		Tvt_ImageBarrier( cb, tvt.image[i], 0, 1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
			VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT, frag,
			VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT );
	const uint32_t side = (uint32_t)tvt.poolSide * SCENE_TVT_PAGE;
	VkRenderPassBeginInfo rb;
	Com_Memset( &rb, 0, sizeof( rb ) );
	rb.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
	rb.renderPass = tvt.pass;
	rb.framebuffer = tvt.fb;
	rb.renderArea.extent.width = rb.renderArea.extent.height = side;
	qvkCmdBeginRenderPass( cb, &rb, VK_SUBPASS_CONTENTS_INLINE );
	qvkCmdBindPipeline( cb, VK_PIPELINE_BIND_POINT_GRAPHICS, tvt.pipe );
	VkDescriptorSet sets[2] = { sc.drawSet[f][0], sc.texSet };
	qvkCmdBindDescriptorSets( cb, VK_PIPELINE_BIND_POINT_GRAPHICS, sc.gdPipeLayout, 0, 2, sets, 0, NULL );
	const VkDeviceSize zero = 0;
	qvkCmdBindVertexBuffers( cb, 0, 1, &sc.vertices.buf, &zero );
	qvkCmdBindIndexBuffer( cb, sc.indices.buf, 0, VK_INDEX_TYPE_UINT32 );
	for ( const std::pair<uint32_t, uint32_t> &b : bakes ) {
		uint32_t px, py;
		const int l = Tvt_Level( b.first, &px, &py );
		const float t = tvt.texel * (float)( 1u << l ), S = SCENE_TVT_USE * t;
		const uint32_t qx = ( b.second % (uint32_t)tvt.poolSide ) * SCENE_TVT_PAGE, qy = ( b.second / (uint32_t)tvt.poolSide ) * SCENE_TVT_PAGE;
		VkViewport v = { (float)qx, (float)qy, (float)SCENE_TVT_PAGE, (float)SCENE_TVT_PAGE, 0.0f, 1.0f };
		VkRect2D r = { { (int32_t)qx, (int32_t)qy }, { SCENE_TVT_PAGE, SCENE_TVT_PAGE } };
		qvkCmdSetViewport( cb, 0, 1, &v );
		qvkCmdSetScissor( cb, 0, 1, &r );
		VkClearAttachment ca[2];
		for ( int i = 0; i < 2; i++ ) {
			Com_Memset( &ca[i], 0, sizeof( ca[i] ) );
			ca[i].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
			ca[i].colorAttachment = i;
		}
		VkClearRect cr = { r, 0, 1 };
		qvkCmdClearAttachments( cb, 2, ca, 1, &cr );
		// the page's square with its border, in units
		const float x0 = ( tvt.origin[0] + (float)px * S - SCENE_TVT_BORDER * t ) * 37.5f, y0 = ( tvt.origin[1] + (float)py * S - SCENE_TVT_BORDER * t ) * 37.5f;
		const float w = SCENE_TVT_PAGE * t * 37.5f;
		scenePush_t push;
		Com_Memset( &push, 0, sizeof( push ) );
		const float rows[4][4] = { { 2.0f / w, 0, 0, -2.0f * x0 / w - 1.0f }, { 0, 2.0f / w, 0, -2.0f * y0 / w - 1.0f }, { 0, 0, 0, 0.5f }, { 0, 0, 0, 1.0f } };
		for ( int rr = 0; rr < 4; rr++ )
			for ( int c = 0; c < 4; c++ )
				push.viewProj[c * 4 + rr] = rows[rr][c];
		for ( const tvtChunk_t &c : tvt.chunks ) {
			if ( c.box[2] < x0 || c.box[0] > x0 + w || c.box[3] < y0 || c.box[1] > y0 + w )
				continue;
			uint32_t k = 0;
			while ( k + 1 < c.numLods && c.cell[k + 1] <= 2.0f * t )
				k++;
			push.info[1] = c.material;
			qvkCmdPushConstants( cb, sc.gdPipeLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof( push ), &push );
			qvkCmdDrawIndexed( cb, c.numIndices[k], 1, c.firstIndex[k], c.vertexOffset[k], c.inst );
		}
	}
	qvkCmdEndRenderPass( cb );
	// the pages' mips
	std::vector<VkImageBlit> blits( bakes.size() );
	for ( size_t k = 0; k < bakes.size(); k++ ) {
		const uint32_t qx = ( bakes[k].second % (uint32_t)tvt.poolSide ) * SCENE_TVT_PAGE, qy = ( bakes[k].second / (uint32_t)tvt.poolSide ) * SCENE_TVT_PAGE;
		VkImageBlit &b = blits[k];
		Com_Memset( &b, 0, sizeof( b ) );
		b.srcSubresource.aspectMask = b.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
		b.srcSubresource.layerCount = b.dstSubresource.layerCount = 1;
		b.dstSubresource.mipLevel = 1;
		b.srcOffsets[0] = { (int32_t)qx, (int32_t)qy, 0 };
		b.srcOffsets[1] = { (int32_t)( qx + SCENE_TVT_PAGE ), (int32_t)( qy + SCENE_TVT_PAGE ), 1 };
		b.dstOffsets[0] = { (int32_t)qx / 2, (int32_t)qy / 2, 0 };
		b.dstOffsets[1] = { (int32_t)( qx + SCENE_TVT_PAGE ) / 2, (int32_t)( qy + SCENE_TVT_PAGE ) / 2, 1 };
	}
	for ( int i = 0; i < 2; i++ ) {
		Tvt_ImageBarrier( cb, tvt.image[i], 0, 1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
			VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );
		Tvt_ImageBarrier( cb, tvt.image[i], 1, 1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
			VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, frag, VK_PIPELINE_STAGE_TRANSFER_BIT );
		qvkCmdBlitImage( cb, tvt.image[i], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, tvt.image[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
			(uint32_t)blits.size(), blits.data(), VK_FILTER_LINEAR );
		Tvt_ImageBarrier( cb, tvt.image[i], 0, 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
			VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, frag );
		Tvt_ImageBarrier( cb, tvt.image[i], 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
			VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, frag );
	}
}

// the frame's part, before its culls and passes: last frames' wants read, pages baked, the table brought up to date,
// this frame's wants cleared
void Scene_TvtFrame( VkCommandBuffer cb, int f )
{
	vkSecTimer_t tSec( VK_SEC_SCENETVT );	// r_cpuTimes
	if ( !tvt.created || !tvt.update || !tvt.fill )
		return;
	const int on = ( r_sceneTerrainVt->integer && tvt.levels > 0 && vk.gpuDriven && Tvt_Pipeline() ) ? 1 : 0;
	const VkPipelineStageFlags frag = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
	if ( !tvt.cleared ) {	// the pool's first use: transparent (no coverage) throughout
		for ( int i = 0; i < 2; i++ ) {
			Tvt_ImageBarrier( cb, tvt.image[i], 0, 2, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
				VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT );
			VkClearColorValue zero;
			Com_Memset( &zero, 0, sizeof( zero ) );
			VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 2, 0, 1 };
			qvkCmdClearColorImage( cb, tvt.image[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1, &range );
			Tvt_ImageBarrier( cb, tvt.image[i], 0, 2, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
				VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, frag );
		}
		tvt.cleared = qtrue;
	}
	if ( !on ) {
		if ( tvt.wasOn != 0 ) {	// the shader's switch off
			VkMemoryBarrier mb = Tvt_Mb( VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT );
			qvkCmdPipelineBarrier( cb, frag, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
			const float head[4] = { 0.0f, 0.0f, (float)( tvt.poolSide * SCENE_TVT_PAGE ), 1.0f };
			tvt.update( cb, tvt.table.buf, 16, 16, head );
			mb = Tvt_Mb( VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT );
			qvkCmdPipelineBarrier( cb, VK_PIPELINE_STAGE_TRANSFER_BIT, frag, 0, 1, &mb, 0, NULL, 0, NULL );
			tvt.wasOn = 0;
		}
		for ( int k = 0; k < NUM_COMMAND_BUFFERS; k++ )
			tvt.readValid[k] = qfalse;
		return;
	}
	tvt.wasOn = 1;
	tvt.frame++;
	tvt.vbNow = qfalse;
	if ( tvt.vbBlocks && r_sceneTerrainVb->integer ) {	// r_sceneTerrainVb: no block recorded yet this frame
		VkMemoryBarrier mb = Tvt_Mb( VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT );
		qvkCmdPipelineBarrier( cb, frag, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
		tvt.fill( cb, tvt.vb.buf, 0, 8 * (VkDeviceSize)tvt.vbBlocks, 0u );
		mb = Tvt_Mb( VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT );
		qvkCmdPipelineBarrier( cb, VK_PIPELINE_STAGE_TRANSFER_BIT, frag, 0, 1, &mb, 0, NULL, 0, NULL );
	}

	// the wants this slot copied out when it last ran (the frame before that one's), now done: the pages wanted
	std::vector<std::pair<int, uint32_t> > need;	// (-level: the coarsest first, entry)
	uint32_t wanted = 0;
	if ( tvt.readValid[f] ) {
		const uint32_t words = ( tvt.entries + 31 ) / 32;
		const uint32_t *w = tvt.readPtr[f];
		for ( uint32_t i = 0; i < words; i++ ) {
			uint32_t bits = w[i];
			while ( bits ) {
				const uint32_t b = Tvt_Ctz( bits );
				bits &= bits - 1;
				const uint32_t e = i * 32 + b;
				if ( e >= tvt.entries )
					break;
				wanted++;
				if ( tvt.physOf[e] ) {
					tvt.lastWant[tvt.physOf[e] - 1] = tvt.frame;
				} else {
					uint32_t px, py;
					need.push_back( std::make_pair( -Tvt_Level( e, &px, &py ), e ) );
				}
			}
		}
	}
	std::sort( need.begin(), need.end() );
	// pool pages for them: free ones, then the ones wanted longest ago (none within SCENE_TVT_KEEP frames)
	std::vector<std::pair<uint32_t, uint32_t> > bakes;	// (entry, pool page)
	std::vector<uint32_t> cleared;	// entries no longer baked
	const size_t budget = (size_t)MAX( r_sceneTerrainVtBakes->integer, 0 );
	for ( size_t k = 0; k < need.size() && bakes.size() < budget; k++ ) {
		uint32_t p = ~0u;
		if ( !tvt.freeList.empty() ) {
			p = tvt.freeList.back();
			tvt.freeList.pop_back();
		} else {
			uint32_t best = ~0u;
			for ( uint32_t q = 0; q < (uint32_t)tvt.pageOf.size(); q++ )
				if ( tvt.lastWant[q] + SCENE_TVT_KEEP < tvt.frame && tvt.lastWant[q] < best ) {
					best = tvt.lastWant[q];
					p = q;
				}
			if ( p == ~0u )
				break;	// (all wanted lately: the pool is too small for the view)
			tvt.physOf[tvt.pageOf[p]] = 0;
			cleared.push_back( tvt.pageOf[p] );
			tvt.statEvicted++;
		}
		tvt.pageOf[p] = need[k].second;
		tvt.physOf[need[k].second] = p + 1;
		tvt.lastWant[p] = tvt.frame;
		bakes.push_back( std::make_pair( need[k].second, p ) );
	}
	tvt.statWanted = MAX( tvt.statWanted, wanted );
	tvt.statMissing = MAX( tvt.statMissing, (uint32_t)( need.size() - bakes.size() ) );
	tvt.statBaked += (uint32_t)bakes.size();

	// the last frame's wants out to this slot's copy, then cleared for this frame's; the pages; the table
	VkMemoryBarrier mb = Tvt_Mb( VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT );
	qvkCmdPipelineBarrier( cb, frag, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
	VkBufferCopy bc = { 0, 0, 4 * (VkDeviceSize)( ( tvt.entries + 31 ) / 32 ) };
	qvkCmdCopyBuffer( cb, tvt.want.buf, tvt.read[f].buf, 1, &bc );
	mb = Tvt_Mb( VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT );
	qvkCmdPipelineBarrier( cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
	tvt.fill( cb, tvt.want.buf, 0, VK_WHOLE_SIZE, 0 );
	tvt.readValid[f] = qtrue;
	if ( !bakes.empty() )
		Tvt_Bake( cb, f, bakes );
	for ( uint32_t e : cleared ) {
		const uint32_t zero = 0;
		tvt.update( cb, tvt.table.buf, SCENE_TVT_HEADER + 4 * (VkDeviceSize)e, 4, &zero );
	}
	for ( const std::pair<uint32_t, uint32_t> &b : bakes ) {
		const uint32_t p = b.second, v = 0x80000000u | ( ( p / (uint32_t)tvt.poolSide ) << 8 ) | ( p % (uint32_t)tvt.poolSide );
		tvt.update( cb, tvt.table.buf, SCENE_TVT_HEADER + 4 * (VkDeviceSize)b.first, 4, &v );
	}
	const float head[4] = { (float)Com_Clamp( 1, 3, r_sceneTerrainVt->integer ), (float)( tvt.frame & 15u ), (float)( tvt.poolSide * SCENE_TVT_PAGE ), MAX( r_sceneTerrainVtSharp->value, 0.05f ) };
	tvt.update( cb, tvt.table.buf, 16, 16, head );
	if ( tvt.vbBlocks ) {	// (r_sceneTerrainVb's mode: 2 and 3 debug views of the resolve)
		const uint32_t mode = (uint32_t)Com_Clamp( 0, 4, r_sceneTerrainVb->integer );
		tvt.update( cb, tvt.table.buf, 32 + 15 * 16 + 12, 4, &mode );
	}
	mb = Tvt_Mb( VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT );
	qvkCmdPipelineBarrier( cb, VK_PIPELINE_STAGE_TRANSFER_BIT, frag, 0, 1, &mb, 0, NULL, 0, NULL );

	if ( r_sceneTerrainVtStats->integer ) {
		const double now = R_SunProfNow();
		if ( now - tvt.statAt >= 2000.0 ) {
			uint32_t resident = 0;
			for ( uint32_t q : tvt.pageOf )
				resident += q != ~0u ? 1u : 0u;
			ri.Printf( PRINT_ALL, "TVT wanted %u (most a frame), resident %u of %u, baked %u, evicted %u, missing %u (most a frame)\n",
				tvt.statWanted, resident, (uint32_t)tvt.pageOf.size(), tvt.statBaked, tvt.statEvicted, tvt.statMissing );
			tvt.statWanted = tvt.statBaked = tvt.statEvicted = tvt.statMissing = 0;
			tvt.statAt = now;
		}
	}
}

void Scene_TvtFree( void )
{
	if ( vk.device ) {
		if ( tvt.pipe ) qvkDestroyPipeline( vk.device, tvt.pipe, NULL );
		if ( tvt.fb ) qvkDestroyFramebuffer( vk.device, tvt.fb, NULL );
		if ( tvt.pass ) qvkDestroyRenderPass( vk.device, tvt.pass, NULL );
		if ( tvt.sampler ) qvkDestroySampler( vk.device, tvt.sampler, NULL );
		for ( int i = 0; i < 2; i++ ) {
			if ( tvt.view[i] ) qvkDestroyImageView( vk.device, tvt.view[i], NULL );
			if ( tvt.target[i] ) qvkDestroyImageView( vk.device, tvt.target[i], NULL );
			if ( tvt.image[i] ) qvkDestroyImage( vk.device, tvt.image[i], NULL );
			if ( tvt.mem[i] ) qvkFreeMemory( vk.device, tvt.mem[i], NULL );
		}
		if ( tvt.vbPipe ) qvkDestroyPipeline( vk.device, tvt.vbPipe, NULL );
		Scene_DestroyBuffer( &tvt.vb );
		Scene_DestroyBuffer( &tvt.table );
		Scene_DestroyBuffer( &tvt.want );
		for ( int f = 0; f < NUM_COMMAND_BUFFERS; f++ )
			Scene_DestroyBuffer( &tvt.read[f] );
	}
	tvt.chunks.clear();
	tvt.pageOf.clear();
	tvt.lastWant.clear();
	tvt.physOf.clear();
	tvt.freeList.clear();
	tvt.pipe = VK_NULL_HANDLE;
	tvt.fb = VK_NULL_HANDLE;
	tvt.pass = VK_NULL_HANDLE;
	tvt.sampler = VK_NULL_HANDLE;
	for ( int i = 0; i < 2; i++ ) {
		tvt.view[i] = tvt.target[i] = VK_NULL_HANDLE;
		tvt.image[i] = VK_NULL_HANDLE;
		tvt.mem[i] = VK_NULL_HANDLE;
	}
	for ( int f = 0; f < NUM_COMMAND_BUFFERS; f++ ) {
		tvt.readPtr[f] = NULL;
		tvt.readValid[f] = qfalse;
	}
	tvt.created = tvt.cleared = tvt.pipeTried = qfalse;
	tvt.levels = 0;
	tvt.vbPipe = VK_NULL_HANDLE;
	tvt.vbTried = tvt.vbNow = qfalse;
	tvt.vbW = tvt.vbH = tvt.vbBlocks = 0;
}

/* ------------------------------------------------------------------ r_sceneTerrainVb */

// the resolve: scene_tvt_resolve.vert's triangle over the view, scene.frag's TVT_RESOLVE at 2 x 2 pixels a fragment (its
// sample mask the block's recorded samples) over the main pass's colour; no depth test (the record is the test)
static qboolean Tvb_Pipeline( void )
{
	if ( tvt.vbPipe || tvt.vbTried )
		return tvt.vbPipe ? qtrue : qfalse;
	tvt.vbTried = qtrue;
	if ( !sc.gdPipeLayout || !vk.render_pass.main.handle )
		return qfalse;
	VkShaderModule vs = Scene_Shader( scene_vert_tvb_spv, scene_vert_tvb_spv_size );
	VkShaderModule fs = Scene_Shader( scene_frag_tvb_spv, scene_frag_tvb_spv_size );
	if ( !vs || !fs ) {
		if ( vs ) qvkDestroyShaderModule( vk.device, vs, NULL );
		if ( fs ) qvkDestroyShaderModule( vk.device, fs, NULL );
		return qfalse;
	}
	VkPipelineVertexInputStateCreateInfo vi;
	Com_Memset( &vi, 0, sizeof( vi ) );
	vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
	VkPipelineInputAssemblyStateCreateInfo ia;
	Com_Memset( &ia, 0, sizeof( ia ) );
	ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
	ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	VkPipelineViewportStateCreateInfo vp;
	Com_Memset( &vp, 0, sizeof( vp ) );
	vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
	vp.viewportCount = vp.scissorCount = 1;
	VkPipelineRasterizationStateCreateInfo rs;
	Com_Memset( &rs, 0, sizeof( rs ) );
	rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
	rs.polygonMode = VK_POLYGON_MODE_FILL;
	rs.cullMode = VK_CULL_MODE_NONE;
	rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
	rs.lineWidth = 1.0f;
	VkPipelineMultisampleStateCreateInfo ms;
	Com_Memset( &ms, 0, sizeof( ms ) );
	ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
	ms.rasterizationSamples = (VkSampleCountFlagBits)vkSamples;
	ms.minSampleShading = 1.0f;
	VkPipelineDepthStencilStateCreateInfo dss;
	Com_Memset( &dss, 0, sizeof( dss ) );
	dss.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
	dss.maxDepthBounds = 1.0f;
	VkPipelineColorBlendAttachmentState ba;
	Com_Memset( &ba, 0, sizeof( ba ) );
	ba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
	if ( vk_frame_alpha_flag( -1 ) )
		ba.colorWriteMask &= ~VK_COLOR_COMPONENT_A_BIT;	// (as the lit pipelines: the frame's alpha stays the grade's weight)
	VkPipelineColorBlendStateCreateInfo cbs;
	Com_Memset( &cbs, 0, sizeof( cbs ) );
	cbs.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
	cbs.attachmentCount = 1;
	cbs.pAttachments = &ba;
	VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
	VkPipelineDynamicStateCreateInfo ds;
	Com_Memset( &ds, 0, sizeof( ds ) );
	ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
	ds.dynamicStateCount = 2;
	ds.pDynamicStates = dyn;
	const int32_t specData[2] = { 0, vk.sunShadow.image ? 1 : 0 };	// (scene.frag's kMode, kSun: as the lit pipelines)
	VkSpecializationMapEntry se[2] = { { 0, 0, 4 }, { 1, 4, 4 } };
	VkSpecializationInfo spec = { 2, se, sizeof( specData ), specData };
	VkPipelineShaderStageCreateInfo st[2];
	Com_Memset( st, 0, sizeof( st ) );
	st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
	st[0].module = vs;
	st[0].pName = "main";
	st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
	st[1].module = fs;
	st[1].pName = "main";
	st[1].pSpecializationInfo = &spec;
	VkPipelineFragmentShadingRateStateCreateInfoKHR rate;	// a fragment a 2 x 2 block, as the lit pass's far triangles
	Com_Memset( &rate, 0, sizeof( rate ) );
	rate.sType = VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR;
	rate.fragmentSize.width = rate.fragmentSize.height = 2;
	rate.combinerOps[0] = rate.combinerOps[1] = VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR;
	VkGraphicsPipelineCreateInfo pi;
	Com_Memset( &pi, 0, sizeof( pi ) );
	pi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
	pi.pNext = &rate;
	pi.stageCount = 2;
	pi.pStages = st;
	pi.pVertexInputState = &vi;
	pi.pInputAssemblyState = &ia;
	pi.pViewportState = &vp;
	pi.pRasterizationState = &rs;
	pi.pMultisampleState = &ms;
	pi.pDepthStencilState = &dss;
	pi.pColorBlendState = &cbs;
	pi.pDynamicState = &ds;
	pi.layout = sc.gdPipeLayout;
	pi.renderPass = vk.render_pass.main.handle;
	const VkResult r = qvkCreateGraphicsPipelines( vk.device, VK_NULL_HANDLE, 1, &pi, NULL, &tvt.vbPipe );
	qvkDestroyShaderModule( vk.device, vs, NULL );
	qvkDestroyShaderModule( vk.device, fs, NULL );
	if ( r != VK_SUCCESS ) {
		tvt.vbPipe = VK_NULL_HANDLE;
		ri.Printf( PRINT_WARNING, "WARNING: scene terrain vb: no resolve pipeline; r_sceneTerrainVb off\n" );
		return qfalse;
	}
	return qtrue;
}

// the eye view's lit pass may record (vk_scene.cpp Scene_DrawView, before its lists): then the resolve must follow
qboolean Scene_TvbBegin( void )
{
	tvt.vbNow = qfalse;
	if ( !tvt.vbBlocks || !r_sceneTerrainVb->integer || tvt.wasOn != 1 || !sc.gdPipeLitVb
		|| tvt.vbScreen[0] != glConfig.vidWidth || tvt.vbScreen[1] != glConfig.vidHeight
		|| !vk.render_pass.main_reload.handle || !vk.mainPassKeeps || vk.renderPassIndex != RENDER_PASS_MAIN || !Tvb_Pipeline() )
		return qfalse;
	tvt.vbNow = qtrue;
	return qtrue;
}

// after the eye view's lit lists: the pass ends (the records' writes then visible), and resumes for the resolve
void Scene_TvbResolve( VkCommandBuffer cb, int f, int v, const void *push, uint32_t pushSize )
{
	if ( !tvt.vbNow )
		return;
	tvt.vbNow = qfalse;
	vk_gputime_split( "scene terrain vb end" );
	vk_end_render_pass();
	VkMemoryBarrier mb = Tvt_Mb( VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT );
	qvkCmdPipelineBarrier( cb, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL );
	vk_gputime_next_label( "scene terrain vb" );
	vk_begin_main_reload_render_pass();
	VkViewport viewport;
	VkRect2D scissor;
	get_viewport( &viewport, DEPTH_RANGE_NORMAL );
	get_scissor_rect( &scissor );
	qvkCmdSetViewport( cb, 0, 1, &viewport );
	qvkCmdSetScissor( cb, 0, 1, &scissor );
	VkDescriptorSet sets[3] = { sc.drawSet[f][v], sc.texSet, vk.sunShadow.descriptor };
	qvkCmdBindDescriptorSets( cb, VK_PIPELINE_BIND_POINT_GRAPHICS, sc.gdPipeLayout, 0, vk.sunShadow.descriptor ? 3 : 2, sets, 0, NULL );
	qvkCmdBindPipeline( cb, VK_PIPELINE_BIND_POINT_GRAPHICS, tvt.vbPipe );
	qvkCmdPushConstants( cb, sc.gdPipeLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, pushSize, push );
	qvkCmdDraw( cb, 3, 1, 0, 0 );
	vk.cmd->last_pipeline = VK_NULL_HANDLE;
}
