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
