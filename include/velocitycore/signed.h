#ifndef VELOCITYCORE_SIGNED_H
#define VELOCITYCORE_SIGNED_H

/*
 * What the update code needs beside types.h. Not in types.h, because the driver is
 * built with that one, and a new name there alone moves its data about.
 */
#include "velocitycore/types.h"

typedef signed long vc_s32;

#define VC_FALSE ((vc_u16)0u)
#define VC_TRUE ((vc_u16)1u)

#endif
