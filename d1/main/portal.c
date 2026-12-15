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

#define PORTAL_RANGE     (F1_0*1000) // how far off a wall can be
#define PORTAL_RECHARGE  F1_0        // between placing one and the next
#define PORTAL_KEEPALIVE (F1_0*3)    // how often the others are told where ours are, for whoever joined or missed it
#define PORTAL_SIDES     32          // of the ring, as drawn
#define PORTAL_FIT_STEPS 8           // tries between where it was aimed and the middle of that wall

static portal Portals[MAX_PLAYERS][PORTAL_ENDS];
static fix64 Next_place_time, Next_keepalive;
int Portal_warps;
#ifdef PORTAL_TEST
const char *portal_why;
#endif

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
	digi_play_sample(SOUND_GOOD_SELECTION_SECONDARY, F1_0);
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
static void map_dir(vms_vector *out, const vms_vector *in, const portal *from, const portal *to)
{
	fix r = vm_vec_dot(in, &from->orient.rvec), u = vm_vec_dot(in, &from->orient.uvec), f = vm_vec_dot(in, &from->orient.fvec);

	vm_vec_copy_scale(out, &to->orient.rvec, -r);
	vm_vec_scale_add2(out, &to->orient.uvec, u);
	vm_vec_scale_add2(out, &to->orient.fvec, -f);
}

// Is the ship, up against a wall, up against this?
static int at_portal(object *obj, const vms_vector *wall_norm, const portal *p)
{
	vms_vector off, front;
	fvi_info hit;
	fix r, u, f;

	if (vm_vec_dot(wall_norm, &p->orient.fvec) < F1_0*9/10 || vm_vec_dot(&obj->mtype.phys_info.velocity, &p->orient.fvec) >= 0)
		return 0;
	if (vm_vec_dist_quick(&obj->pos, (vms_vector *)&p->pos) > PORTAL_RADIUS*3)
		return 0;
	vm_vec_sub(&off, &obj->pos, &p->pos);
	r = vm_vec_dot(&off, &p->orient.rvec);
	u = vm_vec_dot(&off, &p->orient.uvec);
	f = vm_vec_dot(&off, &p->orient.fvec);
	if (f < 0 || f > obj->size + F1_0 || fixmul(r, r) + fixmul(u, u) > fixmul(PORTAL_RADIUS, PORTAL_RADIUS))
		return 0;

	// Levels can have two places in the same spot ("4d"): be sure it's the one with the portal in it
	vm_vec_scale_add(&front, &p->pos, &p->orient.fvec, F1_0);
#ifdef PORTAL_TEST
	{
		static char why[80];
		int fate = trace(&obj->pos, obj->segnum, &front, &hit);
		snprintf(why, sizeof(why), "at it, trace %d to segment %d", fate, hit.hit_seg);
		portal_why = why;
	}
#endif
	return trace(&obj->pos, obj->segnum, &front, &hit) == HIT_NONE &&
		(hit.hit_seg == p->seg || find_connect_side(&Segments[p->seg], &Segments[hit.hit_seg]) != -1);
}

static void portal_flash(const portal *p)
{
	vms_vector pos;
	object *flash;
	int seg;

	vm_vec_scale_add(&pos, &p->pos, &p->orient.fvec, F1_0*2);
	if ((seg = find_point_seg(&pos, p->seg)) == -1)
		return;
	flash = object_create_explosion(seg, &pos, PORTAL_RADIUS, VCLIP_PLAYER_APPEARANCE);
	if (flash && Vclip[VCLIP_PLAYER_APPEARANCE].sound_num > -1)
		digi_link_sound_to_object(Vclip[VCLIP_PLAYER_APPEARANCE].sound_num, flash - Objects, 0, F1_0);
}

