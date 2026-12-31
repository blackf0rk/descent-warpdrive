/* Descent Warpdrive. Portals: a pair per player, two openings in walls that join up. See portal.c. */

#ifndef _PORTAL_H
#define _PORTAL_H

#include "vecmat.h"
#include "object.h"
#include "3d.h"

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

// What the host chose for this game, Netgame.PortalRules
#define PORTALS_SHOTS_SEEN  1  // everyone sees one being fired and landing, not only whose it is
#define PORTALS_SHOTS_HEARD 2  // and hears that
#define PORTALS_ALL_SEEN    4  // everyone sees everyone's, not only their own
#define PORTALS_OWN_ONLY    8  // nobody can go through anyone else's, and nor can their shots
#define PORTALS_SEE_THROUGH 16 // the other side shows in them
#define PORTALS_USUAL       PORTALS_SEE_THROUGH // also what it always is alone
#define PORTALS_EVERY_RULE  31
int portal_rules(void);
int portal_rules_read(const char *text);
const char *portal_rules_text(int rules);

#define PORTAL_BOLTS_OWN 4
#define PORTAL_BOLTS     32 // this player's own, then everyone else's: as many for each of eight

// One that's been fired and hasn't got to a wall yet
typedef struct portal_bolt
{
	int active, owner, end, seg;
	vms_vector pos, dir, up; // up is the ship's when it was fired
	fix gone, tail;          // how far it has come, and how much of that is behind it in a straight line
} portal_bolt;
extern portal_bolt Portal_bolts[PORTAL_BOLTS];
int portal_bolt_seen(const portal_bolt *b);     // by this player, that is

const portal *portal_get(int pnum, int end);
int portal_user(const object *o);               // whose ship or shot it is, for whose portals it can use: -1 if no player's
extern int Portal_warps; // times this player's ship has gone through one, this level

void portals_new_level(void);
void portals_clear(int pnum);                   // take a player's pair away, here only
void portals_drop_own(void);                    // take this player's pair away, for everyone
void portals_frame(void);                       // once a frame: the keys, and keeping others up to date
void portal_fire(int end);                      // send one of this player's where the ship is pointing

// portaldraw.c
void portals_render(void);                      // this player's own, and everyone's if the host said so
void portal_flash_at(const portal *p);          // a ship has gone through this end: everyone sees that, whoever's it is
int  portal_clear_line(const vms_vector *eye, int seg, const vms_vector *to); // portal.c: is there no wall between?
void portal_flashes_clear(void);
void portal_textures_drop(void);                // they're in the level's palette, and in Descent 2 that changes
int  portal_any_open(void);                     // portal.c: is there a pair to go through, anyone's?
int  portal_carry(int user, const vms_vector *from, int seg, vms_vector *to, vms_vector *way, int *to_seg);
void portal_reach(const vms_vector *from, int seg, vms_vector *to, fix most, const object *whose);
fix  portal_dist(int user, const vms_vector *a, const vms_vector *b);
int  portal_within(int user, const vms_vector *a, const vms_vector *b, fix dist);
void portal_splash_at(const vms_vector *pos, const vms_vector *norm, int end); // a bolt has hit a wall here
void portal_bolt_light(const portal_bolt *b, g3s_lrgb *light);
void portal_surge(int owner);                   // somebody has gone through this player's pair: light it up
void portal_map_dir(vms_vector *out, const vms_vector *in, const portal *from, const portal *to);

// Flying through them, from physics.c
int portal_before_move(object *obj, const vms_vector *move, vms_vector *to, fix *rad);
int portal_cross(object *obj, vms_vector *start_pos);
int portal_after_move(object *obj);
int portal_sees(int user, const vms_vector *from, int seg, const object *target, vms_vector *where); // laser.c: homing
int portal_gun(const object *ship, vms_vector *pos, vms_vector *dir, int *seg); // laser.c

// portalsound.c
enum { PORTAL_SOUND_WARP, PORTAL_SOUND_FIRE, PORTAL_SOUND_IMPACT, PORTAL_SOUND_OPEN, PORTAL_SOUNDS };
void portal_sounds_load(void);
void portal_sound_fired(const portal_bolt *b);
void portal_sound_landed(const portal *p);
void portal_sounds_frame(void);
int  portal_sound(int which);

#ifdef NETWORK
void multi_do_portals(const ubyte *buf);
void multi_do_portal_warp(const ubyte *buf);
void multi_do_portal_shot(const ubyte *buf);
#endif

#ifdef PORTAL_TEST
int  portal_place(int end);
void portaltest_pilot(void);
void portaltest_start(void);
void portaltest_frame(void);
extern fix portaltest_frame_time; // game.c
void portaltest_press_enter(void);
extern double portal_draw_ms; // portaldraw.c: how long the last frame's portals took, and how many views they were
extern int portal_draw_views;
extern int portal_draw_others; // and how many portals of other players' there were
void portaltest_others_fired(const portal_bolt *b); // portal.c
void portaltest_theirs(const portal *now); // portal.c: a new pair of another player's
extern int portaltest_slow; // portal.c: others' bolts take so long to land that their portals are there first
extern int portaltest_there_first; // portal.c: how often that has happened
int  portaltest_hold(const ubyte *buf); // portal.c: as if this message had got lost, and came again later
void portaltest_others_landed(const portal_bolt *b, const portal *opened); // portal.c
extern char portal_sound_from[]; // portalsound.c: the file the teleporter sound came from
void portaltest_hit(int objnum); // physics.c
void portaltest_stopped(int fate, int count, double from, double to, int objnum, double left); // physics.c
int  portaltest_on(void);
void portaltest_shot_crossed(object *obj); // portal.c
void portaltest_screen_drawn(void); // kconfig.c
void portaltest_shot_object(object *obj, const object *other); // physics.c
void portaltest_shot_wall(object *obj, int seg, int side, const vms_vector *norm); // physics.c
void portaltest_wall(int seg, int side, const vms_vector *norm); // physics.c
void portaltest_crossed(int end, float off, float speed, float out_speed); // portal.c
#endif

#endif
