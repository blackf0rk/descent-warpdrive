/*
 * Descent Warpdrive: what a portal looks like (portal.c has what it does).
 *
 * Through the hole is the level itself, drawn again from where the eye would be if it carried on out of the other end.
 * The stencil buffer keeps that inside the hole: a pixel's number is how many portals it's seen through. Portals seen
 * through portals go PORTAL_DEPTH deep and PORTAL_VIEWS in all, then they're shown shut. So are they all if the host says
 * they can't be seen through.
 *
 * The ring is what the ship fired: a lumpy tube of plasma that has burnt its way into the wall, with charges racing round
 * it, arcs jumping off it over the rock, and the scorch mark it left. Its textures are made here, in the game's palette
 * and at about its texture sizes.
 */

#include <math.h>
#include <time.h>
#include <string.h>

#include "pstypes.h"
#include "fix.h"
#include "vecmat.h"
#include "3d.h"
#include "../3d/globvars.h"
#include "gr.h"
#include "inferno.h"
#include "segment.h"
#include "gameseg.h"
#include "object.h"
#include "player.h"
#include "game.h"
#include "config.h"
#include "render.h"
#include "newdemo.h"
#include "vclip.h"
#include "piggy.h"
#include "playsave.h"
#include "multi.h"
#include "portal.h"
#ifdef OGL
#include "ogl_init.h"
#ifdef OGL_MERGE
#include "../arch/ogl/oglprog.h"
#endif
#endif

#define POINTS (void *) // Descent 2 wants these const

extern vms_vector Viewer_eye; // render.c

#define PORTAL_DEPTH    4
#define PORTAL_VIEWS    8
#define PORTAL_SIDES    32
#define TUBE_SIDES      6
#define CHARGES         3
#define ARCS            6
#define MAX_SEEDS       10

// How far from the middle, and off the wall
#define HOLE            5.15f // its edge is under the ring
#define HOLE_Z          0.3f
#define TUBE            5.4f  // the middle of the tube
#define TUBE_Z          0.4f
#define TUBE_SIZE       0.46f
#define SCORCH          9.0f  // half as wide as it's drawn

#define OPEN_TIME       0.35f // for the ring to spin out, then for the hole to open once there are two
#define SURGE_TIME      0.6f  // the light of somebody going through

typedef struct portal_view
{
	vms_vector eye;
	vms_matrix orient;
	fix zoom;
	int left, top, right, bot;
#ifdef OGL
	GLfloat proj[16];
#endif
} portal_view;

#define MAX_FLASHES     16
#define FLASH_SIZE      8.5f  // half as wide as it's drawn
#define FLASH_Z         1.2f  // just over the ring

static struct { portal at; fix64 start; } Flashes[MAX_FLASHES];
static int Next_flash;

#define MAX_SPLASHES    8
#define SPLASH_TIME     0.35f
static struct { vms_vector pos, norm; fix64 start; int end, on; } Splashes[MAX_SPLASHES]; // where bolts have hit
static int Next_splash;

static const float Hue[PORTAL_ENDS][3] = { { 0.20f, 0.52f, 1.0f }, { 1.0f, 0.34f, 0.02f } };
static const float Hot[2][3] = { { 0.55f, 0.90f, 1.0f }, { 1.0f, 0.78f, 0.25f } }; // where it's hottest

static portal Last[MAX_PLAYERS][PORTAL_ENDS]; // as last drawn, to tell when one has been placed
static fix64 Placed[MAX_PLAYERS][PORTAL_ENDS], Surge[MAX_PLAYERS];
static int Views_left, Views_kept;    // and how many of those are for portals in plain sight that haven't been drawn yet
#ifdef PORTAL_TEST
double portal_draw_ms;
int portal_draw_views, portal_draw_others;
#endif

void portal_surge(int owner)
{
	Surge[owner] = GameTime64;
}

void portal_flash_at(const portal *p)
{
	Flashes[Next_flash].at = *p;
	Flashes[Next_flash].start = GameTime64;
	Next_flash = (Next_flash + 1) % MAX_FLASHES;
}

void portal_flashes_clear(void)
{
	memset(Flashes, 0, sizeof(Flashes));
	memset(Splashes, 0, sizeof(Splashes));
	memset(Surge, 0, sizeof(Surge)); // the game's clock starts again on a new level
}

void portal_splash_at(const vms_vector *pos, const vms_vector *norm, int end)
{
	Splashes[Next_splash].pos = *pos;
	Splashes[Next_splash].norm = *norm;
	Splashes[Next_splash].start = GameTime64;
	Splashes[Next_splash].end = end;
	Splashes[Next_splash].on = 1;
	Next_splash = (Next_splash + 1) % MAX_SPLASHES;
}

static float since(fix64 t)
{
	fix64 d = GameTime64 - t;

	return d < 0 ? 0 : d > F1_0*1000 ? 1000 : f2fl((fix)d);
}

static float ease(float t)
{
	return t <= 0 ? 0 : t >= 1 ? 1 : 1 - (1 - t) * (1 - t) * (1 - t);
}

// ---------------------------------------------------------------------------------------------------------------------
// Textures

enum { TEX_PLASMA, TEX_STREAM, TEX_SCORCH, TEX_GLOW, N_TEX };
static grs_bitmap *Tex[N_TEX];

static unsigned noise(int x, int y, int seed)
{
	unsigned n = x * 374761393u + y * 668265263u + seed * 2147483647u;

	n = (n ^ (n >> 13)) * 1274126177u;
	return n ^ (n >> 16);
}

static void dot(grs_bitmap *bm, int x, int y, int r, int g, int b)
{
#define CLAMPC(c) ((c) < 0 ? 0 : (c) > 63 ? 63 : (c))
	bm->bm_data[y * bm->bm_rowsize + x] = gr_find_closest_color(CLAMPC(r), CLAMPC(g), CLAMPC(b));
}

