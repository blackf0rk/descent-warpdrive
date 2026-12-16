/*
 *
 * Finds out if there's a newer Warpdrive, says so on the main menu, and gets it when the player wants it.
 * GitHub sends releases/latest on to releases/tag/v<newest>, so where it points is all there is to read.
 *
 * On Windows, when the installer put the game where it is, the game downloads the new installer, makes sure whoever
 * signed the game signed that too, starts it and quits. The installer (tool/installer.nsi) changes the files and starts
 * the game again. Anywhere else, it's the download page in the browser.
 *
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#include <shellapi.h>
#include <wintrust.h>
#include <softpub.h>
#else
#include <unistd.h>
#endif

#include <SDL.h>
#include <SDL_thread.h>

#include "pstypes.h"
#include "gr.h"
#include "gamefont.h"
#include "key.h"
#include "mouse.h"
#include "newmenu.h"
#include "update.h"
#include "version.h"

#define SITE "github.com"
#define LATEST "/blackf0rk/descent-warpdrive/releases/latest"
#define TAG "/releases/tag/v"
#define SETUP "Descent-Warpdrive-Setup.exe"

static volatile int newest; // one number, so the menu can read it while the other thread writes it

// 0.4 is 4000 and 0.4.1 is 4001. 0 if it isn't a version
static int number(const char *version)
{
	int major = 0, minor = 0, micro = 0;

	if (sscanf(version, "%3d.%3d.%3d", &major, &minor, &micro) < 2 || major < 0 || minor < 0 || micro < 0)
		return 0;
	return major * 1000000 + minor * 1000 + micro;
}

// The newer version's name, or NULL: there's none, no answer yet, or no internet
static const char *newer(void)
{
	static char text[20];
	int n = newest;

	if (n <= number(WARPDRIVE_VERSION))
		return NULL;
	snprintf(text, sizeof(text), n % 1000 ? "%d.%d.%d" : "%d.%d", n / 1000000, n / 1000 % 1000, n % 1000);
	return text;
}

#ifdef _WIN32

typedef struct web
{
	HINTERNET web, site, page;
} web;

static void web_close(web *w)
{
	if (w->page)
		WinHttpCloseHandle(w->page);
	if (w->site)
		WinHttpCloseHandle(w->site);
	if (w->web)
		WinHttpCloseHandle(w->web);
}

// Asks the site for a page. 0 if it doesn't answer; web_close() it either way
static int web_open(web *w, const WCHAR *how, const WCHAR *path, DWORD without)
{
	memset(w, 0, sizeof(*w));
	w->web = WinHttpOpen(L"Descent-Warpdrive", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, NULL, NULL, 0);
	if (!w->web)
		return 0;
	WinHttpSetTimeouts(w->web, 10000, 10000, 10000, 10000);
	w->site = WinHttpConnect(w->web, L"" SITE, INTERNET_DEFAULT_HTTPS_PORT, 0);
	if (w->site)
		w->page = WinHttpOpenRequest(w->site, how, path, NULL, NULL, NULL, WINHTTP_FLAG_SECURE);
	return w->page && (!without || WinHttpSetOption(w->page, WINHTTP_OPTION_DISABLE_FEATURE, &without, sizeof(without))) &&
		WinHttpSendRequest(w->page, NULL, 0, NULL, 0, 0, 0) && WinHttpReceiveResponse(w->page, NULL);
}

// Where the page points, or "" if it can't be read
static void ask(char *answer, int size)
{
	WCHAR to[1000];
	DWORD bytes = sizeof(to);
	web w;

	if (web_open(&w, L"HEAD", L"" LATEST, WINHTTP_DISABLE_REDIRECTS) &&
		WinHttpQueryHeaders(w.page, WINHTTP_QUERY_LOCATION, NULL, to, &bytes, NULL))
		WideCharToMultiByte(CP_UTF8, 0, to, -1, answer, size, NULL, NULL);
	web_close(&w);
}

static void open_page(void)
{
	ShellExecuteW(NULL, L"open", L"https://" SITE LATEST, NULL, NULL, SW_SHOWNORMAL);
}

// Where the installer is downloaded to: a folder with nothing else in it, as it would load what it found there
static int setup_path(WCHAR *dir, WCHAR *file)
{
	DWORD n = GetTempPathW(MAX_PATH - 60, dir);

	if (!n || n >= MAX_PATH - 60)
		return 0;
	wcscat(dir, L"Descent Warpdrive Update");
	wcscpy(file, dir);
	wcscat(file, L"\\" SETUP);
	return 1;
}

// After an update, or one that went wrong. It stays if another game is at it
static void tidy(void)
{
	WCHAR dir[MAX_PATH], file[MAX_PATH];

	if (setup_path(dir, file))
	{
		DeleteFileW(file);
		RemoveDirectoryW(dir);
	}
}

// Who signed a program, as their certificate has it. 0 if nobody did, or it was changed since
static DWORD signer(const WCHAR *path, HANDLE file, BYTE *who, DWORD size)
{
	GUID check = WINTRUST_ACTION_GENERIC_VERIFY_V2;
	WINTRUST_FILE_INFO f;
	WINTRUST_DATA d;
	DWORD n = 0;

	memset(&f, 0, sizeof(f));
	f.cbStruct = sizeof(f);
	f.pcwszFilePath = path;
	f.hFile = file;
	memset(&d, 0, sizeof(d));
	d.cbStruct = sizeof(d);
	d.dwUIChoice = WTD_UI_NONE;
	d.fdwRevocationChecks = WTD_REVOKE_NONE;
	d.dwUnionChoice = WTD_CHOICE_FILE;
	d.pFile = &f;
	d.dwStateAction = WTD_STATEACTION_VERIFY;
	if (WinVerifyTrust(INVALID_HANDLE_VALUE, &check, &d) == ERROR_SUCCESS)
	{
		CRYPT_PROVIDER_DATA *data = WTHelperProvDataFromStateData(d.hWVTStateData);
		CRYPT_PROVIDER_SGNR *s = data ? WTHelperGetProvSignerFromChain(data, 0, FALSE, 0) : NULL;
		CRYPT_PROVIDER_CERT *c = s ? WTHelperGetProvCertFromChain(s, 0) : NULL;

		if (c && c->pCert && c->pCert->pCertInfo->Subject.cbData <= size)
		{
			n = c->pCert->pCertInfo->Subject.cbData;
			memcpy(who, c->pCert->pCertInfo->Subject.pbData, n);
		}
	}
	d.dwStateAction = WTD_STATEACTION_CLOSE;
	WinVerifyTrust(INVALID_HANDLE_VALUE, &check, &d);
	return n;
}

static WCHAR here[MAX_PATH]; // the game's folder
static BYTE us[2000]; // who signed it
static DWORD us_size;

// Is this the copy the installer put there, and signed? Then a new installer can change it
static int can_install(void)
{
	WCHAR me[MAX_PATH], installed[MAX_PATH], *slash;
	DWORD n = GetModuleFileNameW(NULL, me, MAX_PATH), size = sizeof(installed);

	if (!n || n >= MAX_PATH)
		return 0;
	wcscpy(here, me);
	if (!(slash = wcsrchr(here, L'\\')))
		return 0;
	*slash = 0;
	if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Descent Warpdrive",
		L"InstallLocation", RRF_RT_REG_SZ, NULL, installed, &size) != ERROR_SUCCESS || _wcsicmp(installed, here))
		return 0;
	us_size = signer(me, NULL, us, sizeof(us));
	return us_size != 0;
}

enum { GETTING, GOT_IT, FAILED };
static volatile int state, percent, stop;
static HANDLE setup = INVALID_HANDLE_VALUE; // kept open from before it's checked until it's started, so it can't be changed

static int download(const WCHAR *file)
{
	static BYTE part[65536];
	HANDLE f = CreateFileW(file, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
	DWORD status = 0, total = 0, size = sizeof(DWORD), have = 0, n, written;
	int ok;
	web w;

	if (f == INVALID_HANDLE_VALUE)
		return 0;
	ok = web_open(&w, L"GET", L"" LATEST "/download/" SETUP, 0) &&
		WinHttpQueryHeaders(w.page, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &status, &size, NULL) &&
		status == 200 && (size = sizeof(DWORD)) &&
		WinHttpQueryHeaders(w.page, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, NULL, &total, &size, NULL) && total;
	while (ok && have < total)
	{
		ok = !stop && WinHttpReadData(w.page, part, sizeof(part), &n) && n &&
			WriteFile(f, part, n, &written, NULL) && written == n;
		have += n;
		percent = (int)(have * 100.0 / total);
	}
	web_close(&w);
	return CloseHandle(f) && ok && have == total;
}

static int get_setup(void *unused)
{
	WCHAR dir[MAX_PATH], file[MAX_PATH];
	BYTE who[sizeof(us)];

	(void)unused;
	tidy();
	if (setup_path(dir, file) && CreateDirectoryW(dir, NULL) && download(file))
	{
		setup = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
		if (setup != INVALID_HANDLE_VALUE && signer(file, setup, who, sizeof(who)) == us_size && !memcmp(who, us, us_size))
		{
			state = GOT_IT;
			return 0;
		}
	}
	state = FAILED;
	return 0;
}

static void forget_setup(void)
{
	if (setup != INVALID_HANDLE_VALUE)
		CloseHandle(setup);
	setup = INVALID_HANDLE_VALUE;
	tidy();
}

// Starts the installer, which waits for this game to close. It starts the game again as it was started this time
static int start_setup(void)
{
	WCHAR dir[MAX_PATH], file[MAX_PATH], command[MAX_PATH * 2 + 60];
	const WCHAR *mine = GetCommandLineW();
	STARTUPINFOW si;
	PROCESS_INFORMATION pi;
	int quoted = 0;

	for (; *mine && (quoted || (*mine != L' ' && *mine != L'\t')); mine++) // past the program's own name
		if (*mine == L'"')
			quoted = !quoted;
	while (*mine == L' ' || *mine == L'\t')
		mine++;
	SetEnvironmentVariableW(L"WARPDRIVE_ARGS", wcslen(mine) < 800 ? mine : L"-notitles"); // the installer's limit is 1024

	memset(&si, 0, sizeof(si));
	si.cb = sizeof(si);
	if (!setup_path(dir, file))
		return 0;
	// The installer wants /D last, and without quotes
#ifdef DESCENT2
	_snwprintf(command, sizeof(command) / sizeof(*command), L"\"%s\" /UPDATE=2 /D=%s", file, here);
#else
	_snwprintf(command, sizeof(command) / sizeof(*command), L"\"%s\" /UPDATE=1 /D=%s", file, here);
#endif
	if (!CreateProcessW(file, command, NULL, NULL, FALSE, 0, NULL, here, &si, &pi))
		return 0;
	AllowSetForegroundWindow(pi.dwProcessId);
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	return 1;
}

static int getting_handler(newmenu *menu, d_event *event, void *text)
{
	(void)menu;
	switch (event->type)
	{
		case EVENT_IDLE:
			if (state != GETTING)
				return -2;
			snprintf(text, 40, percent < 100 ? "Getting %s: %d%%" : "Checking %s", newer(), percent);
			break;

		case EVENT_KEY_COMMAND:
			return event_key_get(event) != KEY_ESC;

		case EVENT_MOUSE_BUTTON_DOWN:
		case EVENT_MOUSE_BUTTON_UP:
			return event_mouse_get_button(event) != MBTN_RIGHT; // that's the same as Esc

		default:
			break;
	}
	return 0;
}

// 1 if the installer is waiting for the game to close
static int update(void)
{
	static SDL_Thread *thread;
	newmenu_item items[2];
	char text[40];

	if (!can_install())
	{
		open_page();
		return 0;
	}
	if (thread) // one that was cancelled
		SDL_WaitThread(thread, NULL);
	forget_setup();
	stop = percent = 0;
	state = GETTING;
	if (!(thread = SDL_CreateThread(get_setup, NULL)))
		state = FAILED;

	memset(items, 0, sizeof(items));
	items[0].type = items[1].type = NM_TYPE_TEXT;
	snprintf(text, sizeof(text), "Getting %s: 100%%", newer()); // as wide as it gets
	items[0].text = text;
	items[1].text = "Esc to cancel";
	if (newmenu_do(NULL, "Update", 2, items, getting_handler, text) != -2)
	{
		stop = 1;
		return 0;
	}
	if (state == GOT_IT && start_setup())
		return 1;
	forget_setup();
	if (nm_messagebox(NULL, 2, "Open the download page", "Not now", "The update didn't work.") == 0)
		open_page();
	return 0;
}

#else

// The same with curl, which every Mac has, or wget. An AppImage's own libraries aren't for them
static void ask(char *answer, int size)
{
	FILE *p = popen("unset LD_LIBRARY_PATH; if command -v curl >/dev/null; "
		"then curl -sI -m 10 -o /dev/null -w '%{redirect_url}' https://" SITE LATEST "; "
		"else wget -S --spider --max-redirect=0 -T 10 -t 1 https://" SITE LATEST "; fi 2>&1", "r");
	int have = 0, n;

	if (!p)
		return;
	// Not fgets: quitting the game would wait for it
	while (have < size - 1 && (n = (int)read(fileno(p), answer + have, size - 1 - have)) > 0)
		have += n;
	answer[have] = 0;
	pclose(p);
}

static void tidy(void)
{
}

static int update(void)
{
#ifdef __APPLE__
	if (system("open https://" SITE LATEST))
#else
	if (system("unset LD_LIBRARY_PATH; command -v xdg-open >/dev/null && (xdg-open https://" SITE LATEST " >/dev/null 2>&1 &)"))
#endif
		nm_messagebox(NULL, 1, "OK", "It's at " SITE "\n" LATEST);
	return 0;
}

#endif

static int look(void *unused)
{
	char answer[8000] = "";
	const char *tag;

	(void)unused;
	ask(answer, sizeof(answer));
	tidy(); // by now the installer that started this game is done, and the player can't have asked for another
	if ((tag = strstr(answer, TAG)))
		newest = number(tag + strlen(TAG));
	return 0;
}

void update_look(void)
{
	SDL_CreateThread(look, NULL);
}

// The line's text, if there is one, and how far down it is. Leaves its font set
static int line(char *text, int size)
{
	const char *version = newer();

	gr_set_current_canvas(NULL);
	gr_set_curfont(GAME_FONT);
	if (!version)
		return -1;
	snprintf(text, size, "Update Available: %s - Press U", version);
	return (int)(SHEIGHT - LINE_SPACING * 3);
}

void update_draw(void)
{
	char text[60];
	int y = line(text, sizeof(text));

	if (y < 0)
		return;
	gr_set_fontcolor(BM_XRGB(31, 31, 0), -1);
	gr_string(0x8000, y, text);
}

static int mouse_on_line(void)
{
	grs_canvas *canvas = grd_curcanv;
	char text[60] = "";
	int x, y, z, w, h, aw, top = line(text, sizeof(text));

	mouse_get_pos(&x, &y, &z);
	gr_get_string_size(text, &w, &h, &aw);
	gr_set_current_canvas(canvas);
	return top >= 0 && y >= top && y < top + h && abs(x - SWIDTH / 2) <= w / 2;
}

int update_event(d_event *event)
{
	if (!newer())
		return 0;
	if (!(event->type == EVENT_KEY_COMMAND && event_key_get(event) == KEY_U) &&
		!(event->type == EVENT_MOUSE_BUTTON_UP && event_mouse_get_button(event) == MBTN_LEFT && mouse_on_line()))
		return 0;
	return update() ? -2 : 1;
}
