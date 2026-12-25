/*
 * Descent Warpdrive. Flies the portals by itself, to check them. Only built with -DPORTAL_TEST=ON (tool/test.ps1).
 *
 *   -portal_test host     hosts a game on -portal_mission (CHAOS), starts it once another comes in, then places pairs
 *                         all over the level and flies through each
 *   -portal_test join     joins it, and when the host has finished flies through the host's
 *   -portal_test solo     the same as host, alone in a single-player game
 *   -portal_test keys     binds portal keys on the controls screens, with pictures of those, and presses them
 *   -portal_test hum      sits by an open portal, further and further off, and without it, to listen to
 *   -portal_test fire     fires five portals, one at a time, to listen to
 *   -portal_test shots    fires every weapon at portals, alone
 *   -portal_test pics     takes pictures for the readme: portals from all over the level, one picture each
 *   -portal_test film     the same, but a run of pictures of firing a portal and flying through it, several times
 * With PORTAL_TEST_RULES set, host and join check that the host's portal rules do what they say instead.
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
#include "kconfig.h"
#include "args.h"
#include "timer.h"
#include "strutil.h"
#include "multi.h"
#include "net_udp.h"
#include "portal.h"

#ifdef DESCENT2
#define KEYS_MORE KeySettingsD2X
#else
#define KEYS_MORE KeySettingsD1X
#endif
#include "laser.h"
#include "weapon.h"
#include "robot.h"
#include "ai.h"
#include "fireball.h"
#include "polyobj.h"

int net_udp_setup_game(void);
int find_homing_object_complete(vms_vector *curpos, object *tracker, int track_obj_type1, int track_obj_type2);
void net_udp_manual_join_game(void);

#define QUICK       (GameArg.PortalQuick) // two games: straight to the shooting
#define HOST_TRIALS (QUICK ? 3 : strcmp(role(), "solo") ? 100 : 400) // alone, there's time for more
#define JOIN_TRIALS (QUICK ? 2 : 40)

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
	if (!strcmp(role(), "solo") || !strcmp(role(), "show") || !strcmp(role(), "shots") || !strcmp(role(), "fire") || !strcmp(role(), "keys") || !strcmp(role(), "hum") || !strcmp(role(), "pics") || !strcmp(role(), "film"))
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

static int Shot_hit_type, Hit_id, Hit_num; // the last thing but a powerup to hit the ship in this trial
static fix Hit_speed;

void portaltest_hit(int objnum)
{
	if (State != 1 || Objects[objnum].type == OBJ_POWERUP)
		return;
	Shot_hit_type = Objects[objnum].type;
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

	if ((State != 1 && State != 2) || Touched[0])
		return;
	vm_vec_sub(&off, &ConsoleObject->pos, &p->pos);
	f = vm_vec_dot(&off, (vms_vector *)&p->orient.fvec);
	in = -vm_vec_dot(&Vel_before, (vms_vector *)&p->orient.fvec);
	vm_vec_scale_add(&meet, &off, &Vel_before, in > F1_0 ? fixdiv(f, in) : 0);
	snprintf(Touched, sizeof(Touched), "touched side %d:%d first (the portal's on %d), its wall turned %.0f degrees from the portal's, %.2f s in, %.1f out; was headed for %.1f off the middle",
		seg, side, p->seg, degrees(norm, (vms_vector *)&p->orient.fvec), f2fl((fix)(GameTime64 - State_time)), f2fl(f), f2fl(vm_vec_mag(&meet)));
}

// The ship in front of an end, somewhere off its middle, flying at it at an angle
static int room(const vms_vector *from, int seg, const vms_vector *to, fix rad);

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
		// With nothing for the ship to scrape on the way there
		{
			vms_vector near_it;

			vm_vec_scale_add(&near_it, &pos, &v, fl2f((dist - f2fl(ConsoleObject->size) - 0.9f) / (60 * cosf(off))));
			if (!room(&pos, seg, &near_it, ConsoleObject->size))
				return 0;
		}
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
		pt_log("PTEST note trial %d: through %d times so far; once out, %s\n", Trial, Portal_warps - Warps_before, Touched[0] ? Touched : "touched nothing");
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
		Touched[0] = 0;
		Trial_in = out;
	}
	else if (GameTime64 > State_time + F1_0*2)
	{
		Failed++;
		vms_vector off;

		if (Hit_num)
		{
			Failed--;
			Bumped++;
			pt_log("PTEST note trial %d: bumped %d times, last by type %d id %d, to speed %.1f\n", Trial, Hit_num, Shot_hit_type, Hit_id, f2fl(Hit_speed));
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
static int sit_at(const portal *p, int d);

static void look_at(const portal *p)
{
	vms_vector pos, back, front;
	vms_matrix m;
	int seg, d;

	vm_vec_copy_scale(&back, &p->orient.fvec, -F1_0);
	vm_vec_scale_add(&front, &p->pos, &p->orient.fvec, F1_0); // with nothing in between
	for (d = 30; d > 6; d -= 2)
	{
		vm_vec_scale_add(&pos, &p->pos, &p->orient.fvec, d * F1_0);
		vm_vec_scale_add2(&pos, &p->orient.rvec, d * F1_0 / 5);
		seg = find_point_seg(&pos, p->seg);
		if (seg != -1 && !point_near_wall(&pos, seg, ConsoleObject->size) && room(&pos, seg, &front, F1_0/4))
		{
			put_ship(&pos, seg);
			vm_vector_2_matrix(&m, &back, (vms_vector *)&p->orient.uvec, NULL);
			ConsoleObject->orient = m;
			return;
		}
	}
	sit_at(p, 12); // nowhere to the side has room: straight on, then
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
			portal_surge(Player_num);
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

// Every weapon, at portals from all angles: those on line for the opening go through and on along it, those that aren't
// hit the wall, and one fired with the ship's nose in a portal starts from the other end
#define SHOTS_EACH 8

static int Shot, Shot_sig, Shot_crossed, Blobs_crossed, Blob_id = PLAYER_SMART_HOMING_ID;
static vms_vector Shot_vel, Shot_want, Shot_at, Shot_out, Shot_went;

static int Any_crossed;

void portaltest_shot_crossed(object *obj)
{
	Any_crossed++;
	if (obj->id == Blob_id)
		Blobs_crossed++;
	if (obj - Objects != Shot || obj->signature != Shot_sig || Shot_crossed++)
		return;
	Shot_out = obj->pos;
	Shot_went = obj->mtype.phys_info.velocity;
}

static char Shot_wall[160];

static int Shot_object;

void portaltest_shot_object(object *obj, const object *other)
{
	if (obj - Objects != Shot || obj->signature != Shot_sig || Shot_object)
		return;
	Shot_object = 1;
	snprintf(Shot_wall, sizeof(Shot_wall), "hit an object, type %d id %d", other->type, other->id);
}

void portaltest_shot_wall(object *obj, int seg, int side, const vms_vector *norm)
{
	const portal *out = portal_get(Player_num, 1);
	vms_vector x;

	if (obj - Objects != Shot || obj->signature != Shot_sig || Shot_wall[0])
		return;
	vm_vec_sub(&x, &obj->pos, &out->pos);
	snprintf(Shot_wall, sizeof(Shot_wall), "hit side %d:%d (the far portal's on %d), turned %.0f degrees from it, %.1f off it and %.1f from its middle", seg, side, out->seg,
		degrees(norm, &out->orient.fvec), f2fl(vm_vec_dot(&x, &out->orient.fvec)), f2fl(vm_vec_mag(&x)));
}

// Is there room for something this big to go this way?
static int room(const vms_vector *from, int seg, const vms_vector *to, fix rad)
{
	fvi_query fq;
	fvi_info hit;

	fq.p0 = from;
	fq.startseg = seg;
	fq.p1 = to;
	fq.rad = rad;
	fq.thisobjnum = ConsoleObject - Objects;
	fq.ignore_obj_list = NULL;
	fq.flags = 0;
	return find_vector_intersection(&fq, &hit) == HIT_NONE;
}

// Portals fired: does the bolt get to where the crosshairs were, through a portal or not, and open one there?
static int bolts(void)
{
	static int n, going, ok, through, shot, pictures;
	static fix64 since;
	static portal want;
	static float worst, slowest;
	portal *blue = (portal *)portal_get(Player_num, 0), *orange = (portal *)portal_get(Player_num, 1);

	if (n == 40)
	{
		pt_log("PTEST %s bolts: %d of %d opened a portal where the crosshairs were, %d of them through a portal; %.2f units off at worst, %.2f s at most\n",
			ok == n ? "ok" : "FAIL", ok, n, through, worst, slowest);
		return 1;
	}
	if (!going)
	{
		portal was;

		portals_drop_own();
		if (n % 2) // through the blue one, and it's the orange one that moves
		{
			if (!place_somewhere(1) || !place_somewhere(0))
				return 1;
			was = *orange;
			if (!portal_place(1) || !memcmp(&was.pos, &orange->pos, sizeof(was.pos)))
				return 0;
			want = *orange;
			*orange = was;
		}
		else
		{
			if (!place_somewhere(1))
				return 1;
			want = *orange;
			portals_drop_own();
		}
		portal_fire(1);
		since = GameTime64;
		going = 1;
		shot = 0;
		return 0;
	}
	vm_vec_zero(&ConsoleObject->mtype.phys_info.velocity);
	if (Portal_bolts[0].active)
	{
		if (!shot && pictures < 10 && Portal_bolts[0].gone > F1_0*(6 + pictures * 3))
		{
			save_screen_shot(1);
			shot = 1;
			pictures++;
		}
		if (GameTime64 < since + F1_0*6)
			return 0;
	}
	else if (shot == 1 && GameTime64 < since + F1_0*6) // and one of it landing
	{
		save_screen_shot(1);
		shot = 2;
		return 0;
	}
	{
		float off = f2fl(vm_vec_dist(&orange->pos, &want.pos));

		worst = max(worst, off);
		slowest = max(slowest, f2fl((fix)(GameTime64 - since)));
		if (orange->active && off < 0.5f)
		{
			ok++;
			through += n % 2;
		}
		else
			pt_log("PTEST FAIL bolt %d: %s, %.2f from where it should be\n", n, orange->active ? "there's a portal" : "no portal", off);
	}
	going = 0;
	n++;
	return 0;
}

// Homing things, with something to hit that's only in sight through a portal, and not straight ahead
static int seekers(void)
{
	// With a child, the missile's gone off there and it's what it throws out that this is about
	static const struct { int id, child; const char *name; } kinds[] = { { HOMING_ID, 0, "homing missile" }, { MEGA_ID, 0, "mega missile" }, { PLAYER_SMART_HOMING_ID, 0, "smart blob" },
#ifdef DESCENT2
		{ EARTHSHAKER_MEGA_ID, 0, "earthshaker bomblet" }, { EARTHSHAKER_ID, EARTHSHAKER_MEGA_ID, "earthshaker's bomblets" },
		{ SUPERPROX_ID, SMART_MINE_HOMING_ID, "smart mine's blobs" },
#endif
		{ SMART_ID, PLAYER_SMART_HOMING_ID, "smart missile's blobs" } };
	static int kind, n, going, robot = -1, hits, turned, blobs, aimed, crossed;
	static fix64 since;
	static float least;
	const portal *in = portal_get(Player_num, 0), *out = portal_get(Player_num, 1);
	vms_vector pos, at, v, near_out;
	int seg, at_seg, i, d;

	if (kind == (int)(sizeof(kinds) / sizeof(*kinds)))
		return 1;
	if (!going)
	{
		if (robot != -1)
			obj_delete(robot);
		robot = -1;
		if (!place_somewhere(0) || !place_somewhere(1))
			return 1;
		park();
		d = 18 + (d_rand() >> 11);
		vm_vec_scale_add(&pos, &in->pos, &in->orient.fvec, d * F1_0);
		vm_vec_scale_add(&at, &out->pos, &out->orient.fvec, F1_0*20);
		vm_vec_scale_add2(&at, &out->orient.rvec, F1_0 * (n & 1 ? 7 : -7));
		vm_vec_scale_add(&near_out, &out->pos, &out->orient.fvec, F1_0*6);
		vm_vec_scale_add(&v, &in->pos, &in->orient.fvec, F1_0*2);
		if ((seg = find_point_seg(&pos, in->seg)) == -1 || (at_seg = find_point_seg(&at, out->seg)) == -1 || point_near_wall(&at, at_seg, F1_0*6) ||
			!room(&pos, seg, &v, F1_0*3/2) || find_point_seg(&near_out, out->seg) == -1 || !room(&near_out, find_point_seg(&near_out, out->seg), &at, F1_0*4) ||
			room(&pos, seg, &at, 0))
			return 0;
		robot = obj_create(OBJ_ROBOT, 0, at_seg, &at, &vmd_identity_matrix, F1_0*4, CT_NONE, MT_NONE, RT_POLYOBJ);
		if (robot < 0)
			return 0;
		Objects[robot].rtype.pobj_info.model_num = Robot_info[0].model_num;
		Objects[robot].shields = F1_0*10000;
		vm_vec_copy_scale(&v, &in->orient.fvec, -F1_0);
		Shot = Laser_create_new(&v, &pos, seg, ConsoleObject - Objects, kinds[kind].id, 0);
		if (Shot < 0)
			return 0;
		Shot_sig = Objects[Shot].signature;
		Shot_crossed = Blobs_crossed = 0;
		if (Weapon_info[kinds[kind].id].homing_flag)
			Objects[Shot].ctype.laser_info.track_goal = find_homing_object_complete(&pos, &Objects[Shot], OBJ_ROBOT, -1); // as one fired in a netgame
		portal_map_dir(&Shot_want, &v, in, out);
		Blob_id = kinds[kind].child;
		if (kinds[kind].child)
		{
			create_smart_children(&Objects[Shot], 6);
			obj_delete(Shot);
			for (i = 0; i <= Highest_object_index; i++)
				if (Objects[i].type == OBJ_WEAPON && Objects[i].id == kinds[kind].child && Objects[i].lifeleft > 0)
				{
					blobs++;
					aimed += Objects[i].ctype.laser_info.track_goal == robot;
				}
		}
		since = GameTime64;
		going = 1;
		return 0;
	}
	if (GameTime64 < since + F1_0*3 && Objects[robot].shields == F1_0*10000)
		return 0;
	if (kinds[kind].child && GameTime64 < since + F1_0*3) // all of them
		return 0;
	going = 0;
	if (kinds[kind].child)
	{
		crossed += Blobs_crossed;
		if (Objects[robot].shields < F1_0*10000)
			hits++;
		else
			pt_log("PTEST note %s %d: %d went through, none hit\n", kinds[kind].name, n, Blobs_crossed);
	}
	else
	{
		float turn = Shot_crossed ? degrees(&Shot_want, &Shot_went) : 0;

		turned += turn > 3;
		if (Objects[robot].shields < F1_0*10000)
			hits++;
		else
			pt_log("PTEST note %s %d: %s, having turned %.1f degrees, and missed\n", kinds[kind].name, n, Shot_crossed ? "went through" : "never went through", turn);
	}
	for (i = 0; i <= Highest_object_index; i++)
		if (Objects[i].type == OBJ_WEAPON)
			Objects[i].flags |= OF_SHOULD_BE_DEAD;
	if (++n == 12)
	{
		if (kinds[kind].child)
			pt_log("PTEST %s %s: %d of %d sent at a target only in sight through a portal, %d went through; it was hit %d times of %d\n", hits >= 10 && aimed == blobs ? "ok" : "FAIL", kinds[kind].name, aimed, blobs, crossed, hits, n);
		else
			pt_log("PTEST %s %s: %d of %d turned toward a target only in sight through a portal before going in, %d hit it\n", hits >= 10 && (turned >= 10 || !Weapon_info[kinds[kind].id].homing_flag) ? "ok" : "FAIL", kinds[kind].name, turned, n, hits);
		kind++;
		n = hits = turned = blobs = aimed = crossed = 0;
	}
	return 0;
}

#ifdef DESCENT2
// The omega cannon, at a robot only in sight through a portal: locked on to it from off to one side, then fired straight in
static int omega(void)
{
	static int n, going, robot = -1, hits, blobs, beyond, made, direct;
	static fix nearest;
	static fix64 since;
	const portal *in = portal_get(Player_num, 0), *out = portal_get(Player_num, 1);
	vms_vector pos, at, near_out, v;
	int seg, at_seg, i;

	if (n == 48)
	{
		pt_log("PTEST %s omega cannon: hit a robot only in sight through a portal %d times of %d; %d of its %d blobs were beyond\n", hits >= direct - 1 ? "ok" : "FAIL", hits, 24, beyond, blobs);
		pt_log("PTEST note with no portal between them, %d times of 24\n", direct);
		return 1;
	}
	if (!going)
	{
		if (robot != -1)
			obj_delete(robot);
		robot = -1;
		if (!place_somewhere(0) || !place_somewhere(1))
			return 1;
		vm_vec_scale_add(&pos, &in->pos, &in->orient.fvec, F1_0*14);
		if ((n & 1) && n < 12) // from off to one side, where only locking on gets it
			vm_vec_scale_add2(&pos, &in->orient.rvec, F1_0*3);
		vm_vec_scale_add(&at, &out->pos, &out->orient.fvec, F1_0*16);
		vm_vec_scale_add(&near_out, &out->pos, &out->orient.fvec, F1_0*2);
		vm_vec_scale_add(&v, &in->pos, &in->orient.fvec, F1_0*2);
		if ((seg = find_point_seg(&pos, in->seg)) == -1 || (at_seg = find_point_seg(&at, out->seg)) == -1 || point_near_wall(&at, at_seg, F1_0*5) || point_near_wall(&pos, seg, F1_0*5) ||
			!room(&pos, seg, &v, F1_0) || (i = find_point_seg(&near_out, out->seg)) == -1 || !room(&near_out, i, &at, F1_0*3/2) || room(&pos, seg, &at, 0))
			return 0;
		robot = obj_create(OBJ_ROBOT, 0, at_seg, &at, &vmd_identity_matrix, F1_0*4, CT_NONE, MT_NONE, RT_POLYOBJ);
		if (robot < 0)
			return 0;
		Objects[robot].rtype.pobj_info.model_num = Robot_info[0].model_num;
		Objects[robot].shields = F1_0*10000;
		if (n >= 24) // from this side of the far end, to compare with
		{
			pos = near_out;
			seg = i;
		}
		put_ship(&pos, seg);
		vm_vec_sub(&v, n >= 24 ? &at : &in->pos, &pos);
		vm_vec_normalize(&v);
		vm_vector_2_matrix(&ConsoleObject->orient, &v, (vms_vector *)&in->orient.uvec, NULL);
		Omega_charge = F1_0;
		Objects[robot].ctype.ai_info.CLOAKED = n % 24 >= 12; // no locking on to it: straight ahead
		made = 0;
		nearest = F1_0*1000;
		Laser_create_new(&v, &pos, seg, ConsoleObject - Objects, OMEGA_ID, 0);
		for (i = 0; i <= Highest_object_index; i++)
			if (Objects[i].type == OBJ_WEAPON && Objects[i].id == OMEGA_ID && !(Objects[i].flags & OF_SHOULD_BE_DEAD))
			{
				blobs += n < 24;
				made++;
				nearest = min(nearest, vm_vec_dist(&Objects[i].pos, &at));
				beyond += n < 24 && vm_vec_dist(&Objects[i].pos, &out->pos) < vm_vec_dist(&Objects[i].pos, &in->pos);
			}
		since = GameTime64;
		going = 1;
		return 0;
	}
	vm_vec_zero(&ConsoleObject->mtype.phys_info.velocity);
	if (n == 2 || n == 14)
		save_screen_shot(1);
	if (GameTime64 < since + F1_0 && Objects[robot].shields == F1_0*10000)
		return 0;
	going = 0;
	if (Objects[robot].shields < F1_0*10000)
		*(n < 24 ? &hits : &direct) += 1;
	else
		pt_log("PTEST note omega %d (%s): missed, the last of it %.1f from the robot at first; %d there\n", n, n % 24 >= 12 ? "straight ahead" : "locked on", f2fl(nearest), made);
	n++;
	return 0;
}
#endif

static int shots(void)
{
	static const struct { int id; const char *name; } kinds[] = { { 0, "laser 1" }, { 3, "laser 4" }, { VULCAN_ID, "vulcan" }, { SPREADFIRE_ID, "spreadfire" },
		{ PLASMA_ID, "plasma" }, { FUSION_ID, "fusion" }, { CONCUSSION_ID, "concussion" }, { HOMING_ID, "homing" }, { SMART_ID, "smart" }, { MEGA_ID, "mega" }, { FLARE_ID, "flare" },
#ifdef DESCENT2
		{ LASER_ID_L6, "laser 6" }, { GAUSS_ID, "gauss" }, { HELIX_ID, "helix" }, { PHOENIX_ID, "phoenix" }, { FLASH_ID, "flash" }, { GUIDEDMISS_ID, "guided" }, { MERCURY_ID, "mercury" },
		{ EARTHSHAKER_ID, "earthshaker" }, { EARTHSHAKER_MEGA_ID, "earthshaker bomblet" }, 
#endif
	};
	static int kind, n, going, hit, miss, through, beside, worst_n, noses, nose_ok, tries;
	static fix64 since;
	static float worst_dir, worst_line;
	static fix farthest;
	static int wants, from;
	const portal *in = portal_get(Player_num, 0), *out = portal_get(Player_num, 1);
	object *o = &Objects[Shot];
	vms_vector v, side, aim, pos, x;
	float off, round, lateral, a, b;
	int seg;
	fix rad;
	static fix size; // this kind's

	if (!kind && !n && getenv("PORTAL_TEST_FROM")) // past the weapons one by one, to the bolts, the omega or the missiles
	{
		kind = sizeof(kinds) / sizeof(*kinds);
		noses = 41;
		from = atoi(getenv("PORTAL_TEST_FROM"));
	}
	if (kind == (int)(sizeof(kinds) / sizeof(*kinds)))
	{
		// The nose of the ship in one, firing
		if (noses == 40)
		{
			pt_log("PTEST %s nose in a portal: %d of %d shots came out of the other\n", nose_ok == noses ? "ok" : "FAIL", nose_ok, noses);
			noses++;
		}
		if (noses > 40)
		{
			static int stage;

			stage = max(stage, from);
			if (stage == 0 && bolts())
				stage = 1;
#ifdef DESCENT2
			else if (stage == 1 && omega())
				stage = 2;
#else
			else if (stage == 1)
				stage = 2;
#endif
			else if (stage == 2 && seekers())
				stage = 3;
			if (stage < 3)
				return 0;
			pt_log("PTEST solo done\n");
			return 1;
		}
		if (!place_somewhere(0) || !place_somewhere(1))
			return 1;
		vm_vec_scale_add(&pos, &in->pos, &in->orient.fvec, F1_0 + d_rand() * 2);
		vm_vec_scale_add2(&pos, &in->orient.rvec, (d_rand() - 16384) * 3);
		if ((seg = find_point_seg(&pos, in->seg)) == -1)
			return 0;
		put_ship(&pos, seg);
		vm_vec_copy_scale(&v, &in->orient.fvec, -F1_0);
		vm_vector_2_matrix(&ConsoleObject->orient, &v, (vms_vector *)&in->orient.uvec, NULL);
		Player_fired_laser_this_frame = -1;
		Laser_player_fire(ConsoleObject, 0, noses & 1, 0, 0, ConsoleObject->orient.fvec);
		noses++;
		seg = Player_fired_laser_this_frame;
		if (seg >= 0 && Objects[seg].type == OBJ_WEAPON)
		{
			vm_vec_sub(&x, &Objects[seg].pos, &in->pos);
			off = f2fl(vm_vec_dot(&x, &in->orient.fvec));
			portal_map_dir(&x, &ConsoleObject->orient.fvec, in, out);
			// Out of the other end already, or this side of the wall still and about to go in
			if ((vm_vec_dist(&Objects[seg].pos, &out->pos) < F1_0*8 && degrees(&x, &Objects[seg].mtype.phys_info.velocity) < 2) || off > 0.2f)
				nose_ok++;
			else
				pt_log("PTEST FAIL nose shot %d: %.1f off the wall, %.1f from the other end\n", noses, off, f2fl(vm_vec_dist(&Objects[seg].pos, &out->pos)));
		}
		else
			pt_log("PTEST FAIL nose shot %d: no shot\n", noses);
		return 0;
	}

	if (!going)
	{
		if (!place_somewhere(0) || !place_somewhere(1))
			return 1;
		rad = max(F1_0, size);
		for (tries = 0; tries < 60; tries++)
		{
			wants = n % 4 != 3;
			off = d_rand() / 32767.0f * 1.1f;
			round = d_rand() / 32767.0f * 6.283f;
			lateral = wants ? d_rand() / 32767.0f * 4.9f : 5.8f + d_rand() / 32767.0f * 2;
			a = d_rand() / 32767.0f * 6.283f;
			vm_vec_copy_scale(&side, &in->orient.rvec, fl2f(lateral * cosf(a)));
			vm_vec_scale_add2(&side, &in->orient.uvec, fl2f(lateral * sinf(a)));
			vm_vec_add(&aim, &in->pos, &side);
			vm_vec_copy_scale(&v, &in->orient.fvec, fl2f(-cosf(off)));
			vm_vec_scale_add2(&v, &in->orient.rvec, fl2f(sinf(off) * cosf(round)));
			vm_vec_scale_add2(&v, &in->orient.uvec, fl2f(sinf(off) * sinf(round)));
			vm_vec_scale_add(&pos, &aim, &v, -F1_0*12);
			// Nothing else in the way, going in or coming out
			vm_vec_scale_add(&x, &aim, &v, -F1_0*3/2);
			if ((seg = find_point_seg(&pos, in->seg)) == -1 || !room(&pos, seg, &x, rad))
				continue;
			portal_map_dir(&Shot_want, &v, in, out);
			portal_map_dir(&Shot_at, &side, in, out);
			vm_vec_add2(&Shot_at, (vms_vector *)&out->pos);
			if (wants)
			{
				vms_vector near_out, far_out;
				int s2;

				vm_vec_scale_add(&near_out, &Shot_at, &Shot_want, F1_0*3/2);
				vm_vec_scale_add(&far_out, &Shot_at, &Shot_want, F1_0*8);
				if ((s2 = find_point_seg(&near_out, out->seg)) == -1 || !room(&near_out, s2, &far_out, rad))
					continue;
			}
			break;
		}
		if (tries == 60)
			return 0;
		Shot = Laser_create_new(&v, &pos, seg, ConsoleObject - Objects, kinds[kind].id, 0);
		if (Shot < 0)
			return 0;
		if (Objects[Shot].size > rad) // a fat one needs more room than that: again
		{
			size = Objects[Shot].size;
			obj_delete(Shot);
			return 0;
		}
		Shot_sig = Objects[Shot].signature;
		Objects[Shot].ctype.laser_info.track_goal = -1; // straight on
		Shot_vel = Objects[Shot].mtype.phys_info.velocity;
		Shot_crossed = 0;
		Shot_wall[0] = 0;
		Shot_object = 0;
		farthest = 0;
		since = GameTime64;
		going = 1;
		return 0;
	}

	// How far out of the other end it got
	if (Shot_crossed && o->type == OBJ_WEAPON && o->signature == Shot_sig)
	{
		vm_vec_sub(&x, &o->pos, &out->pos);
		farthest = max(farthest, vm_vec_dot(&x, &out->orient.fvec));
	}
	if (o->type == OBJ_WEAPON && o->signature == Shot_sig && !(o->flags & OF_SHOULD_BE_DEAD) && farthest < F1_0*3 && GameTime64 < since + F1_0)
		return 0;
	going = 0;
	if (Shot_object) // not what this is about: again
	{
		pt_log("PTEST note %s %d: %s\n", kinds[kind].name, n, Shot_wall);
		return 0;
	}
	if (wants)
	{
		a = b = 0;
		if (Shot_crossed)
		{
			fix along;

			a = degrees(&Shot_want, &Shot_went);
			vm_vec_sub(&x, &Shot_out, &Shot_at); // how far off the line it should be on
			along = vm_vec_dot(&x, &Shot_want);
			vm_vec_scale_add2(&x, &Shot_want, -along);
			b = f2fl(vm_vec_mag(&x));
			worst_dir = max(worst_dir, a);
			worst_line = max(worst_line, b);
		}
		hit++;
		if (Shot_crossed && a < 2 && b < 0.5f && farthest > F1_0*3/2)
			through++;
		else
			pt_log("PTEST FAIL %s %d: %s, %.1f degrees and %.2f units off its line, got %.1f out; %s\n", kinds[kind].name, n, Shot_crossed ? "went through" : "never went through", a, b, f2fl(farthest), Shot_wall);
	}
	else
	{
		miss++;
		if (!Shot_crossed)
			beside++;
		else
			pt_log("PTEST FAIL %s %d: aimed beside it and went through\n", kinds[kind].name, n);
	}
	if (o->type == OBJ_WEAPON && o->signature == Shot_sig)
		o->flags |= OF_SHOULD_BE_DEAD;
	if (++n == SHOTS_EACH)
	{
		pt_log("PTEST %s %s: %d of %d went through, %d of %d beside it hit the wall; at worst %.2f degrees and %.2f units off its line\n",
			through == hit && beside == miss ? "ok" : "FAIL", kinds[kind].name, through, hit, beside, miss, worst_dir, worst_line);
		kind++;
		n = hit = miss = through = beside = 0;
		worst_dir = worst_line = 0;
		size = 0;
	}
	return 0;
}

// Straight out from a portal, looking at it
static int sit_at(const portal *p, int d)
{
	vms_vector pos, back;
	int seg;

	vm_vec_scale_add(&pos, &p->pos, &p->orient.fvec, d * F1_0);
	if ((seg = find_point_seg(&pos, p->seg)) == -1)
		return 0;
	put_ship(&pos, seg);
	vm_vec_copy_scale(&back, &p->orient.fvec, -F1_0);
	vm_vector_2_matrix(&ConsoleObject->orient, &back, (vms_vector *)&p->orient.uvec, NULL);
	return 1;
}

// What's pressed on the controls screens, one a few frames after another. 1 is a picture.
static const int Keyboard_script[] = { 1,
#ifdef DESCENT2
	SDLK_UP, SDLK_UP, SDLK_RIGHT,
#else
	SDLK_RIGHT, SDLK_RIGHT, SDLK_DOWN, SDLK_DOWN, SDLK_DOWN, SDLK_DOWN,
#endif
	SDLK_RETURN, SDLK_g,
	SDLK_RIGHT, SDLK_RETURN, SDLK_h, SDLK_DOWN, SDLK_RETURN, SDLK_j, 1, SDLK_ESCAPE, 0 };
static const int Look_script[] = { 1, SDLK_ESCAPE, 0 };
static const int *Script;

void portaltest_screen_drawn(void)
{
	static int frames;

	if (!portaltest_on() || !Script || !*Script || ++frames % 4)
		return;
	if (*Script == 1)
		save_screen_shot(1);
	else
		press(*Script);
	Script++;
}

static int keys(void)
{
	static const struct { int key, end; char name; } presses[] = { { SDLK_g, 0, 'G' }, { SDLK_h, 0, 'H' }, { SDLK_v, 1, 'V' }, { SDLK_j, 1, 'J' }, { SDLK_c, -1, 'C' } };
	static char *titles[] = { "KEYBOARD", "JOYSTICK", "MOUSE", "WEAPON KEYS" };
	static int step, pressed;
	static fix64 next;
	const ubyte *k = PlayerCfg.KEYS_MORE;
	int i, end = -1;

	if (GameTime64 < next)
		return 0;
	if (step < 4)
	{
		Script = step ? Look_script : Keyboard_script;
		kconfig(step, titles[step]);
		step++;
		next = GameTime64 + F1_0/10;
		return 0;
	}
	if (step == 4)
	{
		ubyte was[sizeof(PlayerCfg.KEYS_MORE)], main_keys[sizeof(PlayerCfg.KeySettings)];

		pt_log("PTEST %s bound: portal 1 %02x %02x, portal 2 %02x %02x\n", k[30] == 0x22 && k[36] == 0x23 && k[33] == 0x2f && k[39] == 0x24 ? "ok" : "FAIL", k[30], k[36], k[33], k[39]);
		memcpy(was, PlayerCfg.KEYS_MORE, sizeof(was));
		memcpy(main_keys, PlayerCfg.KeySettings, sizeof(main_keys));
		write_player_file();
		memset(PlayerCfg.KEYS_MORE, 0x55, sizeof(was));
		read_player_file();
		pt_log("PTEST %s saved and loaded\n", !memcmp(was, PlayerCfg.KEYS_MORE, sizeof(was)) && !memcmp(main_keys, PlayerCfg.KeySettings, sizeof(main_keys)) ? "ok" : "FAIL");
		kc_set_controls();
		step++;
	}
	if (pressed)
	{
		for (i = 0; i < PORTAL_BOLTS; i++)
			if (Portal_bolts[i].active)
				end = Portal_bolts[i].end;
		if (end == -1)
			end = portal_get(Player_num, 0)->active ? 0 : portal_get(Player_num, 1)->active ? 1 : -1;
		pt_log("PTEST %s %c fired portal %d\n", end == presses[step - 5].end ? "ok" : "FAIL", presses[step - 5].name, end + 1);
		pressed = 0;
		step++;
		next = GameTime64 + F1_0*3/2;
		return step - 5 == sizeof(presses) / sizeof(presses[0]);
	}
	portals_drop_own();
	press(presses[step - 5].key);
	pressed = 1;
	next = GameTime64 + F1_0/10;
	return 0;
}

static int hum(void)
{
	static const struct { int off, seconds; } steps[] = { { 8, 60 }, { 30, 4 }, { 60, 4 }, { 90, 4 }, { 0, 4 }, { 8, 4 } };
	static int step = -1, n;
	static fix64 next;

	if (step == -1)
	{
		// One with a long way straight out of it
		for (; n < 4000; n++)
		{
			vms_vector pos, d;

			portals_drop_own();
			if (!place_somewhere(0))
				continue;
			vm_vec_scale_add(&pos, &portal_get(Player_num, 0)->pos, &portal_get(Player_num, 0)->orient.fvec, F1_0*90);
			d = portal_get(Player_num, 0)->pos;
			vm_vec_scale_add2(&d, &portal_get(Player_num, 0)->orient.fvec, F1_0*6);
			if (room(&d, portal_get(Player_num, 0)->seg, &pos, F1_0*5))
				break;
		}
		if (n == 4000)
		{
			pt_log("PTEST FAIL nowhere to listen\n");
			return 1;
		}
	}
	else if (GameTime64 < next)
		return 0;
	if (++step == sizeof(steps) / sizeof(steps[0]))
		return 1;
	if (!steps[step].off)
		portals_drop_own();
	else
	{
		if (!portal_get(Player_num, 0)->active && !portal_place(0)) // it's still looking at where it was
			pt_log("PTEST FAIL can't put it back\n");
		sit_at(portal_get(Player_num, 0), steps[step].off);
	}
	pt_log("PTEST hum: %d units off from %.2f for %d s\n", steps[step].off, f2fl((fix)GameTime64), steps[step].seconds);
	next = GameTime64 + i2f(steps[step].seconds);
	return 0;
}

static fix Lit = F1_0/4; // how bright it has to be where a picture's taken

// Somewhere lit, the right way up, facing any way round
static int stand_somewhere(void)
{
	int i;

	for (i = 0; i < 400; i++)
	{
		vms_vector c, f;
		vms_matrix m;
		float a = d_rand() / 32767.0f * 6.283f;
		int seg = (d_rand() * 32768 + d_rand()) % (Highest_segment_index + 1);

		compute_segment_center(&c, &Segments[seg]);
		if (Segments[seg].static_light < Lit || point_near_wall(&c, seg, ConsoleObject->size * 3/2))
			continue;
		put_ship(&c, seg);
		f.x = fl2f(cosf(a));
		f.y = (d_rand() - 16384) / 2;
		f.z = fl2f(sinf(a));
		vm_vec_normalize(&f);
		vm_vector_2_matrix(&m, &f, (vms_vector *)&vmd_identity_matrix.uvec, NULL);
		ConsoleObject->orient = m;
		return 1;
	}
	return 0;
}

static int lit_portal(int end, fix near_by, fix far_off)
{
	const portal *p = portal_get(Player_num, end);
	fix d;

	if (!portal_place(end) || Segments[p->seg].static_light < Lit)
		return 0;
	d = vm_vec_dist(&p->pos, &ConsoleObject->pos);
	return d > near_by && d < far_off;
}

static void turn(float degrees_round)
{
	vms_angvec a = { 0, 0, (fixang)(degrees_round / 360 * 65536) };
	vms_matrix r, m;

	vm_angles_2_matrix(&r, &a);
	vm_matrix_x_matrix(&m, &ConsoleObject->orient, &r);
	ConsoleObject->orient = m;
}

// How far off straight the ship sees a portal, in degrees
static float off_straight(const portal *p)
{
	vms_vector to;

	vm_vec_sub(&to, &ConsoleObject->pos, &p->pos);
	return degrees(&to, &p->orient.fvec);
}

// Looking into this one, does the ship see itself, through the other? Where, if so
static int sees_itself(const portal *in, const portal *out, vms_vector *image)
{
	vms_vector off, eye;
	float f, g, r, u;

	vm_vec_sub(&off, &ConsoleObject->pos, &out->pos);
	if (vm_vec_dot(&off, &out->orient.fvec) < F1_0*8 || !portal_clear_line(&ConsoleObject->pos, ConsoleObject->segnum, &out->pos))
		return 0;
	portal_map_dir(image, &off, out, in);
	vm_vec_sub(&eye, &ConsoleObject->pos, &in->pos);
	f = f2fl(vm_vec_dot(&eye, &in->orient.fvec));
	g = f / (f - f2fl(vm_vec_dot(image, &in->orient.fvec)));
	r = f2fl(vm_vec_dot(&eye, &in->orient.rvec)) * (1 - g) + f2fl(vm_vec_dot(image, &in->orient.rvec)) * g;
	u = f2fl(vm_vec_dot(&eye, &in->orient.uvec)) * (1 - g) + f2fl(vm_vec_dot(image, &in->orient.uvec)) * g;
	vm_vec_add2(image, &in->pos);
	return f > 5 && r * r + u * u < 3 * 3 && vm_vec_dist(image, &ConsoleObject->pos) < F1_0*65;
}

static int pics(void)
{
	static int n;
	static fix64 next;
	int i;

	if (GameTime64 < next)
		return 0;
	if (n)
		save_screen_shot(1);
	if (n++ == 60)
		return 1;
	if (n == 1)
		select_cockpit(CM_FULL_SCREEN);
	for (i = 0; i < 4000; i++)
	{
		const portal *a = portal_get(Player_num, 0), *b = portal_get(Player_num, 1);
		vms_vector mid, dir;
		vms_matrix m;

		portals_drop_own();
		if (n % 3 == 0) // both ends in view
		{
			if (!stand_somewhere() || !lit_portal(0, F1_0*16, F1_0*60))
				continue;
			turn((d_rand() & 1 ? 1 : -1) * (30 + d_rand() / 32767.0f * 45));
			if (!lit_portal(1, F1_0*16, F1_0*60) || (off_straight(a) < 35 && off_straight(b) < 35))
				continue;
			vm_vec_avg(&mid, &a->pos, &b->pos);
		}
		else // the ship itself, seen from the other end: side on, or from behind
		{
			vms_vector image;

			if (!stand_somewhere() || !lit_portal(n & 1, F1_0*12, F1_0*40))
				continue;
			turn((d_rand() & 1 ? 1 : -1) * (40 + d_rand() / 32767.0f * 140));
			if (!lit_portal(!(n & 1), F1_0*10, F1_0*45))
				continue;
			if (!sees_itself(portal_get(Player_num, n & 1), portal_get(Player_num, !(n & 1)), &image) || off_straight(portal_get(Player_num, n & 1)) < 20)
				continue;
			mid = portal_get(Player_num, n & 1)->pos;
			vm_vec_scale_add2(&mid, &ConsoleObject->orient.rvec, (d_rand() - 16384) * 8);
		}
		vm_vec_sub(&dir, &mid, &ConsoleObject->pos);
		vm_vector_2_matrix(&m, &dir, (vms_vector *)&vmd_identity_matrix.uvec, NULL);
		ConsoleObject->orient = m;
		break;
	}
	next = GameTime64 + F1_0*3/4;
	return 0;
}

fix portaltest_frame_time;

static int film(void)
{
	static int n, frame, warps, i;
	static fix64 from;
	const portal *a = portal_get(Player_num, 0), *b = portal_get(Player_num, 1);
	fix t = GameTime64 - from;
	vms_vector way;

	if (!n || t > F1_0*47/10)
	{
		if (n++ == 14)
			return 1;
		select_cockpit(CM_FULL_SCREEN);
		portaltest_frame_time = F1_0/20;
		Lit = F1_0/2;
		for (i = 0; i <= Highest_object_index; i++) // picking them up flashes the screen
			if (Objects[i].type == OBJ_POWERUP)
				Objects[i].flags |= OF_SHOULD_BE_DEAD;
		for (i = 0; i < 20000; i++)
		{
			vms_vector out;
			vms_matrix m;

			portals_drop_own();
			if (!stand_somewhere() || !lit_portal(0, 0, F1_0*300))
				continue;
			if (n % 2)
				turn((d_rand() & 1 ? 1 : -1) * (40 + d_rand() / 32767.0f * 140));
			else if (!stand_somewhere())
				continue;
			if (!lit_portal(1, F1_0*28, F1_0*50) || off_straight(b) < 25 || off_straight(b) > 60)
				continue;
			if (n % 2 ? !sees_itself(b, a, &way) : vm_vec_dist(&a->pos, &b->pos) < F1_0*80)
				continue;
			portal_map_dir(&out, &ConsoleObject->orient.fvec, b, a);
			vm_vec_scale_add(&way, &a->pos, &a->orient.fvec, F1_0*8);
			vm_vec_scale_add(&out, &way, &out, F1_0*40);
			if (find_point_seg(&way, a->seg) == -1 || !room(&way, find_point_seg(&way, a->seg), &out, ConsoleObject->size))
				continue;
			// Once more with the blue one only: the orange one's fired on film
			{
				portal blue = *a;
				vms_vector at = ConsoleObject->pos;
				int seg = ConsoleObject->segnum;

				m = ConsoleObject->orient;
				portals_drop_own();
				way = blue.pos;
				vm_vec_scale_add2(&way, &blue.orient.fvec, F1_0*8);
				put_ship(&way, find_point_seg(&way, blue.seg));
				vm_vec_copy_scale(&out, &blue.orient.fvec, -F1_0);
				vm_vector_2_matrix(&ConsoleObject->orient, &out, (vms_vector *)&blue.orient.uvec, NULL);
				if (!portal_place(0))
					continue;
				put_ship(&at, seg);
				ConsoleObject->orient = m;
			}
			break;
		}
		pt_log("PTEST film %d starts at picture %d after %d tries\n", n, frame, i);
		from = GameTime64;
		warps = Portal_warps;
		i = 0;
		return 0;
	}
	if (t > F1_0*6/10)
	{
		save_screen_shot(1);
		frame++;
	}
	if (!i && t > F1_0*9/10)
	{
		portal_fire(1);
		i = 1;
	}
	if (t > F1_0*2)
	{
		way = ConsoleObject->orient.fvec;
		if (Portal_warps == warps && b->active)
			vm_vec_normalized_dir(&way, (vms_vector *)&b->pos, &ConsoleObject->pos);
		vm_vec_copy_scale(&ConsoleObject->mtype.phys_info.velocity, &way, min((t - F1_0*2) * 45, F1_0*32));
	}
	return 0;
}

static int is_at(const object *o, const portal *p, int d)
{
	vms_vector pos;

	vm_vec_scale_add(&pos, &p->pos, &p->orient.fvec, d * F1_0);
	return vm_vec_dist(&o->pos, &pos) < F1_0*3;
}

// Where both ships are from the portals, and every shot that's about, once a second
static void log_shooting(void)
{
	static fix64 next;
	const object *h = &Objects[Players[0].objnum], *j = &Objects[Players[1].objnum];
	vms_vector a, b;
	int i;

	if (GameTime64 < next)
		return;
	next = GameTime64 + F1_0/2;
	vm_vec_sub(&a, &h->pos, &portal_get(0, 0)->pos);
	vm_vec_sub(&b, &j->pos, &portal_get(0, 1)->pos);
	pt_log("PTEST note %s at %.1f: host %.1f out of %.1f from its end, joiner %.1f out of %.1f from the other, firing %d, energy %.0f, weapon %d, flags %x\n", role(), f2fl((fix)GameTime64),
		f2fl(vm_vec_dot(&a, &portal_get(0, 0)->orient.fvec)), f2fl(vm_vec_mag(&a)), f2fl(vm_vec_dot(&b, &portal_get(0, 1)->orient.fvec)), f2fl(vm_vec_mag(&b)),
		Controls.fire_primary_state, f2fl(Players[Player_num].energy), Players[Player_num].primary_weapon, Players[Player_num].flags);
	for (i = 0; i <= Highest_object_index; i++)
		if (Objects[i].type == OBJ_WEAPON)
		{
			vm_vec_sub(&a, &Objects[i].pos, &portal_get(0, 0)->pos);
			vm_vec_sub(&b, &Objects[i].pos, &portal_get(0, 1)->pos);
			pt_log("PTEST note   shot %d id %d: %.1f out of %.1f from end 0, %.1f out of %.1f from end 1, going %.2f out of end 0\n", i, Objects[i].id,
				f2fl(vm_vec_dot(&a, &portal_get(0, 0)->orient.fvec)), f2fl(vm_vec_mag(&a)), f2fl(vm_vec_dot(&b, &portal_get(0, 1)->orient.fvec)), f2fl(vm_vec_mag(&b)),
				f2fl(vm_vec_dot(&Objects[i].orient.fvec, &portal_get(0, 0)->orient.fvec)));
		}
}

// ---------------------------------------------------------------------------------------------------------------------
// What the host's rules do. The host fires some portals, then leaves a pair for the other to look at, fly at and shoot at.

#define RULES_SHOTS 12
#define RULES_TRIES 10

int portaltest_slow, portaltest_there_first;
static int Rules_fired, Rules_landed, Rules_right, Rules_want_open, Rules_want_end;
static portal Rules_want;
static fix64 Rules_check, Rules_snap, Rules_release;
static fix Rules_latest; // the longest the host's word on where one landed has taken
static portal Rules_had[PORTAL_ENDS][4]; // where the host's have been, the latest first
static int Rules_had_n[PORTAL_ENDS], Rules_had_then; // how many times each has moved, and that when the last shot was fired
static int Rules_gone_since; // how many landed where the host's did, but it had moved again by then

// A new pair of the host's
void portaltest_theirs(const portal *now)
{
	int e;

	for (e = 0; e < PORTAL_ENDS; e++)
		if (memcmp(&now[e], &Rules_had[e][0], sizeof(portal)))
		{
			memmove(&Rules_had[e][1], &Rules_had[e][0], sizeof(Rules_had[e]) - sizeof(portal));
			Rules_had[e][0] = now[e];
			Rules_had_n[e]++;
		}
}
static ubyte Rules_held[MULTI_PORTAL_SHOT_LEN];

static int check(int ok, const char *what)
{
	pt_log("PTEST %s rules %d: %s\n", ok ? "ok" : "FAIL", portal_rules(), what);
	return ok;
}

extern void digi_get_sound_loc(vms_matrix *listener, vms_vector *listener_pos, int listener_seg, vms_vector *sound_pos, int sound_seg, fix max_volume, int *volume, int *pan, fix max_distance);

// How loud one of the host's has just been here, to go with what -Sound records: they fade with distance like any other
static void note_volume(const char *what, int n, const vms_vector *at, int seg)
{
	vms_vector pos = *at;
	int volume, pan;

	digi_get_sound_loc(&Viewer->orient, &Viewer->pos, Viewer->segnum, &pos, seg, F1_0, &volume, &pan, F1_0*256);
	pt_log("PTEST note shot %d %s %.0f away: volume %.2f\n", n, what, f2fl(vm_vec_dist(&pos, &Viewer->pos)), portal_rules() & PORTALS_SHOTS_HEARD ? f2fl(volume) : 0);
}

// In turn, the host's shots are as they are; so slow here that the portal they open is there first, as it can be with any
// delay; and lost, then sent again once it's there
int portaltest_hold(const ubyte *buf)
{
	static int told;

	if (buf != Rules_held)
	{
		if (!getenv("PORTAL_TEST_RULES") || told++ % 3 != 2)
			return 0;
		memcpy(Rules_held, buf, sizeof(Rules_held));
		Rules_release = GameTime64 + F1_0*3/4;
		return 1;
	}
	return 0;
}

static void compare_landed(int last_chance);

// To beside whoever fired it, looking along with it, for a picture
void portaltest_others_fired(const portal_bolt *b)
{
	vms_vector side, pos, ahead;
	int d, seg;

	portaltest_slow = Rules_fired++ % 3 == 1;
	compare_landed(1); // the one before
	Rules_had_then = Rules_had_n[b->end];
	note_volume("fired", Rules_fired, &b->pos, b->seg);
	vm_vec_cross(&side, (vms_vector *)&b->dir, (vms_vector *)&b->up);
	vm_vec_scale_add(&ahead, &b->pos, &b->dir, F1_0*40);
	for (d = -10; d <= 10; d += 20)
	{
		vm_vec_scale_add(&pos, &b->pos, &side, d * F1_0);
		seg = find_point_seg(&pos, b->seg);
		if (seg == -1 || point_near_wall(&pos, seg, ConsoleObject->size))
			continue;
		put_ship(&pos, seg);
		vm_vec_sub2(&ahead, &pos);
		vm_vector_2_matrix(&ConsoleObject->orient, &ahead, (vms_vector *)&b->up, NULL);
		Rules_snap = GameTime64 + F1_0/10;
		break;
	}
}

void portaltest_others_landed(const portal_bolt *b, const portal *opened)
{
	compare_landed(1); // the one before
	Rules_landed++;
	Rules_want_open = opened != NULL;
	if (opened)
	{
		Rules_want = *opened;
		note_volume("landed", Rules_landed, &opened->pos, opened->seg);
	}
	Rules_want_end = b->end;
	Rules_check = GameTime64;
}

// Room to fly at it and shoot at it?
static int roomy(const portal *p)
{
	int i, ok = 0;

	for (i = 0; i < 40 && !ok; i++)
		ok = line_up(p);
	return ok && sit_at(p, 12) && !point_near_wall(&ConsoleObject->pos, ConsoleObject->segnum, ConsoleObject->size);
}

static int place_roomy_pair(void)
{
	int i;

	for (i = 0; i < 60; i++)
		if (place_somewhere(0) && place_somewhere(1) && roomy(portal_get(Player_num, 0)) && roomy(portal_get(Player_num, 1)))
			return 1;
	return 0;
}

// Fly at this player's pair, then shoot at it: how many of each went through?
static int try_pair(int pnum, int *flown, int *shot)
{
	static int n, going, before;
	static fix64 since;
	int i, ok = 0, shooting = n >= RULES_TRIES;

	if (!n && !going)
		*flown = *shot = 0;
	if (!going)
	{
		if (n == RULES_TRIES * 2)
		{
			n = 0;
			return 1;
		}
		if (shooting)
		{
			sit_at(portal_get(pnum, n & 1), 12);
			Laser_player_fire(ConsoleObject, 0, n >> 1 & 1, 0, 0, ConsoleObject->orient.fvec);
			before = Any_crossed;
		}
		else
		{
			for (i = 0; i < 100 && !ok; i++)
				ok = line_up(portal_get(pnum, n & 1));
			before = Portal_warps;
		}
		going = 1;
		since = GameTime64;
		return 0;
	}
	if (!shooting)
		hold_keys();
	ok = shooting ? Any_crossed > before : Portal_warps > before;
	if (ok || GameTime64 > since + (shooting ? F1_0*3/4 : F1_0*5/4)) // from the furthest it takes 0.9 s to fly
	{
		*(shooting ? shot : flown) += ok;
		going = 0;
		n++;
	}
	return 0;
}

// Would a missile of this player's, in front of one end, see a ship in front of the other?
static int missile_sees(int user, int pnum)
{
	const portal *in = portal_get(pnum, 0);
	vms_vector from, where;
	int seg;

	if (!sit_at(portal_get(pnum, 1), 12))
		return -1;
	vm_vec_scale_add(&from, &in->pos, &in->orient.fvec, F1_0*12);
	seg = find_point_seg(&from, in->seg);
	return seg == -1 ? -1 : portal_sees(user, &from, seg, ConsoleObject, &where);
}

// Keys pressed a while apart, whatever menu's up
static const int *Later;
static Uint32 SDLCALL press_later(Uint32 interval, void *param)
{
	if (!*Later)
		return 0;
	press(*Later++);
	return interval;
}

static void press_in_a_while(const int *script)
{
	Later = script;
	SDL_InitSubSystem(SDL_INIT_TIMER);
	SDL_AddTimer(600, press_later, NULL);
}

void net_udp_more_game_options(void);
void net_udp_show_game_rules(netgame_info *netgame);
extern int netplayerinfo_on;

// This end and the other somewhere, and the ship where it can open this end somewhere else, by way of them or not
static void aim_new_one(int end)
{
	vms_vector pos, was, aim;
	vms_matrix orient, aim_orient;
	int seg, aim_seg, i;

	for (i = 0; i < 50; i++)
	{
		place_somewhere(end);
		pos = ConsoleObject->pos;
		orient = ConsoleObject->orient;
		seg = ConsoleObject->segnum;
		was = portal_get(Player_num, end)->pos;
		place_somewhere(!end);
		place_somewhere(end);
		aim = ConsoleObject->pos;
		aim_orient = ConsoleObject->orient;
		aim_seg = ConsoleObject->segnum;
		if (vm_vec_dist(&was, (vms_vector *)&portal_get(Player_num, end)->pos) < F1_0*30)
			continue;
		put_ship(&pos, seg);
		ConsoleObject->orient = orient;
		if (!portal_place(end) || vm_vec_dist(&was, (vms_vector *)&portal_get(Player_num, end)->pos) > F1_0)
			continue;
		put_ship(&aim, aim_seg);
		ConsoleObject->orient = aim_orient;
		return;
	}
}

static int rules_host(void)
{
	static int stage, fired;
	static fix64 next;
	int i;

	if (GameTime64 < next)
		return 0;
	if (stage == 0)
	{
		for (i = 0; i < PORTAL_BOLTS_OWN; i++)
			if (Portal_bolts[i].active)
				return 0;
		// One that's just landed is left for the other to compare, then the next
		if (fired && !next)
		{
			// After the last one they go. The other may be behind, and must have compared it by then, but it takes a pair
			// that's been there for 5 s for the one that stays.
			next = GameTime64 + (fired == RULES_SHOTS ? F1_0*7/2 : F1_0*2);
			return 0;
		}
		if (fired == RULES_SHOTS)
		{
			portals_drop_own();
			stage = 1;
			next = GameTime64 + F1_0*3/2;
			return 0;
		}
		aim_new_one(fired & 1);
		portal_fire(fired++ & 1);
		next = 0;
		return 0;
	}
	if (stage == 1)
	{
		check(place_roomy_pair(), "the host left a pair");
		park();
		stage = 2;
	}
	else if (stage == 2 && portal_get(1, 0)->active && portal_get(1, 1)->active)
		stage = 3;
	else if (stage == 3 && !portal_get(1, 0)->active && !portal_get(1, 1)->active)
	{
		pt_log("PTEST rules done\n");
		return 1;
	}
	return 0;
}

// Did the last one to land do it where the host's did? The host's word on it may still be on its way. Or this game may have
// stopped for so long that the host's have moved on since: where they were counts too. One that landed anywhere else is wrong.
static void compare_landed(int last_chance)
{
	const portal *had = Rules_had[Rules_want_end];
	int i, at = -1;

	if (!Rules_check)
		return;
	for (i = 0; i < 4 && i <= Rules_had_n[Rules_want_end] - Rules_had_then && at < 0; i++)
		if (Rules_want_open ? had[i].active && vm_vec_dist(&had[i].pos, &Rules_want.pos) < F1_0/4 : !i && !had->active)
			at = i;
	if (at >= 0)
	{
		Rules_right++;
		Rules_gone_since += at > 0;
		Rules_latest = max(Rules_latest, (fix)(GameTime64 - Rules_check));
	}
	else if (!last_chance && GameTime64 <= Rules_check + F1_0*3/2)
		return;
	else
		pt_log("PTEST note shot %d landed %.2f from where the host has it, here %d there %d\n", Rules_landed, f2fl(vm_vec_dist(&had->pos, &Rules_want.pos)), Rules_want_open, had->active);
	Rules_check = 0;
}

static void log_looking(const portal *p)
{
	vms_vector x;

	vm_vec_sub(&x, &ConsoleObject->pos, &p->pos);
	pt_log("PTEST note looking: %.1f in front of it, %.1f from it, turned %.0f degrees from facing it, ship on %d and it on %d, there %d and the other end %d, viewer's the ship %d, frames of %.3f s\n",
		f2fl(vm_vec_dot(&x, (vms_vector *)&p->orient.fvec)), f2fl(vm_vec_mag(&x)), 180 - degrees(&ConsoleObject->orient.fvec, (vms_vector *)&p->orient.fvec),
		ConsoleObject->segnum, p->seg, p->active, portal_get(p == portal_get(0, 0) ? 0 : 1, 1)->active, Viewer == ConsoleObject, f2fl(FrameTime));
}

static int rules_join(void)
{
	static const int look[] = { SDLK_PRINT, SDLK_ESCAPE, 0 }, look_only[] = { SDLK_PRINT, 0 };
	static int stage, flown, shot;
	static fix64 next, steady;
	static portal was[PORTAL_ENDS];
	int rules = portal_rules(), own_only = rules & PORTALS_OWN_ONLY, told = rules & (PORTALS_SHOTS_SEEN | PORTALS_SHOTS_HEARD);
	int through = rules & PORTALS_SEE_THROUGH, all = rules & PORTALS_ALL_SEEN, others = portal_draw_others, views = portal_draw_views;
	char what[250];
	static fix64 called;
	static fix stopped; // the longest between two frames, by the clock

	if (called)
		stopped = max(stopped, (fix)(timer_query() - called));
	called = timer_query();
	if (Rules_snap && GameTime64 >= Rules_snap)
	{
		save_screen_shot(1);
		Rules_snap = 0;
	}
	if (Rules_release && GameTime64 >= Rules_release)
	{
		Rules_release = 0;
		multi_do_portal_shot(Rules_held);
	}
	compare_landed(0);
	if (GameTime64 < next)
		return 0;
	switch (stage)
	{
		case 0: // until the host leaves a pair where it is
			if (!portal_get(0, 0)->active || !portal_get(0, 1)->active || memcmp(&was[0], portal_get(0, 0), sizeof(portal)) || memcmp(&was[1], portal_get(0, 1), sizeof(portal)))
				steady = GameTime64;
			was[0] = *portal_get(0, 0);
			was[1] = *portal_get(0, 1);
			if (GameTime64 < steady + F1_0*5)
				return 0;
			snprintf(what, sizeof(what), "told of %d of the host's shots, %d landed, %d of those where the host's did (known %.2f s later at most, %d moved again by then), %d after their portal was there; stopped for %.2f s at most", Rules_fired, Rules_landed, Rules_right,
				f2fl(Rules_latest), Rules_gone_since, portaltest_there_first, f2fl(stopped));
			check(Rules_fired == (told ? RULES_SHOTS : 0) && Rules_landed == Rules_fired && Rules_right == Rules_fired && portaltest_there_first >= Rules_fired / 2, what);
			look_at(portal_get(0, 0));
			break;
		case 1:
			save_screen_shot(1);
			snprintf(what, sizeof(what), "%d of the host's portals drawn, %d views through them", others, views);
			if (!check(!others == !all && !views == !(all && through), what))
				log_looking(portal_get(0, 0));
			snprintf(what, sizeof(what), "through the host's pair, the host's missile sees: %d, this player's: %d", missile_sees(0, 0), missile_sees(1, 0));
			check(missile_sees(0, 0) == 1 && missile_sees(1, 0) == !own_only, what);
			break;
		case 2:
			if (!try_pair(0, &flown, &shot))
				return 0;
			snprintf(what, sizeof(what), "through the host's pair: flew %d of %d, shot %d of %d", flown, RULES_TRIES, shot, RULES_TRIES);
			check(own_only ? !flown && !shot : flown >= RULES_TRIES - 1 && shot >= RULES_TRIES - 1, what);
			if (!place_roomy_pair())
				check(0, "nowhere for a pair");
			look_at(portal_get(1, 0));
			break;
		case 3:
			save_screen_shot(1);
			snprintf(what, sizeof(what), "%d views through this player's own", views);
			if (!check(!views == !through, what))
				log_looking(portal_get(1, 0));
			break;
		case 4:
			if (!try_pair(1, &flown, &shot))
				return 0;
			snprintf(what, sizeof(what), "through this player's own: flew %d of %d, shot %d of %d", flown, RULES_TRIES, shot, RULES_TRIES);
			check(flown >= RULES_TRIES - 1 && shot >= RULES_TRIES - 1, what);
			netplayerinfo_on = 1;
			press_in_a_while(look_only);
			break;
		case 5:
			netplayerinfo_on = 0;
			press_in_a_while(look);
			net_udp_show_game_rules(&Netgame);
			break;
		case 6:
			stage++; // the game goes on behind the menu, and comes back here
			press_in_a_while(look);
			net_udp_more_game_options();
			check(portal_rules() == rules, "the options menu shows them, and leaves them as they were");
			portals_drop_own();
			pt_log("PTEST rules done\n");
			return 1;
		default:
			return 0;
	}
	stage++;
	next = GameTime64 + F1_0*(stage == 5 || stage == 6 ? 2 : 1);
	return 0;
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
	{
		static fix before, shot;

		// The joiner's a target, once it has finished: the host shoots it through its portals
		if (join && Shots == 3)
		{
			int aiming = is_at(&Objects[Players[0].objnum], portal_get(0, 0), 8);

			*(aiming ? &shot : &before) += max(F1_0*100 - Players[Player_num].shields, 0);
			if (!portal_get(0, 0)->active && !portal_get(0, 1)->active)
				pt_log("PTEST %s join: the host's shots through its portals took %.1f off its shields (%.1f before it fired)\n", shot > F1_0*5 ? "ok" : "FAIL", f2fl(shot), f2fl(before));
			else
				sit_at(portal_get(0, 1), 8);
			log_shooting();
		}
	}
	Players[Player_num].shields = ConsoleObject->shields = F1_0*100;
	{
		int i;

		for (i = 0; i <= Highest_object_index; i++) // or it'd all be over
			if (Objects[i].type == OBJ_CNTRLCEN)
				Objects[i].shields = F1_0*10000;
	}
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

	if (getenv("PORTAL_TEST_RULES"))
	{
		Done = join ? rules_join() : rules_host();
		return;
	}

	if (!strcmp(role(), "show"))
	{
		show();
		return;
	}

	if (!strcmp(role(), "pics") || !strcmp(role(), "film"))
	{
		if ((Done = !strcmp(role(), "pics") ? pics() : film()))
			pt_log("PTEST solo done\n");
		return;
	}

	if (!strcmp(role(), "hum"))
	{
		if ((Done = hum()))
			pt_log("PTEST solo done\n");
		return;
	}

	if (!strcmp(role(), "keys"))
	{
		if ((Done = keys()))
			pt_log("PTEST solo done\n");
		return;
	}

	if (!strcmp(role(), "fire"))
	{
		static int n;
		static fix64 next;

		if (GameTime64 < next)
			return;
		if (n++ == 5)
		{
			pt_log("PTEST solo done\n");
			Done = 1;
			return;
		}
		portals_drop_own();
		for (next = 0; next < 40; next++)
			if (place_somewhere(0) && vm_vec_dist(&portal_get(Player_num, 0)->pos, &ConsoleObject->pos) > F1_0*60)
				break;
		portals_drop_own();
		portal_fire(0);
		pt_log("PTEST fire %d: fired at %.2f\n", n, f2fl((fix)GameTime64));
		next = GameTime64 + F1_0*4;
		return;
	}
	if (!strcmp(role(), "shots"))
	{
		Done = shots();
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
		else if (Shots == 3 && (Game_mode & GM_MULTI))
		{
			static fix64 there;

			// Sitting there, that is, not flying by
			if (!there || (GameTime64 < there + F1_0*3 && !is_at(&Objects[Players[1].objnum], portal_get(Player_num, 1), 8)))
				there = GameTime64;
			if (GameTime64 > there + F1_0*3)
			{
				sit_at(portal_get(Player_num, 0), 8);
				Players[Player_num].energy = F1_0*100;
				Players[Player_num].primary_weapon = LASER_INDEX; // it may have picked up a fusion cannon, that held down never fires
				if (GameTime64 > there + F1_0*4)
					Controls.fire_primary_state = 1;
				log_shooting();
			}
			if (GameTime64 > there + F1_0*9)
				State_time = GameTime64 - F1_0*200;
		}
		if (Shots == 3 && GameTime64 > State_time + F1_0*150)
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
