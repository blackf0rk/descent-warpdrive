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

// portaldraw.c
void portals_render(void);                      // this player's own; nobody else's are ever drawn
void portal_flash_at(const portal *p);          // a ship has gone through this end: everyone sees that, whoever's it is
int  portal_clear_line(const vms_vector *eye, int seg, const vms_vector *to); // portal.c: is there no wall between?
void portal_flashes_clear(void);
void portal_surge(void);                        // somebody has gone through this player's pair: light it up
void portal_map_dir(vms_vector *out, const vms_vector *in, const portal *from, const portal *to);

// Flying through them, from physics.c
int portal_before_move(object *obj, const vms_vector *move, vms_vector *to, fix *rad);
int portal_cross(object *obj, vms_vector *start_pos);
int portal_after_move(object *obj);

// portalsound.c
enum { PORTAL_SOUND_WARP, PORTAL_SOUND_FIRE, PORTAL_SOUND_IMPACT, PORTAL_SOUNDS };
void portal_sounds_load(void);
void portal_sounds_frame(void);
void portal_sound_fired(const portal *p);
int  portal_sound(int which);

#ifdef NETWORK
void multi_do_portals(const ubyte *buf);
void multi_do_portal_warp(const ubyte *buf);
#endif

#ifdef PORTAL_TEST
void portaltest_pilot(void);
void portaltest_start(void);
void portaltest_frame(void);
void portaltest_press_enter(void);
extern double portal_draw_ms; // portaldraw.c: how long the last frame's portals took, and how many views they were
extern int portal_draw_views;
extern char portal_sound_from[]; // portalsound.c: the file the teleporter sound came from
void portaltest_hit(int objnum); // physics.c
void portaltest_stopped(int fate, int count, double from, double to, int objnum, double left); // physics.c
int  portaltest_on(void);
void portaltest_wall(int seg, int side, const vms_vector *norm); // physics.c
void portaltest_crossed(int end, float off, float speed, float out_speed); // portal.c
#endif

#endif
