/*
 * D1: Warpdrive. Flies the portals by itself, to check them. Only built with -DPORTAL_TEST=ON (tool/test.ps1).
 *
 *   -portal_test host     hosts a game on -portal_mission (CHAOS), starts it once another comes in, then places pairs
 *                         all over the level and flies through each
 *   -portal_test join     joins it, and when the host has finished flies through the host's
 *   -portal_test solo     the same as host, alone in a single-player game
 * What happens goes to ptest.txt, in the folder it was started in.
 */

#ifdef PORTAL_TEST

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#include <SDL.h>

#include "pstypes.h"
#include "fix.h"
#include "vecmat.h"
#include "inferno.h"
#include "segment.h"
#include "gameseg.h"
#include "object.h"
#include "fvi.h"
#include "cntrlcen.h"
#include "collide.h"
#include "player.h"
#include "game.h"
#include "gameseq.h"
#include "mission.h"
#include "playsave.h"
#include "args.h"
#include "timer.h"
#include "strutil.h"
#include "multi.h"
#include "net_udp.h"
#include "portal.h"

int net_udp_setup_game(void);
void net_udp_manual_join_game(void);

#define HOST_TRIALS 100
#define JOIN_TRIALS 40

static int Trial, Passed, Failed, Refused, State, Warps_before, Done, Shots, In_end;
static fix64 State_time;
static fix Speed_before;
static vms_vector Other_last;
static int Other_jumps;
static int Bumped;
static fix Longest, Longest_all; // the longest frame in this trial, and in any

// Its own file, written as it goes: gamelog.txt is only written out when the game closes
static void pt_log(const char *format, ...)
{
	static FILE *f;
	va_list args;

	if (!f && !(f = fopen("ptest.txt", "w")))
		return;
	va_start(args, format);
	vfprintf(f, format, args);
	va_end(args);
	fflush(f);
}

static const char *role(void)
{
	return GameArg.PortalTest ? GameArg.PortalTest : "";
}

int portaltest_on(void)
{
	return *role() != 0;
}

static void press(int key)
{
	SDL_Event e;

	memset(&e, 0, sizeof(e));
	e.type = SDL_KEYDOWN;
	e.key.state = SDL_PRESSED;
	e.key.keysym.sym = key;
	SDL_PushEvent(&e);
	e.type = SDL_KEYUP;
	e.key.state = SDL_RELEASED;
	SDL_PushEvent(&e);
}

void portaltest_press_enter(void)
{
	press(SDLK_RETURN);
}

void portaltest_pilot(void)
{
	if (!portaltest_on())
		return;
	strcpy(Players[Player_num].callsign, !strcmp(role(), "join") ? "ptjoin" : "pthost");
	new_player_config();
	PlayerCfg.AutoDemoSp = PlayerCfg.AutoDemoMp = 0;
	write_player_file();
}

void portaltest_start(void)
{
	if (!portaltest_on())
		return;
	if (!strcmp(role(), "join"))
	{
		multi_protocol = MULTI_PROTO_UDP;
		net_udp_manual_join_game();
		return;
	}
	if (!load_mission_by_name(GameArg.PortalMission))
	{
		pt_log("PTEST FAIL no mission %s\n", GameArg.PortalMission);
		return;
	}
	if (!strcmp(role(), "solo") || !strcmp(role(), "show"))
	{
		Difficulty_level = 0;
		StartNewGame(1);
	}
	else
	{
		multi_protocol = MULTI_PROTO_UDP;
		net_udp_setup_game();
	}
}

static portal Show_at[PORTAL_ENDS];

static void random_matrix(vms_matrix *m)
{
	vms_vector f, u;

	make_random_vector(&f);
	make_random_vector(&u);
	vm_vector_2_matrix(m, &f, &u, NULL);
}

static void put_ship(const vms_vector *pos, int seg)
{
	ConsoleObject->pos = ConsoleObject->last_pos = *pos;
	obj_relink(ConsoleObject - Objects, seg);
	vm_vec_zero(&ConsoleObject->mtype.phys_info.velocity);
	vm_vec_zero(&ConsoleObject->mtype.phys_info.rotvel);
}

