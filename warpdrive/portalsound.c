/*
 * Descent Warpdrive. What portals sound like: one fired, one landing on a wall, one that's open, and a ship going through.
 *
 * The first three are stereo and 16 bit, unlike the game's own sounds (digi_mixer.c plays those as they are), and come out
 * of the program itself, which warpdrive/sounds is built into. Only the player whose it is hears them, as only they know
 * where it is, unless the host lets everyone hear one fired and landing (PORTALS_SHOTS_HEARD). An open one is always only
 * theirs to hear.
 */

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pstypes.h"
#include "fix.h"
#include "vecmat.h"
#include "gr.h"
#include "inferno.h"
#include "segment.h"
#include "gameseg.h"
#include "object.h"
#include "vclip.h"
#include "game.h"
#include "player.h"
#include "endlevel.h"
#include "newdemo.h"
#include "digi.h"
#include "sounds.h"
#include "byteswap.h"
#include "portal.h"
#include "args.h"
#include "bm.h"
#include "piggy.h"
#include "physfsx.h"
#include "console.h"

#ifdef DESCENT2
#define digi_sample_rate GameArg.SndDigiSampleRate
#endif

static int Ids[PORTAL_SOUNDS] = { -1, -1, -1, -1 };

// An open one hums for as long as it's there
#define OPEN_VOLUME   (F1_0*7/10)
#define OPEN_DISTANCE (F1_0*128) // with that volume, gone at 112 units
static int Open_sound[PORTAL_ENDS] = { -1, -1 };
static vms_vector Open_pos[PORTAL_ENDS];

#ifdef PORTAL_TEST
char portal_sound_from[PATH_MAX];
#endif

// One more sound for the game, in a place of its lists that nothing else uses: its number, or -1. It keeps data.
static int add_sound(int bits, int freq, int len, ubyte *data)
{
	int id, file;

	for (id = MAX_SOUNDS - 1; id > 0 && Sounds[id] != 255; id--)
		;
	for (file = MAX_SOUND_FILES - 1; file > 0 && GameSounds[file].data; file--)
		;
	if (!id || !file)
	{
		free(data);
		return -1;
	}
	GameSounds[file].bits = bits;
	GameSounds[file].freq = freq;
	GameSounds[file].length = len;
	GameSounds[file].data = data;
	Sounds[id] = AltSounds[id] = file;
	return id;
}

