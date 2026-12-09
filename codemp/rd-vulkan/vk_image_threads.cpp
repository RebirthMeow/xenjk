/*
xenjk: groundwork for map-load image registration on worker threads (docs/renderer-threaded-image-load.md).

imgdecodetest <name>... | @<list file>: decodes each PNG / JPG / TGA both with its file-reading loader (LoadPNG,
LoadJPG, LoadTGA, on this thread) and with rd-common's from-memory decoder (R_DecodePNG / JPG / TGA) on worker
threads, several files at once, and compares size, outcome and every byte. The list file (read through the game's
file system, so a path relative to a search path, e.g. one in fs_homepath's base) holds one name per line.
*/
#include "tr_local.h"
#include <thread>
#include <vector>
#include <string>
#include <algorithm>

namespace {

struct decodeCase_t {
	std::string		name;
	byte			*file = NULL;
	long			len = -1;
	int				kind = 0;		// 1 png, 2 jpg, 3 tga
	imgDecoded_t	dec;
	double			decodeMs = 0.0;
};

int DecodeKind( const char *name ) {
	const char *ext = COM_GetExtension( name );
	if ( !Q_stricmp( ext, "png" ) ) return 1;
	if ( !Q_stricmp( ext, "jpg" ) || !Q_stricmp( ext, "jpeg" ) ) return 2;
	if ( !Q_stricmp( ext, "tga" ) ) return 3;
	return 0;
}

void DecodeOnWorker( decodeCase_t *c ) {
	const double t0 = R_SunProfNow();
	switch ( c->kind ) {
	case 1:	R_DecodePNG( c->file, (size_t)c->len, 0, NULL, &c->dec ); break;
	case 2:	R_DecodeJPG( c->file, (size_t)c->len, 0, NULL, &c->dec ); break;
	default:	R_DecodeTGA( c->file, (size_t)c->len, 0, NULL, &c->dec ); break;
	}
	c->decodeMs = R_SunProfNow() - t0;
}

struct decodeTotals_t {
	int		files, same, differ, missing, refused, legacySkipped;
	double	legacyMs, workerMs, wallMs;
};

// one batch: read on this thread, decode all at once on workers, then the loaders here, then compare
void DecodeBatch( std::vector<decodeCase_t> &batch, decodeTotals_t *t ) {
	std::vector<std::thread> workers;
	double t0;
	size_t i;

	for ( i = 0; i < batch.size(); i++ ) {
		decodeCase_t &c = batch[i];
		c.len = ri.FS_ReadFile( c.name.c_str(), (void **)&c.file );
	}
	t0 = R_SunProfNow();
	for ( i = 0; i < batch.size(); i++ ) {
		if ( batch[i].file && batch[i].len > 0 )
			workers.emplace_back( DecodeOnWorker, &batch[i] );
	}
	for ( i = 0; i < workers.size(); i++ )
		workers[i].join();
	t->wallMs += R_SunProfNow() - t0;

	for ( i = 0; i < batch.size(); i++ ) {
		decodeCase_t &c = batch[i];
		byte *pic = NULL;
		int w = 0, h = 0;

		t->files++;
		if ( !c.file || c.len <= 0 ) {
			ri.Printf( PRINT_ALL, "IMGDEC missing %s\n", c.name.c_str() );
			t->missing++;
			continue;
		}
		ri.FS_FreeFile( c.file );
		c.file = NULL;
		t->workerMs += c.decodeMs;
		// LoadTGA ends the map (ERR_DROP) on a header it refuses, and reads past the end of a short file: not run
		if ( c.kind == 3 && c.dec.status != IMGDEC_OK ) {
			ri.Printf( PRINT_ALL, "IMGDEC tga-refused %s: status %d, %s", c.name.c_str(), c.dec.status, c.dec.error );
			t->legacySkipped++;
			continue;
		}
		const double l0 = R_SunProfNow();
		switch ( c.kind ) {
		case 1:	LoadPNG( c.name.c_str(), &pic, &w, &h ); break;
		case 2:	LoadJPG( c.name.c_str(), &pic, &w, &h ); break;
		default:	LoadTGA( c.name.c_str(), &pic, &w, &h ); break;
		}
		t->legacyMs += R_SunProfNow() - l0;
		if ( !pic && c.dec.status != IMGDEC_OK ) {
			ri.Printf( PRINT_ALL, "IMGDEC both-refuse %s: status %d, %s\n", c.name.c_str(), c.dec.status, c.dec.error );
			t->refused++;
		} else if ( !pic || c.dec.status != IMGDEC_OK || w != c.dec.width || h != c.dec.height ) {
			ri.Printf( PRINT_ALL, "IMGDEC DIFFER %s: loader %s %dx%d, decoder status %d %dx%d %s\n", c.name.c_str(),
				pic ? "ok" : "refused", w, h, c.dec.status, c.dec.width, c.dec.height, c.dec.error );
			t->differ++;
		} else if ( memcmp( pic, c.dec.pic, (size_t)w * h * 4 ) ) {
			size_t at = 0;
			while ( pic[at] == c.dec.pic[at] )
				at++;
			ri.Printf( PRINT_ALL, "IMGDEC DIFFER %s: %dx%d, first byte apart at %d\n", c.name.c_str(), w, h, (int)at );
			t->differ++;
		} else {
			t->same++;
		}
		if ( pic )
			ri.Z_Free( pic );
		free( c.dec.pic );
		c.dec.pic = NULL;
	}
	batch.clear();
}

} // namespace

