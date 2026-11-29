@echo off
rem Solo with the 1.06 update build (the development build on E:, see run_lan_106.bat for multiplayer).
rem Shader variant recording (RSX_VARIANT_LOG, toolkit patch #84) is on by default: every shader variant the game makes the
rem backend compile is added to <RSX_SHADER_CACHE>\variants.bin (F:\Jeux\PS3\_recomp\BCES00484\shader_cache). Play every
rem circuit once, each with a race (docs\journal\2026-11-29.md "20 h-21 h"); scripts\variants_list.py reads the file.
set "PORT_V106=1"
call "%~dp0run.bat" %*