static int place_somewhere(int end)
{
	int i;

	for (i = 0; i < 400; i++)
	{
		vms_vector c;
		int seg = (d_rand() * 32768 + d_rand()) % (Highest_segment_index + 1);

		compute_segment_center(&c, &Segments[seg]);
		if (point_near_wall(&c, seg, ConsoleObject->size))
			continue;
		put_ship(&c, seg);
		random_matrix(&ConsoleObject->orient);
		if (portal_place(end))
			return 1;
		Refused++;
	}
	return 0;
}

static int Hit_type, Hit_id, Hit_num; // the last thing but a powerup to hit the ship in this trial
static fix Hit_speed;

void portaltest_hit(int objnum)
{
	if (State != 1 || Objects[objnum].type == OBJ_POWERUP)
		return;
	Hit_type = Objects[objnum].type;
	Hit_id = Objects[objnum].id;
	Hit_speed = vm_vec_mag(&ConsoleObject->mtype.phys_info.velocity);
	Hit_num++;
}

// Physics has worked the ship's speed out again after a collision, and it's much lower
static float degrees(const vms_vector *a, const vms_vector *b)
{
	vms_vector x = *a, y = *b;
	float d;

	vm_vec_normalize(&x);
	vm_vec_normalize(&y);
	d = f2fl(vm_vec_dot(&x, &y));
	return acosf(d > 1 ? 1 : d < -1 ? -1 : d) * 57.2958f;
}

static char Touched[250];
static const portal *Trial_in;
static vms_vector Vel_before, Facing_before;

void portaltest_stopped(int fate, int count, double from, double to, int objnum, double left)
{
	static int last = -1;

	if (State == 1 && to < from * 0.75 && Trial != last && (last = Trial) >= 0)
		pt_log("PTEST note trial %d: %.1f to %.1f, fate %d after %d tries, object %d type %d id %d, %.4f of %.4f s left\n", Trial,
			from, to, fate, count, objnum, objnum < 0 ? -1 : Objects[objnum].type, objnum < 0 ? -1 : Objects[objnum].id, left, f2fl(FrameTime));
}

// It ran into a wall, that wasn't let through as a portal: what and where, the first time
void portaltest_wall(int seg, int side, const vms_vector *norm)
{
	const portal *p = Trial_in;
	vms_vector off, meet;
	fix f, in;

	if (State != 1 || Touched[0])
		return;
	vm_vec_sub(&off, &ConsoleObject->pos, &p->pos);
	f = vm_vec_dot(&off, (vms_vector *)&p->orient.fvec);
	in = -vm_vec_dot(&Vel_before, (vms_vector *)&p->orient.fvec);
	vm_vec_scale_add(&meet, &off, &Vel_before, in > F1_0 ? fixdiv(f, in) : 0);
	snprintf(Touched, sizeof(Touched), "touched side %d:%d first (the portal's on %d), its wall turned %.0f degrees from the portal's, %.2f s in, %.1f out; was headed for %.1f off the middle",
		seg, side, p->seg, degrees(norm, (vms_vector *)&p->orient.fvec), f2fl((fix)(GameTime64 - State_time)), f2fl(f), f2fl(vm_vec_mag(&meet)));
}