void R_ImgDecodeTest_f( void ) {
	const int BATCH = 8;
	std::vector<std::string> names;
	std::vector<decodeCase_t> batch;
	decodeTotals_t t;
	int i;

	if ( ri.Cmd_Argc() < 2 ) {
		ri.Printf( PRINT_ALL, "usage: imgdecodetest <name.png|jpg|tga>... | @<list file>\n" );
		return;
	}
	for ( i = 1; i < ri.Cmd_Argc(); i++ ) {
		const char *arg = ri.Cmd_Argv( i );
		if ( arg[0] != '@' ) {
			names.push_back( arg );
			continue;
		}
		char *text = NULL;
		if ( ri.FS_ReadFile( arg + 1, (void **)&text ) <= 0 || !text ) {
			ri.Printf( PRINT_ALL, "imgdecodetest: no list file %s\n", arg + 1 );
			continue;
		}
		std::string all( text );
		ri.FS_FreeFile( text );
		size_t pos = 0;
		while ( pos < all.size() ) {
			size_t end = all.find_first_of( "\r\n", pos );
			if ( end == std::string::npos ) end = all.size();
			if ( end > pos ) names.push_back( all.substr( pos, end - pos ) );
			pos = end + 1;
		}
	}
	memset( &t, 0, sizeof( t ) );
	for ( size_t n = 0; n < names.size(); n++ ) {
		decodeCase_t c;
		c.name = names[n];
		c.kind = DecodeKind( c.name.c_str() );
		if ( !c.kind ) {
			ri.Printf( PRINT_ALL, "IMGDEC skipped %s (not png, jpg or tga)\n", c.name.c_str() );
			continue;
		}
		batch.push_back( c );
		if ( (int)batch.size() == BATCH )
			DecodeBatch( batch, &t );
	}
	if ( !batch.empty() )
		DecodeBatch( batch, &t );
	ri.Printf( PRINT_ALL, "IMGDEC done: %d files, %d identical, %d DIFFER, %d refused by both, %d tga refused by the decoder"
		" (loader not run), %d missing; loaders %.0f ms, decoders %.0f ms on workers (%.0f ms wall, %d at once)\n",
		t.files, t.same, t.differ, t.refused, t.legacySkipped, t.missing, t.legacyMs, t.workerMs, t.wallMs, BATCH );
}

/*
=====================================================================================================================
r_imageThreads: map-load images read and decoded on worker threads (docs/renderer-threaded-image-load.md)

While the world's shaders load (tr.mapLoading) and while the render scene requests its textures (the scene window),
R_FindImageFile_Load asks R_ImageJobRequest first. On the main thread it finds the file as the synchronous path would
(a DDS beside the name, then the name's own loader, then jpg, png, tga) without opening anything (FS_LocateEntry), and
makes the image_t with its flags; its size comes at its finish. A worker reads the file's bytes (FS_ReadEntry: its own
handles, inflating a deflated pk3 entry) and decodes a PNG / JPG / TGA (R_Decode*). The main thread creates and
uploads the images in request order at the drain points (R_ImageJobsDrain), and before anything asks the VRAM budget
(R_ImageJobsBeforeVram), so admission sees every image in the order it does with workers off. A DDS the finish cannot
use, or a decode that fails, is loaded there as the synchronous path would after it (R_LoadImage); what that cannot
load either gets grey pixels and a warning, never a NULL image after the fact (the synchronous path's NULL).
r_imageThreads 0 is the synchronous path exactly; an engine without FS_LocateEntry / FS_ReadEntry acts as 0.
=====================================================================================================================
*/
#include <mutex>
#include <condition_variable>
#include <deque>
#include <atomic>

