@echo off
rem CTF on Kejim against seven Bot2 bots: you join red; red and blue each have a strafe-hopping flag runner.
rem The bots run in a hidden XenJK server (127.0.0.1 only), which ends when you quit. Needs the community map
rem ctf_kejim.pk3 in GameData\base (not included). Add -Log to keep the server log in xenjk\bot2-server\home\xenjk.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0xenjk\bot2-server\play_bots.ps1" %*