// The ship in front of an end, somewhere off its middle, flying at it at an angle
static int line_up(const portal *p)
{
	vms_vector pos, v, up;
	vms_matrix m;
	fix out = F1_0*5 + d_rand()*12, r = (d_rand() - 16384) * 5, u = (d_rand() - 16384) * 5;
	int seg;

	vm_vec_scale_add(&pos, &p->pos, &p->orient.fvec, ConsoleObject->size + out);
	vm_vec_scale_add2(&pos, &p->orient.rvec, r);
	vm_vec_scale_add2(&pos, &p->orient.uvec, u);
	seg = find_point_seg(&pos, p->seg);
	if (seg == -1 || point_near_wall(&pos, seg, ConsoleObject->size))
		return 0;
	put_ship(&pos, seg);

	// From up to 65 degrees off straight, aimed so it gets there near the middle
	{
		float off = d_rand() / 32767.0f * 1.13f, round = d_rand() / 32767.0f * 6.283f, dist = f2fl(out + ConsoleObject->size);

		vm_vec_copy_scale(&v, &p->orient.fvec, fl2f(-60 * cosf(off)));
		vm_vec_scale_add2(&v, &p->orient.rvec, fl2f(60 * sinf(off) * cosf(round)));
		vm_vec_scale_add2(&v, &p->orient.uvec, fl2f(60 * sinf(off) * sinf(round)));
		vm_vec_scale_add(&pos, &p->pos, &v, -fl2f(dist / (60 * cosf(off))));
		vm_vec_scale_add2(&pos, &p->orient.rvec, r / 2);
		vm_vec_scale_add2(&pos, &p->orient.uvec, u / 2);
		seg = find_point_seg(&pos, p->seg);
		if (seg == -1 || point_near_wall(&pos, seg, ConsoleObject->size))
			return 0;
		put_ship(&pos, seg);
	}
	ConsoleObject->mtype.phys_info.velocity = v;
	// Facing up to 90 degrees away from the way it's going, as when sliding or trichording, and any way up
	{
		vms_vector side, facing;
		float turn = d_rand() / 32767.0f * 1.5708f;

		make_random_vector(&side);
		facing = v;
		vm_vec_normalize(&facing);
		vm_vec_scale_add2(&side, &facing, -vm_vec_dot(&side, &facing));
		vm_vec_normalize(&side);
		vm_vec_scale(&facing, fl2f(cosf(turn)));
		vm_vec_scale_add2(&facing, &side, fl2f(sinf(turn)));
		make_random_vector(&up);
		vm_vector_2_matrix(&m, &facing, &up, NULL);
	}
	ConsoleObject->orient = m;
	return 1;
}

static float Off_sum, Off_worst, In_sum, Out_sum;
static int Off_n;

static fix Speed_crossing;
static float Clear_sum;
static int Again;

// Just crossed: is it going and facing the way it should?
static void check_direction(const portal *in, const portal *out)
{
	vms_vector facing = ConsoleObject->orient.fvec, v = ConsoleObject->mtype.phys_info.velocity, want, want_facing, in_n;
	float a, b, i;

	portal_map_dir(&want, &Vel_before, in, out);
	portal_map_dir(&want_facing, &Facing_before, in, out);
	vm_vec_copy_scale(&in_n, (vms_vector *)&in->orient.fvec, -F1_0);
	a = degrees(&want, &v);
	b = degrees(&want_facing, &facing);
	i = degrees(&in_n, &Vel_before);
	if (Hit_num)
		return;
	Off_n++;
	Off_sum += a;
	Off_worst = max(Off_worst, a);
	In_sum += i;
	Out_sum += degrees((vms_vector *)&out->orient.fvec, &v);
	if (a > 5 || b > 5)
		pt_log("PTEST FAIL trial %d: in at %.0f degrees off straight, out at %.0f; flying %.0f and facing %.0f away from where it should\n",
			Trial, i, degrees((vms_vector *)&out->orient.fvec, &v), a, b);
}

static void check_arrival(const portal *in, const portal *out)
{
	vms_vector off;
	fix dist, ahead, speed = vm_vec_mag(&ConsoleObject->mtype.phys_info.velocity);
	int inside = !get_seg_masks(&ConsoleObject->pos, ConsoleObject->segnum, 0, __FILE__, __LINE__).centermask;
	int stuck = object_intersects_wall(ConsoleObject), ok;
	vms_vector facing = ConsoleObject->orient.fvec, v = ConsoleObject->mtype.phys_info.velocity;

	vm_vec_sub(&off, &ConsoleObject->pos, &out->pos);
	dist = vm_vec_mag(&off);
	ahead = vm_vec_dot(&v, &out->orient.fvec);
	vm_vec_normalize(&v);
	// Near the far end, going away from it, still facing the way it's going, no faster, and no more than drag slower
	ok = dist < F1_0*25 && inside && !stuck && speed <= max(Speed_crossing, F1_0*55) + F1_0*5;
	if (ok)
		Passed++;
	else if (Hit_num)
		Bumped++;
	else
	{
		Failed++;
		pt_log("PTEST FAIL trial %d dist %.1f ahead %.1f facing %.2f speed %.1f->%.1f inside %d stuck %d, longest frame %.3f, this one %.3f\n", Trial,
			f2fl(dist), f2fl(ahead), f2fl(vm_vec_dot(&facing, &v)), f2fl(Speed_crossing), f2fl(speed), inside, stuck, f2fl(Longest), f2fl(FrameTime));
	}
}