void portal_textures_drop(void)
{
	int i;

	for (i = 0; i < N_TEX; i++)
		if (Tex[i])
		{
			gr_free_bitmap(Tex[i]);
			Tex[i] = NULL;
		}
}

static void make_textures(void)
{
	int x, y;

	if (Tex[0])
		return;

	// Filaments on black, that join up with themselves both ways; whatever draws it gives it a color
	Tex[TEX_PLASMA] = gr_create_bitmap(64, 32);
	for (y = 0; y < 32; y++)
		for (x = 0; x < 64; x++)
		{
			float a = x * 6.2831853f / 64, b = y * 6.2831853f / 32;
			float f = sinf(a * 2 + 1.7f * sinf(b + a)) + sinf(b * 2 - a * 3 + 1.3f * sinf(a * 2)) * 0.8f + sinf(a * 5 + b) * 0.4f;
			float l = 1 - fabsf(f) * 0.9f;
			int v;

			l = l < 0 ? 0 : l * l;
			v = (int)(17 + l * 46) + (int)(noise(x, y, 4) % 5) - 2;
			dot(Tex[TEX_PLASMA], x, y, v, v, v);
		}

	// What the ring itself is made of: streaks, drawn out along it, hot in the middle. Joins up with itself too.
	Tex[TEX_STREAM] = gr_create_bitmap(64, 32);
	for (y = 0; y < 32; y++)
		for (x = 0; x < 64; x++)
		{
			float a = x * 6.2831853f / 64, b = y * 6.2831853f / 32;
			float f = sinf(b * 2 + 1.4f * sinf(a) + 0.6f * sinf(a * 3 + 1)) * 0.5f + sinf(b * 5 - 1.8f * sinf(a * 2 + 2)) * 0.32f + sinf(b * 3 + a * 2) * 0.18f;
			int v = (int)(40 + f * 34) + (int)(noise(x / 2, y, 7) % 7) - 3;

			v = v < 8 ? 8 : v > 63 ? 63 : v;

			dot(Tex[TEX_STREAM], x, y, v, v, v);
		}

	// A ball of light
	Tex[TEX_GLOW] = gr_create_bitmap(32, 32);
	for (y = 0; y < 32; y++)
		for (x = 0; x < 32; x++)
		{
			float dx = (x - 15.5f) / 15.5f, dy = (y - 15.5f) / 15.5f, d = 1 - sqrtf(dx * dx + dy * dy);
			int v = d <= 0 ? 0 : (int)(63 * d * d + 0.5f);

			dot(Tex[TEX_GLOW], x, y, v, v, v);
		}

	// Char, thinning out into specks the way the game's own textures do it, with the wall showing in between
	Tex[TEX_SCORCH] = gr_create_bitmap(64, 64);
	gr_set_bitmap_flags(Tex[TEX_SCORCH], BM_FLAG_TRANSPARENT);
	for (y = 0; y < 64; y++)
		for (x = 0; x < 64; x++)
		{
			float dx = (x - 31.5f) / 32, dy = (y - 31.5f) / 32, d = sqrtf(dx * dx + dy * dy), a = atan2f(dy, dx);
			float edge = 0.80f + 0.07f * sinf(a * 5 + 1) + 0.06f * sinf(a * 9 + 4) + 0.05f * sinf(a * 14);
			float thick = (edge - d) / (edge - 0.60f); // all of it at the ring, none by the edge
			int grain = noise(x, y, 5) % 100;

			if (grain < thick * 100)
				dot(Tex[TEX_SCORCH], x, y, 3 + grain % 5, 2 + grain % 4, 2 + grain % 3);
			else
				Tex[TEX_SCORCH]->bm_data[y * Tex[TEX_SCORCH]->bm_rowsize + x] = TRANSPARENCY_COLOR;
		}
}

// ---------------------------------------------------------------------------------------------------------------------
// Shapes

// A point by its angle round the ring (1 is all the way), how far out, and how far off the wall
static void ring_point(g3s_point *pt, const portal *p, float turn, float radius, float z)
{
	vms_vector v;
	float a = turn * 6.2831853f;

	vm_vec_scale_add(&v, &p->pos, &p->orient.fvec, fl2f(z));
	vm_vec_scale_add2(&v, &p->orient.rvec, fl2f(cosf(a) * radius));
	vm_vec_scale_add2(&v, &p->orient.uvec, fl2f(sinf(a) * radius));
	g3_rotate_point(pt, &v);
}

static void set_light(g3s_lrgb *l, float r, float g, float b)
{
	l->r = fl2f(r > 1 ? 1 : r);
	l->g = fl2f(g > 1 ? 1 : g);
	l->b = fl2f(b > 1 ? 1 : b);
}

static void set_uv(g3s_uvl *uv, float u, float v)
{
	uv->u = fl2f(u);
	uv->v = fl2f(v);
	uv->l = F1_0;
}

// Part of a band round the ring, from its outer edge (r0, z0) to its inner (r1, z1)
static void strip(const portal *p, int tex, float t0, float t1, float r0, float z0, float r1, float z1,
	float u0, float u1, float v0, float v1, const g3s_lrgb *outer, const g3s_lrgb *inner)
{
	g3s_point pt[4], *list[4] = { &pt[0], &pt[1], &pt[2], &pt[3] };
	g3s_uvl uv[4];
	g3s_lrgb light[4];

	ring_point(&pt[0], p, t0, r0, z0);
	ring_point(&pt[1], p, t1, r0, z0);
	ring_point(&pt[2], p, t1, r1, z1);
	ring_point(&pt[3], p, t0, r1, z1);
	set_uv(&uv[0], u0, v0);
	set_uv(&uv[1], u1, v0);
	set_uv(&uv[2], u1, v1);
	set_uv(&uv[3], u0, v1);
	light[0] = light[1] = *outer;
	light[2] = light[3] = *inner;
	g3_draw_tmap(4, POINTS list, uv, light, Tex[tex]);
}