enum { IMGJOB_DDS, IMGJOB_PNG, IMGJOB_JPG, IMGJOB_TGA };

struct imageJob_s {
	image_t				*image;
	int					kind;
	fsEntryLoc_t		loc;
	char				name[MAX_QPATH];			// the image's
	char				fileName[MAX_QPATH + 8];	// the file read (the .dds, or the decoded one)
	imgFlags_t			flags;						// as requested (R_NewImage may add some)
	qboolean			mapLoading;					// tr.mapLoading at the request (picmip, grey scale)
	size_t				bytes;						// held while pending (file and pixels, estimated)
	size_t				vramBound;					// at most what its texture takes in VRAM (vk_vram.cpp's skip)
	std::atomic<bool>	done;
	bool				queued;						// handed to the workers (else dropped by a cancel before)
	// the worker's
	byte				*file;						// DDS: the file's bytes (malloc)
	imgDecoded_t		dec;						// PNG / JPG / TGA: the pixels (malloc)
	bool				readFailed;
	double				readMs, decodeMs;
};

static struct {
	std::mutex					lock;
	std::condition_variable		wake;		// a job queued, or quit
	std::condition_variable		finished;	// a job done
	std::deque<imageJob_s *>	todo;		// not started
	std::vector<std::thread *>	threads;
	bool						quit;
} s_jobs;

static std::deque<imageJob_s *>	s_pending;		// main thread: every unfinished job, in request order
static size_t					s_pendingBytes;
static size_t					s_pendingVram;		// the pending jobs' vramBound
static qboolean					s_sceneWindow;
static qboolean					s_finishing;	// inside R_ImageJobFinish: no drain from within
static imageJob_s				*s_finishingJob;	// the job R_ImageJobFinish holds (popped): freed by a cancel if an error leaves it
static qboolean					s_finishingMapLoading;	// tr.mapLoading before that finish, restored by a cancel

static void R_ImageJobRun( imageJob_s *job ) {
	double t0 = R_SunProfNow();

	job->file = (byte *)malloc( job->loc.size > 0 ? (size_t)job->loc.size : 1 );
	if ( !job->file || ri.FS_ReadEntry( &job->loc, job->file ) != 0 ) {
		free( job->file );
		job->file = NULL;
		job->readFailed = true;
	}
	const double t1 = R_SunProfNow();
	job->readMs = t1 - t0;
	if ( job->file && job->kind != IMGJOB_DDS ) {
		const size_t len = (size_t)job->loc.size;
		switch ( job->kind ) {
		case IMGJOB_PNG:	R_DecodePNG( job->file, len, 0, NULL, &job->dec ); break;
		case IMGJOB_JPG:	R_DecodeJPG( job->file, len, 0, NULL, &job->dec ); break;
		default:			R_DecodeTGA( job->file, len, 0, NULL, &job->dec ); break;
		}
		free( job->file );
		job->file = NULL;
		job->decodeMs = R_SunProfNow() - t1;
	}
}

static void R_ImageJobWorker( void ) {
	bool held = false;	// packs FS_ReadEntry keeps open for this thread: closed when the queue empties
	for ( ;; ) {
		imageJob_s *job;
		{
			std::unique_lock<std::mutex> l( s_jobs.lock );
			if ( held && s_jobs.todo.empty() && !s_jobs.quit ) {
				l.unlock();
				ri.FS_ReadEntryRelease();
				held = false;
				l.lock();
			}
			s_jobs.wake.wait( l, [] { return s_jobs.quit || !s_jobs.todo.empty(); } );
			if ( s_jobs.quit )
				break;
			job = s_jobs.todo.front();
			s_jobs.todo.pop_front();
		}
		R_ImageJobRun( job );
		held = true;
		{
			std::lock_guard<std::mutex> g( s_jobs.lock );
			job->done = true;
		}
		s_jobs.finished.notify_all();
	}
	if ( held )
		ri.FS_ReadEntryRelease();
}

