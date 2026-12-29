/*
 * The Ed25519 public key that VCUPDATE.EXE trusts for new releases. Its private half
 * signs them (scripts\sign-release.ps1) and is never in the repository.
 *
 * Michael made it on 29 Dec 2026 and has the private half. If it is empty, VCUPDATE
 * refuses every update. Do not put a made-up value here: with some of them anybody can
 * make a signature that passes.
 *
 * A program trusts only the key it was built with. To change the key, release a version
 * with the new one that is still signed with the old one.
 */
#ifndef VELOCITYCORE_RELEASE_KEY_H
#define VELOCITYCORE_RELEASE_KEY_H

/* Its private half is in tests\host\test_signed.c, so anybody can sign with it. Only
 * build.ps1 -TestUpdates makes a program that trusts it. */
#define VC_RELEASE_TEST_KEY_HEX "0d5bc9c8147ed94a60af9e1dda13b7f885523d85e42e7bf7fbc0889479709956"

#ifdef VC_TEST_UPDATES
#define VC_RELEASE_PUBLIC_KEY_HEX VC_RELEASE_TEST_KEY_HEX
#else
#define VC_RELEASE_PUBLIC_KEY_HEX "6a8dd28a41106cce7b1995e0cfc9c43b131781cfe31e9f6018a9656b2d6fb7b1"
#endif

#endif