int portal_warp_object(object *obj, const vms_vector *wall_norm, vms_vector *start_pos)
{
	const portal *in = NULL, *out = NULL;
	vms_vector off, across, pos, fvec, uvec, v, moved;
	int p, e, owner = 0, end = 0, seg = -1, step;

	if (obj != ConsoleObject || !can_use_portals())
		return 0;

	for (p = 0; p < MAX_PLAYERS && !in; p++)
		for (e = 0; e < PORTAL_ENDS && !in; e++)
			if (Portals[p][0].active && Portals[p][1].active && at_portal(obj, wall_norm, &Portals[p][e]))
			{
				in = &Portals[p][e];
				out = &Portals[p][!e];
				owner = p;
				end = e;
			}
	if (!in)
		return 0;

	// Off the middle going in, as far off it coming out; nearer, if there's something in the way at that side
	vm_vec_sub(&off, &obj->pos, &in->pos);
	vm_vec_scale_add2(&off, &in->orient.fvec, -vm_vec_dot(&off, &in->orient.fvec));
	map_dir(&across, &off, in, out);
	for (step = 4; step >= 0; step--)
	{
		vm_vec_scale_add(&pos, &out->pos, &out->orient.fvec, obj->size + F1_0/4);
		vm_vec_scale_add2(&pos, &across, F1_0 * step / 4);
		seg = find_point_seg(&pos, out->seg);
		if (seg != -1 && !point_near_wall(&pos, seg, obj->size))
			break;
	}
	if (seg == -1)
		return 0;

	vm_vec_sub(&v, &obj->pos, start_pos);
	map_dir(&moved, &v, in, out);
	vm_vec_sub(start_pos, &pos, &moved);

	map_dir(&fvec, &obj->orient.fvec, in, out);
	map_dir(&uvec, &obj->orient.uvec, in, out);
	vm_vector_2_matrix(&obj->orient, &fvec, &uvec, NULL);
	v = obj->mtype.phys_info.velocity;
	map_dir(&obj->mtype.phys_info.velocity, &v, in, out);
	v = obj->mtype.phys_info.thrust;
	map_dir(&obj->mtype.phys_info.thrust, &v, in, out);

	obj->pos = obj->last_pos = pos;
	obj_relink(obj - Objects, seg);

	Portal_warps++;
	portal_flash(in);
	portal_flash(out);
#ifdef NETWORK
	if (Game_mode & GM_MULTI)
	{
		multi_send_portal_warp(owner, end);
		multi_send_position(obj - Objects);
	}
#endif
	return 1;
}

// ---------------------------------------------------------------------------------------------------------------------
// Drawing

static void ring_point(g3s_point *pt, const portal *p, fix radius, int i)
{
	vms_vector v;
	fix s, c;

	fix_sincos((i % PORTAL_SIDES) * (F1_0 / PORTAL_SIDES), &s, &c);
	vm_vec_scale_add(&v, &p->pos, &p->orient.fvec, F1_0/4); // just off the wall, so it isn't lost in it
	vm_vec_scale_add2(&v, &p->orient.rvec, fixmul(c, radius));
	vm_vec_scale_add2(&v, &p->orient.uvec, fixmul(s, radius));
	g3_rotate_point(pt, &v);
}

static void render_portal(const portal *p, int end)
{
	g3s_point pts[PORTAL_SIDES], quad[4], *list[PORTAL_SIDES];
	int i, turn = (int)((GameTime64 / (F1_0/24)) % PORTAL_SIDES);
	int open = Portals[Player_num][!end].active;

	// Inside it, a haze; brighter once it leads somewhere
	for (i = 0; i < PORTAL_SIDES; i++)
	{
		ring_point(&pts[i], p, PORTAL_RADIUS*7/8, i); // up to the ring and no further: drawn in the same place, they'd flicker
		list[i] = &pts[i];
	}
	gr_settransblend(open ? 20 : 27, GR_BLEND_ADDITIVE_A);
	gr_setcolor(end == PORTAL_BLUE ? BM_XRGB(4, 12, 31) : BM_XRGB(31, 14, 2));
	g3_draw_poly(PORTAL_SIDES, list);

	// The ring, with four brighter stretches going round it
	gr_settransblend(GR_FADE_OFF, GR_BLEND_NORMAL);
	for (i = 0; i < 4; i++)
		list[i] = &quad[i];
	for (i = 0; i < PORTAL_SIDES; i++)
	{
		int bright = open && (i + (end == PORTAL_BLUE ? turn : PORTAL_SIDES - turn)) % 8 < 3;

		if (end == PORTAL_BLUE)
			gr_setcolor(bright ? BM_XRGB(20, 26, 31) : BM_XRGB(4, 12, 31));
		else
			gr_setcolor(bright ? BM_XRGB(31, 26, 14) : BM_XRGB(31, 14, 2));
		ring_point(&quad[0], p, PORTAL_RADIUS, i);
		ring_point(&quad[1], p, PORTAL_RADIUS, i + 1);
		ring_point(&quad[2], p, PORTAL_RADIUS*7/8, i + 1);
		ring_point(&quad[3], p, PORTAL_RADIUS*7/8, i);
		g3_draw_poly(4, list);
	}
}

void portals_render(void)
{
	vms_vector front;
	fvi_info hit;
	int e;

	if (Newdemo_state == ND_STATE_PLAYBACK || is_observer() || Viewer != ConsoleObject)
		return;
	for (e = 0; e < PORTAL_ENDS; e++)
	{
		const portal *p = &Portals[Player_num][e];

		if (!p->active)
			continue;
#ifdef OGL
		if (GameCfg.ClassicDepth && !(Game_mode & GM_MULTI))
#endif
		{
			// Nothing hides what's behind a wall in this mode, so look whether there is one
			vm_vec_scale_add(&front, &p->pos, &p->orient.fvec, F1_0);
			if (trace(&Viewer->pos, Viewer->segnum, &front, &hit) != HIT_NONE)
				continue;
		}
		render_portal(p, e);
	}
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
	portal_flash(&Portals[owner][0]);
	portal_flash(&Portals[owner][1]);
}

#endif
