@echo off
rem Builds the samples with MinGW GCC (i686, MSVCRT), from the zip for programmers.
gcc -O2 -march=i586 -fno-tree-loop-distribute-patterns -static-libgcc -s -I../include -o blur.exe blur.c ../lib/libvelcore.a
if errorlevel 1 goto end
gcc -O2 -march=i586 -fno-tree-loop-distribute-patterns -static-libgcc -s -I../include -o mixer.exe mixer.c ../lib/libvelcore.a
if errorlevel 1 goto end
gcc -O2 -march=i586 -fno-tree-loop-distribute-patterns -static-libgcc -s -mwindows -I../include -o vcdemo.exe vcdemo.c ../lib/libvelcore.a
if errorlevel 1 goto end
gcc -O2 -march=i586 -static-libgcc -s -o drvjob.exe drvjob.c
:end
