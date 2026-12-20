# Audio: OpenAL Soft with the maps' EAX rooms, and a sturdier software mixer

## What it does

**OpenAL Soft, opt-in.** `s_UseOpenAL 1` (latched, off by default) plays sound through OpenAL Soft, loaded at run
time from `s_alDriver` (`soft_oal.dll`). Creative's `OpenAL32.dll` wrapper is refused. If the library is missing or
anything fails at startup, the software mixer plays as before. The stock OpenAL path was revived rather than
replaced with a new backend.

- **Same reach.** Distance falloff matches the software mixer for each channel class, so sounds carry exactly as far
  as before. Doppler is off.
- **Headphones.** `s_alHRTF 1` turns on OpenAL Soft's HRTF. `-1` lets OpenAL Soft decide, and `s_alDevice` picks
  the output device.
- **Your own sounds.** With HRTF on, `s_alHRTFSelf 0` (default) plays your own sounds, your saber's hum, the
  announcer and global voices down the middle without the head filter, as the software mixer does; `1` filters them
  too. "Your own" follows the player you view, so it holds when you spectate, follow or play a demo.
- **Sample rate.** Buffers upload at 44.1 kHz. OpenAL Soft resamples the output and limits it.
- **Recording.** A video recording (`cl_avi`) switches to the software mixer, which writes the video's sound, and
  switches back when the recording ends.

**The maps' room reverb.** Stock JKA shipped EAX 4 room data for its maps (`eagle/<map>.eal`) but only played it on
Creative hardware, through the closed 32-bit `EaxMan.dll`. `tools/sound/make_rooms.py` converts each `.eal` once,
offline, into `sound/rooms/<map>.rooms`. Each file holds every room's reverb, the doorways between rooms, and a room
id for each 32-unit grid cell. At run time, `snd_al_rooms.cpp` does what the stock code did with EaxMan, through EFX:

- **Three reverb slots.** They hold the listener's room and the two rooms whose doorways are nearest. The
  neighbouring rooms are panned toward their doorways. Each sound goes to its own room's slot, 1000 mB quieter when
  that is not the listener's room.
- **Underwater.** One underwater reverb, plus a low-pass on every sound.
- **Changes from stock.** Rooms fade in and out over `s_alRoomsFade` instead of switching, and the announcer and
  global voice channels stay dry.
- **Not carried over.** EaxMan's per-sound obstruction and occlusion by walls is left out, because it changes what
  players hear through cover.
- **Maps with no room data.** They can take a reverb preset from `s_alRoomsPreset` or from a cgame ambience zone
  (`reverb <set> <preset>`).

The room data loads on any server and in demo playback, not only on a listen server. A `.rooms` file from a
server's packs is size-, count- and range-checked before it is used.

`s_alRooms 0` turns the reverb off, and `s_alRoomsDebug 1` prints the listener's room as it changes.

**Software mixer fixes.** These run with or without OpenAL:

- **Voice stealing.** It never takes the protected slot 0, and looping sounds get voices loudest first, so a crowd
  of quiet loops cannot take every channel. `soundinfo` counts the sounds that were cut to start another.
- **Doppler off by default** (`s_doppler 0`). The stock Doppler used squared distances, so a close, fast loop such as
  a passing rocket jumped up to 50x in pitch.
- **Steadier timing.** The mixer clock counts the samples the device has consumed, instead of inferring wraps of
  the ring buffer. `soundinfo` reports underruns and how long each paint holds the device.
- **Sturdier WAV loading.** Damaged or truncated WAVs and odd sample widths fail cleanly instead of reading past the
  file, and resampling uses an exact step.
- **Footsteps.** They play on their own channel at the foot, never the same sample twice in a row.
- **Music.** MP3 streams no longer overrun their buffer.

## Take this piece

| Piece | Files | Hooks |
|---|---|---|
| Loader | `codemp/client/snd_qal.cpp/h` | `S_Init` in `snd_dma.cpp` |
| Rooms | `codemp/client/snd_al_rooms.cpp/h`, `snd_al_presets.h` | the AL listener and source updates in `snd_dma.cpp` |
| Room data | `tools/sound/make_rooms.py`, `eal_extract.cpp`, `gen_presets.py` | offline |
| Headers | `lib/openal-soft/include/AL/` (OpenAL Soft 1.25.2) | |

## Do it yourself

1. Get OpenAL Soft's Windows build and put `soft_oal.dll` beside the exe. The repository ships no binaries (see
   `lib/VENDORED.md`).
2. Build `tools/sound/eal_extract` (32-bit, because it loads `codemp/EaxMan.dll`).
3. Run `python tools/sound/make_rooms.py --base <GameData/base> --extract <eal_extract.exe> --eaxman <EaxMan.dll>
   --out <folder>`. The `.rooms` files come from your own game files, so they are not committed. Pack them under
   `sound/rooms/`.
4. Set `s_UseOpenAL 1` and restart the sound system.

## Limits

- OpenAL is opt-in, and the default is still the software mixer.
- Per-sound occlusion by walls is deliberately not carried over.
- Windows is the only platform built here.