static void draw_disc(const portal *p, float radius)
{
	g3s_point pts[PORTAL_SIDES], *list[PORTAL_SIDES];
	int i;

	for (i = 0; i < PORTAL_SIDES; i++)
	{
		ring_point(&pts[i], p, (float)i / PORTAL_SIDES, radius, HOLE_Z);
		list[i] = &pts[i];
	}
	gr_setcolor(BM_XRGB(0, 0, 0));
	g3_draw_poly(PORTAL_SIDES, POINTS list);
}

// Plasma swirling inward over the part of the hole that's shut
static void draw_shut(const portal *p, int end, float from, float scale, float bright)
{
	float t = f2fl((fix)(GameTime64 % (F1_0*1000)));
	int i, j, layer;

	if (from < 0.02f)
		from = 0.02f;
	for (layer = 0; layer < 2; layer++)
	{
		if (layer)
			gr_settransblend(GR_FADE_OFF, GR_BLEND_ADDITIVE_A);
		for (j = 0; j < 3; j++)
		{
			float a = 1 + (from - 1) * j / 3, b = 1 + (from - 1) * (j + 1) / 3;
			float la = bright * (0.12f + 0.45f * a * a), lb = bright * (0.12f + 0.45f * b * b);
			float way = layer ? -1.0f : 1.0f, u = way * t * 0.05f, v = t * (layer ? 0.16f : 0.11f);
			g3s_lrgb ca, cb;

			set_light(&ca, Hue[end][0] * la, Hue[end][1] * la, Hue[end][2] * la);
			set_light(&cb, Hue[end][0] * lb, Hue[end][1] * lb, Hue[end][2] * lb);
			u -= floorf(u);
			v -= floorf(v);
			for (i = 0; i < PORTAL_SIDES; i++)
				strip(p, TEX_PLASMA, (float)i / PORTAL_SIDES, (float)(i + 1) / PORTAL_SIDES, HOLE * scale * a, HOLE_Z, HOLE * scale * b, HOLE_Z,
					u + i * 2.0f / PORTAL_SIDES + way * a * 0.5f, u + (i + 1) * 2.0f / PORTAL_SIDES + way * a * 0.5f, a * 0.8f + v, b * 0.8f + v, &ca, &cb);
		}
	}
	gr_settransblend(GR_FADE_OFF, GR_BLEND_NORMAL);
}

static float rnd(int a, int b) // 0 to 1, always the same for the same two
{
	return (noise(a, b, 6) % 10000) / 10000.0f;
}

// How far round the ring one place is from another, at most half
static float apart(float a, float b)
{
	float d = a - b - floorf(a - b);

	return d > 0.5f ? 1 - d : d;
}

static void draw_scorch(const portal *p, float scale)
{
	g3s_point pt[4], *list[4];
	g3s_uvl uv[4];
	g3s_lrgb light[4];
	int k;

	for (k = 0; k < 4; k++)
	{
		ring_point(&pt[k], p, 0.125f + k * 0.25f, SCORCH * 1.41421f * scale, 0.1f);
		list[k] = &pt[k];
		set_uv(&uv[k], k == 0 || k == 3 ? 1.0f : 0.0f, k < 2 ? 0.0f : 1.0f);
		set_light(&light[k], 1, 1, 1);
	}
	gr_settransblend(8, GR_BLEND_NORMAL);
	g3_draw_tmap(4, POINTS list, uv, light, Tex[TEX_SCORCH]);
	gr_settransblend(GR_FADE_OFF, GR_BLEND_NORMAL);
}

