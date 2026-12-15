/*
 *
 * Finds the player's Descent, so they needn't copy its files: where GOG and Steam put it, or else they're asked, once.
 *
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#endif

#include "physfsx.h"
#include "finddescent.h"

#define REMEMBERED "descent-folder.txt"
#define SHOP "https://www.gog.com/en/game/descent"

static int have_it(void)
{
	return PHYSFSX_exists("descent.hog", 1) && PHYSFSX_exists("descent.pig", 1);
}

// Is it in this folder (UTF-8)? Then the game reads from there too, after its own folders
static int try_folder(const char *dir)
{
	if (!dir || !*dir || !PHYSFS_addToSearchPath(dir, 1))
		return 0;
	if (have_it())
		return 1;
	PHYSFS_removeFromSearchPath(dir);
	return 0;
}

static int try_remembered(void)
{
	char dir[PATH_MAX];
	PHYSFS_file *f = PHYSFS_openRead(REMEMBERED);
	PHYSFS_sint64 n;

	if (!f)
		return 0;
	n = PHYSFS_read(f, dir, 1, sizeof(dir) - 1);
	PHYSFS_close(f);
	dir[n > 0 ? n : 0] = 0;
	dir[strcspn(dir, "\r\n")] = 0;
	return try_folder(dir);
}

static void remember(const char *dir)
{
	PHYSFS_file *f = PHYSFS_openWrite(REMEMBERED);

	if (!f)
		return;
	PHYSFS_write(f, dir, 1, (PHYSFS_uint32)strlen(dir));
	PHYSFS_close(f);
}

#ifdef _WIN32

static int try_wide(const WCHAR *dir)
{
	char path[PATH_MAX];

	return WideCharToMultiByte(CP_UTF8, 0, dir, -1, path, sizeof(path), NULL, NULL) && try_folder(path);
}

static int try_registry(const WCHAR *key, const WCHAR *value)
{
	static const REGSAM views[] = { KEY_WOW64_32KEY, KEY_WOW64_64KEY };
	WCHAR dir[MAX_PATH + 1];
	HKEY k;
	int i, found = 0;

	for (i = 0; i < 2 && !found; i++)
	{
		DWORD size = sizeof(dir) - sizeof(*dir), type = 0;

		if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_READ | views[i], &k) != ERROR_SUCCESS)
			continue;
		memset(dir, 0, sizeof(dir));
		if (RegQueryValueExW(k, value, NULL, &type, (BYTE *)dir, &size) == ERROR_SUCCESS && type == REG_SZ)
			found = try_wide(dir);
		RegCloseKey(k);
	}
	return found;
}

static int try_shops(void)
{
	static const char *const usual[] = {
		"C:\\GOG Games\\Descent",
		"C:\\Program Files (x86)\\GOG Galaxy\\Games\\Descent",
		"C:\\Program Files\\GOG Galaxy\\Games\\Descent",
		"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Descent",
		"C:\\Games\\Descent",
		"C:\\Descent",
	};
	int i;

	if (try_registry(L"SOFTWARE\\GOG.com\\Games\\1207663083", L"path") ||
		try_registry(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Steam App 273570", L"InstallLocation"))
		return 1;
	for (i = 0; i < (int)(sizeof(usual) / sizeof(*usual)); i++)
		if (try_folder(usual[i]))
			return 1;
	return 0;
}

static int ask(char *dir, int size)
{
	WCHAR path[MAX_PATH];
	BROWSEINFOW b;
	LPITEMIDLIST picked;
	int ok;

	memset(&b, 0, sizeof(b));
	b.lpszTitle = L"Pick your Descent folder: the one with DESCENT.HOG and DESCENT.PIG in it.";
	b.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_NONEWFOLDERBUTTON;
	OleInitialize(NULL);
	picked = SHBrowseForFolderW(&b);
	ok = picked && SHGetPathFromIDListW(picked, path) && WideCharToMultiByte(CP_UTF8, 0, path, -1, dir, size, NULL, NULL);
	if (picked)
		CoTaskMemFree(picked);
	OleUninitialize();
	return ok;
}

static int wants_to_show_it(void)
{
	int answer = MessageBoxW(NULL,
		L"Descent Warpdrive plays with the levels, ships and sounds of Descent 1, and couldn't find it on this PC.\n\n"
		L"Do you have Descent 1?\n\n"
		L"Yes: show the game where it is.\n"
		L"No: open the page where GOG sells it.",
		L"Descent Warpdrive", MB_YESNOCANCEL | MB_ICONQUESTION | MB_SETFOREGROUND);

	if (answer == IDNO)
		ShellExecuteW(NULL, L"open", L"" SHOP, NULL, NULL, SW_SHOWNORMAL);
	return answer == IDYES;
}

static void not_there(void)
{
	MessageBoxW(NULL, L"DESCENT.HOG and DESCENT.PIG aren't in that folder. Try another one.", L"Descent Warpdrive",
		MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
}

#else

// The first line a command prints
static int run(const char *command, char *line, int size)
{
	FILE *p = popen(command, "r");
	int got = p && fgets(line, size, p);

	if (p)
		pclose(p);
	if (!got)
		return 0;
	line[strcspn(line, "\n")] = 0;
	return *line != 0;
}

static int try_shops(void)
{
	char line[PATH_MAX], *slash;
	// GOG's and Steam's keep it some folders down, inside the app on a Mac
#ifdef __APPLE__
	const char *find = "for d in /Applications/*[Dd]escent* \"$HOME\"/Applications/*[Dd]escent* \"$HOME/GOG Games\"/*[Dd]escent* "
		"\"$HOME/Library/Application Support/Steam/steamapps/common\"/Descent; do "
#else
	const char *find = "for d in \"$HOME\"/.steam/steam/steamapps/common/Descent \"$HOME\"/.local/share/Steam/steamapps/common/Descent "
		"\"$HOME\"/.var/app/com.valvesoftware.Steam/.local/share/Steam/steamapps/common/Descent "
		"\"$HOME/GOG Games\"/*[Dd]escent* \"$HOME\"/Games/*[Dd]escent* \"$HOME\"/Games/Heroic/*[Dd]escent*; do "
#endif
		"case \"$d\" in *[Dd]escent*[23]*|*Warpdrive*) continue;; esac; "
		"[ -d \"$d\" ] && find \"$d\" -maxdepth 12 -iname descent.hog 2>/dev/null; done | head -1";

	if (!run(find, line, sizeof(line)) || !(slash = strrchr(line, '/')))
		return 0;
	*slash = 0;
	return try_folder(line);
}

#ifdef __APPLE__
static int wants_to_show_it(void)
{
	char answer[200];

	if (!run("osascript -e 'button returned of (display dialog \"Descent Warpdrive plays with the levels, ships and sounds "
		"of Descent 1, and could not find it on this Mac.\" with title \"Descent Warpdrive\" buttons {\"Quit\", \"Get Descent\", "
		"\"Show Where It Is\"} default button 3)' 2>/dev/null", answer, sizeof(answer)))
		return 0;
	if (!strcmp(answer, "Get Descent"))
		run("open " SHOP, answer, sizeof(answer));
	return !strcmp(answer, "Show Where It Is");
}

static int ask(char *dir, int size)
{
	return run("osascript -e 'POSIX path of (choose folder with prompt \"Pick your Descent folder: the one with descent.hog and "
		"descent.pig in it.\")' 2>/dev/null", dir, size);
}

static void not_there(void)
{
	char line[200];

	run("osascript -e 'display dialog \"descent.hog and descent.pig are not in that folder. Try another one.\" with title "
		"\"Descent Warpdrive\" buttons {\"OK\"} default button 1' 2>/dev/null", line, sizeof(line));
}
#else
static int wants_to_show_it(void)
{
	char line[PATH_MAX];

	if (run("command -v zenity || command -v kdialog", line, sizeof(line)))
		return 1;
	fprintf(stderr, "Descent Warpdrive couldn't find Descent 1. Put descent.hog and descent.pig beside the game, or in ~/.d1x-redux\n");
	return 0;
}

static int ask(char *dir, int size)
{
	const char *title = "Where is your Descent 1? Pick the folder with descent.hog and descent.pig in it";
	char command[600];

	snprintf(command, sizeof(command), "zenity --file-selection --directory --title='%s' 2>/dev/null || "
		"kdialog --title '%s' --getexistingdirectory \"$HOME\" 2>/dev/null", title, title);
	return run(command, dir, size);
}

static void not_there(void)
{
}
#endif

#endif

int find_descent(void)
{
	char dir[PATH_MAX];

	if (have_it() || try_remembered() || try_shops())
		return 1;
	if (!wants_to_show_it())
		return 0;
	while (ask(dir, sizeof(dir)))
	{
		if (try_folder(dir))
		{
			remember(dir);
			return 1;
		}
		not_there();
	}
	return 0;
}