// Thrust the way it's going, with whichever of the forward, slide and up keys that takes
static void hold_keys(void)
{
	vms_vector way = ConsoleObject->mtype.phys_info.velocity;

	if (vm_vec_normalize(&way) == 0)
		return;
	Controls.forward_thrust_time = fixmul(vm_vec_dot(&way, &ConsoleObject->orient.fvec), FrameTime);
	Controls.sideways_thrust_time = fixmul(vm_vec_dot(&way, &ConsoleObject->orient.rvec), FrameTime);
	Controls.vertical_thrust_time = fixmul(vm_vec_dot(&way, &ConsoleObject->orient.uvec), FrameTime);
}

void portaltest_crossed(int end, float off, float speed, float out_speed)
{
	if (!d_stricmp(role(), "show"))
		pt_log("PTEST note crossed into end %d at %.3f, %.2f off, speed %.1f, %.1f of it outward\n", end, f2fl((fix)GameTime64), off, speed, out_speed);
}

static int trials(int pnum, int n, int place)
{
	const portal *in = portal_get(pnum, In_end), *out = portal_get(pnum, !In_end);

	if (Trial >= n)
		return 1;
	if (State == 0)
	{
		int i, ok = 0;

		if (place && !(place_somewhere(0) && place_somewhere(1)))
		{
			pt_log("PTEST FAIL nowhere to place a portal\n");
			return 1;
		}
		if (!portal_get(pnum, 0)->active || !portal_get(pnum, 1)->active)
			return 0;
		In_end = d_rand() & 1;
		for (i = 0; i < 100 && !ok; i++)
			ok = line_up(portal_get(pnum, In_end));
		if (!ok)
		{
			pt_log("PTEST note trial %d: no room to line up\n", Trial);
			Trial++;
			return 0;
		}
		Warps_before = Portal_warps;
		Touched[0] = 0;
		Trial_in = in = portal_get(pnum, In_end);
		Longest = 0;
		Hit_num = 0;
		State_time = GameTime64;
		State = 1;
	}
	else if (State == 2)
	{
		// Clear of the wall yet? It has half a second
		vms_vector o;
		fix f;

		vm_vec_sub(&o, &ConsoleObject->pos, &out->pos);
		f = vm_vec_dot(&o, &out->orient.fvec);
		if ((f < ConsoleObject->size + F1_0/2 || object_intersects_wall(ConsoleObject)) && GameTime64 < State_time + F1_0/2)
		{
			hold_keys();
			return 0;
		}
		Clear_sum += f2fl((fix)(GameTime64 - State_time));
		check_arrival(in, out);
		State = 4;
		State_time = GameTime64;
	}
	else if (State == 4)
	{
		// Half a second more: it might come round again
		if (GameTime64 < State_time + F1_0/2)
		{
			hold_keys();
			return 0;
		}
		if (Portal_warps > Warps_before + 1)
		{
			vms_vector apart;

			Again++;
			vm_vec_sub(&apart, &in->pos, &out->pos);
			pt_log("PTEST note trial %d: went through %d times in a row; ends %.1f apart, facing %.2f of each other, hit %d things\n", Trial,
				Portal_warps - Warps_before, f2fl(vm_vec_mag(&apart)), f2fl(vm_vec_dot((vms_vector *)&in->orient.fvec, (vms_vector *)&out->orient.fvec)), Hit_num);
		}
		State = 0;
		Trial++;
	}
	else if (Portal_warps > Warps_before)
	{
		check_direction(in, out);
		Speed_crossing = vm_vec_mag(&ConsoleObject->mtype.phys_info.velocity);
		if (Speed_crossing < Speed_before * 3 / 4 || Speed_crossing > Speed_before + F1_0)
			pt_log("PTEST %s trial %d: speed %.1f->%.1f crossing\n", Hit_num ? "note" : "FAIL", Trial, f2fl(Speed_before), f2fl(Speed_crossing));
		State_time = GameTime64;
		State = 2;
	}
	else if (GameTime64 > State_time + F1_0*2)
	{
		Failed++;
		vms_vector off;

		if (Hit_num)
		{
			Failed--;
			Bumped++;
			pt_log("PTEST note trial %d: bumped %d times, last by type %d id %d, to speed %.1f\n", Trial, Hit_num, Hit_type, Hit_id, f2fl(Hit_speed));
		}
		else
		{
		vm_vec_sub(&off, &ConsoleObject->pos, &in->pos);
		pt_log("PTEST FAIL trial %d: never went through; off it %.1f right %.1f up %.1f out, speed %.1f, segment %d, its %d, longest frame %.3f\n",
			Trial, f2fl(vm_vec_dot(&off, &in->orient.rvec)), f2fl(vm_vec_dot(&off, &in->orient.uvec)),
			f2fl(vm_vec_dot(&off, &in->orient.fvec)), f2fl(vm_vec_mag(&ConsoleObject->mtype.phys_info.velocity)),
			ConsoleObject->segnum, in->seg, f2fl(Longest));
		pt_log("PTEST note trial %d: %s\n", Trial, Touched);
		}
		State = 0;
		Trial++;
	}
	if (FrameTime > Longest)
		Longest = FrameTime;
	if (FrameTime > Longest_all)
		Longest_all = FrameTime;
	if (State == 1)
		hold_keys();
	Vel_before = ConsoleObject->mtype.phys_info.velocity;
	Facing_before = ConsoleObject->orient.fvec;
	Speed_before = vm_vec_mag(&ConsoleObject->mtype.phys_info.velocity);
	return 0;
}