// r_imageThreads -1: as many workers as the machine has threads less two, at most 6 (at least 1)
static int R_ImageThreadCount( void ) {
	if ( !r_imageThreads || !ri.FS_LocateEntry || !ri.FS_ReadEntry || !ri.FS_ReadEntryRelease )
		return 0;
	int n = r_imageThreads->integer;
	if ( n < 0 ) {
		const int hw = (int)std::thread::hardware_concurrency();
		n = MIN( MAX( hw - 2, 1 ), 6 );
	}
	return MIN( n, 16 );
}

static void R_ImageJobsStopThreads( void ) {
	{
		std::lock_guard<std::mutex> g( s_jobs.lock );
		s_jobs.quit = true;
	}
	s_jobs.wake.notify_all();
	for ( size_t i = 0; i < s_jobs.threads.size(); i++ ) {
		s_jobs.threads[i]->join();
		delete s_jobs.threads[i];
	}
	s_jobs.threads.clear();
	s_jobs.quit = false;
}

static void R_ImageJobFree( imageJob_s *job ) {
	free( job->file );
	free( job->dec.pic );
	if ( job->image && job->image->job == job )
		job->image->job = NULL;
	delete job;
}

static bool R_IsPow2( int v ) {
	return v > 0 && !( v & ( v - 1 ) );
}

// what the synchronous path does after its DDS lookup (R_FindImageFile_Load): R_LoadImage, its size refused unless a
// power of two. NULL: it would have returned no image
static byte *R_ImageJobLoadSync( imageJob_s *job, int *width, int *height ) {
	byte *pic = NULL;
	R_LoadImage( job->name, &pic, width, height );
	if ( pic && ( !R_IsPow2( *width ) || !R_IsPow2( *height ) ) ) {
		ri.Printf( PRINT_ALL, "Refusing to load non-power-2-dims(%d,%d) pic \"%s\"...\n", *width, *height, job->name );
		ri.Z_Free( pic );
		pic = NULL;
	}
	if ( r_loadProfile->integer )
		tr_loadProfCount[LOADPROF_IMGSYNC]++;
	return pic;
}

static void R_ImageJobFinish( imageJob_s *job ) {
	image_t *image = job->image;
	const qboolean prof = r_loadProfile->integer ? qtrue : qfalse;
	const qboolean mapLoading = tr.mapLoading;
	const double t0 = prof ? R_SunProfNow() : 0.0;
	byte *pic = NULL;			// malloc'd (a worker's)
	byte *zonePic = NULL;		// Z_Malloc'd (R_LoadImage's)
	int width = 0, height = 0;

	s_finishing = qtrue;
	s_finishingJob = job;
	s_finishingMapLoading = mapLoading;
	vk_staging_reserve( (VkDeviceSize)64 << 20 );	// (many images to a submit)
	tr.mapLoading = job->mapLoading;	// (vk_generate_image_upload_data's picmip reads it)
	if ( job->kind == IMGJOB_DDS ) {
		qboolean ddsDone = qfalse;
		if ( job->file ) {
			vk_staging_ring( qtrue );	// (a full buffer swapped for the spare: only around these uploads, so an error in
			ddsDone = R_DDSDeferFinish( image, job->fileName, job->name, job->flags, job->file, job->loc.size );
			vk_staging_ring( qfalse );	// the synchronous loaders below can't leave it on)
		}
		if ( ddsDone ) {
			free( job->file );
			job->file = NULL;
		} else {
			if ( job->readFailed )
				ri.Printf( PRINT_WARNING, "image: %s: reading failed\n", job->fileName );
			zonePic = R_ImageJobLoadSync( job, &width, &height );	// (the synchronous path's next step)
		}
	} else {
		const char *w, *nl;
		for ( w = job->dec.warnings; *w; w = nl + 1 ) {
			nl = strchr( w, '\n' );
			ri.Printf( PRINT_WARNING, "%.*s\n", (int)( nl - w ), w );
		}
		if ( job->dec.status == IMGDEC_OK && R_IsPow2( job->dec.width ) && R_IsPow2( job->dec.height ) ) {
			pic = job->dec.pic;	// (still the job's: R_ImageJobFree frees it, also after an error)
			width = job->dec.width;
			height = job->dec.height;
		} else {	// the loaders as the synchronous path runs them, with their messages
			zonePic = R_ImageJobLoadSync( job, &width, &height );
		}
	}
	if ( !image->handle ) {	// a decoded image, or grey
		if ( !pic && !zonePic ) {
			ri.Printf( PRINT_WARNING, "image: %s: no usable file, using grey\n", job->name );
			width = height = 64;
			free( job->dec.pic );	// (a refused decode's)
			job->dec.pic = (byte *)malloc( (size_t)width * height * 4 );	// (the job's, as above)
			pic = job->dec.pic;
			if ( pic )
				memset( pic, 128, (size_t)width * height * 4 );
		}
		byte *p = pic ? pic : zonePic;
		if ( p ) {
			image->width = width;
			image->height = height;
			if ( job->mapLoading && r_mapGreyScale->value > 0 )
				R_MapGreyScale( p, width, height );
			tr_imgProfCreate = prof;
			vk_staging_ring( qtrue );
			vk_upload_image( image, p );
			vk_staging_ring( qfalse );
			tr_imgProfCreate = qfalse;
		}
		if ( zonePic )
			ri.Z_Free( zonePic );
	}
	tr.mapLoading = mapLoading;
	s_finishingJob = NULL;
	s_finishing = qfalse;
	if ( prof ) {
		tr_loadProf[LOADPROF_IMGFINISH] += R_SunProfNow() - t0;
		tr_loadProfCount[LOADPROF_IMGFINISH]++;
		tr_loadProf[LOADPROF_IMGWREAD] += job->readMs;
		tr_loadProfCount[LOADPROF_IMGWREAD]++;
		if ( job->kind != IMGJOB_DDS ) {
			tr_loadProf[LOADPROF_IMGWDECODE] += job->decodeMs;
			tr_loadProfCount[LOADPROF_IMGWDECODE]++;
		}
	}
	s_pendingBytes -= MIN( s_pendingBytes, job->bytes );
	s_pendingVram -= MIN( s_pendingVram, job->vramBound );
	R_ImageJobFree( job );
}

