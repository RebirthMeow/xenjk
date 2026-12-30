# XenJK + Moonrise package scripts

The launchers and the Bot2 Kejim server files shipped in the release zip (`GameData\` layout). The engine, renderer
and game DLLs in the zip are built from the release's tagged commit; the packs are built by the tools in this
repository. `xenjk\mpdefault.cfg` in the zip is the stock `mpdefault.cfg` followed by these defaults, which run before
the player's own `openjk.cfg`:

```
seta r_mode "-2"
seta r_fullscreen "1"
seta s_UseOpenAL "1"
seta s_alHRTF "0"
```

`Bot2-Kejim.cmd` is a listen server: the player's own game hosts the match, so the zip needs no PowerShell and starts no
hidden process (Defender flagged the 2026-12-29 zip, which had both). Its files go here in the zip:

| In the zip, under `GameData\xenjk` | What |
|---|---|
| `bot2-server\kejim.cfg` | the match settings |
| `bot2-server\seed\*_g750_s250.txt` | the learned hops a first game starts from |
| `bot2-graph\*.guide` | the guide goals (this folder must exist: the launcher copies the hops into it) |
| `scripts\kejim_*.bot`, `botfiles\kejim_*.jkb` | the bots |