// The keys themselves, C and V as a new pilot has them: aimed where a portal is known to go, does each put its own there?
static int keys_checked(void)
{
	static int key, waiting;
	static fix64 since;

	if (key > 1)
		return 1;
	if (!waiting && since && GameTime64 < since + F1_0*3/2)
		return 0; // it's recharging
	if (!waiting)
	{
		portals_drop_own();
		if (!place_somewhere(key))
			return key = 2;
		portals_drop_own();
		press(key ? SDLK_v : SDLK_c);
		waiting = 1;
		since = GameTime64;
	}
	else if (portal_get(Player_num, key)->active || GameTime64 > since + F1_0*3)
	{
		int ok = portal_get(Player_num, key)->active && !portal_get(Player_num, !key)->active;

		pt_log("PTEST %s key %s %s\n", ok ? "ok" : "FAIL", key ? "V" : "C", ok ? "placed its portal" : "didn't place its portal");
		waiting = 0;
		since = GameTime64;
		key++;
	}
	return 0;
}

// Sit a little way off an end, looking at it
static void look_at(const portal *p)
{
	vms_vector pos, back;
	vms_matrix m;
	int seg, d;

	vm_vec_copy_scale(&back, &p->orient.fvec, -F1_0);
	for (d = 30; d > 6; d -= 2)
	{
		vm_vec_scale_add(&pos, &p->pos, &p->orient.fvec, d * F1_0);
		vm_vec_scale_add2(&pos, &p->orient.rvec, d * F1_0 / 5);
		seg = find_point_seg(&pos, p->seg);
		if (seg != -1 && !point_near_wall(&pos, seg, ConsoleObject->size))
		{
			put_ship(&pos, seg);
			vm_vector_2_matrix(&m, &back, (vms_vector *)&p->orient.uvec, NULL);
			ConsoleObject->orient = m;
			return;
		}
	}
}

// Out of the other's way: as far off this player's pair as there's room
static void park(void)
{
	int seg, best = -1;
	fix far_off = 0;
	vms_vector c, at;

	for (seg = 0; seg <= Highest_segment_index; seg++)
	{
		fix a, b;

		compute_segment_center(&c, &Segments[seg]);
		a = vm_vec_dist(&c, &portal_get(Player_num, 0)->pos);
		b = vm_vec_dist(&c, &portal_get(Player_num, 1)->pos);
		if (min(a, b) > far_off && !point_near_wall(&c, seg, ConsoleObject->size))
		{
			far_off = min(a, b);
			best = seg;
			at = c;
		}
	}
	if (best != -1)
		put_ship(&at, best);
}

