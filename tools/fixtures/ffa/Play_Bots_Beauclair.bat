@echo off
rem Free-for-all on the whole of Beauclair (w3_city) against four Bot2 FFA hunters. Everyone spawns with the rocket
rem launcher and 999 rockets; no pickups, no stock bots. The hunters run in a hidden local server
rem (bin64\xenjkded.x86_64.exe, 127.0.0.1 only) with its own game DLL, bot2-server\ffa\jampgamex86_64.dll; the installed
rem base\jampgamex86_64.dll is untouched. The first launch builds the city's graph (about half a minute before the game
rem opens); later launches load it. The server ends when you quit.
rem Files: bot2-server\ffa\ (settings w3_city_ffa.cfg, the hunters' bot file, the game DLL), bot2-server\play_ffa.ps1;
rem the server writes only bot2-server\home-ffa.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0bot2-server\play_ffa.ps1"
