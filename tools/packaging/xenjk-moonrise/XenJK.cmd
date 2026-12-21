@echo off
rem XenJK launcher: the engine is in xenjk-bin, the game code and packs in the xenjk mod folder.
rem fs_stockUi 1: menus come from the stock game, not from a menu mod in base (NewMod, JA+).
rem Settings and screenshots are written to the xenjk folder; the defaults are in xenjk\mpdefault.cfg. Extra arguments are passed on, e.g. XenJK.cmd +map mp/ffa3
cd /d "%~dp0xenjk-bin"
start "" xenjk.x86_64.exe +set fs_basepath "%~dp0." +set fs_homepath "%~dp0." +set fs_game xenjk +set fs_stockUi 1 +set cl_renderer rd-vulkan %*