// Pictures of them: -portal_test show
static void show(void)
{
	static int step = -1, frames, tries, flashed;
	static fix64 from;
	static double ms, worst;
	static const int away[] = { 60, 30, 16, 9, 30 };
	const portal *p;
	vms_vector pos, dir;
	int seg, i;

	if (step >= 0 && GameTime64 < from + F1_0)
	{
		if (step == 19)
			return;
		ConsoleObject->mtype.phys_info.velocity.x = ConsoleObject->mtype.phys_info.velocity.y = ConsoleObject->mtype.phys_info.velocity.z = 0;
		frames++;
		ms += portal_draw_ms;
		worst = max(worst, portal_draw_ms);
		portal_draw_ms = 0;
		if (step >= 6 && step < 12 && !flashed && GameTime64 > from + F1_0*3/4)
		{
			portal_flash_at(portal_get(Player_num, step % 2));
			portal_surge();
			flashed = 1;
		}
		return;
	}
	if (step >= 0)
	{
		pt_log("PTEST show %d: %d frames in %.2f s, portals %.2f ms average, %.2f worst, %d views\n", step, frames, f2fl((fix)(GameTime64 - from)), ms / max(frames, 1), worst, portal_draw_views);
		ms = worst = 0;
		save_screen_shot(1);
	}
	step++;
	frames = flashed = 0;
	if (step == 19) // one flight through, on its own, for its sound
	{
		portals_drop_own();
		place_somewhere(0);
		place_somewhere(1);
		for (i = 0; i < 100 && !line_up(portal_get(Player_num, 0)); i++)
			;
		from = GameTime64 + F1_0*3;
		return;
	}
	if (step >= 20)
	{
		pt_log("PTEST show flew through %d times\n", Portal_warps);
		pt_log("PTEST solo done\n");
		Done = 1;
		return;
	}
	if (step % 6 == 0) // another pair; the third faces itself
	{
		portals_drop_own();
		for (tries = 0; tries < 300; tries++)
		{
			vms_matrix m;

			if (place_somewhere(0) && step == 18)
				break; // on its own, leading nowhere
			if (step < 12)
			{
				if (place_somewhere(1) && vm_vec_dist(&portal_get(Player_num, 0)->pos, &portal_get(Player_num, 1)->pos) > F1_0*60)
					break;
				continue;
			}
			m = ConsoleObject->orient;
			vm_vec_negate(&m.fvec);
			vm_vec_negate(&m.rvec);
			ConsoleObject->orient = m;
			if (portal_place(1) && vm_vec_dot(&portal_get(Player_num, 0)->orient.fvec, &portal_get(Player_num, 1)->orient.fvec) < -F1_0*9/10)
				break;
		}
	}
	p = portal_get(Player_num, step % 2);
	if (step % 6 == 5) // nothing to see but the level, for the frame rate
		portals_drop_own();
	for (i = step == 18 ? 16 : step % 6 < 5 ? away[step % 6] : 30; i > 5; i--)
	{
		fix side = step % 6 == 4 ? i * F1_0*3/4 : i * F1_0/8;
		vms_matrix m;

		vm_vec_scale_add(&pos, &Show_at[step % 2].pos, &Show_at[step % 2].orient.fvec, i * F1_0);
		if (step % 6 < 5)
		{
			Show_at[step % 2] = *p;
			vm_vec_scale_add(&pos, &p->pos, &p->orient.fvec, i * F1_0);
			vm_vec_scale_add2(&pos, &p->orient.rvec, side);
		}
		seg = find_point_seg(&pos, Show_at[step % 2].seg);
		if (seg == -1 || point_near_wall(&pos, seg, ConsoleObject->size))
			continue;
		put_ship(&pos, seg);
		vm_vec_sub(&dir, &Show_at[step % 2].pos, &pos);
		vm_vector_2_matrix(&m, &dir, &Show_at[step % 2].orient.uvec, NULL);
		ConsoleObject->orient = m;
		break;
	}
	from = GameTime64;
}