// the oldest pending job, waited for and finished
static void R_ImageJobsFinishFront( void ) {
	imageJob_s *job = s_pending.front();
	if ( !job->done ) {
		const double t0 = r_loadProfile->integer ? R_SunProfNow() : 0.0;
		std::unique_lock<std::mutex> l( s_jobs.lock );
		s_jobs.finished.wait( l, [job] { return job->done.load(); } );
		l.unlock();
		if ( r_loadProfile->integer ) {
			tr_loadProf[LOADPROF_IMGWAIT] += R_SunProfNow() - t0;
			tr_loadProfCount[LOADPROF_IMGWAIT]++;
		}
	}
	s_pending.pop_front();
	R_ImageJobFinish( job );
}

qboolean R_ImageJobsPending( void ) {
	return s_pending.empty() ? qfalse : qtrue;
}

// every pending image created and uploaded, in request order (not from within a finish: its own order comes first)
void R_ImageJobsDrain( void ) {
	if ( s_finishing )
		return;
	while ( !s_pending.empty() )
		R_ImageJobsFinishFront();
	vk_staging_settle();	// (their copies complete before anything else is submitted)
}

// vk_vram.cpp: whether images are pending that a budget read could have to admit first (not from within a finish),
// and at most the VRAM they take
qboolean R_ImageJobsVramPending( size_t *bytes ) {
	*bytes = s_pendingVram;
	return ( s_finishing || s_pending.empty() ) ? qfalse : qtrue;
}

// vk_vram.cpp, before the budget is read: every image asked for before this is admitted first, as with workers off
void R_ImageJobsBeforeVram( void ) {
	if ( s_finishing || s_pending.empty() )
		return;
	const double t0 = r_loadProfile->integer ? R_SunProfNow() : 0.0;
	R_ImageJobsDrain();
	if ( t0 > 0.0 ) {
		tr_loadProf[LOADPROF_IMGVRAMDRAIN] += R_SunProfNow() - t0;
		tr_loadProfCount[LOADPROF_IMGVRAMDRAIN]++;
	}
}