static void draw_ring(const portal *p, int end, float scale, float spin, int open, float surge, int depth)
{
	float t = f2fl((fix)(GameTime64 % (F1_0*1000))), way = end == PORTAL_BLUE ? 1.0f : -1.0f;
	float size[PORTAL_SIDES], heat[PORTAL_SIDES], u, v, power = (open ? 1.0f : 0.55f) + surge;
	const float *hue = Hue[end], *hot = Hot[end];
	g3s_lrgb a, b;
	int i, j, k;

	draw_scorch(p, scale);

	// It swells and shrinks as it goes round, most where the charges are
	for (i = 0; i < PORTAL_SIDES; i++)
	{
		float at = (float)i / PORTAL_SIDES, turn = at * 6.2831853f;

		heat[i] = 0;
		for (k = 0; k < CHARGES; k++)
		{
			float d = apart(at, way * t * (0.33f + 0.13f * k) + k * 0.37f) * 11;

			heat[i] += expf(-d * d) * (open ? 1.0f : 0.5f);
		}
		size[i] = TUBE_SIZE * (0.85f + 0.16f * sinf(turn * 3 + t * 4.3f * way) + 0.12f * sinf(turn * 7 - t * 6.1f) + 0.35f * heat[i] + 0.8f * surge) * (open ? 1.0f : 0.8f);
	}

	// The tube, then a bigger, fainter one round it
	for (k = 0; k < (depth < 2 ? 2 : 1); k++) // seen through two others, it's too small for that
	{
		float fat = k ? 1.75f : 1.0f;

		if (k)
			gr_settransblend(GR_FADE_OFF, GR_BLEND_ADDITIVE_A);
		u = way * t * (k ? -0.21f : 0.47f);
		v = t * (k ? 0.37f : 0.23f);
		u -= floorf(u);
		v -= floorf(v);
		for (j = k; j < TUBE_SIDES - k; j++)
		{
			// From where it meets the wall outside, over the top, to the edge of the hole
			float g0 = -0.35f + j * 3.85f / TUBE_SIDES, g1 = -0.35f + (j + 1) * 3.85f / TUBE_SIDES;

			for (i = 0; i < PORTAL_SIDES; i++)
			{
				int n = (i + 1) % PORTAL_SIDES;
				g3s_point pt[4], *list[4] = { &pt[0], &pt[1], &pt[2], &pt[3] };
				g3s_uvl uv[4];
				g3s_lrgb light[4];
				float t0 = spin + (float)i / PORTAL_SIDES, t1 = spin + (float)(i + 1) / PORTAL_SIDES;
				float u0 = u + i * 5.0f / PORTAL_SIDES, u1 = u + (i + 1) * 5.0f / PORTAL_SIDES;
				int c;

				ring_point(&pt[0], p, t0, (TUBE + cosf(g0) * size[i] * fat) * scale, TUBE_Z + sinf(g0) * size[i] * fat);
				ring_point(&pt[1], p, t1, (TUBE + cosf(g0) * size[n] * fat) * scale, TUBE_Z + sinf(g0) * size[n] * fat);
				ring_point(&pt[2], p, t1, (TUBE + cosf(g1) * size[n] * fat) * scale, TUBE_Z + sinf(g1) * size[n] * fat);
				ring_point(&pt[3], p, t0, (TUBE + cosf(g1) * size[i] * fat) * scale, TUBE_Z + sinf(g1) * size[i] * fat);
				set_uv(&uv[0], u0, v + j * 0.17f);
				set_uv(&uv[1], u1, v + j * 0.17f);
				set_uv(&uv[2], u1, v + (j + 1) * 0.17f);
				set_uv(&uv[3], u0, v + (j + 1) * 0.17f);
				for (c = 0; c < 4; c++)
				{
					float top = sinf(c < 2 ? g0 : g1), h = heat[c == 0 || c == 3 ? i : n];
					float l = power * (k ? 0.38f * (top > 0 ? top : 0) : 0.62f + 0.42f * top) * (1 + 0.35f * h);
					float q = k || top < 0 ? 0 : (0.08f + 0.75f * h + surge) * top * top;

					if (l > 1) // or it changes color as it gets brighter
						l = 1;
					if (q > 1)
						q = 1;
					set_light(&light[c], l * (hue[0] + (hot[0] - hue[0]) * q), l * (hue[1] + (hot[1] - hue[1]) * q), l * (hue[2] + (hot[2] - hue[2]) * q));
				}
				g3_draw_tmap(4, POINTS list, uv, light, Tex[k ? TEX_PLASMA : TEX_STREAM]);
			}
		}
	}

	// Its light on the wall round about
	set_light(&a, hue[0] * power * 0.5f, hue[1] * power * 0.5f, hue[2] * power * 0.5f);
	set_light(&b, 0, 0, 0);
	u = way * t * 0.06f;
	u -= floorf(u);
	for (i = 0; i < PORTAL_SIDES; i++)
		strip(p, TEX_PLASMA, (float)(i + 1) / PORTAL_SIDES, (float)i / PORTAL_SIDES, (TUBE + 0.2f) * scale, 0.2f, (TUBE + 2.4f) * scale, 0.2f,
			u + (i + 1) * 3.0f / PORTAL_SIDES, u + i * 3.0f / PORTAL_SIDES, 0, 0.6f, &a, &b);
	if (depth > 1)
	{
		gr_settransblend(GR_FADE_OFF, GR_BLEND_NORMAL);
		return;
	}

	// Arcs over the rock, each there for a moment
	for (k = 0; k < (open ? ARCS : ARCS / 2); k++)
	{
		float clock = t * (5 + k * 0.7f) + k * 0.31f, at, r = TUBE + 0.2f, z = TUBE_Z + 0.2f;
		int life = (int)clock * ARCS + k, steps = 6 + (int)(rnd(life, 1) * 5);

		if (rnd(life, 2) > 0.6f + surge || clock - floorf(clock) > 0.75f)
			continue;
		at = rnd(life, 3);
		set_light(&a, (hue[0] + hot[0]) * 0.5f, (hue[1] + hot[1]) * 0.5f, (hue[2] + hot[2]) * 0.5f);
		for (j = 0; j < steps; j++)
		{
			// The whole of it jumps about a little while it lasts
			float at2 = at + (life & 1 ? 0.011f : -0.011f) + (rnd(life * 16 + j, 5 + (int)(clock * 4)) - 0.5f) * 0.014f, r2 = r + 0.06f + 0.30f * rnd(life * 16 + j, 99), z2 = 0.35f;
			float w = 0.06f * (1 - 0.7f * j / steps);
			g3s_point pt[4], *list[4] = { &pt[0], &pt[1], &pt[2], &pt[3] };
			g3s_uvl uv[4];
			g3s_lrgb light[4] = { a, a, a, a };

			set_uv(&uv[0], j * 0.2f, 0.1f);
			set_uv(&uv[1], j * 0.2f, 0.3f);
			set_uv(&uv[2], j * 0.2f + 0.2f, 0.3f);
			set_uv(&uv[3], j * 0.2f + 0.2f, 0.1f);
#ifdef OGL
			glDisable(GL_CULL_FACE); // it can bend either way
#endif
			ring_point(&pt[0], p, at - w / r, r * scale, z);
			ring_point(&pt[1], p, at + w / r, r * scale, z);
			ring_point(&pt[2], p, at2 + w * 0.8f / r2, r2 * scale, z2);
			ring_point(&pt[3], p, at2 - w * 0.8f / r2, r2 * scale, z2);
			g3_draw_tmap(4, POINTS list, uv, light, Tex[TEX_STREAM]);
#ifdef OGL
			glEnable(GL_CULL_FACE);
#endif
			at = at2;
			r = r2;
			z = z2;
		}
	}
	gr_settransblend(GR_FADE_OFF, GR_BLEND_NORMAL);
}

