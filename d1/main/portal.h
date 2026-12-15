/* D1: Warpdrive. Portals: a pair per player, two openings in walls that join up. See portal.c. */

#ifndef _PORTAL_H
#define _PORTAL_H

#include "vecmat.h"
#include "object.h"

#define PORTAL_BLUE     0
#define PORTAL_ORANGE   1
#define PORTAL_ENDS     2

#define PORTAL_RADIUS   (F1_0*6)

typedef struct portal
{
	int active;
	short seg;          // the segment whose wall it's on
	vms_vector pos;     // its middle, on the wall
	vms_matrix orient;  // fvec points out of the wall, into the room
} portal;

const portal *portal_get(int pnum, int end);
extern int Portal_warps; // times this player's ship has gone through one, this level

void portals_new_level(void);
void portals_clear(int pnum);                   // take a player's pair away, here only
void portals_drop_own(void);                    // take this player's pair away, for everyone
void portals_frame(void);                       // once a frame: the keys, and keeping others up to date
int  portal_place(int end);                     // put one of this player's where the ship is pointing
void portals_render(void);                      // this player's own; nobody else's are ever drawn

// The ship has hit a wall: if there's a portal there, it goes through and this returns 1. start_pos (where the ship was
// when the frame began) is moved along with it, as physics works out speeds from it.
int portal_warp_object(object *obj, const vms_vector *wall_norm, vms_vector *start_pos);

#ifdef NETWORK
void multi_do_portals(const ubyte *buf);
void multi_do_portal_warp(const ubyte *buf);
#endif

#ifdef PORTAL_TEST
void portaltest_pilot(void);
void portaltest_start(void);
void portaltest_frame(void);
void portaltest_press_enter(void);
void portaltest_hit(int objnum); // physics.c
void portaltest_stopped(int fate, int count, double from, double to, int objnum, double left); // physics.c
int  portaltest_on(void);
#endif

#endif
