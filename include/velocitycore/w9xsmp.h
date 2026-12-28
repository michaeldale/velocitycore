#ifndef VELOCITYCORE_W9XSMP_H
#define VELOCITYCORE_W9XSMP_H

#include "velocitycore/select.h"

/*
 * w9xSMP starts the spare cores from DOS, before Windows, and leaves the block
 * it talks to them through in DOS memory. Its VxD is loaded only while a game
 * runs, so the block is the one sign that is always there. Plain C, given the
 * function that reads physical memory, so the host tests run the driver's code.
 */

/* The physical address of a block whose cores are in use, or 0. */
vc_u32 vc_find_w9xsmp(vc_read_fn read);

/* Does the block at this address still hold cores? 0 once all have stopped. */
int vc_w9xsmp_holds(vc_read_fn read, vc_u32 region);

#endif
