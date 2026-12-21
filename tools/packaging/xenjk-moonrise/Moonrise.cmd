@echo off
rem Starts XenJK straight into the Moonrise waterfall garden. The engine's default picture settings are its best
rem ones, and the map sets its own look while it is loaded. Extra arguments are passed on.
call "%~dp0XenJK.cmd" +devmap rt_waterfall %*
