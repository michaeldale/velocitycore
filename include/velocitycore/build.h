#ifndef VELOCITYCORE_BUILD_H
#define VELOCITYCORE_BUILD_H

/* The build scripts will pass the commit in here. */
#ifndef VC_BUILD_ID
#define VC_BUILD_ID "dev-unversioned"
#endif

/*
 * The single source of the product version. Keep the string and the three
 * numbers in step; scripts\check-tree.ps1 compares them with each other, the
 * changelog and the README.
 *
 * This is not the version of the programming interface, which will have its
 * own number and change less often.
 */
#define VC_VERSION_MAJOR 0
#define VC_VERSION_MINOR 1
#define VC_VERSION_PATCH 1
#ifndef VC_VERSION_STRING /* build.ps1 -Version gives another, for update tests */
#define VC_VERSION_STRING "0.1.1"
#endif

#endif