// The .wavs in warpdrive/sounds, built into the program: on Windows as resources (arch/win32/*.rc), elsewhere by the
// assembler (PORTAL_SOUNDS_DIR is from CMakeLists.txt)
#ifdef _WIN32
static const ubyte *built_in(int number, int *size)
{
	HRSRC found = FindResourceA(NULL, MAKEINTRESOURCEA(number), (LPCSTR)RT_RCDATA);
	HGLOBAL loaded = found ? LoadResource(NULL, found) : NULL;

	*size = found ? (int)SizeofResource(NULL, found) : 0;
	return loaded ? LockResource(loaded) : NULL;
}
#else
#ifdef __APPLE__
#define SOUND_SECTION ".const_data\n"
#define SOUND_SYMBOL(name) "_" name
#else
#define SOUND_SECTION ".section .rodata\n"
#define SOUND_SYMBOL(name) name
#endif
#define BUILT_IN(name, file) \
	__asm__(SOUND_SECTION ".balign 16\n.globl " SOUND_SYMBOL(#name) "\n" SOUND_SYMBOL(#name) ":\n.incbin \"" PORTAL_SOUNDS_DIR "/" file "\"\n" \
		".globl " SOUND_SYMBOL(#name "_end") "\n" SOUND_SYMBOL(#name "_end") ":\n.byte 0\n.text\n"); \
	extern const ubyte name[], name##_end[]

BUILT_IN(portal_wav_fire, "portal-fire.wav");
BUILT_IN(portal_wav_impact, "portal-impact.wav");
BUILT_IN(portal_wav_open, "portal-open.wav");

static const ubyte *built_in(int number, int *size)
{
	const ubyte *from = number == 301 ? portal_wav_fire : number == 302 ? portal_wav_impact : portal_wav_open;
	const ubyte *to = number == 301 ? portal_wav_fire_end : number == 302 ? portal_wav_impact_end : portal_wav_open_end;

	*size = (int)(to - from);
	return from;
}
#endif

// One of those, 44100 Hz, stereo, 16 bit
static int load_built_in(int number)
{
	int size, at = 12, len, i;
	const ubyte *wav = built_in(number, &size);
	ubyte *data;

	if (!wav || size < 44 || memcmp(wav, "RIFF", 4))
		return -1;
	while (at + 8 < size && memcmp(wav + at, "data", 4))
		at += 8 + GET_INTEL_INT(wav + at + 4);
	if (at + 8 >= size)
		return -1;
	len = min(GET_INTEL_INT(wav + at + 4), size - at - 8) & ~3;
	wav += at + 8;
	if (!GameArg.SndDisableSdlMixer)
	{
		if (!(data = malloc(len)))
			return -1;
		memcpy(data, wav, len);
		return add_sound(16, SAMPLE_RATE_44K, len, data);
	}

	// The old mixer only knows 8 bit mono, at its own rate
	{
		int step = SAMPLE_RATE_44K / digi_sample_rate, n = len / 4 / step;

		if (!(data = malloc(n)))
			return -1;
		for (i = 0; i < n; i++)
		{
			int k, sum = 0;

			for (k = 0; k < step * 2; k++)
				sum += (short)GET_INTEL_SHORT(wav + (i * step * 2 + k) * 2);
			data[i] = 128 + sum / (step * 2) / 256;
		}
		return add_sound(8, digi_sample_rate, n, data);
	}
}

#ifdef DESCENT2
// The sound of it is the teleporter's, on the way to the secret levels
static void load_warp_sound(void)
{
	Ids[PORTAL_SOUND_WARP] = SOUND_SECRET_EXIT;
#ifdef PORTAL_TEST
	strcpy(portal_sound_from, "the game's own");
#endif
}
#else
// The sound of it is Descent 2's teleporter, on the way to its secret levels. This game has nothing like it and it isn't
// ours to hand out, so it's read from the player's own copy of Descent 2: -d2dir, the game's folders, or the folder
// next to Descent's where GOG puts it. Without one, it's the sound of a ship appearing.
static int load_warp_sound_from(FILE *f)
{
	ubyte head[12], e[20], *data = NULL;
	int n, i, len = 0, at = 0;

	if (fread(head, 1, 12, f) != 12 || memcmp(head, "DSND", 4))
		return 0;
	n = GET_INTEL_INT(head + 8);
	for (i = 0; i < n && !len; i++)
	{
		if (fread(e, 1, 20, f) != 20)
			return 0;
		if (!d_strnicmp((char *)e, "secexit", 8))
		{
			len = GET_INTEL_INT(e + 8);
			at = GET_INTEL_INT(e + 16);
		}
	}
	if (len <= 0 || len > 1000000)
		return 0;
	if (fseek(f, 12 + n * 20 + at, SEEK_SET) || !(data = malloc(len)) || fread(data, 1, len, f) != (size_t)len)
	{
		free(data);
		return 0;
	}
	Ids[PORTAL_SOUND_WARP] = add_sound(8, SAMPLE_RATE_22K, len, data);
	return Ids[PORTAL_SOUND_WARP] > -1;
}

static void load_warp_sound(void)
{
	char path[PATH_MAX];
	const char *descent = PHYSFS_getRealDir("descent.hog"); // wherever it was found (finddescent.c)
	int i;

	if (!descent)
		descent = PHYSFS_getRealDir("DESCENT.HOG");
	for (i = 0; i < 4 && Ids[PORTAL_SOUND_WARP] == -1; i++)
	{
		FILE *f;

		if (i == 0 && GameArg.PortalD2Dir)
			snprintf(path, sizeof(path), "%s/descent2.s22", GameArg.PortalD2Dir);
		else if (i == 1 && PHYSFSX_exists("descent2.s22", 1))
			PHYSFSX_getRealPath("descent2.s22", path);
		else if (i >= 2 && descent)
			snprintf(path, sizeof(path), "%s/%s/descent2.s22", descent, i == 2 ? "../Descent 2" : "../Descent2");
		else
			continue;
		if (!(f = fopen(path, "rb")))
			continue;
		if (load_warp_sound_from(f))
		{
			con_printf(CON_NORMAL, "Portal sound from %s\n", path);
#ifdef PORTAL_TEST
			strcpy(portal_sound_from, path);
#endif
		}
		fclose(f);
	}
	if (Ids[PORTAL_SOUND_WARP] == -1)
	{
		con_printf(CON_NORMAL, "No Descent 2 found for the portal sound (-d2dir <folder>)\n");
		Ids[PORTAL_SOUND_WARP] = Vclip[VCLIP_PLAYER_APPEARANCE].sound_num;
	}
}

#endif

int portal_sound(int which)
{
	return Ids[which];
}

// At the start of each level
void portal_sounds_load(void)
{
	static int loaded;

	if (loaded)
		return;
	loaded = 1;
	load_warp_sound();
	if ((Ids[PORTAL_SOUND_FIRE] = load_built_in(301)) == -1)
		Ids[PORTAL_SOUND_FIRE] = SOUND_GOOD_SELECTION_SECONDARY;
	Ids[PORTAL_SOUND_IMPACT] = load_built_in(302);
	Ids[PORTAL_SOUND_OPEN] = load_built_in(303);
}

// Somebody else's is heard from where they are
void portal_sound_fired(const portal_bolt *b)
{
	vms_vector pos = b->pos;

	if (b->owner == Player_num)
		digi_play_sample(Ids[PORTAL_SOUND_FIRE], F1_0);
	else
		digi_link_sound_to_pos(Ids[PORTAL_SOUND_FIRE], b->seg, 0, &pos, 0, F1_0);
}

// It's heard from the wall it opens on
void portal_sound_landed(const portal *p)
{
	vms_vector pos;
	int seg;

	vm_vec_scale_add(&pos, &p->pos, &p->orient.fvec, F1_0*2);
	if ((seg = find_point_seg(&pos, p->seg)) != -1 && Ids[PORTAL_SOUND_IMPACT] != -1)
		digi_link_sound_to_pos(Ids[PORTAL_SOUND_IMPACT], seg, 0, &pos, 0, F1_0);
}

// Each of the player's own has its hum, at the wall it's on now. All sounds can be stopped by the game, on a new level say:
// then it's started again.
void portal_sounds_frame(void)
{
	int e;

	for (e = 0; e < PORTAL_ENDS; e++)
	{
		const portal *p = portal_get(Player_num, e);
		int open = p->active && !Endlevel_sequence && Newdemo_state != ND_STATE_PLAYBACK && Ids[PORTAL_SOUND_OPEN] != -1;
		vms_vector pos;
		int seg;

		if (Open_sound[e] != -1 && (!open || memcmp(&Open_pos[e], &p->pos, sizeof(p->pos)) || !digi_has_linked_sound(Open_sound[e])))
		{
			digi_kill_linked_sound(Open_sound[e]);
			Open_sound[e] = -1;
		}
		if (!open || Open_sound[e] != -1)
			continue;
		vm_vec_scale_add(&pos, &p->pos, &p->orient.fvec, F1_0*2);
		if ((seg = find_point_seg(&pos, p->seg)) == -1)
			continue;
		Open_sound[e] = digi_link_sound_to_pos2(Ids[PORTAL_SOUND_OPEN], seg, 0, &pos, 1, OPEN_VOLUME, OPEN_DISTANCE);
		Open_pos[e] = p->pos;
	}
}
