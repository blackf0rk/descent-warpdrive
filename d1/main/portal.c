/*
 * D1: Warpdrive
 *
 * Each player can have one pair of portals: two round openings on walls, joined to each other. Anyone can fly through
 * anyone's, but each player only sees their own.
 *
 * Every player's game knows about all the portals (it has to: each game moves its own ship), and only draws its own
 * player's. The owner's game decides where theirs are and tells the others (MULTI_PORTALS); whoever's ship goes
 * through one moves itself, and tells the others so they can show the flash (MULTI_PORTAL_WARP).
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
#define PORTAL_FIT_STEPS 8           // tries between where it was aimed and the middle of that wall

static portal Portals[MAX_PLAYERS][PORTAL_ENDS];
static fix64 Next_place_time, Next_keepalive;
int Portal_warps;
static void load_warp_sound(void);

#ifdef NETWORK
static ubyte Own_seq;                 // goes up each time ours change
static ubyte Seq[MAX_PLAYERS], Seq_known[MAX_PLAYERS];
static void multi_send_portals(int keepalive);
static void multi_send_portal_warp(int owner, int end);
#endif

const portal *portal_get(int pnum, int end)
{
	return &Portals[pnum][end];
}

void portals_clear(int pnum)
{
	if (pnum < 0 || pnum >= MAX_PLAYERS)
		return;
	memset(Portals[pnum], 0, sizeof(Portals[pnum]));
#ifdef NETWORK
	Seq_known[pnum] = 0;
#endif
}

void portals_new_level(void)
{
	int i;

	for (i = 0; i < MAX_PLAYERS; i++)
		portals_clear(i);
	Next_place_time = Next_keepalive = 0;
	Portal_warps = 0;
	portal_flashes_clear();
	portal_sounds_load();
}

void portals_drop_own(void)
{
	if (!Portals[Player_num][0].active && !Portals[Player_num][1].active)
		return;
	portals_clear(Player_num);
#ifdef NETWORK
	if (Game_mode & GM_MULTI)
		multi_send_portals(0);
#endif
}

// ---------------------------------------------------------------------------------------------------------------------
// Placing them

static int trace(const vms_vector *from, int seg, const vms_vector *to, fvi_info *hit)
{
	fvi_query fq;

	fq.p0 = from;
	fq.startseg = seg;
	fq.p1 = to;
	fq.rad = 0;
	fq.thisobjnum = ConsoleObject - Objects;
	fq.ignore_obj_list = NULL;
	fq.flags = 0;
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
	return Segments[seg].children[side] == -1 && Segments[seg].sides[side].wall_num == -1;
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

// Would it run into another, whoever's it is?
static int portal_overlaps(const vms_vector *c, const vms_matrix *m, int end)
{
	int p, e;

	for (p = 0; p < MAX_PLAYERS; p++)
		for (e = 0; e < PORTAL_ENDS; e++)
			if (Portals[p][e].active && !(p == Player_num && e == end) &&
				vm_vec_dot(&Portals[p][e].orient.fvec, &m->fvec) > 0 &&
				vm_vec_dist(&Portals[p][e].pos, c) < PORTAL_RADIUS*2)
				return 1;
	return 0;
}

// Returns 1 if it's there. Nobody else is shown or told anything; the same message covers a wall it doesn't fit on and
// one with somebody's portal already there, so which it was is for the player to work out.
int portal_place(int end)
{
	vms_vector far_off, up, mid, to_mid, c;
	vms_matrix m;
	fvi_info hit;
	int i, ok = 0;

	vm_vec_scale_add(&far_off, &ConsoleObject->pos, &ConsoleObject->orient.fvec, PORTAL_RANGE);
	if (trace(&ConsoleObject->pos, ConsoleObject->segnum, &far_off, &hit) == HIT_WALL &&
		solid_side(hit.hit_side_seg, hit.hit_side))
	{
		// The way up through a portal is the way the ship was up when it was placed
		up = ConsoleObject->orient.uvec;
		vm_vec_scale_add2(&up, &hit.hit_wallnorm, -vm_vec_dot(&up, &hit.hit_wallnorm));
		if (vm_vec_mag(&up) < F1_0/4)
		{
			up = ConsoleObject->orient.fvec;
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
			ok = portal_fits(&c, &m, hit.hit_side_seg) && !portal_overlaps(&c, &m, end);
		}
	}

	if (!ok)
	{
		HUD_init_message_literal(HM_DEFAULT, "The portal won't stick there");
		digi_play_sample(SOUND_BAD_SELECTION, F1_0);
		return 0;
	}

	Portals[Player_num][end].active = 1;
	Portals[Player_num][end].seg = hit.hit_side_seg;
	Portals[Player_num][end].pos = c;
	Portals[Player_num][end].orient = m;
	portal_sound_fired(&Portals[Player_num][end]);
#ifdef NETWORK
	if (Game_mode & GM_MULTI)
		multi_send_portals(0);
#endif
	return 1;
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
	portal_sounds_frame();

#ifdef PORTAL_TEST
	portaltest_frame();
#endif

	if (!can_use_portals())
		return;

	if (pressed && GameTime64 >= Next_place_time && portal_place(end))
		Next_place_time = GameTime64 + PORTAL_RECHARGE;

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

#define CROSSING   (F1_0*3/4)   // how near the wall a ship's middle gets: some walls bulge a little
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
	return vm_vec_mag(&there) < MOUTH;
}

// Is a ship that's here, and about to move by this much, in the mouth of a portal or going into one?
static int find_mouth(object *obj, const vms_vector *move, mouth *m)
{
	int p, e;

	if (obj->type != OBJ_PLAYER || (obj == ConsoleObject && !can_use_portals()))
		return 0;
	for (p = 0; p < MAX_PLAYERS; p++)
		for (e = 0; e < PORTAL_ENDS; e++)
		{
			vms_vector front;
			fvi_info hit;
			fix in;

			m->in = &Portals[p][e];
			m->out = &Portals[p][!e];
			if (!m->in->active || !m->out->active || vm_vec_dist_quick(&obj->pos, (vms_vector *)&m->in->pos) > PORTAL_RADIUS*4 + vm_vec_mag_quick((vms_vector *)move))
				continue;
			where_at(m->in, &obj->pos, &m->off, &m->side);
			in = -vm_vec_dot(move, &m->in->orient.fvec);
			if (m->off < -F1_0/4 || (m->off >= obj->size && m->off - in >= obj->size))
				continue;
			front = m->side; // as it is now, or will be when it gets to the wall
			if (m->off > obj->size)
			{
				vms_vector along = *move;

				vm_vec_scale_add2(&along, &m->in->orient.fvec, in);
				vm_vec_scale_add2(&front, &along, fixdiv(m->off - obj->size, in));
			}
			m->aimed = flying_through(obj, m);
			if (!m->aimed && vm_vec_mag(&front) > MOUTH)
				continue;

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
	*rad = min(*rad, max(min(m.off, after) - F1_0*3/5, 0));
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

	if (!find_mouth(obj, &still, &m) || m.off > obj->size - F1_0/20)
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

// The player's ship is as far into one end as it can get: on from the other, the same way. start_pos (where it was when
// the frame began) is moved along with it, as physics works out speeds from it.
int portal_cross(object *obj, vms_vector *start_pos)
{
	vms_vector still = { 0, 0, 0 }, side, pos, fvec, uvec, v, along, moved;
	mouth m;
	fix in;
	int seg = -1, step;

	if (obj != ConsoleObject || !find_mouth(obj, &still, &m) || m.off > CROSSING + F1_0)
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

#ifdef PORTAL_TEST
	portaltest_crossed(m.end, f2fl(m.off), f2fl(vm_vec_mag(&obj->mtype.phys_info.velocity)), f2fl(vm_vec_dot(&obj->mtype.phys_info.velocity, (vms_vector *)&m.out->orient.fvec)));
#endif
	Portal_warps++;
	portal_flash(m.in, 0);
	portal_flash(m.out, 0);
	digi_play_sample(portal_sound(PORTAL_SOUND_WARP), F1_0); // all round the one going through; the others hear it from each end
	if (m.owner == Player_num)
		portal_surge();
#ifdef NETWORK
	if (Game_mode & GM_MULTI)
	{
		multi_send_portal_warp(m.owner, m.end);
		multi_send_position(obj - Objects);
	}
#endif
	return 1;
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

	if (pnum >= MAX_PLAYERS || pnum == Player_num || buf[3] != (ubyte)Current_level_num)
		return;
	// A change that got lost is sent again, maybe after a later one has come. Keepalives aren't sent again.
	if (!(flags & 4) && Seq_known[pnum] && (sbyte)(buf[2] - Seq[pnum]) < 0)
		return;
	Seq[pnum] = buf[2];
	Seq_known[pnum] = 1;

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
		Portals[pnum][e] = p;
	}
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
	if (owner == Player_num)
		portal_surge();
}

#endif