// The ring's light spilling a little way over what's seen through the hole
static void draw_spill(const portal *p, int end, float scale, float surge)
{
	float t = f2fl((fix)(GameTime64 % (F1_0*1000))), u = t * (end == PORTAL_BLUE ? 0.1f : -0.1f), k = 0.55f + surge;
	g3s_lrgb a, b;
	int i;

	u -= floorf(u);
	set_light(&a, Hue[end][0] * k, Hue[end][1] * k, Hue[end][2] * k);
	set_light(&b, 0, 0, 0);
	gr_settransblend(GR_FADE_OFF, GR_BLEND_ADDITIVE_A);
	for (i = 0; i < PORTAL_SIDES; i++)
		strip(p, TEX_PLASMA, (float)i / PORTAL_SIDES, (float)(i + 1) / PORTAL_SIDES, HOLE * scale, HOLE_Z + 0.02f, HOLE * scale * (0.86f - surge * 0.3f), HOLE_Z + 0.02f,
			u + i * 2.0f / PORTAL_SIDES, u + (i + 1) * 2.0f / PORTAL_SIDES, 0, 0.5f, &a, &b);
	gr_settransblend(GR_FADE_OFF, GR_BLEND_NORMAL);
}

// A ball of light this big, facing the eye. turn: how far round it is.
static void glow(const portal_view *v, const vms_vector *at, float size, float turn, const float *hue, float bright)
{
	g3s_point pt[4], *list[4];
	g3s_uvl uv[4];
	g3s_lrgb light[4];
	ubyte off = 0xff;
	int k;

	for (k = 0; k < 4; k++)
	{
		float a = turn + 0.7853982f + k * 1.5707963f;
		vms_vector c = *at;

		vm_vec_scale_add2(&c, &v->orient.rvec, fl2f(cosf(a) * size * 1.41421f));
		vm_vec_scale_add2(&c, &v->orient.uvec, fl2f(-sinf(a) * size * 1.41421f)); // clockwise, as seen
		off &= g3_rotate_point(&pt[k], &c);
		list[k] = &pt[k];
		set_uv(&uv[k], k == 0 || k == 3 ? 0.98f : 0.02f, k < 2 ? 0.02f : 0.98f);
		set_light(&light[k], hue[0] * bright, hue[1] * bright, hue[2] * bright);
	}
	if (!off)
		g3_draw_tmap(4, POINTS list, uv, light, Tex[TEX_GLOW]);
}

#define TAIL_LENGTH 9.0f

// Portals on their way to a wall, and where they've hit one
static void draw_bolts(const portal_view *v, int depth_buffer, int eye_seg)
{
	float t = f2fl((fix)(GameTime64 % (F1_0*1000)));
	int i, k;

#ifdef OGL
	glDisable(GL_CULL_FACE);
	glDepthMask(GL_FALSE);
#endif
	gr_settransblend(GR_FADE_OFF, GR_BLEND_ADDITIVE_C);
	for (i = 0; i < PORTAL_BOLTS; i++)
	{
		const portal_bolt *b = &Portal_bolts[i];
		const float *hue = Hue[b->end], *hot = Hot[b->end];
		float tail = min(f2fl(b->tail), TAIL_LENGTH), beat = 1 + 0.12f * sinf(t * 47);

		if (!b->active || !portal_bolt_seen(b) || (!depth_buffer && !portal_clear_line(&v->eye, eye_seg, &b->pos)))
			continue;
		// The tail winds round the line it's flying, like the plasma it'll be
		for (k = 14; k > 0; k--)
		{
			float back = tail * k / 14, thin = 1 - (float)k / 15, a = back * 1.1f - t * 26;
			vms_vector at, side;

			vm_vec_scale_add(&at, &b->pos, &b->dir, fl2f(-back));
			vm_vec_cross(&side, (vms_vector *)&b->dir, (vms_vector *)&b->up);
			vm_vec_scale_add2(&at, &side, fl2f(0.45f * thin * cosf(a)));
			vm_vec_scale_add2(&at, &b->up, fl2f(0.45f * thin * sinf(a)));
			glow(v, &at, 0.25f + 0.65f * thin, a, hue, 0.5f * thin);
		}
		glow(v, &b->pos, 1.9f * beat, t * 9, hue, 0.9f);
		glow(v, &b->pos, 1.0f, -t * 13, hue, 1);
		glow(v, &b->pos, 0.5f * beat, t * 5, hot, 0.9f);
	}
	for (i = 0; i < MAX_SPLASHES; i++)
	{
		float age = since(Splashes[i].start) / SPLASH_TIME, left = 1 - age;
		const float *hue = Hue[Splashes[i].end], *hot = Hot[Splashes[i].end];
		vms_vector at;
		vms_matrix m;

		if (!Splashes[i].on)
			continue;
		if (age >= 1)
		{
			Splashes[i].on = 0;
			continue;
		}
		vm_vec_scale_add(&at, &Splashes[i].pos, &Splashes[i].norm, F1_0);
		if (!depth_buffer && !portal_clear_line(&v->eye, eye_seg, &at))
			continue;
		glow(v, &at, 2 + 4 * ease(age), age * 2, hue, left);
		glow(v, &at, 1.2f * left + 0.2f, 0, hot, left * 0.7f);
		// Bits of it, thrown off along the wall
		vm_vector_2_matrix(&m, &Splashes[i].norm, NULL, NULL);
		for (k = 0; k < 10; k++)
		{
			float a = k * 0.628f + rnd(k, i) * 0.6f, far_off = ease(age) * (4 + 4 * rnd(k, 7)), up = (1 + 2 * rnd(k, 3)) * age * (1 - age) * 3;
			vms_vector bit = Splashes[i].pos;

			vm_vec_scale_add2(&bit, &m.rvec, fl2f(cosf(a) * far_off));
			vm_vec_scale_add2(&bit, &m.uvec, fl2f(sinf(a) * far_off));
			vm_vec_scale_add2(&bit, &m.fvec, fl2f(0.4f + up));
			glow(v, &bit, 0.6f * left + 0.1f, a, hue, left);
		}
	}
	gr_settransblend(GR_FADE_OFF, GR_BLEND_NORMAL);
#ifdef OGL
	glDepthMask(GL_TRUE);
	glEnable(GL_CULL_FACE);
#endif
}