// the jobs dropped (vk_delete_textures, shutdown, an error during a load): the images go with their caller
void R_ImageJobsCancel( void ) {
	{
		std::lock_guard<std::mutex> g( s_jobs.lock );
		for ( size_t i = 0; i < s_jobs.todo.size(); i++ )
			s_jobs.todo[i]->queued = false;
		s_jobs.todo.clear();
	}
	while ( !s_pending.empty() ) {
		imageJob_s *job = s_pending.front();
		s_pending.pop_front();
		if ( job->queued && !job->done ) {
			std::unique_lock<std::mutex> l( s_jobs.lock );
			s_jobs.finished.wait( l, [job] { return job->done.load(); } );
		}
		R_ImageJobFree( job );
	}
	if ( s_finishing ) {	// an error (ERR_DROP) left a finish midway: undo what it set and free its job
		vk_staging_ring( qfalse );
		tr_imgProfCreate = qfalse;
		tr.mapLoading = s_finishingMapLoading;
		if ( s_finishingJob )
			R_ImageJobFree( s_finishingJob );
	}
	s_finishingJob = NULL;
	vk_staging_ring( qfalse );
	s_pendingBytes = 0;
	s_pendingVram = 0;
	s_sceneWindow = qfalse;
	s_finishing = qfalse;
}

void R_ImageJobsShutdown( void ) {
	R_ImageJobsCancel();
	R_ImageJobsStopThreads();
}

// vk_scene.cpp's texture requests (R_SceneLoad) are deferred too
void R_ImageJobsSceneWindow( qboolean on ) {
	s_sceneWindow = on;
}

qboolean R_ImageJobsWanted( imgFlags_t flags ) {
	if ( !( tr.mapLoading || s_sceneWindow ) || !vk.active || !( flags & IMGFLAG_MIPMAP )
		|| ( flags & ( IMGFLAG_CUBEMAP | IMGFLAG_ARRAY | IMGFLAG_STORAGE ) ) )
		return qfalse;
	return R_ImageThreadCount() > 0 ? qtrue : qfalse;
}

// the synchronous path is taken for one inside the window: what is pending is created first, to keep the order
void R_ImageJobsSyncFallback( void ) {
	R_ImageJobsDrain();
	if ( r_loadProfile->integer )
		tr_loadProfCount[LOADPROF_IMGSYNC]++;
}

static void R_ImageJobQueue( imageJob_s *job ) {
	const size_t cap = sizeof( void * ) > 4 ? (size_t)1024 << 20 : (size_t)192 << 20;
	const int want = R_ImageThreadCount();

	while ( !s_pending.empty() && s_pendingBytes + job->bytes > cap )	// held bytes: the oldest go first
		R_ImageJobsFinishFront();
	if ( (int)s_jobs.threads.size() != want && s_pending.empty() ) {
		R_ImageJobsStopThreads();
		for ( int i = 0; i < want; i++ )
			s_jobs.threads.push_back( new std::thread( R_ImageJobWorker ) );
	}
	job->image->job = job;
	job->queued = true;
	s_pending.push_back( job );
	s_pendingBytes += job->bytes;
	s_pendingVram += job->vramBound;
	{
		std::lock_guard<std::mutex> g( s_jobs.lock );
		s_jobs.todo.push_back( job );
	}
	s_jobs.wake.notify_one();
}

