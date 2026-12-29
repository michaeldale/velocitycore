# The panel can send a report, and shows all of it first

Status: accepted
Date: 2026-12-29

## Context

The second of the two buttons in section 6 of the [driver plan](../plans/multi-core-driver.md). Until now a tester had to
save `VCREPORT.TXT` and open an issue on GitHub with it. The update server already takes reports for Velocity9x.

## Decision

- **"Send report" in the panel** writes a new `VCREPORT.TXT` and starts `VCUPDATE.EXE /report`, so that is still the only
  program here that uses the network.
- **The window shows the whole report** and has a box for what happened, which can stay empty. Nothing is sent until "Send
  report" is pressed there. It says where it goes, who can read it, and that the connection is not encrypted.
- **What the person writes goes in the body,** in front of the report. The server also takes it in the address, but
  addresses end up in the logs of servers and proxies. The server takes it out of the report again for its list.
- **A report is never sent twice by itself.** If no answer comes after it may have arrived, the window says so and does not
  try another way. With WinInet the body therefore goes in a step of its own after the connection is there
  (`HttpSendRequestEx`, Internet Explorer 4 or later; without it Winsock is used). The first version judged by WinInet's
  error numbers instead, and said "it may have arrived" when there was no server at all.
- **The server's code to quote,** such as V9X-4F7K2Q, is shown, can be copied, and is kept in `VCUPDATE.LOG`. The key to add
  more files is not used and not kept.
- At most 60,000 bytes are shown and sent, which an edit box of Windows 98 can hold. A report is about 5,000.

- **The report names the graphics cards that are in the computer now,** with vendor and device ID (Michael, 29 Dec 2026),
  because Velocity9x is the first program meant to use the cores. The panel reads them from Windows' list of running
  devices (`HKEY_DYN_DATA`), not from the registry's list of all devices ever seen. The slot and the maker's number are left
  out.

## Tested

- **Windows 98 SE in QEMU** (`run-report.ps1`, 23 checks, all passed), with WinInet and with Winsock, against a made-up
  server: the panel's report and one of 50 KB arrive byte for byte, once, but for zero bytes, which the server would refuse
  and which become `?`. The address holds only the program and the file name. No answer, a refusal with its reason, an answer
  from something else, a wrong code and no server are each told apart.
- **The window**, by hand in the same guest: opening it from the panel sends nothing. Two lines written in it arrived, and
  the code was pasted into Notepad.
- **Updates still work** after the change to the shared network code (`run-update.ps1`).
- **What a report has in it** was read for one from the i5-4570: hardware, versions and test results, and no names, paths or
  network addresses.

- **From a real computer to the real server**, with Michael's OK: the HP t630 with build dbf41787 sent one from the panel's
  button. The server kept it byte for byte as V9X-RYYF12, a test report that can be deleted. Its list showed
  no version or hardware for it. The server's plugin now reads them from these reports too (`v9x_update_checker`,
  `v9xu_parse_velocitycore_report`).

- **The graphics card** was right on the i5-4570 (Intel HD 4600), the HP t630 (Radeon R7E) and in QEMU. No computer with two
  cards was tried.

## Not tested

- A modem, and Windows other than 98 SE.
