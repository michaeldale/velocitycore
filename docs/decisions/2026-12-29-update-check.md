# The panel can check for updates, and installs only what is signed

Status: accepted
Date: 2026-12-29

## Context

The plan (section 6 of the [driver plan](../plans/multi-core-driver.md)) wanted two buttons in the panel, as
Velocity9x has: check for updates, and send a report. 0.1.1 is public, and anyone who has it must update by hand
once. This record is about the first button. The report button is not built.

## Decision

- **"Check for updates" in the panel starts `VCUPDATE.EXE`,** the only VelocityCore program that uses the network. It
  says what it will send, and sends it when "Check now" is pressed: the installed version, to `michaeldale.com.au`.
  There are no checks in the background.
- **Trust comes from a signature, not the connection,** which is plain HTTP. `SIGNED.TXT` has the version, and the
  size and SHA-256 of the zip, under an Ed25519 signature. A version that is not newer is refused even if it is signed.
  The host in the server's addresses is ignored, so only one server is ever contacted.
- **The new version's own `VCSETUP.EXE /update` installs it.** Setup already updates safely, closes the panel, and
  keeps a newer version. It now also waits until `VCUPDATE.EXE` has ended, because it replaces that too.
- **Without a key it refuses.** `release_key.h` is empty until Michael makes a key (`new-signing-key.ps1`). A made-up key
  such as all zeros was ruled out: signatures for some such keys are easy to forge.
- **The update server is used as it is.** It wants `<app>-<version>-<family>.zip`, so the package is now
  `VelocityCore-<version>-win32.zip`, not `-test.zip`. It lists GitHub pre-releases as `beta`, so versions before 1.0 ask
  for `beta`, which has the stable ones too.
- **Test builds are separate.** `build.ps1 -TestUpdates` trusts a public test key and can be told another server. Its
  build text ends in `-testkey`. `package.ps1` does not use it.

## Where the code comes from

The signature, hash, unzip, release file and protocol code, and the design of the HTTP client, come from Velocity9x at
`122802f63`, which is GPL 3. Git shows Michael as the only author of those files. **He released them here under MIT
(Michael, 29 Dec 2026).** This covers those files only. The parts about graphics cards and reports were left out.

One fault was found on the way and not carried over: Velocity9x's Winsock client fails if the first piece it receives
is longer than 2 KB, because it reads up to 4 KB into a header buffer of 2 KB. It was read in the source, not seen to happen.

## Tested

- **Host:** 127 checks. The examples of FIPS 180-4 and RFC 8032, the signed file and a real package zip changed or cut
  short at many places, and names and addresses that must be refused.
- **Windows 98 SE in QEMU** (`run-update.ps1`, 21 checks, all passed). Refused, with no installed file changed: a changed
  signed file, a genuine file of a version that is not newer, a changed, short or long package, a missing signed file.
  With WinInet and with Winsock. Then an update from 0.1.2 to a 0.1.3 made for the test: every file was the new one, the
  new driver ran after a restart, it refused the same release again, and it was removed cleanly.
- **The window**, by hand in the same guest: the panel's button, the offer with its notes, the download, and setup's
  request for a restart. The build without a key said so and contacted nobody.
- **The driver did not change.** It is the same as the one of 769ab17, byte for byte, but for its build text. So the core
  and job tests were not run again. A name added to `types.h` had moved the driver's data, which is why the update code
  has `signed.h`.

## Not tested

- A release signed with the real key, and an update from the real server. *Done later on 29 Dec 2026, with 0.1.2:* on
  Windows 98 SE in QEMU, a build with the real key that says it is 0.1.1 updated from the real server, and its panel,
  updater and driver files were then the released ones. The new updater said it is the newest. The one of 0.1.2 said the
  same on the HP t630. Before the release the same update passed through a proxy, from a stand-in server.
- Installing an update on a real computer, a modem, Windows other than 98 SE, and Windows without Internet Explorer (Winsock was
  tried on a guest that has both).

## Before it works for anybody

1. Michael makes the key and keeps it safe, and its public half goes into `release_key.h`. *Done, 29 Dec 2026.*
2. A release is packaged, signed with `sign-release.ps1`, and put on GitHub with its `SIGNED.TXT`. *Done with 0.1.2.*
3. VelocityCore is added to the update server. *Done, 29 Dec 2026, with Michael's OK.*
4. The release is published there. *Done with 0.1.2, 29 Dec 2026.* 0.1.1 is not signed and has no update check.
