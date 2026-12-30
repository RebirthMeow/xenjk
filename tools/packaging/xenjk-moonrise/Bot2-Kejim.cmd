@echo off
rem CTF on Kejim against seven Bot2 bots: you play for red; red and blue each have a strafe-hopping flag runner.
rem Your own game hosts the match (a listen server), as in Create Game. Needs the community map ctf_kejim.pk3 in
rem GameData\base (not included). Extra arguments are passed on.
rem The runners' learned hops are kept between games. The first game starts from the packaged ones, and so does the
rem next one after the file has passed 3.7 MB (about 20,000 hops), which keeps the bots' planning time bounded.
set "SEED=%~dp0xenjk\bot2-server\seed\mp_ctf_kejim_-1301924053_g750_s250.txt"
set "HOPS=%~dp0xenjk\bot2-graph\mp_ctf_kejim_-1301924053_g750_s250.txt"
if not exist "%HOPS%" copy "%SEED%" "%HOPS%" >nul
for %%F in ("%HOPS%") do if %%~zF GTR 3700000 copy /y "%SEED%" "%HOPS%" >nul
call "%~dp0XenJK.cmd" +exec bot2-server/kejim.cfg %*
