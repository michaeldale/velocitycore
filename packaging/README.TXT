VelocityCore @VERSION@, test version
Build @BUILD@

Windows 95, 98 and Me use one processor core, however many there are.
VelocityCore starts the others, for programs written for it. It does not make
existing programs or games faster.

PLEASE READ FIRST

  This is a test version for Windows 98 Second Edition. So far it has run in
  virtual machines and on three real computers (Intel Core i5-4570, Atom N280,
  AMD GX-420GI). On another it can lock up Windows.
  Use a computer whose contents you can lose, or make a backup first.

  Not tested: KernelEx, and sleep on a real computer.

  Do not use it together with GLSMP.VXD (Glidulator), smp.vxd, APEMU or
  w9xSMP. If one of them has the cores, VelocityCore leaves them alone.

INSTALL

  1. Copy this folder to the hard disk.
  2. Run VCSETUP.EXE and answer Yes.
  3. Open VelocityCore from the Start menu, under Programs.

  To update, press "Check for updates" in the panel, or run the new
  VCSETUP.EXE. If VelocityCore is running, the new driver is put in place and
  starts after Windows restarts. "VCSETUP /list" writes VCSETUP.LOG, which names
  the driver running and the one on disk.

  The panel shows how many extra cores were found. They sleep until a program
  needs them. With one core there is nothing to start. That is not an error.
  If the processor has hyperthreading, such as an Atom, choose "Use all" under
  Hyperthreads and press Apply to try it.

TEST

  1. In the panel, press Test. It takes about half a minute.
  2. Run VCDEMO.EXE. Press 1, 2 and 3. After 2 to 20 seconds the title shows the
     pictures drawn each second with one core, with jobs, and with core threads.
  3. In the panel, press Send report. It shows what it will send and sends
     nothing until you press Send there. Please write:
       - which computer or mainboard, and which processor
       - the three numbers from VCDEMO
       - anything that went wrong, and what you did just before it
     You get a code such as V9X-4F7K2Q. If you want an answer, open an issue at
     https://github.com/michaeldale/velocitycore/issues and quote the code.

  Without a network, press Save report, and open the issue from another
  computer with VCREPORT.TXT, from C:\Program Files\VelocityCore.

  The report has no names, files or addresses of yours.

LICENCE

  MIT. See LICENSE.TXT.

UPDATES

  "Check for updates" in the panel asks michaeldale.com.au for a newer version
  when you press it, and never by itself. It sends the version you have and
  nothing else. A new version is installed only if its signature is right.

REMOVE

  Control Panel, Add/Remove Programs, VelocityCore. No restart is needed.

IF WINDOWS LOCKS UP

  Switch the computer off and on. The cores are started by programs, never
  while Windows starts, so it should start normally. Then open the panel, take
  the tick away from "Use the extra cores" and press Apply, or remove it.

IF WINDOWS DOES NOT START

  Hold Ctrl while the computer starts and choose Safe mode. VelocityCore is not
  loaded there. Open Control Panel, System, Device Manager, System devices,
  and remove "VelocityCore multi-core driver".

  If Safe mode does not work either, choose Command prompt only and type
     DEL C:\WINDOWS\SYSTEM\VELCORE.VXD

OTHER PROGRAMS HERE

  VCTEST.EXE    the full test, with many options
  VCSURVEY.EXE  writes what the computer has to VCSURVEY.TXT. Changes nothing
  VELCORE.INF   to install by hand with Add New Hardware, Have Disk

FOR PROGRAMMERS

  The programming interface, version 1, is frozen as 0.1.0 had it: a program
  built for it works with this and later drivers. To write one, get
  VelocityCoreSDK-@VERSION@.zip from the same place as this.

This is unfinished work, for testing. Source and newer versions:
https://github.com/michaeldale/velocitycore
