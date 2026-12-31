/*
 * Descent Warpdrive
 *
 * Each player can have one pair of portals: two round openings on walls, joined to each other. Anyone can fly through
 * anyone's, but each player only sees their own. That's unless the host says otherwise (Netgame.PortalRules, portal.h).
 *
 * Every player's game knows about all the portals (it has to: each game moves its own ship), and only draws its own
 * player's. The owner's game decides where theirs are and tells the others (MULTI_PORTALS); whoever's ship goes
 * through one moves itself, and tells the others so they can show the flash (MULTI_PORTAL_WARP). If the host lets everyone
 * see or hear them being fired, they're told of each bolt too (MULTI_PORTAL_SHOT) and fly it themselves, to the same wall.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pstypes.h"
#include "fix.h"
#include "vecmat.h"
#include "3d.h"
#include "gr.h"
#include "inferno.h"
#include "segment.h"
#include "gameseg.h"
#include "object.h"
#include "physics.h"
#include "fvi.h"
#include "wall.h"
#include "player.h"
#include "game.h"
#include "config.h"
#include "gameseq.h"
#include "endlevel.h"
#include "fireball.h"
#include "vclip.h"
#include "digi.h"
#include "sounds.h"
#include "hudmsg.h"
#include "kconfig.h"
#include "newdemo.h"
#include "palette.h"
#include "byteswap.h"
#include "multi.h"
#include "portal.h"
#include "args.h"
#include "bm.h"
#include "piggy.h"
#include "physfsx.h"
#include "console.h"

#define PORTAL_RANGE     (F1_0*1000) // how far off a wall can be
#define PORTAL_RECHARGE  F1_0        // between placing one and the next
#define PORTAL_KEEPALIVE (F1_0*3)    // how often the others are told where ours are, for whoever joined or missed it
#define BOLT_SPEED       240         // units a second
#define PORTAL_GUN       7           // where smart and mega missiles leave from: the bottom, in the middle
#define OPENING          (F1_0*103/20) // what looks open (HOLE in portaldraw.c): weapons and bolts go through that
#define PORTAL_FIT_STEPS 8           // tries between where it was aimed and the middle of that wall

static portal Portals[MAX_PLAYERS][PORTAL_ENDS];
static fix64 Next_place_time, Next_keepalive;
portal_bolt Portal_bolts[PORTAL_BOLTS]; // fired and not there yet
int Portal_warps;
static void load_warp_sound(void);

#ifdef NETWORK
static ubyte Own_seq;                 // goes up each time ours change
static ubyte Seq[MAX_PLAYERS], Seq_known[MAX_PLAYERS], Stale[MAX_PLAYERS];
static portal Before[MAX_PLAYERS][PORTAL_ENDS]; // each player's as they were until they last changed
static void multi_send_portals(int keepalive);
static void multi_send_portal_warp(int owner, int end);
static void multi_send_portal_shot(const portal_bolt *b);
#endif

const portal *portal_get(int pnum, int end)
{
	return &Portals[pnum][end];
}

int portal_rules(void)
{
	return (Game_mode & GM_MULTI) ? Netgame.PortalRules : PORTALS_USUAL;
}

// In a few words, for the screens that list a game's settings
const char *portal_rules_text(int rules)
{
	static const char *const shots[] = { "hidden", "seen", "heard", "seen+heard" };
	static char text[80];

	snprintf(text, sizeof(text), "see %s%s, use %s, shots %s", (rules & PORTALS_ALL_SEEN) ? "all" : "yours", (rules & PORTALS_SEE_THROUGH) ? "" : " (solid)",
		(rules & PORTALS_OWN_ONLY) ? "yours" : "all", shots[rules & (PORTALS_SHOTS_SEEN | PORTALS_SHOTS_HEARD)]);
	return text;
}

// From a settings file, where anything could be written: the usual ones if it isn't a set of these
int portal_rules_read(const char *text)
{
	char *end;
	long rules = strtol(text, &end, 10);

	return end == text || rules < 0 || rules > PORTALS_EVERY_RULE ? PORTALS_USUAL : (int)rules;
}

int portal_user(const object *o)
{
	if (o->type == OBJ_WEAPON)
	{
		int parent = o->ctype.laser_info.parent_num;

		if (o->ctype.laser_info.parent_type != OBJ_PLAYER || parent < 0 || parent > Highest_object_index)
			return -1;
		o = &Objects[parent];
	}
	return o->type == OBJ_PLAYER || o->type == OBJ_GHOST ? o->id : -1; // a ghost's a player who's dead or gone
}

static int can_use(int user, int owner)
{
	return user == owner || !(portal_rules() & PORTALS_OWN_ONLY);
}

int portal_bolt_seen(const portal_bolt *b)
{
	return b->owner == Player_num || (portal_rules() & PORTALS_SHOTS_SEEN);
}

// Take away any this player has in the air: were there any?
static int clear_bolts(int pnum)
{
	int i, any = 0;

	for (i = 0; i < PORTAL_BOLTS; i++)
		if (Portal_bolts[i].active && Portal_bolts[i].owner == pnum)
		{
			Portal_bolts[i].active = 0;
			any = 1;
		}
	return any;
}

// Room for one more of this player's. With as many in the air as they can have, it takes the oldest's.
static portal_bolt *free_bolt(int owner)
{
	int from = owner == Player_num ? 0 : PORTAL_BOLTS_OWN, to = owner == Player_num ? PORTAL_BOLTS_OWN : PORTAL_BOLTS, i, n = 0;
	portal_bolt *unused = NULL, *oldest = NULL;

	for (i = from; i < to; i++)
	{
		portal_bolt *b = &Portal_bolts[i];

		if (!b->active)
			unused = unused ? unused : b;
		else if (b->owner == owner)
		{
			n++;
			if (!oldest || b->gone > oldest->gone)
				oldest = b;
		}
	}
	return n < PORTAL_BOLTS_OWN && unused ? unused : oldest;
}

void portals_clear(int pnum)
{
	if (pnum < 0 || pnum >= MAX_PLAYERS)
		return;
	memset(Portals[pnum], 0, sizeof(Portals[pnum]));
	clear_bolts(pnum);
#ifdef NETWORK
	Seq_known[pnum] = Stale[pnum] = 0;
	memset(Before[pnum], 0, sizeof(Before[pnum]));
#endif
}

void portals_new_level(void)
{
	int i;

	for (i = 0; i < MAX_PLAYERS; i++)
		portals_clear(i);
	Next_place_time = Next_keepalive = 0;
	memset(Portal_bolts, 0, sizeof(Portal_bolts));
	Portal_warps = 0;
	portal_flashes_clear();
	portal_textures_drop();
	portal_sounds_load();
}

void portals_drop_own(void)
{
	if (!clear_bolts(Player_num) && !Portals[Player_num][0].active && !Portals[Player_num][1].active)
		return;
	portals_clear(Player_num);
#ifdef NETWORK
	if (Game_mode & GM_MULTI)
		multi_send_portals(0);
#endif
}

// ---------------------------------------------------------------------------------------------------------------------
// Placing them

static int Trace_flags, Trace_for = -1; // only portal_reach changes these
static int Passed_through;             // how many portals the last go() did

static int trace(const vms_vector *from, int seg, const vms_vector *to, fvi_info *hit)
{
	fvi_query fq;

	fq.p0 = (vms_vector *)from;
	fq.startseg = seg;
	fq.p1 = (vms_vector *)to;
	fq.rad = 0;
	fq.thisobjnum = Trace_for >= 0 ? Trace_for : ConsoleObject - Objects;
	fq.ignore_obj_list = NULL;
	fq.flags = Trace_flags;
	return find_vector_intersection(&fq, hit);
}

int portal_clear_line(const vms_vector *eye, int seg, const vms_vector *to)
{
	fvi_info hit;

	return trace(eye, seg, to, &hit) == HIT_NONE;
}

// Solid rock: not a door, a grate, the way out or anything else that does something
static int solid_side(int seg, int side)
{
	if (Segments[seg].children[side] != -1 || Segments[seg].sides[side].wall_num != -1)
		return 0;
#ifdef DESCENT2
	if (TmapInfo[Segments[seg].sides[side].tmap_num].flags & TMI_FORCE_FIELD) // everything's thrown back off those
		return 0;
#endif
	return 1;
}

// Is there flat, solid wall behind the whole of a portal here, and room for a ship in front of it?
static int portal_fits(const vms_vector *c, const vms_matrix *m, int seg)
{
	vms_vector air, p, q, back;
	fvi_info hit;
	int i, airseg;

	vm_vec_scale_add(&air, c, &m->fvec, F1_0);
	if ((airseg = find_point_seg(&air, seg)) == -1)
		return 0;

	for (i = 0; i <= 8; i++)
	{
		p = air;
		if (i < 8) // around the edge, then the middle
		{
			fix s, co;
			fix_sincos(i * (F1_0 / 8), &s, &co);
			vm_vec_scale_add2(&p, &m->rvec, fixmul(co, PORTAL_RADIUS));
			vm_vec_scale_add2(&p, &m->uvec, fixmul(s, PORTAL_RADIUS));
			if (trace(&air, airseg, &p, &hit) != HIT_NONE)
				return 0;
		}
		else
			hit.hit_seg = airseg;
		vm_vec_scale_add(&q, &p, &m->fvec, -F1_0*3);
		if (trace(&p, hit.hit_seg, &q, &hit) != HIT_WALL || !solid_side(hit.hit_side_seg, hit.hit_side))
			return 0;
		if (vm_vec_dot(&hit.hit_wallnorm, &m->fvec) < F1_0*97/100)
			return 0;
		vm_vec_sub(&back, &hit.hit_pnt, c);
		if (abs(vm_vec_dot(&back, &m->fvec)) > F1_0/2)
			return 0;
	}

	vm_vec_scale_add(&p, c, &m->fvec, ConsoleObject->size + F1_0/4);
	i = find_point_seg(&p, airseg);
	return i != -1 && !point_near_wall(&p, i, ConsoleObject->size);
}

// Would this one of a player's run into another, whoever's it is?
static int portal_overlaps(const vms_vector *c, const vms_matrix *m, int pnum, int end)
{
	int p, e;

	for (p = 0; p < MAX_PLAYERS; p++)
		for (e = 0; e < PORTAL_ENDS; e++)
			if (Portals[p][e].active && !(p == pnum && e == end) &&
				vm_vec_dot(&Portals[p][e].orient.fvec, &m->fvec) > 0 &&
				vm_vec_dist(&Portals[p][e].pos, c) < PORTAL_RADIUS*2)
				return 1;
	return 0;
}

// On from here, this way, through any portals on the line that this player can use, until there's a wall or it's gone as far
// as is left. Returns 1 at a wall. Everything's moved along with it: up is a direction that goes with it.
static int go(int user, vms_vector *pos, int *seg, vms_vector *dir, vms_vector *up, fix *left, fvi_info *hit)
{
	int tries, p, e, fate;

	Passed_through = 0;
	for (tries = 0; tries < 8; tries++)
	{
		vms_vector to, side, v, way;
		fix off;
		int through = 0;

		vm_vec_scale_add(&to, pos, dir, *left);
		fate = trace(pos, *seg, &to, hit);
		if (fate != HIT_WALL && fate != HIT_OBJECT)
		{
			*pos = to;
			*left = 0;
			if (hit->hit_seg != -1)
				*seg = hit->hit_seg;
			return 0;
		}
		*left = max(*left - vm_vec_dist(pos, &hit->hit_pnt), 0);
		*pos = hit->hit_pnt;
		if (fate == HIT_OBJECT)
			return 1;
		for (p = 0; p < MAX_PLAYERS && !through; p++)
			for (e = 0; e < PORTAL_ENDS && !through; e++)
			{
				const portal *in = &Portals[p][e], *out = &Portals[p][!e];

				if (!in->active || !out->active || !can_use(user, p) || vm_vec_dot(&hit->hit_wallnorm, &in->orient.fvec) < F1_0*9/10 ||
					!(hit->hit_side_seg == in->seg || find_connect_side(&Segments[in->seg], &Segments[hit->hit_side_seg]) != -1))
					continue;
				vm_vec_sub(&side, &hit->hit_pnt, &in->pos);
				off = vm_vec_dot(&side, &in->orient.fvec);
				vm_vec_scale_add2(&side, &in->orient.fvec, -off);
				if (abs(off) > F1_0 || vm_vec_mag(&side) > OPENING)
					continue;
				portal_map_dir(&v, &side, in, out);
				portal_map_dir(&way, dir, in, out);
				// Clear of the wall there: along its way, which counts, unless that's nearly along the wall
				off = vm_vec_dot(&way, (vms_vector *)&out->orient.fvec);
				if (off > F1_0/4)
				{
					off = min(fixdiv(F1_0*6/10, off), *left);
					vm_vec_scale_add(&to, &out->pos, &way, off);
					*left -= off;
				}
				else
					vm_vec_scale_add(&to, &out->pos, &out->orient.fvec, F1_0*6/10);
				vm_vec_add2(&to, &v);
				if ((*seg = find_point_seg(&to, out->seg)) == -1)
				{
					*seg = hit->hit_side_seg;
					return 1;
				}
				*pos = to;
				*dir = way;
				v = *up;
				portal_map_dir(up, &v, in, out);
				through = 1;
				Passed_through++;
			}
		if (!through)
			return 1;
	}
	return 1;
}

// A bolt of this player's has hit this wall, going this way: does a portal open there, and where exactly?
static int opens_at(int pnum, int end, const fvi_info *at, const vms_vector *dir, const vms_vector *ship_up, portal *p)
{
	vms_vector up, mid, to_mid, c;
	vms_matrix m;
	fvi_info hit = *at;
	int i, ok = 0;

	if (solid_side(hit.hit_side_seg, hit.hit_side))
	{
		// The way up through a portal is the way the ship was up when it was fired
		up = *ship_up;
		vm_vec_scale_add2(&up, &hit.hit_wallnorm, -vm_vec_dot(&up, &hit.hit_wallnorm));
		if (vm_vec_mag(&up) < F1_0/4)
		{
			up = *dir;
			vm_vec_scale_add2(&up, &hit.hit_wallnorm, -vm_vec_dot(&up, &hit.hit_wallnorm));
		}
		vm_vector_2_matrix(&m, &hit.hit_wallnorm, &up, NULL);

		// Too near an edge, it moves over toward the middle of the wall
		compute_center_point_on_side(&mid, &Segments[hit.hit_side_seg], hit.hit_side);
		vm_vec_sub(&to_mid, &mid, &hit.hit_pnt);
		vm_vec_scale_add2(&to_mid, &m.fvec, -vm_vec_dot(&to_mid, &m.fvec));
		for (i = 0; i <= PORTAL_FIT_STEPS && !ok; i++)
		{
			vm_vec_scale_add(&c, &hit.hit_pnt, &to_mid, F1_0 * i / PORTAL_FIT_STEPS);
			ok = portal_fits(&c, &m, hit.hit_side_seg) && !portal_overlaps(&c, &m, pnum, end);
		}
	}

	if (!ok)
		return 0;

	p->active = 1;
	p->seg = hit.hit_side_seg;
	p->pos = c;
	p->orient = m;
	return 1;
}

// One of this player's own. The same message covers a wall it doesn't fit on and one with somebody's portal already
// there, so which it was is for the player to work out.
static int land(int end, const fvi_info *at, const vms_vector *dir, const vms_vector *ship_up)
{
	if (!opens_at(Player_num, end, at, dir, ship_up, &Portals[Player_num][end]))
		return 0;
#ifdef NETWORK
	if (Game_mode & GM_MULTI)
		multi_send_portals(0);
#endif
	return 1;
}

#ifdef PORTAL_TEST
// Straight there, without waiting for a bolt
int portal_place(int end)
{
	vms_vector pos = ConsoleObject->pos, dir = ConsoleObject->orient.fvec, up = ConsoleObject->orient.uvec;
	fix left = PORTAL_RANGE;
	fvi_info hit;
	int seg = ConsoleObject->segnum;

	return go(Player_num, &pos, &seg, &dir, &up, &left, &hit) && land(end, &hit, &dir, &up);
}
#endif

// One bolt, from the gun under the middle of the ship to what's in the crosshairs, through a portal if that's in them
void portal_fire(int end)
{
	vms_vector pos = ConsoleObject->pos, dir = ConsoleObject->orient.fvec, up = ConsoleObject->orient.uvec, muzzle, aim;
	fix left = PORTAL_RANGE;
	fvi_info hit, end_hit;
	vms_matrix m;
	portal_bolt *b = free_bolt(Player_num);
	int seg = ConsoleObject->segnum, i;

	i = go(Player_num, &pos, &seg, &dir, &up, &left, &end_hit);
	vm_vec_scale_add(&aim, &ConsoleObject->pos, &ConsoleObject->orient.fvec, max(PORTAL_RANGE - left, F1_0));

	vm_copy_transpose_matrix(&m, &ConsoleObject->orient);
	vm_vec_rotate(&muzzle, &Player_ship->gun_points[PORTAL_GUN], &m);
	vm_vec_add2(&muzzle, &ConsoleObject->pos);
	memset(b, 0, sizeof(*b));
	b->seg = ConsoleObject->segnum;
	b->pos = ConsoleObject->pos;
	// Right up against a wall, the gun can be in it
	if (trace(&ConsoleObject->pos, ConsoleObject->segnum, &muzzle, &hit) == HIT_NONE && hit.hit_seg != -1)
	{
		b->pos = muzzle;
		b->seg = hit.hit_seg;
	}
	vm_vec_sub(&b->dir, &aim, &b->pos);
	if (vm_vec_normalize(&b->dir) == 0 || vm_vec_dot(&b->dir, &ConsoleObject->orient.fvec) <= 0)
		b->dir = ConsoleObject->orient.fvec;

	// From down there it could clip an edge, or a portal's rim, that's clear of the crosshairs. Then it's from the middle.
	{
		vms_vector to = b->pos, way = b->dir;
		int there = b->seg;

		up = ConsoleObject->orient.uvec;
		left = PORTAL_RANGE;
		if (i && (!go(Player_num, &to, &there, &way, &up, &left, &hit) || vm_vec_dist(&hit.hit_pnt, &end_hit.hit_pnt) > F1_0))
		{
			b->pos = ConsoleObject->pos;
			b->seg = ConsoleObject->segnum;
			b->dir = ConsoleObject->orient.fvec;
		}
	}
	b->up = ConsoleObject->orient.uvec;
	b->owner = Player_num;
	b->end = end;
	b->active = 1;
	portal_sound_fired(b);
#ifdef NETWORK
	if (portal_rules() & (PORTALS_SHOTS_SEEN | PORTALS_SHOTS_HEARD))
		multi_send_portal_shot(b);
#endif
}

// Somebody else's has hit this wall, and opened this portal there or none
static void others_landed(const portal_bolt *b, const fvi_info *hit, const portal *opened)
{
	if (opened && (portal_rules() & PORTALS_SHOTS_HEARD))
		portal_sound_landed(opened);
	if (portal_bolt_seen(b))
		portal_splash_at(&hit->hit_pnt, &hit->hit_wallnorm, b->end);
#ifdef PORTAL_TEST
	portaltest_others_landed(b, opened);
#endif
}

#ifdef NETWORK
// Is this bolt the one that has opened its end of its owner's pair where that is now? Then where did it hit? It flew by the
// pair as that was before, and if that isn't known here, by none.
static int opened_it(const portal_bolt *bolt, const portal *before, const portal *now, fvi_info *hit)
{
	portal kept[PORTAL_ENDS], by[2][PORTAL_ENDS], made = now[bolt->end], p;
	int i, yes = 0;

	memcpy(kept, Portals[bolt->owner], sizeof(kept)); // which before or now can be
	memcpy(by[0], before, sizeof(by[0]));
	memcpy(by[1], now, sizeof(by[1]));
	by[1][bolt->end].active = 0;
	for (i = 0; i < 2 && !yes; i++)
	{
		portal_bolt b = *bolt;
		fix left = PORTAL_RANGE - b.gone;

		memcpy(Portals[b.owner], by[i], sizeof(kept));
		yes = left > 0 && go(b.owner, &b.pos, &b.seg, &b.dir, &b.up, &left, hit) && vm_vec_dot(&hit->hit_wallnorm, &made.orient.fvec) > F1_0*9/10 &&
			(vm_vec_dist(&hit->hit_pnt, &made.pos) < PORTAL_RADIUS ||
			(opens_at(b.owner, b.end, hit, &b.dir, &b.up, &p) && vm_vec_dist(&p.pos, &made.pos) < F1_0));
	}
	memcpy(Portals[bolt->owner], kept, sizeof(kept));
	return yes;
}

// This player's pair is about to be this. What's open is down, and here too then, not on its way through what it has opened.
static void land_theirs(int pnum, const portal *now)
{
	int e, i;

	for (e = 0; e < PORTAL_ENDS; e++)
	{
		const portal *was = &Portals[pnum][e];
		portal_bolt *b = NULL;
		fvi_info hit, h;

		if (!now[e].active || (was->active && !memcmp(&was->pos, &now[e].pos, sizeof(was->pos))))
			continue;
		for (i = PORTAL_BOLTS_OWN; i < PORTAL_BOLTS; i++)
			if (Portal_bolts[i].active && Portal_bolts[i].owner == pnum && Portal_bolts[i].end == e && (!b || Portal_bolts[i].gone > b->gone) &&
				opened_it(&Portal_bolts[i], Portals[pnum], now, &h))
			{
				b = &Portal_bolts[i];
				hit = h;
			}
		if (!b)
			continue;
		b->active = 0;
#ifdef PORTAL_TEST
		portaltest_there_first++;
#endif
		others_landed(b, &hit, &now[e]);
	}
}
#endif

static void move_bolts(void)
{
	int i;

	for (i = 0; i < PORTAL_BOLTS; i++)
	{
		portal_bolt *b = &Portal_bolts[i];
		vms_vector was = b->pos, dir = b->dir;
		fix left = FrameTime * BOLT_SPEED;
		fvi_info hit;

		if (!b->active)
			continue;
#ifdef PORTAL_TEST
		if (b->owner != Player_num && portaltest_slow)
			left /= 4;
#endif
		b->gone += left;
		if (go(b->owner, &b->pos, &b->seg, &b->dir, &b->up, &left, &hit))
		{
			b->active = 0;
			if (b->owner != Player_num)
			{
				// Their game hasn't said yet, but it goes by the same walls and portals as this one
				portal p;

				others_landed(b, &hit, opens_at(b->owner, b->end, &hit, &b->dir, &b->up, &p) ? &p : NULL);
				continue;
			}
			if (land(b->end, &hit, &b->dir, &b->up))
				portal_sound_landed(&Portals[Player_num][b->end]);
			else
			{
				HUD_init_message_literal(HM_DEFAULT, "The portal won't stick there");
				digi_play_sample(SOUND_BAD_SELECTION, F1_0);
			}
			portal_splash_at(&hit.hit_pnt, &hit.hit_wallnorm, b->end);
		}
		else if (b->gone > PORTAL_RANGE)
			b->active = 0;
		// Its tail starts again on the far side of a portal
		if (memcmp(&dir, &b->dir, sizeof(dir)))
			b->tail = 0;
		else
			b->tail = min(b->tail + vm_vec_dist(&was, &b->pos), F1_0*100);
	}
}

static int can_use_portals(void)
{
	return !Player_is_dead && !Endlevel_sequence && Newdemo_state != ND_STATE_PLAYBACK && !is_observer();
}

void portals_frame(void)
{
	int end = Controls.portal_blue_count ? PORTAL_BLUE : PORTAL_ORANGE;
	int pressed = Controls.portal_blue_count || Controls.portal_orange_count;

	Controls.portal_blue_count = Controls.portal_orange_count = 0;
	if (Endlevel_sequence)
		memset(Portal_bolts, 0, sizeof(Portal_bolts));
	move_bolts();

#ifdef PORTAL_TEST
	portaltest_frame();
#endif
	portal_sounds_frame();

	if (!can_use_portals())
		return;

	if (pressed && GameTime64 >= Next_place_time)
	{
		portal_fire(end);
		Next_place_time = GameTime64 + PORTAL_RECHARGE;
	}

#ifdef NETWORK
	if ((Game_mode & GM_MULTI) && GameTime64 >= Next_keepalive)
	{
		multi_send_portals(1);
		Next_keepalive = GameTime64 + PORTAL_KEEPALIVE;
	}
#endif
}

// ---------------------------------------------------------------------------------------------------------------------
// Going through

// A direction going in at one end, as it comes out of the other
void portal_map_dir(vms_vector *out, const vms_vector *in, const portal *from, const portal *to)
{
	fix r = vm_vec_dot(in, &from->orient.rvec), u = vm_vec_dot(in, &from->orient.uvec), f = vm_vec_dot(in, &from->orient.fvec);

	vm_vec_copy_scale(out, &to->orient.rvec, -r);
	vm_vec_scale_add2(out, &to->orient.uvec, u);
	vm_vec_scale_add2(out, &to->orient.fvec, -f);
}

// The opening has no wall in it: a ship sinks in, and when its middle is nearly at the wall it carries on from the other
// end, along the line it was flying. Until it's clear again it's "in the mouth" of one end or the other, and the wall
// it's partly inside doesn't count.
//
// Everyone's ship does the first part in everyone's game, or they'd be seen bumping into the wall; only the player's own
// goes on to the other end, and the others hear about that from its position as always.
//
// Weapons go through the same way, whoever's they are, if the line they're on goes through the opening. Every game flies
// every shot itself, and knows where everyone's portals are, so there's nothing to tell.

#define CROSSING   (F1_0*3/4)   // how near the wall a ship's middle gets: some walls bulge a little
#define BULGE      (F1_0*3/2)   // and so it can touch one this much sooner than it would a flat one
#define MOUTH      (F1_0*11/2)  // how far off the portal's middle it can be going in
#define THROAT     (F1_0*22/5)  // and when it crosses

typedef struct mouth
{
	const portal *in, *out;
	int owner, end;
	fix off;         // how far off the wall the ship's middle is
	vms_vector side; // and how far off the portal's middle, along the wall
	int aimed;       // the line it's flying goes through the hole, so it does, or has: its hull at a slant is no matter
} mouth;

static void where_at(const portal *p, const vms_vector *pos, fix *off, vms_vector *side)
{
	vm_vec_sub(side, pos, &p->pos);
	*off = vm_vec_dot(side, &p->orient.fvec);
	vm_vec_scale_add2(side, &p->orient.fvec, -*off);
}

static int flying_through(const object *obj, const mouth *m)
{
	vms_vector along = obj->mtype.phys_info.velocity, there = m->side;
	fix in = -vm_vec_dot(&along, &m->in->orient.fvec);

	if (abs(in) < F1_0*2 || abs(in) < vm_vec_mag(&along) / 8)
		return 0;
	vm_vec_scale_add2(&along, &m->in->orient.fvec, in);
	vm_vec_scale_add2(&there, &along, fixdiv(m->off, in)); // where the line meets the wall, ahead or behind
	return vm_vec_mag(&there) < (obj->type == OBJ_WEAPON ? OPENING : MOUTH);
}

// Is a ship or a weapon that's here, and about to move by this much, in the mouth of a portal or going into one?
static int find_mouth(object *obj, const vms_vector *move, mouth *m)
{
	int p, e, weapon = obj->type == OBJ_WEAPON, user = portal_user(obj);
	fix size = weapon ? max(obj->size, F1_0*2) : obj->size + BULGE;

	if (weapon ? Endlevel_sequence || Newdemo_state == ND_STATE_PLAYBACK : obj->type != OBJ_PLAYER || (obj == ConsoleObject && !can_use_portals()))
		return 0;
	for (p = 0; p < MAX_PLAYERS; p++)
		for (e = 0; e < PORTAL_ENDS; e++)
		{
			vms_vector front;
			fvi_info hit;
			fix in;

			m->in = &Portals[p][e];
			m->out = &Portals[p][!e];
			if (!m->in->active || !m->out->active || !can_use(user, p) || vm_vec_dist_quick(&obj->pos, (vms_vector *)&m->in->pos) > PORTAL_RADIUS*4 + vm_vec_mag_quick((vms_vector *)move))
				continue;
			where_at(m->in, &obj->pos, &m->off, &m->side);
			in = -vm_vec_dot(move, &m->in->orient.fvec);
			if (m->off < -F1_0/4 || (m->off >= size && m->off - in >= size))
				continue;
			front = m->side; // as it is now, or will be when it gets to the wall
			if (m->off > size)
			{
				vms_vector along = *move;

				vm_vec_scale_add2(&along, &m->in->orient.fvec, in);
				vm_vec_scale_add2(&front, &along, fixdiv(m->off - size, in));
			}
			m->aimed = flying_through(obj, m);
			if (!m->aimed && vm_vec_mag(&front) > (weapon ? OPENING : MOUTH))
				continue;
			if (!m->aimed && weapon && vm_vec_dot(&obj->mtype.phys_info.velocity, &m->in->orient.fvec) <= 0)
				continue; // it'll hit the wall beside it

			// Levels can have two places in the same spot ("4d"): be sure it's the one with the portal in it
			vm_vec_scale_add(&front, &m->in->pos, &m->in->orient.fvec, F1_0);
			if (trace(&obj->pos, obj->segnum, &front, &hit) != HIT_NONE ||
				!(hit.hit_seg == m->in->seg || find_connect_side(&Segments[m->in->seg], &Segments[hit.hit_seg]) != -1))
				continue;
			m->owner = p;
			m->end = e;
			return 1;
		}
	return 0;
}

// A ship is about to move this far. In a portal's mouth it's made thin enough not to touch the wall it's going into, and
// if this takes it across, 1 is returned and to is where that happens.
int portal_before_move(object *obj, const vms_vector *move, vms_vector *to, fix *rad)
{
	mouth m;
	fix after;

	if (!find_mouth(obj, move, &m))
		return 0;
	after = m.off + vm_vec_dot(move, &m.in->orient.fvec);
	after = min(m.off, after) - F1_0*3/5;
	// One headed in doesn't brush against walls beside it that lean over it a little, and get thrown off its way
	*rad = min(*rad, max(m.aimed && obj->type == OBJ_PLAYER ? after * 4 / 5 : after, 0));
	after = m.off + vm_vec_dot(move, &m.in->orient.fvec);
	if (after > CROSSING || after >= m.off)
		return 0;
	vm_vec_scale_add(to, &obj->pos, move, m.off <= CROSSING ? 0 : fixdiv(m.off - CROSSING, m.off - after));
	return 1;
}

// Out of the way of the rim, narrower the further in. The ship keeps its speed and direction whatever the rim does.
static void clear_rim(const mouth *m, const object *obj, vms_vector *side, fix off)
{
	fix far_off = vm_vec_mag(side), room = THROAT + fixmul(MOUTH - THROAT, fixdiv(min(max(off, 0), obj->size), obj->size));

	if (far_off > room)
		vm_vec_scale(side, fixdiv(room, far_off));
}

// After a ship has moved: 1 if it's in a portal's mouth, so the wall it's in is nothing to worry about
int portal_after_move(object *obj)
{
	vms_vector still = { 0, 0, 0 }, side;
	mouth m;
	fix out;

	if (obj->type != OBJ_PLAYER || !find_mouth(obj, &still, &m))
		return 0;
	side = m.side;
	if (!m.aimed)
		clear_rim(&m, obj, &side, m.off);
	out = vm_vec_dot(&obj->mtype.phys_info.velocity, &m.in->orient.fvec);

	// There's only room for all of a ship in front of the middle for sure. If there's a floor or something too near where
	// it'll be when it's clear of the opening, over toward the middle meanwhile.
	{
		fix far_off = vm_vec_mag(&side);
		vms_vector clear;
		int seg;

		vm_vec_scale_add(&clear, &m.in->pos, &m.in->orient.fvec, obj->size + F1_0/4);
		vm_vec_add2(&clear, &side);
		seg = find_point_seg(&clear, m.in->seg);
		if (far_off > F1_0/8 && out > 0 && (seg == -1 || point_near_wall(&clear, seg, obj->size)))
			vm_vec_scale(&side, fixdiv(max(far_off - FrameTime * 25, 0), far_off));
	}
	if (side.x != m.side.x || side.y != m.side.y || side.z != m.side.z)
	{
		vm_vec_scale_add(&obj->pos, &m.in->pos, &m.in->orient.fvec, m.off);
		vm_vec_add2(&obj->pos, &side);
		// Only skimming over it, and come up against the far side: back out onto the wall
		if (!m.aimed && abs(out) < vm_vec_mag(&obj->mtype.phys_info.velocity) / 6)
			vm_vec_scale_add2(&obj->pos, &m.in->orient.fvec, FrameTime * 15);
		update_object_seg(obj);
	}
	return 1;
}

static void portal_flash(const portal *p, int sound)
{
	vms_vector pos;
	int seg;

	vm_vec_scale_add(&pos, &p->pos, &p->orient.fvec, F1_0*2);
	if ((seg = find_point_seg(&pos, p->seg)) == -1)
		return;
	portal_flash_at(p);
	if (sound)
		digi_link_sound_to_pos(portal_sound(PORTAL_SOUND_WARP), seg, 0, &pos, 0, F1_0);
}

// The player's ship, or any weapon, is as far into one end as it can get: on from the other, the same way. start_pos (where it was when
// the frame began) is moved along with it, as physics works out speeds from it.
int portal_cross(object *obj, vms_vector *start_pos)
{
	vms_vector still = { 0, 0, 0 }, side, pos, fvec, uvec, v, along, moved;
	mouth m;
	fix in;
	int seg = -1, step, weapon = obj->type == OBJ_WEAPON;

	if ((obj != ConsoleObject && !weapon) || !find_mouth(obj, &still, &m) || m.off > CROSSING + F1_0)
		return 0;
	v = obj->mtype.phys_info.velocity;
	in = -vm_vec_dot(&v, &m.in->orient.fvec);
	if (in <= 0)
		return 0;

	// From just short of one wall to just clear of the other, it'd have gone this much further along them
	along = v;
	vm_vec_scale_add2(&along, &m.in->orient.fvec, in);
	side = m.side;
	if (in > F1_0)
		vm_vec_scale_add2(&side, &along, fixdiv(CROSSING*2, in));
	if (!weapon)
		clear_rim(&m, obj, &side, 0);
	portal_map_dir(&along, &side, m.in, m.out);
	for (step = 4; step >= 0 && seg == -1; step--)
	{
		vm_vec_scale_add(&pos, &m.out->pos, &m.out->orient.fvec, CROSSING);
		vm_vec_scale_add2(&pos, &along, F1_0 * step / 4);
		seg = find_point_seg(&pos, m.out->seg);
	}
	if (seg == -1)
		return 0;

	vm_vec_sub(&side, &obj->pos, start_pos);
	portal_map_dir(&moved, &side, m.in, m.out);
	vm_vec_sub(start_pos, &pos, &moved);

	portal_map_dir(&fvec, &obj->orient.fvec, m.in, m.out);
	portal_map_dir(&uvec, &obj->orient.uvec, m.in, m.out);
	vm_vector_2_matrix(&obj->orient, &fvec, &uvec, NULL);
	portal_map_dir(&obj->mtype.phys_info.velocity, &v, m.in, m.out);
	v = obj->mtype.phys_info.thrust;
	portal_map_dir(&obj->mtype.phys_info.thrust, &v, m.in, m.out);

	obj->pos = obj->last_pos = pos;
	obj_relink(obj - Objects, seg);

	if (weapon)
	{
#ifdef PORTAL_TEST
		portaltest_shot_crossed(obj);
#endif
		return 1;
	}

#ifdef PORTAL_TEST
	portaltest_crossed(m.end, f2fl(m.off), f2fl(vm_vec_mag(&obj->mtype.phys_info.velocity)), f2fl(vm_vec_dot(&obj->mtype.phys_info.velocity, (vms_vector *)&m.out->orient.fvec)));
#endif
	Portal_warps++;
	portal_flash(m.in, 0);
	portal_flash(m.out, 0);
	digi_play_sample(portal_sound(PORTAL_SOUND_WARP), F1_0); // all round the one going through; the others hear it from each end
	portal_surge(m.owner);
#ifdef NETWORK
	if (Game_mode & GM_MULTI)
	{
		multi_send_portal_warp(m.owner, m.end);
		multi_send_position(obj - Objects);
	}
#endif
	return 1;
}

// A ship firing with its nose in a portal, and the end of the gun beyond the wall: the shot starts from the other end
int portal_gun(const object *ship, vms_vector *pos, vms_vector *dir, int *seg)
{
	int p, e;

	for (p = 0; p < MAX_PLAYERS; p++)
		for (e = 0; e < PORTAL_ENDS; e++)
		{
			const portal *in = &Portals[p][e], *out = &Portals[p][!e];
			vms_vector side, there, front, v;
			fix ship_off, off;
			fvi_info hit;

			if (!in->active || !out->active || !can_use(portal_user(ship), p))
				continue;
			where_at(in, &ship->pos, &ship_off, &there);
			where_at(in, pos, &off, &side);
			if (ship_off < -F1_0/4 || ship_off > ship->size || off >= F1_0/2 || vm_vec_mag(&side) > OPENING || vm_vec_mag(&there) > MOUTH)
				continue;
			vm_vec_scale_add(&front, &in->pos, &in->orient.fvec, F1_0);
			if (trace(&ship->pos, ship->segnum, &front, &hit) != HIT_NONE ||
				!(hit.hit_seg == in->seg || find_connect_side(&Segments[in->seg], &Segments[hit.hit_seg]) != -1))
				continue;

			portal_map_dir(&v, &side, in, out);
			vm_vec_scale_add(pos, &out->pos, &out->orient.fvec, max(-off, F1_0/2));
			vm_vec_add2(pos, &v);
			v = *dir;
			portal_map_dir(dir, &v, in, out);
			return (*seg = find_point_seg(pos, out->seg)) != -1;
		}
	return 0;
}

// Can something here see this object through a portal this player can use? Then where is it where it seems to be, in the
// opening: what a homing missile steers for. Through one portal only, the nearest way if there are more.
int portal_sees(int user, const vms_vector *from, int seg, const object *target, vms_vector *where)
{
	fix nearest = 0;
	int p, e, seen = 0;

	for (p = 0; p < MAX_PLAYERS; p++)
		for (e = 0; e < PORTAL_ENDS; e++)
		{
			const portal *in = &Portals[p][e], *out = &Portals[p][!e];
			vms_vector side, target_side, there, way, cross, near_in, near_out, v;
			fix off, target_off, dist;
			fvi_info hit;
			fvi_query fq;

			if (!in->active || !out->active || !can_use(user, p))
				continue;
			where_at(in, from, &off, &side);
			where_at(out, &target->pos, &target_off, &target_side);
			if (off <= F1_0/10 || target_off <= F1_0/10)
				continue;
			vm_vec_sub(&v, &target->pos, &out->pos);
			portal_map_dir(&there, &v, out, in);
			vm_vec_add2(&there, &in->pos);
			vm_vec_sub(&way, &there, from);
			dist = vm_vec_mag(&way);
			if (seen && dist >= nearest)
				continue;

			// Where that line goes through the opening, and is there anything in the way on either side?
			vm_vec_scale_add(&cross, from, &way, fixdiv(off, off + target_off));
			if (vm_vec_dist(&cross, &in->pos) > OPENING)
				continue;
			vm_vec_scale_add(&near_in, &cross, &in->orient.fvec, min(off, F1_0*3/4));
			if (trace(from, seg, &near_in, &hit) != HIT_NONE ||
				!(hit.hit_seg == in->seg || find_connect_side(&Segments[in->seg], &Segments[hit.hit_seg]) != -1))
				continue;
			vm_vec_sub(&v, &cross, &in->pos);
			portal_map_dir(&near_out, &v, in, out);
			vm_vec_add2(&near_out, &out->pos);
			vm_vec_scale_add2(&near_out, &out->orient.fvec, min(target_off, F1_0*3/4));
			fq.p0 = &near_out;
			if ((fq.startseg = find_point_seg(&near_out, out->seg)) == -1)
				continue;
			fq.p1 = (vms_vector *)&target->pos;
			fq.rad = 0x10;
			fq.thisobjnum = target - Objects;
			fq.ignore_obj_list = NULL;
			fq.flags = FQ_TRANSWALL;
			if (find_vector_intersection(&fq, &hit) != HIT_NONE)
				continue;
			seen = 1;
			nearest = dist;
			*where = there;
		}
	return seen;
}

int portal_any_open(void)
{
	int p;

	for (p = 0; p < MAX_PLAYERS; p++)
		if (Portals[p][0].active && Portals[p][1].active)
			return 1;
	return 0;
}

// Descent 2's omega cannon doesn't fire anything: it lays a bolt along a straight line, all at once. These three bend it.

// A point that looks to be straight ahead from here: if there's a portal on the way to it, where it really is, beyond the
// other end. way is turned along with it. 0 if there's none.
int portal_carry(int user, const vms_vector *from, int seg, vms_vector *to, vms_vector *way, int *to_seg)
{
	vms_vector pos = *from, dir, turned = *way;
	fvi_info hit;
	fix left;

	if (seg == -1 || !portal_any_open())
		return 0;
	vm_vec_sub(&dir, to, from);
	left = vm_vec_normalize(&dir);
	if (left <= 0)
		return 0;
	go(user, &pos, &seg, &dir, &turned, &left, &hit);
	if (!Passed_through)
		return 0;
	*to = pos;
	*way = turned;
	*to_seg = find_point_seg(&pos, seg);
	return 1;
}

#ifdef DESCENT2
// The line to here ends at a wall. If that's a portal, move the end on to what stops it beyond there, as it looks from here
void portal_reach(const vms_vector *from, int seg, vms_vector *to, fix most, const object *whose)
{
	vms_vector pos = *from, dir, ahead, up = whose->orient.uvec;
	fix left = most;
	fvi_info hit;

	if (seg == -1 || !portal_any_open())
		return;
	vm_vec_sub(&dir, to, from);
	if (vm_vec_normalize(&dir) <= 0)
		return;
	ahead = dir;
	Trace_flags = FQ_CHECK_OBJS | FQ_IGNORE_POWERUPS;
	Trace_for = whose - Objects;
	go(portal_user(whose), &pos, &seg, &dir, &up, &left, &hit);
	Trace_flags = 0;
	Trace_for = -1;
	if (Passed_through)
		vm_vec_scale_add(to, from, &ahead, most - left);
}
#endif

// How far apart these are: straight, or through a portal if that's shorter
fix portal_dist(int user, const vms_vector *a, const vms_vector *b)
{
	fix nearest = vm_vec_dist((vms_vector *)a, (vms_vector *)b), dist;
	int p, e;

	for (p = 0; p < MAX_PLAYERS; p++)
		for (e = 0; e < PORTAL_ENDS; e++)
			if (Portals[p][e].active && Portals[p][!e].active && can_use(user, p)) {
				dist = vm_vec_dist((vms_vector *)a, &Portals[p][e].pos) + vm_vec_dist(&Portals[p][!e].pos, (vms_vector *)b) - PORTAL_RADIUS*2;
				if (dist < nearest)
					nearest = max(dist, 0);
			}
	return nearest;
}

// Are these no further apart than this, straight or through a portal?
int portal_within(int user, const vms_vector *a, const vms_vector *b, fix dist)
{
	return portal_dist(user, a, b) <= dist;
}

// ---------------------------------------------------------------------------------------------------------------------
// Telling the others

#ifdef NETWORK

static int put_vec(ubyte *buf, const vms_vector *v)
{
	PUT_INTEL_INT(buf, v->x);
	PUT_INTEL_INT(buf + 4, v->y);
	PUT_INTEL_INT(buf + 8, v->z);
	return 12;
}

static int get_vec(const ubyte *buf, vms_vector *v)
{
	v->x = GET_INTEL_INT(buf);
	v->y = GET_INTEL_INT(buf + 4);
	v->z = GET_INTEL_INT(buf + 8);
	return 12;
}

// type, player, sequence, level, flags (1 and 2: that end is there; 4: a keepalive), then each end: segment (2 bytes),
// position, fvec, uvec
static void multi_send_portals(int keepalive)
{
	ubyte buf[MULTI_PORTALS_LEN];
	int n = 0, e;

	if (is_observer())
		return;
	if (!keepalive)
		Own_seq++;
	memset(buf, 0, sizeof(buf));
	buf[n++] = MULTI_PORTALS;
	buf[n++] = Player_num;
	buf[n++] = Own_seq;
	buf[n++] = (ubyte)Current_level_num;
	buf[n++] = (Portals[Player_num][0].active ? 1 : 0) | (Portals[Player_num][1].active ? 2 : 0) | (keepalive ? 4 : 0);
	for (e = 0; e < PORTAL_ENDS; e++)
	{
		const portal *p = &Portals[Player_num][e];

		PUT_INTEL_SHORT(buf + n, p->seg);
		n += 2;
		n += put_vec(buf + n, &p->pos);
		n += put_vec(buf + n, &p->orient.fvec);
		n += put_vec(buf + n, &p->orient.uvec);
	}
	multi_send_data(buf, n, keepalive ? 0 : 2);
}

void multi_do_portals(const ubyte *buf)
{
	int pnum = buf[1], flags = buf[4], n = 5, e;
	portal now[PORTAL_ENDS];

	if (pnum >= MAX_PLAYERS || pnum == Player_num || buf[3] != (ubyte)Current_level_num)
		return;
	// A change that got lost is sent again, maybe after a later one has come. A keepalive isn't, but it can come late: two in
	// a row that are behind and it's their count that's started again.
	if (Seq_known[pnum] && (sbyte)(buf[2] - Seq[pnum]) < 0 && (!(flags & 4) || !Stale[pnum]++))
		return;
	Stale[pnum] = 0;
	Seq[pnum] = buf[2];
	Seq_known[pnum] = 1;
	if (!(flags & 7)) // they've died, so what they had in the air is gone too
		clear_bolts(pnum);

	for (e = 0; e < PORTAL_ENDS; e++)
	{
		portal p;
		vms_vector f, u;

		memset(&p, 0, sizeof(p));
		p.seg = GET_INTEL_SHORT(buf + n);
		n += 2;
		n += get_vec(buf + n, &p.pos);
		n += get_vec(buf + n, &f);
		n += get_vec(buf + n, &u);
		p.active = (flags & (1 << e)) && p.seg >= 0 && p.seg <= Highest_segment_index && (f.x || f.y || f.z);
		if (p.active)
			vm_vector_2_matrix(&p.orient, &f, &u, NULL);
		now[e] = p;
	}
	if (!memcmp(now, Portals[pnum], sizeof(now)))
		return;
#ifdef PORTAL_TEST
	portaltest_theirs(now);
#endif
	land_theirs(pnum, now);
	memcpy(Before[pnum], Portals[pnum], sizeof(now));
	memcpy(Portals[pnum], now, sizeof(now));
}

static void multi_send_portal_warp(int owner, int end)
{
	ubyte buf[4];

	buf[0] = MULTI_PORTAL_WARP;
	buf[1] = Player_num;
	buf[2] = owner;
	buf[3] = end;
	multi_send_data(buf, 4, 2);
}

void multi_do_portal_warp(const ubyte *buf)
{
	int owner = buf[2];

	if (owner >= MAX_PLAYERS || !Portals[owner][0].active || !Portals[owner][1].active)
		return;
	portal_flash(&Portals[owner][0], 1);
	portal_flash(&Portals[owner][1], 1);
	portal_surge(owner);
}

// type, player, sequence (of the player's portals when it was fired), level, end, then where the bolt starts: segment (2
// bytes), position, direction, which way is up
static void multi_send_portal_shot(const portal_bolt *b)
{
	ubyte buf[MULTI_PORTAL_SHOT_LEN];
	int n = 0;

	buf[n++] = MULTI_PORTAL_SHOT;
	buf[n++] = Player_num;
	buf[n++] = Own_seq;
	buf[n++] = (ubyte)Current_level_num;
	buf[n++] = b->end;
	PUT_INTEL_SHORT(buf + n, b->seg);
	n += 2;
	n += put_vec(buf + n, &b->pos);
	n += put_vec(buf + n, &b->dir);
	n += put_vec(buf + n, &b->up);
	multi_send_data(buf, n, 2);
}

void multi_do_portal_shot(const ubyte *buf)
{
	portal_bolt b;
	fvi_info hit;
	int n = 5;

#ifdef PORTAL_TEST
	if (portaltest_hold(buf))
		return;
#endif
	memset(&b, 0, sizeof(b));
	b.active = 1;
	b.owner = buf[1];
	b.end = buf[4];
	b.seg = (short)GET_INTEL_SHORT(buf + n);
	n += 2;
	n += get_vec(buf + n, &b.pos);
	n += get_vec(buf + n, &b.dir);
	n += get_vec(buf + n, &b.up);
	if (!(portal_rules() & (PORTALS_SHOTS_SEEN | PORTALS_SHOTS_HEARD)) || b.owner >= MAX_PLAYERS || b.owner == Player_num ||
		buf[3] != (ubyte)Current_level_num || b.end >= PORTAL_ENDS || b.seg < 0 || b.seg > Highest_segment_index ||
		vm_vec_normalize(&b.dir) <= 0 || vm_vec_normalize(&b.up) <= 0 || (b.seg = find_point_seg(&b.pos, b.seg)) == -1)
		return;

	// Their portals have changed since: it got lost, and was sent again. If they've none now, they've died since. If it's
	// what opened this one, it's down already.
	if (Seq_known[b.owner] && (sbyte)(Seq[b.owner] - buf[2]) > 0)
	{
		const portal *now = Portals[b.owner];

		if (!now[b.end].active && !now[!b.end].active)
			return;
		if (now[b.end].active && opened_it(&b, Before[b.owner], now, &hit))
		{
#ifdef PORTAL_TEST
			portaltest_others_fired(&b);
			portaltest_there_first++;
#endif
			if (portal_rules() & PORTALS_SHOTS_HEARD)
				portal_sound_fired(&b);
			others_landed(&b, &hit, &now[b.end]);
			return;
		}
	}

	*free_bolt(b.owner) = b;
	if (portal_rules() & PORTALS_SHOTS_HEARD)
		portal_sound_fired(&b);
#ifdef PORTAL_TEST
	portaltest_others_fired(&b);
#endif
}

#endif