// What they light up on the way: r, g, b. lighting.c
void portal_bolt_light(const portal_bolt *b, g3s_lrgb *light)
{
	set_light(light, Hue[b->end][0] * 1.6f, Hue[b->end][1] * 1.6f, Hue[b->end][2] * 1.6f);
}

// The flash of a ship going through: the one the game has for a ship appearing, but lying flat on the wall the portal's
// in. As an object it would be turned to face whoever's looking.
static void draw_flashes(const portal_view *v, int depth_buffer, int eye_seg)
{
	const vclip *vc = &Vclip[VCLIP_PLAYER_APPEARANCE];
	int i, k, frame;

	for (i = 0; i < MAX_FLASHES; i++)
	{
		const portal *p = &Flashes[i].at;
		g3s_point pt[4], *list[4];
		g3s_uvl uv[4];
		g3s_lrgb light[4];
		vms_vector to_eye, front;
		float age = since(Flashes[i].start);
		ubyte off = 0xff;

		if (!p->active || vc->num_frames < 1)
			continue;
		frame = (int)(age / f2fl(vc->play_time) * vc->num_frames);
		if (frame >= vc->num_frames)
		{
			Flashes[i].at.active = 0;
			continue;
		}
		vm_vec_sub(&to_eye, &v->eye, &p->pos);
		if (vm_vec_dot(&to_eye, &p->orient.fvec) <= fl2f(FLASH_Z))
			continue;
		if (!depth_buffer)
		{
			vm_vec_scale_add(&front, &p->pos, &p->orient.fvec, F1_0);
			if (!portal_clear_line(&v->eye, eye_seg, &front))
				continue;
		}
		for (k = 0; k < 4; k++)
		{
			ring_point(&pt[k], p, 0.125f + k * 0.25f, FLASH_SIZE * 1.41421f, FLASH_Z);
			off &= pt[k].p3_codes;
			list[k] = &pt[k];
			set_uv(&uv[k], k == 0 || k == 3 ? 1.0f : 0.0f, k < 2 ? 0.0f : 1.0f);
			set_light(&light[k], 1, 1, 1);
		}
		if (off)
			continue;
		PIGGY_PAGE_IN(vc->frames[frame]);
		if (PlayerCfg.AlphaEffects)
			gr_settransblend(GR_FADE_OFF, GR_BLEND_ADDITIVE_C);
		g3_draw_tmap(4, POINTS list, uv, light, &GameBitmaps[vc->frames[frame].index]);
		gr_settransblend(GR_FADE_OFF, GR_BLEND_NORMAL);
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// The other side

// The segments with some of a portal in them: one can lie across a few
static int portal_segs(const portal *p, int *segs)
{
	int i, j, n = 0;

	for (i = 0; i < 9; i++)
	{
		vms_vector v;
		fix s = 0, c = 0;
		int seg;

		if (i)
			fix_sincos(i * (F1_0 / 8), &s, &c);
		vm_vec_scale_add(&v, &p->pos, &p->orient.fvec, F1_0);
		vm_vec_scale_add2(&v, &p->orient.rvec, fixmul(c, fl2f(HOLE)));
		vm_vec_scale_add2(&v, &p->orient.uvec, fixmul(s, fl2f(HOLE)));
		seg = find_point_seg(&v, p->seg);
		for (j = 0; j < n && segs[j] != seg; j++)
			;
		if (seg != -1 && j == n)
			segs[n++] = seg;
	}
	return n;
}

// Might it be in sight? And which part of the picture is it in?
static int in_sight(const portal *p, const portal_view *v, portal_view *part, int depth_buffer)
{
	int segs[MAX_SEEDS], i, n = portal_segs(p, segs), seen = 0, whole = 0;
	int l = 32767, t = 32767, r = -32767, b = -32767;
	ubyte off = 0xff;
	vms_vector to_eye;

	vm_vec_sub(&to_eye, &v->eye, &p->pos);
	if (vm_vec_dot(&to_eye, &p->orient.fvec) < fl2f(HOLE_Z + 0.1f))
		return 0;
	for (i = 0; i < n; i++)
		seen |= render_seg_listed(segs[i]);
	if (!seen)
		return 0;
	if (!depth_buffer)
	{
		// Nothing hides what's behind a wall in this mode, so look whether there is one
		vms_vector front;

		vm_vec_scale_add(&front, &p->pos, &p->orient.fvec, F1_0);
		if (!portal_clear_line(&Viewer->pos, Viewer->segnum, &front))
			return 0;
	}
	for (i = 0; i < 16; i++)
	{
		g3s_point pt;

		ring_point(&pt, p, i / 16.0f, 8.0f, i & 1 ? 0 : FLASH_Z);
		off &= pt.p3_codes;
		g3_project_point(&pt);
		if (!(pt.p3_flags & PF_PROJECTED))
			whole = 1;
		else
		{
			int x = f2i(pt.p3_sx), y = f2i(pt.p3_sy);

			l = min(l, x); r = max(r, x);
			t = min(t, y); b = max(b, y);
		}
	}
	if (off)
		return 0;
	part->left = whole ? v->left : max(v->left, l);
	part->right = whole ? v->right : min(v->right, r);
	part->top = whole ? v->top : max(v->top, t);
	part->bot = whole ? v->bot : min(v->bot, b);
	return part->left <= part->right && part->top <= part->bot;
}

static void set_view(portal_view *v)
{
	g3_set_view_matrix(&v->eye, &v->orient, v->zoom);
#ifdef OGL
	glMatrixMode(GL_PROJECTION);
	glLoadMatrixf(v->proj);
	glMatrixMode(GL_MODELVIEW);
#ifdef OGL_MERGE
	ogl_prog_set_matrix(v->proj);
#endif
#endif
}

#ifdef OGL
// The eye is in the rock behind the far end, or in some other room that's there. Nothing nearer than the far end's wall
// is to be drawn: make that wall the near plane (Lengyel, "Oblique View Frustum Depth Projection and Clipping").
static void clip_to(portal_view *v, const GLfloat *base, const portal *out)
{
	vms_vector off;
	float c[4], q[4], k;

	memcpy(v->proj, base, sizeof(v->proj));
	vm_vec_sub(&off, &v->eye, &out->pos);
	c[0] = f2fl(vm_vec_dot(&out->orient.fvec, &v->orient.rvec)) / f2fl(Matrix_scale.x);
	c[1] = f2fl(vm_vec_dot(&out->orient.fvec, &v->orient.uvec)) / f2fl(Matrix_scale.y);
	c[2] = -f2fl(vm_vec_dot(&out->orient.fvec, &v->orient.fvec)) / f2fl(Matrix_scale.z);
	c[3] = f2fl(vm_vec_dot(&off, &out->orient.fvec));
	if (c[3] > -0.2f)
		return;
	q[0] = ((c[0] > 0) - (c[0] < 0) + base[8]) / base[0];
	q[1] = ((c[1] > 0) - (c[1] < 0) + base[9]) / base[5];
	q[2] = -1;
	q[3] = (1 + base[10]) / base[14];
	k = c[0] * q[0] + c[1] * q[1] + c[2] * q[2] + c[3] * q[3];
	if (k < 1e-4f)
		return;
	k = 2 / k;
	v->proj[2] = c[0] * k;
	v->proj[6] = c[1] * k;
	v->proj[10] = c[2] * k + 1;
	v->proj[14] = c[3] * k;
}

static void draw_portals(portal_view *v, const GLfloat *base, int depth, int stencil, int depth_buffer);

static void draw_through(const portal *p, const portal *out, portal_view *v, const portal_view *part, const GLfloat *base, int depth, float radius)
{
	static object eye; // whose view it is: nobody's, so the player's own ship gets drawn
	portal_view w = *part;
	vms_vector off;
	int segs[MAX_SEEDS], n = portal_segs(out, segs);

	if (!n)
		return;

	// Mark the pixels of the hole that aren't behind anything, and clear them
	glStencilFunc(GL_EQUAL, depth, 0xff);
	glStencilOp(GL_KEEP, GL_KEEP, GL_INCR);
	glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
	draw_disc(p, radius);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glStencilFunc(GL_EQUAL, depth + 1, 0xff);
	glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
	glDepthFunc(GL_ALWAYS);
	glDepthRange(1, 1);
	draw_disc(p, radius);
	glDepthRange(0, 1);
	glDepthFunc(GL_LEQUAL);
	glDisable(GL_POLYGON_OFFSET_FILL);

	vm_vec_sub(&off, &v->eye, &p->pos);
	portal_map_dir(&w.eye, &off, p, out);
	vm_vec_add2(&w.eye, &out->pos);
	portal_map_dir(&w.orient.rvec, &v->orient.rvec, p, out);
	portal_map_dir(&w.orient.uvec, &v->orient.uvec, p, out);
	portal_map_dir(&w.orient.fvec, &v->orient.fvec, p, out);
	w.zoom = v->zoom;
	clip_to(&w, base, out);
	set_view(&w);

	memset(&eye, 0, sizeof(eye));
	eye.type = OBJ_CAMERA;
	eye.pos = w.eye;
	eye.orient = w.orient;
	eye.segnum = segs[0];
	eye.next = eye.prev = eye.attached_obj = -1;
	Viewer = &eye;
	render_extra_view(&w.eye, segs, n, w.left, w.top, w.right, w.bot);
	draw_portals(&w, base, depth + 1, 1, 1);
	draw_flashes(&w, 1, segs[0]);
	draw_bolts(&w, 1, segs[0]);

	// Put the hole itself back in the depth buffer, and unmark it
	set_view(v);
	glEnable(GL_POLYGON_OFFSET_FILL);
	glStencilFunc(GL_EQUAL, depth + 1, 0xff);
	glStencilOp(GL_KEEP, GL_KEEP, GL_DECR);
	glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
	glDepthFunc(GL_ALWAYS);
	draw_disc(p, radius);
	glDepthFunc(GL_LEQUAL);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glStencilFunc(GL_EQUAL, depth, 0xff);
	glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
}
#else
typedef float GLfloat;
#endif

// What was in sight, which homing missiles go by
#ifdef DESCENT2
#define OWN_VIEW 1 // the small views too: behind the ship, or from a missile
typedef window_rendered_data seen_list;
#else
#define OWN_VIEW (Viewer == ConsoleObject)
typedef struct seen_list { int n; short list[MAX_RENDERED_OBJECTS]; } seen_list;
#endif

static int Own_view;

// Does this player get to see that one's pair?
static int pair_seen(int pnum)
{
	return pnum == Player_num ? Own_view : portal_rules() & PORTALS_ALL_SEEN;
}

static void draw_portals(portal_view *v, const GLfloat *base, int depth, int stencil, int depth_buffer)
{
	struct { int owner, end; portal_view part; } seen[MAX_PLAYERS * PORTAL_ENDS];
	int n = 0, i;

	for (i = 0; i < MAX_PLAYERS * PORTAL_ENDS; i++) // all of them first: drawing through one changes what's listed
	{
		int owner = (Player_num + i / PORTAL_ENDS) % MAX_PLAYERS, end = i % PORTAL_ENDS; // the player's own before others'

		if (!portal_get(owner, end)->active || !pair_seen(owner))
			continue;
		seen[n].part = *v;
		if (!in_sight(portal_get(owner, end), v, &seen[n].part, depth_buffer))
			continue;
		seen[n].owner = owner;
		seen[n++].end = end;
	}
	for (i = 0; i < n; i++)
	{
		int owner = seen[i].owner, e = seen[i].end;
		const portal *p = portal_get(owner, e), *out = portal_get(owner, !e);
		float out_t = ease(since(Placed[owner][e]) / OPEN_TIME), open = 0, surge, scale, spin;

		if (!depth)
			Views_kept = portal_rules() & PORTALS_ALL_SEEN ? n - 1 - i : 0;
#ifdef PORTAL_TEST
		portal_draw_others += owner != Player_num;
#endif
		if (out->active)
			open = ease((since(max(Placed[owner][0], Placed[owner][1])) - OPEN_TIME * 0.6f) / OPEN_TIME);
		surge = since(Surge[owner]) / SURGE_TIME;
		surge = Surge[owner] && surge < 1 ? (1 - surge) * (1 - surge) * 0.8f : 0;
		scale = 0.25f + 0.75f * out_t;
		spin = (e == PORTAL_BLUE ? 1 : -1) * ((out_t - 1) * 0.6f + f2fl((fix)(GameTime64 % (F1_0*80))) / 80);

#ifdef OGL
		glEnable(GL_POLYGON_OFFSET_FILL); // a little toward the eye, so the wall never shows through
		glPolygonOffset(-1, -4);
#endif
		draw_ring(p, e, scale, spin, out->active, surge, depth);
#ifdef OGL
		if (open > 0 && stencil && depth < PORTAL_DEPTH && Views_left > (depth ? Views_kept : 0))
		{
			Views_left--;
			draw_through(p, out, v, &seen[i].part, base, depth, HOLE * scale * open);
			if (open < 1)
				draw_shut(p, e, open, scale, 1);
			draw_spill(p, e, scale, surge);
		}
		else
#endif
			draw_shut(p, e, 0, scale, out->active ? 1.0f : 0.6f);
#ifdef OGL
		glDisable(GL_POLYGON_OFFSET_FILL);
#endif
	}
}

#ifdef PORTAL_TEST
static double now_ms(void)
{
#ifdef _WIN32
	LARGE_INTEGER hz, t;

	QueryPerformanceFrequency(&hz);
	QueryPerformanceCounter(&t);
	return t.QuadPart * 1000.0 / hz.QuadPart;
#else
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
#endif
}
#endif

void portals_render(void)
{
	portal_view v;
	object *viewer = Viewer;
	vms_vector eye = Viewer_eye;
	int e, pnum, any = 0, flashing = 0, depth_buffer = 1, demo = Newdemo_state, stencil = 0;
	static seen_list seen;
	static GLfloat base[16];

	for (e = 0; e < MAX_FLASHES; e++)
		flashing |= Flashes[e].at.active;
	for (e = 0; e < PORTAL_BOLTS; e++)
		flashing |= Portal_bolts[e].active && portal_bolt_seen(&Portal_bolts[e]);
	for (e = 0; e < MAX_SPLASHES; e++)
		flashing |= Splashes[e].on;
	Own_view = OWN_VIEW && !is_observer();
#ifdef PORTAL_TEST
	portal_draw_views = portal_draw_others = 0;
#endif
	for (pnum = 0; pnum < MAX_PLAYERS && Newdemo_state != ND_STATE_PLAYBACK; pnum++)
		for (e = 0; e < PORTAL_ENDS && pair_seen(pnum); e++)
		{
			const portal *p = portal_get(pnum, e);
			portal *last = &Last[pnum][e];

			if (p->active && (!last->active || memcmp(&p->pos, &last->pos, sizeof(p->pos))))
				Placed[pnum][e] = GameTime64;
			*last = *p;
			any |= p->active;
		}
	if (!any && !flashing)
		return;
	make_textures();

	v.eye = View_position;
	v.orient = Unscaled_matrix;
	v.zoom = View_zoom;
	v.left = v.top = 0;
	v.right = grd_curcanv->cv_bitmap.bm_w - 1;
	v.bot = grd_curcanv->cv_bitmap.bm_h - 1;
	Views_left = PORTAL_VIEWS;
#ifdef OGL
	// "Classic depth ordering" draws without a depth buffer: no seeing through them there
	depth_buffer = !GameCfg.ClassicDepth || (Game_mode & GM_MULTI);
	if (any && depth_buffer && (portal_rules() & PORTALS_SEE_THROUGH))
	{
		GLint bits = 0;

		glGetIntegerv(GL_STENCIL_BITS, &bits);
		stencil = bits >= 4;
	}
	glGetFloatv(GL_PROJECTION_MATRIX, base);
	memcpy(v.proj, base, sizeof(base));
	if (stencil)
	{
		glClearStencil(0);
		glClear(GL_STENCIL_BUFFER_BIT);
		glEnable(GL_STENCIL_TEST);
		glStencilFunc(GL_EQUAL, 0, 0xff);
		glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
	}
#endif

	// What homing missiles can see is what the player can see, not what's through a portal; and a demo records one view
#ifdef DESCENT2
	seen = Window_rendered_data[0];
#else
	seen.n = Num_rendered_objects;
	memcpy(seen.list, Ordered_rendered_object_list, sizeof(seen.list));
#endif
	if (Newdemo_state == ND_STATE_RECORDING)
		Newdemo_state = ND_STATE_NORMAL;

	if (any)
	{
#ifdef PORTAL_TEST
		double from;

		glFinish();
		from = now_ms();
#endif
		draw_portals(&v, base, 0, stencil, depth_buffer);
#ifdef PORTAL_TEST
		glFinish();
		portal_draw_ms = now_ms() - from;
		portal_draw_views = PORTAL_VIEWS - Views_left;
#endif
	}
	draw_flashes(&v, depth_buffer, Viewer->segnum);
	draw_bolts(&v, depth_buffer, Viewer->segnum);

	Newdemo_state = demo;
#ifdef DESCENT2
	Window_rendered_data[0] = seen;
#else
	memcpy(Ordered_rendered_object_list, seen.list, sizeof(seen.list));
	Num_rendered_objects = seen.n;
#endif
	Viewer = viewer;
	Viewer_eye = eye;
#ifdef OGL
	if (stencil)
		glDisable(GL_STENCIL_TEST);
#endif
	set_view(&v);
}