void portaltest_frame(void)
{
	static int begun;
	int join = !strcmp(role(), "join"), other = join ? 0 : 1;

	static int was_dead, was_playing;

	static fix64 beat;

	if (!portaltest_on())
		return;
	if (timer_query() > beat + F1_0*15)
	{
		beat = timer_query();
		pt_log("PTEST note %s alive: trial %d, stage %d, game time %.0f, reactor gone %d\n", role(), Trial, Shots, f2fl((fix)min(GameTime64, (fix64)0x7fffffff)),
			Control_center_destroyed);
	}
	if (Done)
		return;
	if (!Player_is_dead != !was_dead)
		pt_log("PTEST note %s %s\n", role(), Player_is_dead ? "died" : "is alive again");
	was_dead = Player_is_dead;
	if ((Game_mode & GM_MULTI) && (Players[other].connected == CONNECT_PLAYING) != was_playing)
	{
		was_playing = !was_playing;
		pt_log("PTEST note %s: the other player %s\n", role(), was_playing ? "is in" : "is gone");
	}
	if (Player_is_dead)
		return;
	Players[Player_num].shields = ConsoleObject->shields = F1_0*100;
	if ((Game_mode & GM_MULTI) && Players[other].connected != CONNECT_PLAYING)
		return;
	if (GameTime64 < F1_0*3)
		return;
	if (!begun)
	{
		begun = 1;
		pt_log("PTEST %s in the game: level %d, %d segments\n", role(), Current_level_num, Highest_segment_index + 1);
		pt_log("PTEST %s sound: %s\n", role(), portal_sound_from[0] ? portal_sound_from : "FAIL, none");
	}

	if (!strcmp(role(), "show"))
	{
		show();
		return;
	}

	// The other ship, as it's seen here: how often it has jumped
	if (Game_mode & GM_MULTI)
	{
		object *o = &Objects[Players[other].objnum];

		if (vm_vec_dist(&o->pos, &Other_last) > F1_0*25)
			Other_jumps++;
		Other_last = o->pos;
	}

	if (!join)
	{
		if (!Shots && keys_checked() && trials(Player_num, HOST_TRIALS, 1))
		{
			pt_log("PTEST %s done: %d passed, %d failed, %d bumped, %d places refused, longest frame %.3f\n", role(), Passed, Failed, Bumped, Refused, f2fl(Longest_all));
			pt_log("PTEST %s angles: in %.1f degrees off straight on average, out %.1f; direction off by %.1f on average, %.1f at worst; clear of the wall in %.2f s\n", role(), In_sum / max(Off_n, 1), Out_sum / max(Off_n, 1), Off_sum / max(Off_n, 1), Off_worst, Clear_sum / max(Off_n, 1));
			Shots = 1;
			State_time = GameTime64;
			look_at(portal_get(Player_num, 0));
		}
		if (Shots == 1 && GameTime64 > State_time + F1_0)
		{
			save_screen_shot(1);
			look_at(portal_get(Player_num, 1));
			State_time = GameTime64;
			Shots = 2;
		}
		else if (Shots == 2 && GameTime64 > State_time + F1_0)
		{
			save_screen_shot(1);
			Shots = 3;
			State_time = GameTime64;
			park();
		}
		else if (Shots == 3 && GameTime64 > State_time + F1_0*100)
		{
			pt_log("PTEST %s saw the other ship jump %d times\n", role(), Other_jumps);
			Players[Player_num].shields = 0;
			apply_damage_to_player(ConsoleObject, ConsoleObject, F1_0*200, 0); // its pair should go with it
			Done = 1;
		}
		return;
	}

	// Joining: wait for the host's pair to stay put, then use it
	if (Shots == 0)
	{
		static vms_vector last;
		const portal *p = portal_get(0, 0);

		if (!p->active || !portal_get(0, 1)->active || memcmp(&last, &p->pos, sizeof(last)))
		{
			last = p->pos;
			State_time = GameTime64;
		}
		else if (GameTime64 > State_time + F1_0*6)
		{
			pt_log("PTEST join saw the host's ship jump %d times\n", Other_jumps);
			look_at(p);
			State_time = GameTime64;
			Shots = 1;
		}
	}
	else if (Shots == 1 && GameTime64 > State_time + F1_0)
	{
		save_screen_shot(1);
		State_time = GameTime64;
		Shots = 2;
	}
	else if (Shots == 2 && (State || Trial || GameTime64 > State_time + F1_0) && trials(0, JOIN_TRIALS, 0))
	{
		pt_log("PTEST join done: %d passed, %d failed, %d bumped\n", Passed, Failed, Bumped);
		Shots = 3;
	}
	else if (Shots == 3 && !portal_get(0, 0)->active && !portal_get(0, 1)->active)
	{
		pt_log("PTEST join: ok the host's pair went away when it died\n");
		Done = 1;
	}
}

#endif