/*
On the main thread, inside the window (R_ImageJobsWanted): qtrue with *out the pending image, or NULL when there is no
file at all (as the synchronous path finds); qfalse: load it synchronously (R_ImageJobsSyncFallback first).
*/
qboolean R_ImageJobRequest( const char *name, imgFlags_t flags, uint32_t type, image_t **out ) {
	static const int kinds[3] = { IMGJOB_JPG, IMGJOB_PNG, IMGJOB_TGA };	// R_ImageLoader_Init's order
	static const char *exts[3] = { "jpg", "png", "tga" };
	char stripped[MAX_QPATH], cand[MAX_QPATH + 8];
	fsEntryLoc_t loc;
	int len, i, own = -1;

	*out = NULL;
	if ( !name || !name[0] || name[0] == '*' || strlen( name ) >= MAX_QPATH || R_StreamPath( name )
		|| !Q_stricmpn( name, "models/players/", 15 ) )
		return qfalse;
	// finished ones go now (their memory, and their uploads overlap the rest)
	while ( !s_pending.empty() && s_pending.front()->done )
		R_ImageJobsFinishFront();
	// (imgreq: from here)
	const double t0 = r_loadProfile->integer ? R_SunProfNow() : 0.0;

	imageJob_s *job = NULL;
	if ( r_ddsTextures && r_ddsTextures->integer ) {	// R_LoadDDSImage's whole read
		COM_StripExtension( name, cand, sizeof( cand ) );
		Q_strcat( cand, sizeof( cand ), ".dds" );
		len = ri.FS_LocateEntry( cand, &loc );
		if ( len == -2 )
			return qfalse;
		if ( len >= 0 ) {
			job = new imageJob_s();
			job->kind = IMGJOB_DDS;
			job->bytes = (size_t)len;
			job->vramBound = (size_t)len * 2;	// (its levels as in the file; twice, for any it is given)
		}
	}
	if ( !job ) {	// R_LoadImage's order: the name's own loader, then each other one
		const char *ext = COM_GetExtension( name );
		for ( i = 0; i < 3; i++ ) {
			if ( !Q_stricmp( ext, exts[i] ) )
				own = i;
		}
		COM_StripExtension( name, stripped, sizeof( stripped ) );
		for ( int pass = -1; pass < 3 && !job; pass++ ) {
			const int k = pass < 0 ? own : pass;
			if ( k < 0 || ( pass >= 0 && k == own ) )
				continue;
			if ( pass < 0 )
				Q_strncpyz( cand, name, sizeof( cand ) );
			else
				Com_sprintf( cand, sizeof( cand ), "%s.%s", stripped, exts[k] );
			len = ri.FS_LocateEntry( cand, &loc );
			if ( len == -2 )
				return qfalse;
			if ( len < 0 )
				continue;
			job = new imageJob_s();
			job->kind = kinds[k];
			job->bytes = (size_t)len * 6;	// (its pixels: an estimate until decoded)
			job->vramBound = (size_t)len * 64;	// (RGBA with levels from a file compressed up to ~48:1; more, rarely)
		}
	}
	if ( !job ) {
		if ( t0 > 0.0 )
			tr_loadProf[LOADPROF_IMGREQ] += R_SunProfNow() - t0;
		return qtrue;	// no file: as the synchronous path finds
	}
	job->loc = loc;
	Q_strncpyz( job->name, name, sizeof( job->name ) );
	Q_strncpyz( job->fileName, cand, sizeof( job->fileName ) );
	job->flags = flags;
	job->mapLoading = tr.mapLoading;
	job->done = false;
	job->image = R_NewImage( name, 0, 0, flags, 0, type );	// (its size and format at its finish)
	if ( t0 > 0.0 ) {	// (what the queue waits for is imgwait and imgfinish's)
		tr_loadProf[LOADPROF_IMGREQ] += R_SunProfNow() - t0;
		tr_loadProfCount[LOADPROF_IMGREQ]++;
	}
	R_ImageJobQueue( job );
	*out = job->image;
	return qtrue;
}

/*
imagehashes <file>: every image's name, size, upload size, format, levels, layers and r_imageHash hash, sorted by name,
written under fs_homepath (compare two loads, r_imageThreads 0 and N, with r_imageHash 1 from before the map loads)
*/
void R_ImageHashes_f( void ) {
	std::vector<const image_t *> list;
	std::string out;
	char line[MAX_QPATH + 160];

	if ( ri.Cmd_Argc() != 2 ) {
		ri.Printf( PRINT_ALL, "usage: imagehashes <file>\n" );
		return;
	}
	R_ImageJobsDrain();
	for ( int i = 0; i < tr.images.count; i++ )
		if ( tr.images.items[i] )
			list.push_back( tr.images.items[i] );
	std::sort( list.begin(), list.end(), []( const image_t *a, const image_t *b ) { return Q_stricmp( a->imgName, b->imgName ) < 0; } );
	for ( size_t i = 0; i < list.size(); i++ ) {
		const image_t *im = list[i];
		Com_sprintf( line, sizeof( line ), "%s %d %d %d %d %d %u %u %016llx\n", im->imgName, im->width, im->height, im->uploadWidth,
			im->uploadHeight, im->internalFormat, im->mipLevels, im->layers, (unsigned long long)im->uploadHash );
		out += line;
	}
	ri.FS_WriteFile( ri.Cmd_Argv( 1 ), out.c_str(), (int)out.size() );
	ri.Printf( PRINT_ALL, "imagehashes: %d images to %s%s\n", (int)list.size(), ri.Cmd_Argv( 1 ),
		r_imageHash->integer ? "" : " (r_imageHash 0: no hashes)" );
}
