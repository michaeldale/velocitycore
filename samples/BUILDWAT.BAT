@echo off
rem Builds the samples with Open Watcom, from the zip for programmers.
wcl386 -zq -bt=nt -l=nt -s -ox -i=..\include blur.c ..\lib\velcore.lib
if errorlevel 1 goto end
wcl386 -zq -bt=nt -l=nt -s -ox -i=..\include mixer.c ..\lib\velcore.lib
if errorlevel 1 goto end
wcl386 -zq -bt=nt -l=nt_win -s -ox -i=..\include vcdemo.c ..\lib\velcore.lib
if errorlevel 1 goto end
wcl386 -zq -bt=nt -l=nt drvjob.c
:end
