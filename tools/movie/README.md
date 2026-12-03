# Movie clips from demos

Movie mode (`cg_movie 1`, [`codemp/cgame/cg_movie.c`](../../codemp/cgame/cg_movie.c)) draws a demo for a video: no
HUD but the kill feed, chat and centre prints; stock player models replaced from a list; a kill cam that cuts to each
victim in slow motion; client-made gore; a cloth flag. `record_clips.py` turns a folder of demos into videos with it,
one game launch per take, through the engine's ffmpeg capture (`cl_video*`).

| File | What it is |
|---|---|
| `record_clips.py` | the recorder |
| `example_home/` | a movie home folder to copy and edit |
| `make_flag.py` | builds the cloth CTF flag pack (`models/flags/xen_flag`) that `cg_movieFlag 1` draws |

## Set up

1. Build or install xenjk with this cgame and rd-vulkan, and put `ffmpeg` on `PATH` (the engine's capture and the
   name card both use it). The name card also needs Pillow (`pip install pillow`).
2. Copy `example_home` to `<GameData>/movie`. The game runs with that folder as its home (`fs_homepath`), so your
   normal `base/openjk.cfg` is read for graphics and controls but never written.
3. Put demos in `<GameData>/base/demos/good_clips` (or pass `--clips-dir`).
4. Edit the copy:
   - `base/movie.cfg`: everything movie mode does, as cvars (every `cg_movie*` is in
     [docs/xenjk-cvars.md](../../docs/xenjk-cvars.md));
   - `base/movie_models.txt`: the models stock or missing player models are drawn as;
   - `shooters.tsv`, `victims.tsv`: who wears which model, and the name on the card (optional);
   - `recorder.json`: render quality, window size, sound level and the card's look (optional; the defaults are in
     `record_clips.py`);
   - `base/shaders/xen_movie.shader`: the outline and absorb shaders movie mode uses.

## Record

```
python tools/movie/record_clips.py                       every demo not yet recorded
python tools/movie/record_clips.py f0006 f0045           demos whose names start with these
python tools/movie/record_clips.py --size 1920x1080 --killcam off --out D:/clips
```

`--gamedata`, `--home`, `--exe` and `--clips-dir` point it elsewhere; `--show` keeps the game window on screen
(otherwise it is moved off the desktop and never takes the focus). Each demo gives `<demo>.mp4` and
`<demo> killcam.mp4`. A small first pass logs the kills (`cg_movieKillLog`), because a demo cannot look ahead; the
kill cam take is then told when each kill happens (`cg_movieKills`). A demo with no kill by the viewed player gets a
`<demo> killcam.none` note instead of a kill cam take.

## How people get their models

- The demo's own player: `shooters.tsv` (`@pov = model` for that take).
- Victims: the first pass prints each victim's client number and name; a `victims.tsv` row for that demo, or a `*`
  row with that name, pins them (`#N = model`).
- Everyone else on a stock or missing model: one model from `movie_models.txt`, picked by name, so the same name gets
  the same model in every clip.

The tables hold player names, so keep your own copies out of version control; the ones in `example_home` are made up.
