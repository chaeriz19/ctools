// CTools - small Windows tools in one program (Windows 10/11).
//
//   Spotify:     global keybinds for toggle, play, stop, next and previous, with
//                an overlay that shows the song. Only controls the Spotify app.
//   Menu:        one key opens it. Go through it with Ctrl taps or the mouse.
//                - volume: every app that makes sound (green) or did before
//                  (yellow); scroll to change it
//                - search: does math, and finds any file if you have Everything
//                - the folders you opened last, and your open windows
//                - the current song, the next three, and your playlists
//                - the apps you used last
//   Windows:     hold a button + a letter to jump to a program.
//   Screens:     swaps everything on your two monitors with one keybind.
//   Screenshots: saves every screenshot you make as a PNG, with a notification.
//
// The settings show the menu around them, and there you can drag its parts around.
//
// Everything you choose is saved in C:\ctools\settings.ini.
// CTools lives as an icon next to the clock. Click it for the settings.
//
// ctools.exe is also its own installer: started from another folder, it offers to
// install itself in C:\ctools. So that one file is all you need to share.
//
// Build (MSYS2 g++):
//   run build.bat, or see the command in it
//
// Adding a new tool: give it a section like the ones below, options in Settings,
// a line in loadSettings and writeSettings, and controls in createControls.

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef _WIN32_IE
#define _WIN32_IE 0x0600 // for notifications
#endif
#include <winsock2.h> // has to come before windows.h
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <winhttp.h>
#include <commctrl.h> // for the HOTKEYF_ numbers
#include <commdlg.h> // for choosing a color
#include <shellapi.h>
#include <shlobj.h>
#include <gdiplus.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <initializer_list>
#include <map>
#include <string>
#include <vector>

// ---------- constants ----------

const wchar_t* const APP_NAME     = L"CTools";
const wchar_t* const SETTINGS_FOLDER = L"C:\\ctools";
const wchar_t* const SETTINGS_FILE   = L"C:\\ctools\\settings.ini";
const wchar_t* const INSTALLED_EXE   = L"C:\\ctools\\ctools.exe";
const wchar_t* const VERSION         = L"1.9"; // the same as the release on GitHub
// Updates only come from the releases of this page.
const wchar_t* const GITHUB_PAGE     = L"https://github.com/chaeriz19/ctools";
const wchar_t* const GITHUB_LATEST   = L"/repos/chaeriz19/ctools/releases/latest";
const wchar_t* const GITHUB_DOWNLOAD = L"/chaeriz19/ctools/releases/download/";
const wchar_t* const APPS_KEY  = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\CTools";
const wchar_t* const STARTUP_KEY  = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

constexpr UINT WM_TRAY          = WM_APP + 1; // sent by our tray icon
constexpr UINT WM_SHOW_SETTINGS = WM_APP + 2; // sent when the exe is started twice

constexpr UINT_PTR TIMER_ID   = 1; // waits until Ctrl/Shift/Alt are released
constexpr UINT_PTR OPEN_TIMER = 2; // runs while Spotify is starting

constexpr UINT_PTR OVERLAY_TIMER = 3; // hides the overlay again
constexpr UINT_PTR HOVER_TIMER = 5;   // looks where the mouse is while the overlay shows
constexpr UINT_PTR QUEUE_TIMER = 6;   // asks Spotify again when it was behind
constexpr UINT_PTR MIXER_TIMER = 4;   // runs while the menu is open
constexpr UINT WM_SONG = WM_APP + 3;       // the reader thread has new song info
constexpr UINT WM_SAVED = WM_APP + 4;      // the screenshot thread saved a file
constexpr UINT WM_MIXER = WM_APP + 6;      // the mixer thread has new volumes
constexpr UINT WM_MENU = WM_APP + 7;       // the menu thread has the folders and windows
constexpr UINT WM_MENU_OPEN = WM_APP + 8;  // you clicked a row in the menu
constexpr UINT WM_REMOVE_KEY = WM_APP + 13; // you right-clicked a window in the menu
constexpr UINT WM_RELEASED = WM_APP + 9;   // you let go of a mouse button
constexpr UINT WM_QUEUE = WM_APP + 10;     // the queue thread has the next songs
constexpr UINT WM_PLAYLISTS = WM_APP + 12; // it also has the playlists you played last
constexpr UINT WM_COVER = WM_APP + 14;    // it also has an album cover
constexpr UINT WM_LOGIN = WM_APP + 11;     // logging in to Spotify is done
constexpr UINT WM_PICKED = WM_APP + 16;   // you clicked while picking a color
constexpr UINT WM_UPDATE = WM_APP + 15;   // the update thread is done checking
constexpr UINT WM_DRAW_BLOCK = WM_APP + 17; // a part of the menu has to be drawn again
constexpr UINT WM_NEW_CONFIG = WM_APP + 5; // tells that thread about new settings

constexpr int ID_SAVE     = IDOK;     // Enter presses this button
constexpr int ID_CANCEL   = IDCANCEL; // Escape presses this button
constexpr int ID_KEYBOX   = 100; // 100, 101, ...: one box per action
constexpr int ID_BROWSE     = 150;
constexpr int ID_CONNECT    = 151;
constexpr int ID_COLOR      = 152;
constexpr int ID_TEXT       = 153; // the two sliders
constexpr int ID_BACKGROUND = 154;
constexpr int ID_RESET      = 155;
constexpr int LETTER_ID     = 1000; // keybinds 1000 + a letter: see startLetters
constexpr int LETTER_ID2    = 2000; // the same, while you also hold Ctrl, Shift or Alt

constexpr UINT_PTR PICK_TIMER = 9;    // runs while you pick a color
constexpr UINT_PTR UPDATE_TIMER = 8;  // waits for a quiet moment to start the new version
constexpr UINT_PTR HOLD_TIMER = 7;    // waits until you let go of the key for the letters

// The parts of the menu that Ctrl goes through, in this order.
constexpr int PANEL_VOLUME  = 0;
constexpr int PANEL_SEARCH  = 1;
constexpr int PANEL_FOLDERS = 2;
constexpr int PANEL_WINDOWS = 3;
constexpr int PANEL_QUEUE   = 4; // the next songs
constexpr int PANEL_PLAYLISTS = 5;
constexpr int PANEL_HEART   = 6; // likes the song
constexpr int PANEL_APPS    = 7;
constexpr int PANEL_COUNT   = 8;

constexpr int ICON_ID       = 1;   // the number in ctools.rc
constexpr int ID_TAB        = 160; // one for each page of the settings
constexpr int ID_TOGGLE     = 170; // every on/off switch
constexpr int ID_CLEAR      = 180; // + the index of the action
constexpr int ID_UPDATE     = 190;
constexpr int ID_EVERYTHING = 191;
constexpr int ID_RECHECK    = 192;
constexpr int ID_OPEN_SETTINGS = 193;
constexpr int ID_GITHUB     = 194;
constexpr int ID_OPEN_FOLDER = 195;
constexpr int ID_HEX        = 196;
constexpr int ID_RGB        = 197;

constexpr int MENU_SETTINGS = 201;
constexpr int MENU_FOLDER   = 202;
constexpr int MENU_QUIT     = 203;

// ---------- settings ----------

constexpr COLORREF ACCENT_COLOR = RGB(30, 215, 96); // green, until you choose another one

constexpr int MIN_TEXT = 40; // less than this is hard to read

// The parts of the menu that you can drag to another place.
constexpr int BLOCK_VOLUME = 0;
constexpr int BLOCK_SEARCH = 1;
constexpr int BLOCK_LISTS = 2;
constexpr int BLOCK_SPOTIFY = 3;
constexpr int BLOCK_APPS = 4;
constexpr int BLOCK_COUNT = 5;
const wchar_t* const BLOCK_NAMES[BLOCK_COUNT] = {L"Volume", L"Search", L"Lists", L"Spotify", L"Apps"}; // in settings.ini

// Counted from the nearest side of the screen, so that it also works on another screen.
struct Place {
    bool own = false; // you dragged it; otherwise it's at its normal place
    int side = 0;     // 0 = x is from the left, 1 = from the middle, 2 = from the right
    int x = 0;
    bool low = false; // y is from the bottom instead of the top
    int y = 0;
    bool operator==(const Place& other) const {
        return own == other.own && side == other.side && x == other.x && low == other.low && y == other.y;
    }
};

struct Settings {
    bool startup = true;       // start with Windows
    bool updates = true;       // install new versions automatically
    bool spotify = true;       // the Spotify keybinds
    bool overlay = true;       // show the song after using one
    bool overlayMore = true;   // and also the next songs and the playlists
    bool mixer = true;         // the menu
    COLORREF accentColor = ACCENT_COLOR; // of the bars and headings in the menu
    bool windowsColor = false; // Windows gets the same color
    int textOpacity = 100;     // of the menu and the overlay, in percent
    int backgroundOpacity = 98;
    std::array<Place, BLOCK_COUNT> places;
    bool pickRgb = false;      // the color picker copies rgb() instead of #hex
    bool screenshots = true;   // save screenshots
    bool notify = true;        // show a notification for each one
    std::wstring folder = L"D:\\Screenshots";
};
Settings g_settings;

// While the settings are open, the menu shows what you chose there but didn't save yet.
bool g_preview = false;
Settings g_chosen;
const Settings& look() { return g_preview ? g_chosen : g_settings; }

// ---------- the actions ----------

enum class Command { Toggle, Play, Stop, Next, Previous, Mixer, Swap, Hold, Like, Pick };

struct Action {
    const wchar_t* label;        // text in the settings window
    const wchar_t* settingName; // its name in settings.ini
    Command command;             // what it does in Spotify
    // The key you press last, then Ctrl/Shift/Alt, and then up to two other keys that
    // have to be down already. One byte each. 0 = none.
    DWORD keybind;
    int  pending;                // presses waiting until Ctrl/Shift/Alt are released
    HWND keyBox;                 // its box in the settings window
    DWORD chosen;                // what that box shows now, not saved yet
};

Action g_actions[] = {
    {L"Toggle",         L"Toggle",   Command::Toggle,   0, 0, nullptr, 0},
    {L"Play",           L"Play",     Command::Play,     0, 0, nullptr, 0},
    {L"Stop",           L"Stop",     Command::Stop,     0, 0, nullptr, 0}, // pauses
    {L"Next track",     L"Next",     Command::Next,     0, 0, nullptr, 0},
    {L"Previous track", L"Previous", Command::Previous, 0, 0, nullptr, 0},
    {L"CTools menu",    L"Key",      Command::Mixer,    0, 0, nullptr, 0},
    // Starts as Shift + mouse side button 1.
    {L"Swap screens",   L"SwapKey",  Command::Swap, MAKEWORD(VK_XBUTTON1, HOTKEYF_SHIFT), 0, nullptr, 0},
    // Hold this and press a letter to go to a program.
    {L"Hold + letter",  L"HoldKey",  Command::Hold, VK_XBUTTON1, 0, nullptr, 0},
    {L"Like / unlike",  L"Like",     Command::Like,     0, 0, nullptr, 0},
    {L"Pick a color",   L"Key",      Command::Pick,     0, 0, nullptr, 0},
};
constexpr int ACTION_COUNT = ARRAYSIZE(g_actions);
constexpr int MIXER_ACTION = 5; // the ones before it are for Spotify
constexpr int SWAP_ACTION = 6;
constexpr int HOLD_ACTION = 7;
constexpr int LIKE_ACTION = 8;  // also for Spotify
constexpr int PICK_ACTION = 9;

bool isTurnedOn(int action, const Settings& settings) {
    if (action == SWAP_ACTION || action == HOLD_ACTION || action == PICK_ACTION) return true; // an empty keybind is its off switch
    return action == MIXER_ACTION ? settings.mixer : settings.spotify;
}

// In which part of settings.ini its keybind is.
const wchar_t* sectionOf(const Action& action) {
    if (action.command == Command::Swap) return L"Screens";
    if (action.command == Command::Hold) return L"Menu";
    if (action.command == Command::Pick) return L"ColorPicker";
    return action.command == Command::Mixer ? L"Mixer" : L"Spotify";
}

HWND g_window = nullptr;
std::atomic<bool> g_mixerOpen{false};  // the menu is open
HHOOK g_mouseHook = nullptr;           // only set while a mouse button is in use
DWORD g_mouseBinds[ACTION_COUNT] = {}; // the active keybinds that end with a mouse button
DWORD g_keyCombos[ACTION_COUNT] = {};  // and with a key, if you have to hold other keys too
HHOOK g_keyHook = nullptr;             // only set while there are any of those
void closePicker();

DWORD g_holdBind = 0; // what to hold for the letters, 0 = nothing
BYTE g_holdKey = 0;   // its last key or mouse button
WNDPROC g_editProc = nullptr;          // the normal behaviour of a text box
UINT g_taskbarCreated = 0; // Windows broadcasts this when the taskbar (re)starts

// ---------- the settings file ----------

int readNumber(const wchar_t* section, const wchar_t* name, int standard) {
    return static_cast<int>(GetPrivateProfileIntW(section, name, standard, SETTINGS_FILE));
}

bool writeText(const wchar_t* section, const wchar_t* name, const std::wstring& text) {
    return WritePrivateProfileStringW(section, name, text.c_str(), SETTINGS_FILE) != 0;
}

// Colors are saved like on websites: FF6400 is orange.
COLORREF readColor(const wchar_t* section, const wchar_t* name, COLORREF standard) {
    wchar_t text[16] = L"";
    GetPrivateProfileStringW(section, name, L"", text, ARRAYSIZE(text), SETTINGS_FILE);
    unsigned value = 0;
    int digits = 0;
    for (const wchar_t* c = text; *c; c++, digits++) {
        if (*c >= L'0' && *c <= L'9') value = value * 16 + (*c - L'0');
        else if (*c >= L'A' && *c <= L'F') value = value * 16 + (*c - L'A' + 10);
        else if (*c >= L'a' && *c <= L'f') value = value * 16 + (*c - L'a' + 10);
        else return standard;
    }
    if (digits != 6) return standard;
    return RGB(value >> 16 & 255, value >> 8 & 255, value & 255);
}

std::wstring colorToText(COLORREF color) {
    const wchar_t* digits = L"0123456789ABCDEF";
    std::wstring text;
    for (int part : {GetRValue(color), GetGValue(color), GetBValue(color)}) {
        text += digits[part / 16];
        text += digits[part % 16];
    }
    return text;
}

bool settingsFileExists() {
    return GetFileAttributesW(SETTINGS_FILE) != INVALID_FILE_ATTRIBUTES;
}

void loadSettings() {
    g_settings.startup     = readNumber(L"General", L"Startup", 1) != 0;
    g_settings.updates     = readNumber(L"Updates", L"Automatic", 1) != 0;
    g_settings.spotify     = readNumber(L"Spotify", L"Enabled", 1) != 0;
    g_settings.overlay     = readNumber(L"Spotify", L"Overlay", 1) != 0;
    g_settings.overlayMore = readNumber(L"Spotify", L"OverlayMore", 1) != 0;
    g_settings.mixer       = readNumber(L"Mixer", L"Enabled", 1) != 0;
    g_settings.pickRgb     = readNumber(L"ColorPicker", L"Rgb", 0) != 0;
    g_settings.accentColor = readColor(L"Menu", L"AccentColor", ACCENT_COLOR);
    g_settings.windowsColor = readNumber(L"Menu", L"WindowsColor", 0) != 0;
    g_settings.textOpacity = (std::max)(MIN_TEXT, (std::min)(readNumber(L"Menu", L"TextOpacity", 100), 100));
    g_settings.backgroundOpacity = (std::max)(0, (std::min)(readNumber(L"Menu", L"BackgroundOpacity", 98), 100));
    for (int i = 0; i < BLOCK_COUNT; i++) {
        wchar_t text[60] = L"";
        GetPrivateProfileStringW(L"Layout", BLOCK_NAMES[i], L"", text, ARRAYSIZE(text), SETTINGS_FILE);
        int side = 0, x = 0, low = 0, y = 0;
        Place place;
        if (std::swscanf(text, L"%d,%d,%d,%d", &side, &x, &low, &y) == 4 && side >= 0 && side <= 2 &&
            std::abs(x) < 20000 && std::abs(y) < 20000) place = {true, side, x, low != 0, y};
        g_settings.places[i] = place;
    }
    g_settings.screenshots = readNumber(L"Screenshots", L"Enabled", 1) != 0;
    g_settings.notify      = readNumber(L"Screenshots", L"Notification", 1) != 0;

    wchar_t folder[MAX_PATH] = L"";
    GetPrivateProfileStringW(L"Screenshots", L"Folder", g_settings.folder.c_str(),
                             folder, MAX_PATH, SETTINGS_FILE);
    g_settings.folder = folder;

    for (Action& action : g_actions) {
        wchar_t text[20] = L"";
        GetPrivateProfileStringW(sectionOf(action), action.settingName, L"", text, ARRAYSIZE(text), SETTINGS_FILE);
        if (text[0]) action.keybind = std::wcstoul(text, nullptr, 10);
    }
}

bool writeSettings() {
    if (!settingsFileExists()) {
        CreateDirectoryW(SETTINGS_FOLDER, nullptr); // does nothing if it exists
        HANDLE file = CreateFileW(SETTINGS_FILE, GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        // Starting with this mark makes it a Unicode file, so that folder names
        // may contain any letter.
        const wchar_t start[] = L"\xFEFF; Settings of CTools\r\n";
        DWORD written = 0;
        WriteFile(file, start, sizeof(start) - sizeof(wchar_t), &written, nullptr);
        CloseHandle(file);
    }

    auto yesNo = [](bool value) { return std::wstring(value ? L"1" : L"0"); };
    bool ok = writeText(L"General", L"Startup", yesNo(g_settings.startup));
    ok = writeText(L"Updates", L"Automatic", yesNo(g_settings.updates)) && ok;
    ok = writeText(L"Spotify", L"Enabled", yesNo(g_settings.spotify)) && ok;
    ok = writeText(L"Spotify", L"Overlay", yesNo(g_settings.overlay)) && ok;
    ok = writeText(L"Spotify", L"OverlayMore", yesNo(g_settings.overlayMore)) && ok;
    for (const Action& action : g_actions) {
        ok = writeText(sectionOf(action), action.settingName, std::to_wstring(action.keybind)) && ok;
    }
    ok = writeText(L"Mixer", L"Enabled", yesNo(g_settings.mixer)) && ok;
    ok = writeText(L"ColorPicker", L"Rgb", yesNo(g_settings.pickRgb)) && ok;
    ok = writeText(L"Menu", L"AccentColor", colorToText(g_settings.accentColor)) && ok;
    ok = writeText(L"Menu", L"WindowsColor", yesNo(g_settings.windowsColor)) && ok;
    ok = writeText(L"Menu", L"TextOpacity", std::to_wstring(g_settings.textOpacity)) && ok;
    ok = writeText(L"Menu", L"BackgroundOpacity", std::to_wstring(g_settings.backgroundOpacity)) && ok;
    for (int i = 0; i < BLOCK_COUNT; i++) {
        const Place& place = g_settings.places[i];
        const std::wstring text = std::to_wstring(place.side) + L"," + std::to_wstring(place.x) + L"," +
                                  yesNo(place.low) + L"," + std::to_wstring(place.y);
        ok = writeText(L"Layout", BLOCK_NAMES[i], place.own ? text : L"") && ok;
    }
    ok = writeText(L"Screenshots", L"Enabled", yesNo(g_settings.screenshots)) && ok;
    ok = writeText(L"Screenshots", L"Notification", yesNo(g_settings.notify)) && ok;
    ok = writeText(L"Screenshots", L"Folder", g_settings.folder) && ok;
    return ok;
}

// ---------- running at Windows startup ----------

bool startupEnabled() {
    return RegGetValueW(HKEY_CURRENT_USER, STARTUP_KEY, APP_NAME,
                        RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}

bool setStartup(bool enable) {
    if (!enable) {
        return RegDeleteKeyValueW(HKEY_CURRENT_USER, STARTUP_KEY, APP_NAME) == ERROR_SUCCESS;
    }

    // The path goes between quotes, because it may contain spaces.
    wchar_t command[MAX_PATH + 3] = L"\"";
    DWORD length = GetModuleFileNameW(nullptr, command + 1, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return false;
    command[length + 1] = L'"';
    command[length + 2] = L'\0';

    DWORD bytes = (length + 3) * sizeof(wchar_t);
    return RegSetKeyValueW(HKEY_CURRENT_USER, STARTUP_KEY, APP_NAME,
                           REG_SZ, command, bytes) == ERROR_SUCCESS;
}

// ---------- replacing MusicKey and ScreenshotSaver ----------

// Takes over the keybinds you already chose in MusicKey.
void importMusicKey() {
    for (Action& action : g_actions) {
        DWORD value = 0;
        DWORD size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\MusicKey", action.settingName,
                         RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS) {
            action.keybind = value;
        }
    }
}

// The old programs would grab the same keys and save every screenshot twice. So
// close them and take them out of startup. Their files stay where they are.
void replaceOldPrograms() {
    RegDeleteKeyValueW(HKEY_CURRENT_USER, STARTUP_KEY, L"MusicKey");
    RegDeleteKeyValueW(HKEY_CURRENT_USER, STARTUP_KEY, L"ScreenshotSaver");

    HWND musicKey = FindWindowW(L"MusicKeyWindow", nullptr);
    HWND saver = FindWindowW(L"ScreenshotSaverWindow", nullptr);
    if (musicKey) PostMessageW(musicKey, WM_COMMAND, 203, 0); // its Quit menu item
    if (saver) PostMessageW(saver, WM_CLOSE, 0, 0);
    for (int i = 0; i < 30; i++) { // wait at most 3 seconds until they are gone
        if (!(musicKey && IsWindow(musicKey)) && !(saver && IsWindow(saver))) break;
        Sleep(100);
    }
}

// ---------- mouse buttons ----------

// RegisterHotKey only knows keyboard keys. For mouse buttons we use a "hook":
// Windows then shows us every mouse event before other programs get it.

bool isMouseButton(BYTE key) {
    return key == VK_MBUTTON || key == VK_XBUTTON1 || key == VK_XBUTTON2;
}

BYTE heldModifiers() {
    BYTE flags = 0;
    if (GetAsyncKeyState(VK_CONTROL) & 0x8000) flags |= HOTKEYF_CONTROL;
    if (GetAsyncKeyState(VK_SHIFT)   & 0x8000) flags |= HOTKEYF_SHIFT;
    if (GetAsyncKeyState(VK_MENU)    & 0x8000) flags |= HOTKEYF_ALT; // VK_MENU is Alt
    return flags;
}

bool g_swallowed[256] = {}; // keys and mouse buttons we kept for ourselves and that are still down

bool isDown(BYTE key) { return g_swallowed[key] || (GetAsyncKeyState(key) & 0x8000) != 0; }

constexpr BYTE MODIFIERS = HOTKEYF_CONTROL | HOTKEYF_SHIFT | HOTKEYF_ALT;
bool isCombination(DWORD keybind) { return HIWORD(keybind) != 0; } // more than Ctrl/Shift/Alt + one key

// Does pressing this key now complete the keybind?
bool completes(DWORD keybind, BYTE key, bool anyModifiers = false) {
    if (keybind == 0 || LOBYTE(keybind) != key) return false;
    if (!anyModifiers && (HIBYTE(keybind) & MODIFIERS) != heldModifiers()) return false;
    for (BYTE other : {LOBYTE(HIWORD(keybind)), HIBYTE(HIWORD(keybind))}) {
        if (other != 0 && !isDown(other)) return false;
    }
    return true;
}

// The action for this key, or -1. With side button 1 held, "side button 1 + 2" goes
// before "side button 2".
int actionFor(const DWORD (&keybinds)[ACTION_COUNT], BYTE key) {
    int best = -1;
    for (int i = 0; i < ACTION_COUNT; i++) {
        if (!completes(keybinds[i], key)) continue;
        if (best < 0 || HIWORD(keybinds[i]) > 0) best = i;
    }
    return best;
}

// Is it a mouse button that you hold for a combination?
bool isHeldPart(BYTE button) {
    for (int i = 0; i < ACTION_COUNT; i++) {
        for (DWORD keybind : {g_mouseBinds[i], g_keyCombos[i]}) {
            if (LOBYTE(HIWORD(keybind)) == button || HIBYTE(HIWORD(keybind)) == button) return true;
        }
    }
    return false;
}

constexpr int NO_ACTION = -1;
constexpr int NORMAL_CLICK = -2; // you didn't use it in a combination after all: click it again
constexpr ULONG_PTR OUR_CLICK = 0xC7001; // marks that click, so that the hook leaves it alone

int g_heldAction[256] = {}; // which action belongs to it, or one of the two above

// The buttons you're holding are part of a combination now, so letting go does nothing.
void useHeldButtons(DWORD keybind) {
    for (BYTE other : {LOBYTE(HIWORD(keybind)), HIBYTE(HIWORD(keybind))}) g_heldAction[other] = NO_ACTION;
}
bool g_leftSwallowed = false;
bool g_rightSwallowed = false;

// These are in the menu section. The first three return true if the mouse event was
// for the menu, so that other programs shouldn't get it.
bool menuWheel(int delta);
bool menuClick(bool middle);
bool menuRightClick();
bool switchButtonWanted();
void startLetters();
void stopLetters();

bool g_picking = false; // you are choosing a color: the next click is for that

LRESULT CALLBACK mouseHook(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION) {
        const auto* info = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
        if (info->dwExtraInfo == OUR_CLICK) return CallNextHookEx(nullptr, code, wParam, lParam);
        if (g_picking && (wParam == WM_LBUTTONDOWN || wParam == WM_RBUTTONDOWN)) {
            const bool left = wParam == WM_LBUTTONDOWN;
            (left ? g_leftSwallowed : g_rightSwallowed) = true;
            PostMessageW(g_window, WM_PICKED, left, 0);
            return 1;
        }
        if (wParam == WM_MOUSEWHEEL && menuWheel(static_cast<short>(HIWORD(info->mouseData)))) return 1;

        if (wParam == WM_LBUTTONDOWN && menuClick(false)) {
            g_leftSwallowed = true;
            return 1;
        }
        if (wParam == WM_LBUTTONUP && g_leftSwallowed) {
            g_leftSwallowed = false;
            PostMessageW(g_window, WM_RELEASED, 0, -1);
            return 1;
        }
        if (wParam == WM_RBUTTONDOWN && menuRightClick()) {
            g_rightSwallowed = true;
            return 1;
        }
        if (wParam == WM_RBUTTONUP && g_rightSwallowed) {
            g_rightSwallowed = false;
            PostMessageW(g_window, WM_RELEASED, 0, -1);
            return 1;
        }

        BYTE sideButton = HIWORD(info->mouseData) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2;
        BYTE button = 0;
        bool down = false;
        switch (wParam) {
        case WM_MBUTTONDOWN: button = VK_MBUTTON; down = true; break;
        case WM_MBUTTONUP:   button = VK_MBUTTON; break;
        case WM_XBUTTONDOWN: button = sideButton; down = true; break;
        case WM_XBUTTONUP:   button = sideButton; break;
        }

        if (button != 0 && down) {
            const int action = actionFor(g_mouseBinds, button);
            bool forMenu = button == VK_MBUTTON && menuClick(true);
            bool forSwitching = completes(g_holdBind, button, (HIBYTE(g_holdBind) & MODIFIERS) == 0) && switchButtonWanted();
            const bool part = isHeldPart(button);
            if (action >= 0 || forMenu || forSwitching || part) {
                g_swallowed[button] = true;
                g_heldAction[button] = forMenu ? NO_ACTION : action;
                if (part && action < 0 && !forMenu && !forSwitching) g_heldAction[button] = NORMAL_CLICK;
                if (action >= 0) useHeldButtons(g_mouseBinds[action]);
                if (forSwitching) startLetters();
                return 1; // other programs don't get this click
            }
        } else if (button != 0 && g_swallowed[button]) {
            // The action happens when you let go, because until then you could still
            // press a letter to switch to another window.
            g_swallowed[button] = false;
            PostMessageW(g_window, WM_RELEASED, button, g_heldAction[button]);
            return 1; // hide the matching "up" as well
        }
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

// ---------- the keybinds themselves ----------

// Sees every key before other programs do. Only used for combinations like Q + W,
// because RegisterHotKey doesn't know those.
LRESULT CALLBACK keyHook(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION) {
        const BYTE key = static_cast<BYTE>(reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam)->vkCode);
        if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
            if (g_swallowed[key]) return 1; // you're still holding it
            const int action = actionFor(g_keyCombos, key);
            if (action >= 0) {
                g_swallowed[key] = true;
                useHeldButtons(g_keyCombos[action]);
                PostMessageW(g_window, WM_HOTKEY, action, 0);
                return 1; // other programs don't get this key
            }
        } else if (g_swallowed[key]) {
            g_swallowed[key] = false;
            return 1;
        }
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

bool startMouseHook() {
    if (!g_mouseHook) {
        g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, mouseHook, GetModuleHandleW(nullptr), 0);
    }
    return g_mouseHook != nullptr;
}

void stopMouseHook() {
    if (g_mouseHook) UnhookWindowsHookEx(g_mouseHook);
    g_mouseHook = nullptr;
    g_leftSwallowed = g_rightSwallowed = false;
}

void unregisterAll() {
    for (int i = 0; i < ACTION_COUNT; i++) {
        UnregisterHotKey(g_window, i);
        g_mouseBinds[i] = g_keyCombos[i] = 0;
    }
    if (g_keyHook) UnhookWindowsHookEx(g_keyHook);
    g_keyHook = nullptr;
    for (int key = 0; key < 256; key++) {
        if (!isMouseButton(static_cast<BYTE>(key))) g_swallowed[key] = false;
    }
    g_holdKey = 0;
    g_holdBind = 0;
    KillTimer(g_window, HOLD_TIMER);
    stopLetters();
    stopMouseHook();
}

// The key box and RegisterHotKey use different numbers for Ctrl/Shift/Alt.
UINT hotkeyModifiers(DWORD keybind) {
    const BYTE flags = HIBYTE(keybind);
    UINT modifiers = MOD_NOREPEAT; // holding the key counts as one press
    if (flags & HOTKEYF_CONTROL) modifiers |= MOD_CONTROL;
    if (flags & HOTKEYF_SHIFT)   modifiers |= MOD_SHIFT;
    if (flags & HOTKEYF_ALT)     modifiers |= MOD_ALT;
    return modifiers;
}

bool hasHeldButton(DWORD keybind) {
    return isMouseButton(LOBYTE(HIWORD(keybind))) || isMouseButton(HIBYTE(HIWORD(keybind)));
}

// Returns the index of the first keybind that another program already uses,
// or -1 if everything worked.
int registerAll(const DWORD (&keybinds)[ACTION_COUNT]) {
    unregisterAll();
    for (int i = 0; i < ACTION_COUNT; i++) {
        if (keybinds[i] == 0) continue; // no keybind for this action

        if (i == HOLD_ACTION) {
            g_holdBind = keybinds[i];
            g_holdKey = LOBYTE(keybinds[i]);
            if (isMouseButton(g_holdKey)) continue; // the hook starts below, if it's needed
        }
        if (isMouseButton(LOBYTE(keybinds[i]))) {
            if (!startMouseHook()) {
                unregisterAll();
                return i;
            }
            g_mouseBinds[i] = keybinds[i];
            continue;
        }

        if (isCombination(keybinds[i])) {
            if (!g_keyHook) g_keyHook = SetWindowsHookExW(WH_KEYBOARD_LL, keyHook, GetModuleHandleW(nullptr), 0);
            if (!g_keyHook) {
                unregisterAll();
                return i;
            }
            g_keyCombos[i] = keybinds[i];
            if (hasHeldButton(keybinds[i])) startMouseHook(); // to know that you're holding it
            continue;
        }
        if (!RegisterHotKey(g_window, i, hotkeyModifiers(keybinds[i]), LOBYTE(keybinds[i]))) {
            unregisterAll();
            return i;
        }
    }
    if (switchButtonWanted()) startMouseHook();
    return -1;
}

int registerCurrent() {
    DWORD keybinds[ACTION_COUNT];
    for (int i = 0; i < ACTION_COUNT; i++) {
        keybinds[i] = isTurnedOn(i, g_settings) ? g_actions[i].keybind : 0;
    }
    return registerAll(keybinds);
}

// A global keybind is taken away from every other program. So with a bare "P", or
// Shift+P, you can't type that letter anymore. You may do that, but not by accident.
bool blocksTyping(DWORD keybind) {
    if (isCombination(keybind)) return false; // on its own, the key still works
    if (HIBYTE(keybind) & (HOTKEYF_CONTROL | HOTKEYF_ALT)) return false;
    BYTE key = LOBYTE(keybind);
    bool letterOrDigit = (key >= '0' && key <= '9') || (key >= 'A' && key <= 'Z');
    bool numpad        = key >= VK_NUMPAD0 && key <= VK_DIVIDE;
    bool punctuation   = (key >= VK_OEM_1 && key <= VK_OEM_3) ||
                         (key >= VK_OEM_4 && key <= VK_OEM_102);
    // The arrows, Home, End and Page Up/Down. The numpad has these too, without Num Lock.
    bool moving        = key >= VK_PRIOR && key <= VK_DOWN;
    bool editing       = key == VK_SPACE || key == VK_RETURN || key == VK_TAB || key == VK_ESCAPE ||
                         key == VK_BACK || key == VK_DELETE || key == VK_INSERT;
    return letterOrDigit || numpad || punctuation || moving || editing || key == VK_MBUTTON;
}

bool modifierHeld() { return heldModifiers() != 0; }

bool isFolder(const std::wstring& path) {
    DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}

// ---------- controlling Spotify ----------

// A real media key goes to whichever player Windows picks, which can be YouTube.
// So we look up Spotify's own window and send the command only there.

// The full path of the exe of a program, or an empty text if Windows won't say.
std::wstring programPath(DWORD processId) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (!process) return L"";
    wchar_t path[1024] = L"";
    DWORD size = ARRAYSIZE(path);
    bool ok = QueryFullProcessImageNameW(process, 0, path, &size) != 0;
    CloseHandle(process);
    return ok ? path : L"";
}

std::wstring fileName(const std::wstring& path) { // the part after the last backslash
    size_t slash = path.rfind(L'\\');
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

bool belongsToSpotify(HWND window) {
    DWORD processId = 0;
    GetWindowThreadProcessId(window, &processId);
    return lstrcmpiW(fileName(programPath(processId)).c_str(), L"Spotify.exe") == 0;
}

struct SpotifyWindows { HWND visible; HWND hidden; };

// Windows calls this once for every open window.
BOOL CALLBACK checkWindow(HWND window, LPARAM lParam) {
    auto* found = reinterpret_cast<SpotifyWindows*>(lParam);

    // Spotify also has invisible helper windows. The main one is a Chromium
    // window (Spotify is built on Chrome's engine) that has a title.
    wchar_t type[64] = L"";
    GetClassNameW(window, type, ARRAYSIZE(type));
    type[16] = L'\0'; // compare only the first 16 letters
    if (lstrcmpW(type, L"Chrome_WidgetWin") != 0) return TRUE;
    if (GetWindowTextLengthW(window) == 0 || !belongsToSpotify(window)) return TRUE;

    if (IsWindowVisible(window)) {
        found->visible = window;
        return FALSE; // found it, stop searching
    }
    if (!found->hidden) found->hidden = window; // e.g. closed to the tray
    return TRUE;
}

HWND findSpotify() {
    SpotifyWindows found = {};
    EnumWindows(checkWindow, reinterpret_cast<LPARAM>(&found));
    return found.visible ? found.visible : found.hidden;
}

ULONGLONG g_changedAt = 0; // when we last started or paused the music
bool g_changedTo = false;  // and what we changed it to

// While music plays, Spotify's title is "Artist - Song". Otherwise it is just
// "Spotify Premium" or "Spotify Free".
bool hasSong(const wchar_t* title) {
    for (const wchar_t* c = title; *c; c++) {
        if (c[0] == L' ' && c[1] == L'-' && c[2] == L' ') return true;
    }
    return false;
}

bool isPlaying(HWND spotify) {
    // The title needs a moment to change, so trust our own last action first.
    if (g_changedAt != 0 && GetTickCount64() - g_changedAt < 1500) return g_changedTo;

    wchar_t title[512] = L"";
    GetWindowTextW(spotify, title, ARRAYSIZE(title));
    return hasSong(title);
}

void sendToSpotify(HWND spotify, WORD command) {
    PostMessageW(spotify, WM_APPCOMMAND, 0, MAKELPARAM(0, command));
}

void setPlaying(HWND spotify, bool play) {
    if (isPlaying(spotify) == play) return;
    sendToSpotify(spotify, APPCOMMAND_MEDIA_PLAY_PAUSE);
    g_changedAt = GetTickCount64();
    g_changedTo = play;
}

// ---------- reading the current song ----------

// Windows knows which song every player plays: you see it in the volume popup.
// That is a "WinRT" interface. g++ has no headers for it, so we call it by hand:
// an object starts with a pointer to a table of functions, and "slot" is the
// position in that table. Slots 0-5 are the same for every WinRT object.

struct Song {
    wchar_t title[200] = L"";
    wchar_t artist[200] = L"";
    bool playing = false;
    LONGLONG position = 0; // in units of 100 nanoseconds
    LONGLONG length = 0;   // 0 = unknown
};

const GUID IID_MANAGER_STATICS = {0x2050c4ee, 0x11a0, 0x57de, {0xae, 0xd7, 0xc9, 0x7c, 0x70, 0x33, 0x82, 0x45}};
const GUID IID_ASYNC_INFO      = {0x00000036, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

template <typename... Args>
bool callSlot(IUnknown* object, int slot, Args... args) {
    using Function = HRESULT(STDMETHODCALLTYPE*)(IUnknown*, Args...);
    void** table = *reinterpret_cast<void***>(object);
    return SUCCEEDED(reinterpret_cast<Function>(table[slot])(object, args...));
}

// Owns an object and releases it automatically at the end of the scope.
struct Object {
    IUnknown* pointer = nullptr;
    Object() = default;
    Object(const Object&) = delete;
    Object& operator=(const Object&) = delete;
    ~Object() { if (pointer) pointer->Release(); }
};

using HStr = void*; // WinRT's own string type
HRESULT (WINAPI* roInitialize)(int);
HRESULT (WINAPI* roGetFactory)(HStr, const GUID&, void**);
HRESULT (WINAPI* createString)(const wchar_t*, UINT32, HStr*);
HRESULT (WINAPI* deleteString)(HStr);
const wchar_t* (WINAPI* stringText)(HStr, UINT32*);

template <typename Function>
bool loadFunction(HMODULE library, const char* name, Function& function) {
    function = reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(library, name)));
    return function != nullptr;
}

bool loadWinRT() {
    HMODULE library = LoadLibraryW(L"combase.dll");
    return library &&
           loadFunction(library, "RoInitialize", roInitialize) &&
           loadFunction(library, "RoGetActivationFactory", roGetFactory) &&
           loadFunction(library, "WindowsCreateString", createString) &&
           loadFunction(library, "WindowsDeleteString", deleteString) &&
           loadFunction(library, "WindowsGetStringRawBuffer", stringText) &&
           SUCCEEDED(roInitialize(1)); // 1 = multithreaded
}

bool readText(IUnknown* object, int slot, wchar_t (&text)[200]) {
    HStr value = nullptr;
    if (!callSlot(object, slot, &value)) return false;
    lstrcpynW(text, stringText(value, nullptr), 200);
    deleteString(value);
    return true;
}

// Waits (at most a second) until an operation is done and gets its result.
bool waitForResult(IUnknown* operation, IUnknown** result) {
    Object info;
    if (FAILED(operation->QueryInterface(IID_ASYNC_INFO, reinterpret_cast<void**>(&info.pointer)))) return false;
    for (int i = 0; i < 100; i++) {
        int status = 0;
        if (!callSlot(info.pointer, 7, &status)) return false;
        if (status == 1) return callSlot(operation, 8, result) && *result; // completed
        if (status != 0) return false; // cancelled or failed
        Sleep(10);
    }
    return false;
}

bool getManager(IUnknown** manager) {
    const wchar_t name[] = L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager";
    HStr className = nullptr;
    if (FAILED(createString(name, ARRAYSIZE(name) - 1, &className))) return false;
    Object factory, operation;
    HRESULT result = roGetFactory(className, IID_MANAGER_STATICS, reinterpret_cast<void**>(&factory.pointer));
    deleteString(className);
    return SUCCEEDED(result) &&
           callSlot(factory.pointer, 6, &operation.pointer) && // RequestAsync
           operation.pointer && waitForResult(operation.pointer, manager);
}

bool containsSpotify(const wchar_t* text) {
    for (; *text; text++) {
        wchar_t part[8] = L"";
        lstrcpynW(part, text, 8); // the next 7 letters
        if (lstrcmpiW(part, L"spotify") == 0) return true;
    }
    return false;
}

LONGLONG utcNow() { // same units and starting point as WinRT's times
    FILETIME time;
    GetSystemTimeAsFileTime(&time);
    return (static_cast<LONGLONG>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

bool readSong(IUnknown* manager, Song& song) {
    Object sessions;
    if (!callSlot(manager, 7, &sessions.pointer) || !sessions.pointer) return false; // GetSessions
    UINT32 count = 0;
    callSlot(sessions.pointer, 7, &count);

    for (UINT32 i = 0; i < count; i++) {
        Object session;
        if (!callSlot(sessions.pointer, 6, i, &session.pointer) || !session.pointer) continue;
        wchar_t app[200] = L"";
        if (!readText(session.pointer, 6, app) || !containsSpotify(app)) continue;

        Object operation, properties;
        if (!callSlot(session.pointer, 7, &operation.pointer) || !operation.pointer ||
            !waitForResult(operation.pointer, &properties.pointer)) return false;
        readText(properties.pointer, 6, song.title);
        readText(properties.pointer, 9, song.artist);

        Object playback;
        int status = 0;
        if (callSlot(session.pointer, 9, &playback.pointer) && playback.pointer) {
            callSlot(playback.pointer, 7, &status);
        }
        song.playing = status == 4;

        Object timeline;
        if (callSlot(session.pointer, 8, &timeline.pointer) && timeline.pointer) {
            LONGLONG updated = 0;
            callSlot(timeline.pointer, 7, &song.length);
            callSlot(timeline.pointer, 10, &song.position);
            callSlot(timeline.pointer, 11, &updated);
            // Spotify reports the position only now and then, so add the time since.
            LONGLONG passed = utcNow() - updated;
            if (song.playing && passed > 0 && passed < song.length) song.position += passed;
            if (song.position > song.length) song.position = song.length;
            if (song.position < 0) song.position = 0;
        }
        return song.title[0] != 0;
    }
    return false;
}

// Plan B if Windows tells us nothing: the title of Spotify's window.
bool readWindowTitle(Song& song) {
    wchar_t text[400] = L"";
    HWND spotify = findSpotify();
    if (spotify) GetWindowTextW(spotify, text, ARRAYSIZE(text));
    for (wchar_t* c = text; *c; c++) {
        if (c[0] == L' ' && c[1] == L'-' && c[2] == L' ') {
            *c = L'\0';
            lstrcpynW(song.artist, text, 200);
            lstrcpynW(song.title, c + 3, 200);
            song.playing = true;
            return true;
        }
    }
    return false;
}

HANDLE g_wantSong = nullptr; // "on" while the overlay is showing

// Runs on its own thread, because reading can take a moment, and the main
// thread must stay fast: every mouse movement passes through our mouse hook.
DWORD WINAPI readerThread(void*) {
    bool ready = loadWinRT();
    IUnknown* manager = nullptr; // kept until the program closes
    while (true) {
        WaitForSingleObject(g_wantSong, INFINITE); // sleeps until the overlay is needed
        if (ready && !manager) getManager(&manager);

        Song* song = new Song;
        if ((manager && readSong(manager, *song)) || readWindowTitle(*song)) {
            // The main thread gets the song and deletes it.
            if (!PostMessageW(g_window, WM_SONG, 0, reinterpret_cast<LPARAM>(song))) delete song;
        } else {
            delete song;
        }
        Sleep(250);
    }
}

// ---------- which screen to use ----------

RECT monitorArea(HMONITOR monitor) {
    MONITORINFO info = {};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(monitor, &info);
    return info.rcMonitor;
}

// Windows keeps some windows "visible" that you can't see, for example those on
// another virtual desktop. It calls them cloaked.
bool isCloaked(HWND window) {
    static HRESULT (WINAPI* getAttribute)(HWND, DWORD, void*, DWORD) = nullptr;
    static bool ready = loadFunction(LoadLibraryW(L"dwmapi.dll"), "DwmGetWindowAttribute", getAttribute);
    DWORD cloaked = 0;
    return ready && SUCCEEDED(getAttribute(window, 14, &cloaked, sizeof(cloaked))) && cloaked != 0;
}

struct FullscreenSearch {
    RECT area;
    bool found;
};

// Windows calls this for every window, from front to back.
BOOL CALLBACK checkFullscreen(HWND window, LPARAM lParam) {
    auto* search = reinterpret_cast<FullscreenSearch*>(lParam);
    if (!IsWindowVisible(window) || IsIconic(window)) return TRUE; // hidden or minimized

    // Skip overlays (ours, but also those of Nvidia and Discord).
    LONG_PTR extra = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if (extra & (WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) return TRUE;

    RECT r = {};
    GetWindowRect(window, &r);
    const RECT& area = search->area;
    bool coversAll = r.left <= area.left && r.top <= area.top &&
                     r.right >= area.right && r.bottom >= area.bottom;
    if (!coversAll || isCloaked(window)) return TRUE;

    wchar_t type[64] = L"";
    GetClassNameW(window, type, ARRAYSIZE(type));
    if (lstrcmpW(type, L"Progman") == 0 || lstrcmpW(type, L"WorkerW") == 0) return TRUE; // the desktop

    // A maximized window can be just as big, but it still has a title bar.
    search->found = (GetWindowLongPtrW(window, GWL_STYLE) & WS_CAPTION) != WS_CAPTION;
    return FALSE; // this one hides everything behind it, so stop
}

bool hasFullscreen(HMONITOR monitor) {
    FullscreenSearch search = {monitorArea(monitor), false};
    EnumWindows(checkFullscreen, reinterpret_cast<LPARAM>(&search));
    return search.found;
}

BOOL CALLBACK checkMonitor(HMONITOR monitor, HDC, RECT*, LPARAM lParam) {
    if (hasFullscreen(monitor)) return TRUE; // try the next one
    *reinterpret_cast<HMONITOR*>(lParam) = monitor;
    return FALSE;
}

// The screen you are using, or another one if something is fullscreen there. With
// one screen, or if all of them are fullscreen, it stays on the one you are using.
RECT freeScreen(HMONITOR wanted) {
    HMONITOR chosen = wanted;
    if (hasFullscreen(wanted)) {
        EnumDisplayMonitors(nullptr, nullptr, checkMonitor, reinterpret_cast<LPARAM>(&chosen));
    }
    return monitorArea(chosen);
}

// ---------- the overlay ----------

constexpr int OVERLAY_WIDTH = 360;
constexpr int OVERLAY_HEIGHT = 100;
constexpr int OVERLAY_MARGIN = 20;  // distance from the corner of the screen
constexpr UINT OVERLAY_TIME = 5000; // how long it stays, in milliseconds

Song g_song;
bool g_overlayActive = false;
RECT g_overlayScreen = {};
wchar_t g_titleBefore[512] = L""; // Spotify's window title before a skip
ULONGLONG g_skipUntil = 0;        // how long we wait for the new song
bool g_waitForPlaying = false;    // you chose a playlist, so it has to start first
std::wstring g_waitForTitle;      // you chose this song, so skip the ones before it
bool isSong(const std::wstring& window, const std::wstring& title);

// The overlay is the Spotify part of the menu, so these are in the menu section.
void newSong(const Song& song);
void showSpotify();
void hideSpotify();

void formatTime(LONGLONG time, wchar_t (&text)[32]) {
    int seconds = static_cast<int>(time / 10000000);
    wsprintfW(text, L"%d:%02d", seconds / 60, seconds % 60);
}

void drawText(HDC dc, HFONT font, COLORREF color, const wchar_t* text, RECT area, UINT align) {
    SelectObject(dc, font);
    SetTextColor(dc, color);
    DrawTextW(dc, text, -1, &area, align | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
}

// The text and the background can each be see-through. To know which pixels are the
// background, a part of the menu is also drawn with a black and a white one: see drawBlock.
constexpr COLORREF BACKGROUND = RGB(24, 24, 24);
constexpr COLORREF TEXT_BOX = RGB(45, 45, 45);
int g_matte = 0; // 0 = the normal background, 1 = black, 2 = white

void fill(HDC dc, RECT area, COLORREF color) {
    if (g_matte != 0 && (color == BACKGROUND || color == TEXT_BOX)) color = g_matte == 1 ? RGB(0, 0, 0) : RGB(255, 255, 255);
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc, &area, brush);
    DeleteObject(brush);
}

constexpr int COVER_SIZE = 72;
HBITMAP currentCover(); // in the menu section; nullptr if there is none (yet)

std::wstring g_fromPlaylist; // the name of the playlist you're in, or empty
int g_liked = -1;            // do you like this song? 1 = yes, 0 = no, -1 = we don't know

bool heartVisible();
bool heartSelected();
void drawHeart(HDC dc, const RECT& area, bool filled, COLORREF color);
void fillRound(HDC dc, const RECT& area, int radius, COLORREF color);

void drawSong(HDC dc) {
    static HFONT big = CreateFontW(-18, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                   ANTIALIASED_QUALITY, 0, L"Segoe UI");
    static HFONT small_ = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                      ANTIALIASED_QUALITY, 0, L"Segoe UI");
    static HFONT tiny = CreateFontW(-12, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                    ANTIALIASED_QUALITY, 0, L"Segoe UI");
    const COLORREF white = RGB(255, 255, 255), grey = RGB(180, 180, 180), accent = look().accentColor;
    const HBITMAP cover = currentCover();
    const int left = cover ? 14 + COVER_SIZE + 12 : 16, right = OVERLAY_WIDTH - 16;
    // The playlist needs a line, so then the rest moves a little.
    const bool from = !g_fromPlaylist.empty();
    const int top = from ? 6 : 10, artist = from ? 29 : 35, bar = from ? 68 : 62, times = bar + 10;

    fill(dc, {0, 0, OVERLAY_WIDTH, OVERLAY_HEIGHT}, BACKGROUND);
    SetBkMode(dc, TRANSPARENT);
    if (cover) {
        HDC picture = CreateCompatibleDC(dc);
        HGDIOBJ old = SelectObject(picture, cover);
        BitBlt(dc, 14, 14, COVER_SIZE, COVER_SIZE, picture, 0, 0, SRCCOPY);
        SelectObject(picture, old);
        DeleteDC(picture);
    }
    const bool heart = heartVisible();
    drawText(dc, big, white, g_song.title, {left, top, heart ? right - 28 : right, top + 24}, DT_LEFT);
    if (heart) {
        const RECT area = {right - 18, top + 4, right, top + 20};
        if (heartSelected()) fillRound(dc, {area.left - 6, area.top - 5, area.right + 6, area.bottom + 6}, 6, RGB(60, 60, 60));
        drawHeart(dc, area, g_liked == 1, g_liked == 1 ? accent : RGB(170, 170, 170));
    }
    drawText(dc, small_, grey, g_song.artist, {left, artist, right, artist + 19}, DT_LEFT);
    if (from) drawText(dc, tiny, RGB(150, 150, 150), (L"From: " + g_fromPlaylist).c_str(), {left, 48, right, 65}, DT_LEFT);
    if (!g_song.playing) drawText(dc, small_, grey, L"Paused", {left, times, right, times + 20}, DT_CENTER);
    if (g_song.length <= 0) return; // no times known

    int filled = static_cast<int>((right - left) * g_song.position / g_song.length);
    fill(dc, {left, bar, right, bar + 4}, RGB(70, 70, 70));
    fill(dc, {left, bar, left + filled, bar + 4}, accent);

    wchar_t time[32];
    formatTime(g_song.position, time);
    drawText(dc, small_, grey, time, {left, times, right, times + 20}, DT_LEFT);
    formatTime(g_song.length, time);
    drawText(dc, small_, grey, time, {left, times, right, times + 20}, DT_RIGHT);
}

// Draws on a hidden picture first and copies it in one go: no flicker.
void paintWindow(HWND window, int width, int height, void (*draw)(HDC)) {
    PAINTSTRUCT paint;
    HDC screen = BeginPaint(window, &paint);
    HDC memory = CreateCompatibleDC(screen);
    HBITMAP picture = CreateCompatibleBitmap(screen, width, height);
    HGDIOBJ oldPicture = SelectObject(memory, picture);
    HGDIOBJ oldFont = GetCurrentObject(memory, OBJ_FONT);
    draw(memory);
    BitBlt(screen, 0, 0, width, height, memory, 0, 0, SRCCOPY);
    SelectObject(memory, oldFont);
    SelectObject(memory, oldPicture);
    DeleteObject(picture);
    DeleteDC(memory);
    EndPaint(window, &paint);
}

// A window on top of everything. You can only click and type in a "usable" one.
BYTE opacityByte(int percent) { return static_cast<BYTE>((255 * percent + 50) / 100); }

// The parts of the menu; these are in the menu section.
RECT blockArea(int block);
void showBlock(int block);
void hideBlock(int block);
void refresh(int block);
LRESULT blockMessage(int block, HWND window, UINT message, WPARAM wParam, LPARAM lParam);

HWND createTopWindow(HINSTANCE instance, const wchar_t* name, WNDPROC procedure, int width, int height,
                     bool usable = false) {
    WNDCLASSW windowClass = {};
    windowClass.lpfnWndProc = procedure;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    windowClass.lpszClassName = name;
    RegisterClassW(&windowClass);

    // TOPMOST: above other windows. NOACTIVATE: never takes the focus from your
    // game. LAYERED + TRANSPARENT: see-through, and clicks go through it.
    // TOOLWINDOW: not in the taskbar or Alt+Tab.
    HWND window = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW | (usable ? 0 : WS_EX_NOACTIVATE | WS_EX_TRANSPARENT),
        name, L"", WS_POPUP | WS_CLIPCHILDREN, 0, 0, width, height, nullptr, nullptr, instance, nullptr);
    return window;
}

void startReader() {
    g_wantSong = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_wantSong) return;
    HANDLE thread = CreateThread(nullptr, 0, readerThread, nullptr, 0, nullptr);
    if (thread) CloseHandle(thread); // the thread itself keeps running
}

// Asks for the overlay. It appears as soon as the reader thread has the song.
// "wait" is how many milliseconds a new song may take, or 0 if it stays the same.
void showOverlay(HWND spotify, UINT wait) {
    if (!g_settings.overlay || !g_wantSong || g_mixerOpen) return;
    g_waitForPlaying = false;
    g_waitForTitle.clear();
    g_skipUntil = 0;
    if (wait > 0) {
        g_titleBefore[0] = 0;
        if (spotify) GetWindowTextW(spotify, g_titleBefore, ARRAYSIZE(g_titleBefore));
        g_skipUntil = GetTickCount64() + wait;
    }
    g_overlayScreen = freeScreen(MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY));
    g_overlayActive = true;
    SetTimer(g_window, OVERLAY_TIMER, wait + OVERLAY_TIME, nullptr); // restarts if it was running
    SetTimer(g_window, HOVER_TIMER, 30, nullptr);
    SetEvent(g_wantSong);
}

// After choosing a playlist or a song: shows the overlay once it plays.
void showChosen(const RECT& screen, const std::wstring& title) {
    HWND spotify = findSpotify();
    showOverlay(spotify, spotify ? 4000 : 20000); // opening Spotify takes longer
    if (!g_overlayActive) return;
    g_overlayScreen = screen;
    g_waitForPlaying = true;
    g_waitForTitle = title;
}

void hideOverlay() {
    KillTimer(g_window, OVERLAY_TIMER);
    KillTimer(g_window, HOVER_TIMER);
    g_overlayActive = false;
    if (g_mixerOpen) return; // the menu is using it
    if (g_wantSong) ResetEvent(g_wantSong);
    hideSpotify();
}

void songArrived(const Song& song) {
    if (g_mixerOpen) {
        newSong(song);
        return;
    }
    if (!g_overlayActive) return;

    // Just after a skip Spotify still reports the old song: wait for the new one.
    if (GetTickCount64() < g_skipUntil) {
        wchar_t title[512] = L"";
        HWND spotify = findSpotify();
        if (spotify) GetWindowTextW(spotify, title, ARRAYSIZE(title));
        if (lstrcmpW(title, g_titleBefore) == 0 || (g_waitForPlaying && !hasSong(title)) ||
            (!g_waitForTitle.empty() && !isSong(title, g_waitForTitle))) return;
    }
    if (g_skipUntil != 0) { // here it is, so from now on it stays the normal time
        g_skipUntil = 0;
        SetTimer(g_window, OVERLAY_TIMER, OVERLAY_TIME, nullptr);
    }
    newSong(song);
    // Doing this on every update also puts it back on top if a game moved above it.
    showSpotify();
}

// ---------- volume mixer: talking to Windows ----------

// Windows gives every program its own volume (you see them in the volume mixer).
// We reach them with "COM" objects. That can take a few milliseconds, so it runs
// on its own thread and the mouse stays smooth.

const GUID ID_DEVICE_ENUMERATOR       = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
const GUID IID_DEVICE_ENUMERATOR      = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
const GUID IID_AUDIO_SESSION_MANAGER2 = {0x77AA99A0, 0x1BD6, 0x484F, {0x8B, 0xC7, 0x2C, 0x65, 0x4C, 0x9A, 0x9B, 0x6F}};
const GUID IID_AUDIO_SESSION_CONTROL2 = {0xBFB7FF88, 0x7239, 0x4FC9, {0x8F, 0xA2, 0x07, 0xC9, 0x50, 0xBE, 0x9C, 0x6D}};
const GUID IID_SIMPLE_AUDIO_VOLUME    = {0x87CE5498, 0x68D6, 0x44E5, {0x92, 0x15, 0x6D, 0xA4, 0x7E, 0xF8, 0x83, 0xD8}};
const GUID IID_AUDIO_METER            = {0xC02216F6, 0x8C67, 0x4B5B, {0x9D, 0x00, 0xD0, 0x08, 0xE7, 0x3E, 0x00, 0x64}};

// Tells how loud something is. g++ doesn't have the full definition of Windows'
// IAudioMeterInformation, so this is the part of it that we use.
struct AudioMeter : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetPeakValue(float* peak) = 0;
};

// Owns a COM object of type T and releases it automatically.
template <typename T>
struct Com {
    T* pointer = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() { if (pointer) pointer->Release(); }
    T* operator->() const { return pointer; }
    void** any() { return reinterpret_cast<void**>(&pointer); }
};

const wchar_t* const SYSTEM_SOUNDS = L"System sounds";

struct MixerApp {
    std::wstring key;    // the path of its exe
    std::wstring name;
    HICON icon = nullptr;
    float volume = 1;    // 0 to 1
    bool muted = false;  // keeps its volume for later
    bool audible = false;
    ULONGLONG heardAt = 0; // when it last made sound while the menu was open
};

struct VolumeChange {
    std::wstring key;
    float volume;
    bool muted;
};

struct MixerSnapshot {
    int changesDone = 0; // how many of your changes these volumes include
    std::vector<MixerApp> apps;
};

HANDLE g_mixerWork = nullptr;           // "on" when the thread has something to do
SRWLOCK g_mixerLock = SRWLOCK_INIT;     // protects the two below
std::vector<VolumeChange> g_volumeChanges;
int g_changesMade = 0;

// From version.dll, for reading the name that is stored in an exe.
DWORD (WINAPI* versionSize)(const wchar_t*, DWORD*);
BOOL (WINAPI* versionRead)(const wchar_t*, DWORD, DWORD, void*);
BOOL (WINAPI* versionFind)(const void*, const wchar_t*, void**, UINT*);

bool loadVersionFunctions() {
    HMODULE library = LoadLibraryW(L"version.dll");
    return library &&
           loadFunction(library, "GetFileVersionInfoSizeW", versionSize) &&
           loadFunction(library, "GetFileVersionInfoW", versionRead) &&
           loadFunction(library, "VerQueryValueW", versionFind);
}

// "Google Chrome" instead of "chrome.exe", if the exe tells us.
std::wstring programName(const std::wstring& path) {
    DWORD unused = 0;
    static bool ready = loadVersionFunctions();
    DWORD size = ready ? versionSize(path.c_str(), &unused) : 0;
    std::vector<BYTE> data(size);
    if (size > 0 && versionRead(path.c_str(), 0, size, data.data())) {
        void* found = nullptr;
        UINT length = 0;
        if (versionFind(data.data(), L"\\VarFileInfo\\Translation", &found, &length) && length >= 4) {
            const WORD* language = static_cast<const WORD*>(found);
            wchar_t query[64];
            wsprintfW(query, L"\\StringFileInfo\\%04x%04x\\FileDescription", language[0], language[1]);
            if (versionFind(data.data(), query, &found, &length) && length > 1) {
                return static_cast<const wchar_t*>(found);
            }
        }
    }
    std::wstring name = fileName(path);
    size_t dot = name.rfind(L'.');
    return dot == std::wstring::npos ? name : name.substr(0, dot);
}

// Finds out what one sound session belongs to.
MixerApp identify(IAudioSessionControl2* control) {
    MixerApp app;
    DWORD processId = 0;
    control->GetProcessId(&processId);
    if (control->IsSystemSoundsSession() == S_OK || processId == 0) {
        app.key = app.name = SYSTEM_SOUNDS;
        return app;
    }
    app.key = programPath(processId);
    if (app.key.empty()) {
        app.key = app.name = L"Program " + std::to_wstring(processId);
        return app;
    }

    // Reading the name and icon from the exe is slow, so do it once per program.
    static std::map<std::wstring, MixerApp> known;
    auto found = known.find(app.key);
    if (found != known.end()) return found->second;
    app.name = programName(app.key);
    ExtractIconExW(app.key.c_str(), 0, &app.icon, nullptr, 1);
    known[app.key] = app;
    return app;
}

void readSession(IAudioSessionControl* session, const std::vector<VolumeChange>& changes,
                 std::vector<MixerApp>& apps) {
    Com<IAudioSessionControl2> control;
    Com<ISimpleAudioVolume> volume;
    Com<AudioMeter> meter;
    if (FAILED(session->QueryInterface(IID_AUDIO_SESSION_CONTROL2, control.any())) ||
        FAILED(session->QueryInterface(IID_SIMPLE_AUDIO_VOLUME, volume.any())) ||
        FAILED(session->QueryInterface(IID_AUDIO_METER, meter.any()))) return;

    AudioSessionState state = AudioSessionStateInactive;
    session->GetState(&state);
    if (state == AudioSessionStateExpired) return; // that program has stopped

    MixerApp app = identify(control.pointer);
    for (const VolumeChange& change : changes) {
        if (change.key != app.key) continue;
        volume->SetMasterVolume(change.volume, nullptr);
        volume->SetMute(change.muted, nullptr);
    }

    BOOL muted = FALSE;
    float peak = 0; // how loud it is at this very moment
    volume->GetMasterVolume(&app.volume);
    volume->GetMute(&muted);
    meter->GetPeakValue(&peak);
    app.muted = muted != FALSE;
    // An app that is muted or at 0% is silent, but must stay in the list: otherwise you could never
    // turn it up again.
    bool active = state == AudioSessionStateActive;
    app.audible = active && (peak > 0.0005f || app.muted || app.volume < 0.005f);

    // One program can have several sessions. Show it once.
    for (MixerApp& other : apps) {
        if (other.key != app.key) continue;
        if (app.audible && !other.audible) {
            other.volume = app.volume;
            other.muted = app.muted;
        }
        other.audible = other.audible || app.audible;
        return;
    }
    apps.push_back(app);
}

// Goes through all sound of all speakers and headsets. Sets the volumes you
// changed and collects the current ones.
void readMixer(const std::vector<VolumeChange>& changes, std::vector<MixerApp>& apps) {
    Com<IMMDeviceEnumerator> enumerator;
    Com<IMMDeviceCollection> devices;
    if (FAILED(CoCreateInstance(ID_DEVICE_ENUMERATOR, nullptr, CLSCTX_ALL,
                                IID_DEVICE_ENUMERATOR, enumerator.any())) ||
        FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices.pointer))) return;

    UINT deviceCount = 0;
    devices->GetCount(&deviceCount);
    for (UINT d = 0; d < deviceCount; d++) {
        Com<IMMDevice> device;
        Com<IAudioSessionManager2> manager;
        Com<IAudioSessionEnumerator> sessions;
        if (FAILED(devices->Item(d, &device.pointer)) ||
            FAILED(device->Activate(IID_AUDIO_SESSION_MANAGER2, CLSCTX_ALL, nullptr, manager.any())) ||
            FAILED(manager->GetSessionEnumerator(&sessions.pointer))) continue;

        int sessionCount = 0;
        sessions->GetCount(&sessionCount);
        for (int i = 0; i < sessionCount; i++) {
            Com<IAudioSessionControl> session;
            if (SUCCEEDED(sessions->GetSession(i, &session.pointer))) {
                readSession(session.pointer, changes, apps);
            }
        }
    }
}

// One round of work: apply your changes and, if the mixer is open, report back.
void mixerRound() {
    std::vector<VolumeChange> changes;
    auto* snapshot = new MixerSnapshot;
    AcquireSRWLockExclusive(&g_mixerLock);
    changes.swap(g_volumeChanges);
    snapshot->changesDone = g_changesMade;
    ReleaseSRWLockExclusive(&g_mixerLock);

    readMixer(changes, snapshot->apps);
    if (!PostMessageW(g_window, WM_MIXER, 0, reinterpret_cast<LPARAM>(snapshot))) delete snapshot;
}

DWORD WINAPI mixerThread(void*) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    while (true) {
        WaitForSingleObject(g_mixerWork, INFINITE); // sleeps while the mixer is closed
        // Switch it off before looking, so that a change made meanwhile isn't missed.
        ResetEvent(g_mixerWork);
        bool open = g_mixerOpen;
        mixerRound();
        if (open) {
            SetEvent(g_mixerWork); // go again; the round after closing is the last
            Sleep(50);
        }
    }
}

// ---------- volume mixer: the window ----------

constexpr int MIXER_WIDTH = 440;
constexpr int MIXER_ROW = 44;       // height of one app
constexpr int MIXER_PADDING = 8;
constexpr int MIXER_MAX_ROWS = 12;   // for apps that are silent; the others always fit
constexpr ULONGLONG SILENT_AFTER = 2000; // a short pause in the sound doesn't count
constexpr ULONGLONG MIXER_IDLE = 2000; // closes after this many milliseconds without use
constexpr float MIXER_STEP = 0.05f; // 5% for each step of the scroll wheel

HWND g_mixer = nullptr;
std::vector<MixerApp> g_mixerRows;
RECT g_mixerMonitor = {};
bool g_mixerShown = false;
int g_panel = -1;               // the part of the menu you selected a row in, or -1
int g_row = -1;                 // and which row
bool g_ctrlSelected = false;    // you selected the row with Ctrl, not with the mouse
bool g_ctrlWasDown = false;
int g_wheelRest = 0;            // some mice scroll in smaller steps
bool g_mouseHidden = false;     // a game has hidden the mouse: use Ctrl there
ULONGLONG g_mixerOpenedAt = 0;
ULONGLONG g_mixerUsedAt = 0;    // when you last did something with it

bool isSilent(const MixerApp& app) {
    return app.heardAt == 0 || GetTickCount64() - app.heardAt >= SILENT_AFTER;
}

int mixerHeight() {
    int rows = g_mixerRows.empty() ? 1 : static_cast<int>(g_mixerRows.size());
    return 2 * MIXER_PADDING + rows * MIXER_ROW;
}

void drawMixer(HDC dc) {
    static HFONT font = CreateFontW(-16, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                    ANTIALIASED_QUALITY, 0, L"Segoe UI");
    const COLORREF white = RGB(255, 255, 255), accent = look().accentColor, yellow = RGB(240, 190, 40);
    fill(dc, {0, 0, MIXER_WIDTH, mixerHeight()}, BACKGROUND);
    SetBkMode(dc, TRANSPARENT);
    if (g_mixerRows.empty()) {
        drawText(dc, font, white, L"No app has made sound yet", {0, 0, MIXER_WIDTH, mixerHeight()},
                 DT_CENTER | DT_VCENTER);
        return;
    }

    int y = MIXER_PADDING;
    for (int i = 0; i < static_cast<int>(g_mixerRows.size()); i++, y += MIXER_ROW) {
        const MixerApp& app = g_mixerRows[i];
        const int middle = y + MIXER_ROW / 2;
        if (g_panel == PANEL_VOLUME && i == g_row) fill(dc, {6, y + 2, MIXER_WIDTH - 6, y + MIXER_ROW - 2}, RGB(60, 60, 60));

        HICON icon = app.icon ? app.icon : LoadIconW(nullptr, reinterpret_cast<LPCWSTR>(IDI_APPLICATION));
        DrawIconEx(dc, 16, middle - 12, icon, 24, 24, 0, nullptr, DI_NORMAL);
        drawText(dc, font, white, app.name.c_str(), {52, y, 210, y + MIXER_ROW}, DT_LEFT | DT_VCENTER);

        const int left = 222, right = 374;
        int filled = static_cast<int>((right - left) * app.volume + 0.5f);
        fill(dc, {left, middle - 3, right, middle + 3}, RGB(90, 90, 90));
        fill(dc, {left, middle - 3, left + filled, middle + 3}, app.muted ? RGB(120, 120, 120) : isSilent(app) ? yellow : accent);

        wchar_t percent[16];
        wsprintfW(percent, L"%d%%", static_cast<int>(app.volume * 100 + 0.5f));
        drawText(dc, font, app.muted ? RGB(160, 160, 160) : white, app.muted ? L"Muted" : percent, {376, y, MIXER_WIDTH - 14, y + MIXER_ROW}, DT_RIGHT | DT_VCENTER);
    }
}

LRESULT CALLBACK mixerProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    return blockMessage(BLOCK_VOLUME, window, message, wParam, lParam);
}

void createMixer(HINSTANCE instance) {
    g_mixer = createTopWindow(instance, L"CToolsMixer", mixerProc, MIXER_WIDTH, MIXER_ROW);
    g_mixerWork = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_mixer || !g_mixerWork) return;
    HANDLE thread = CreateThread(nullptr, 0, mixerThread, nullptr, 0, nullptr);
    if (thread) CloseHandle(thread); // the thread itself keeps running
}

// ---------- swapping the screens ----------

struct Screen {
    HMONITOR monitor = nullptr;
    RECT all = {};  // the whole screen
    RECT work = {}; // without the taskbar
};

struct SwapList {
    Screen screens[2];
    std::vector<HWND> windows; // from front to back
};

std::atomic<bool> g_swapping{false};

// Finds the main monitor and the first other one.
BOOL CALLBACK collectScreen(HMONITOR monitor, HDC, RECT*, LPARAM lParam) {
    Screen* screens = reinterpret_cast<SwapList*>(lParam)->screens;
    MONITORINFO info = {};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) return TRUE;
    Screen& screen = screens[(info.dwFlags & MONITORINFOF_PRIMARY) ? 0 : 1];
    if (!screen.monitor) {
        screen.monitor = monitor;
        screen.all = info.rcMonitor;
        screen.work = info.rcWork;
    }
    return TRUE;
}

BOOL CALLBACK collectWindow(HWND window, LPARAM lParam) {
    if (!IsWindowVisible(window) || IsIconic(window)) return TRUE; // minimized ones stay minimized
    LONG_PTR extra = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if (extra & (WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) return TRUE;

    RECT r = {};
    GetWindowRect(window, &r);
    if (r.right <= r.left || r.bottom <= r.top) return TRUE;
    wchar_t type[64] = L"";
    GetClassNameW(window, type, ARRAYSIZE(type));
    for (const wchar_t* part : {L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"}) {
        if (lstrcmpW(type, part) == 0) return TRUE; // the desktop and the taskbars
    }
    // A program that hangs would make us wait, so leave it alone.
    if (isCloaked(window) || IsHungAppWindow(window)) return TRUE;
    reinterpret_cast<SwapList*>(lParam)->windows.push_back(window);
    return TRUE;
}

// The same place on the other screen. If that one has a different size, the
// window is scaled along, so half a screen stays half a screen.
RECT samePlace(const RECT& r, const RECT& from, const RECT& to) {
    auto x = [&](LONG value) { return to.left + MulDiv(value - from.left, to.right - to.left, from.right - from.left); };
    auto y = [&](LONG value) { return to.top + MulDiv(value - from.top, to.bottom - to.top, from.bottom - from.top); };
    return {x(r.left), y(r.top), x(r.right), y(r.bottom)};
}

void placeWindow(HWND window, const RECT& r, UINT extraFlags) {
    // Twice: going to a screen with other scaling, a program may resize itself.
    for (int i = 0; i < 2; i++) {
        SetWindowPos(window, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                     SWP_NOZORDER | SWP_NOACTIVATE | extraFlags);
    }
}

void moveToScreen(HWND window, const Screen& from, const Screen& to) {
    RECT r = {};
    GetWindowRect(window, &r);
    LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE);
    bool coversAll = r.left <= from.all.left && r.top <= from.all.top &&
                     r.right >= from.all.right && r.bottom >= from.all.bottom;

    if (coversAll && (style & WS_CAPTION) != WS_CAPTION) {
        placeWindow(window, to.all, 0); // fullscreen
    } else if (IsZoomed(window)) {
        // Windows maximizes a window on the screen where its normal, smaller size
        // is. So go to that size, move it, and maximize it again.
        WINDOWPLACEMENT placement = {};
        placement.length = sizeof(placement);
        GetWindowPlacement(window, &placement);
        placement.rcNormalPosition = samePlace(placement.rcNormalPosition, from.work, to.work);
        placement.showCmd = SW_SHOWNOACTIVATE;
        placement.flags = 0;
        SetWindowPlacement(window, &placement);
        ShowWindow(window, SW_MAXIMIZE);
    } else {
        // Some windows have a fixed size.
        placeWindow(window, samePlace(r, from.work, to.work), (style & WS_THICKFRAME) ? 0 : SWP_NOSIZE);
    }
}

// Work with real pixels, also if the screens have different scaling.
void usePhysicalPixels() {
    HANDLE (WINAPI* setAwareness)(HANDLE) = nullptr;
    if (loadFunction(LoadLibraryW(L"user32.dll"), "SetThreadDpiAwarenessContext", setAwareness)) {
        setAwareness(reinterpret_cast<HANDLE>(static_cast<INT_PTR>(-4))); // per monitor, version 2
    }
}

// Runs on its own thread, because other programs can be slow to move and the main
// thread must stay fast for the mouse.
DWORD WINAPI swapThread(void*) {
    usePhysicalPixels();

    SwapList list;
    EnumDisplayMonitors(nullptr, nullptr, collectScreen, reinterpret_cast<LPARAM>(&list));
    if (list.screens[0].monitor && list.screens[1].monitor) {
        HWND active = GetForegroundWindow();
        EnumWindows(collectWindow, reinterpret_cast<LPARAM>(&list));

        // Look where everything is before moving anything.
        std::vector<int> screenOf;
        for (HWND window : list.windows) {
            HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
            screenOf.push_back(monitor == list.screens[0].monitor ? 0 : monitor == list.screens[1].monitor ? 1 : -1);
        }
        for (size_t i = 0; i < list.windows.size(); i++) {
            int from = screenOf[i];
            if (from >= 0) moveToScreen(list.windows[i], list.screens[from], list.screens[1 - from]);
        }

        // Maximizing brings a window to the front. Put them back in the old order.
        HWND previous = HWND_TOP;
        for (HWND window : list.windows) {
            if (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) continue;
            SetWindowPos(window, previous, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            previous = window;
        }
        if (active) SetForegroundWindow(active);
    }
    g_swapping = false;
    return 0;
}

void swapScreens() {
    if (g_swapping.exchange(true)) return; // still busy with the last one
    HANDLE thread = CreateThread(nullptr, 0, swapThread, nullptr, 0, nullptr);
    if (thread) CloseHandle(thread);
    else g_swapping = false;
}

// ---------- switching between windows ----------

// Hold a button (side button 1 by default) and press a letter to jump to the program with that key.
// The programs are saved, so this also works after a restart, and opens a program
// that is closed. Side button 1 + Tab goes back to the window you had before.

std::map<BYTE, std::wstring> g_appKeys; // letter or digit -> path of the exe
bool g_lettersOn = false;
bool g_letterUsed = false; // you pressed a letter while holding the button
std::atomic<bool> g_switching{false};

std::vector<BYTE> letterKeys() {
    std::vector<BYTE> keys;
    for (BYTE key = '0'; key <= '9'; key++) keys.push_back(key);
    for (BYTE key = 'A'; key <= 'Z'; key++) keys.push_back(key);
    return keys;
}

// Is a mouse button for the letters? Then we have to catch it.
bool switchButtonWanted() { return isMouseButton(g_holdKey) && (g_mixerOpen || !g_appKeys.empty()); }

void loadAppKeys() {
    g_appKeys.clear();
    for (BYTE key : letterKeys()) {
        wchar_t path[1024] = L"";
        GetPrivateProfileStringW(L"Windows", std::wstring(1, key).c_str(), L"", path, 1024, SETTINGS_FILE);
        if (path[0]) g_appKeys[key] = path;
    }
}

// Programs like Discord get a new folder with every update, so compare only the
// name of the exe.
bool sameProgram(const std::wstring& a, const std::wstring& b) {
    return !a.empty() && lstrcmpiW(fileName(a).c_str(), fileName(b).c_str()) == 0;
}

BYTE keyOf(const std::wstring& path) { // 0 = no key
    for (const auto& entry : g_appKeys) {
        if (sameProgram(entry.second, path)) return entry.first;
    }
    return 0;
}

void setAppKey(BYTE key, const std::wstring& path) {
    writeText(L"Windows", std::wstring(1, key).c_str(), path);
    if (path.empty()) g_appKeys.erase(key);
    else g_appKeys[key] = path;
}

// Gives a program this key. Doing it again with the same key takes it away.
void assignKey(BYTE key, const std::wstring& path) {
    BYTE old = keyOf(path);
    if (old != 0) setAppKey(old, L"");
    if (old != key) setAppKey(key, path);
}

void registerLetter(BYTE key) {
    RegisterHotKey(g_window, LETTER_ID + key, MOD_NOREPEAT, key);
    const UINT modifiers = hotkeyModifiers(g_holdBind); // you may still be holding those
    if (modifiers != MOD_NOREPEAT) RegisterHotKey(g_window, LETTER_ID2 + key, modifiers, key);
}

// The letters are only ours while you hold the button, so typing stays normal.
void startLetters() {
    g_letterUsed = false;
    if (g_lettersOn) return;
    g_lettersOn = true;
    for (BYTE key : letterKeys()) {
        if (g_mixerOpen || g_appKeys.count(key)) registerLetter(key);
    }
    registerLetter(VK_TAB);
}

void stopLetters() {
    if (!g_lettersOn) return;
    g_lettersOn = false;
    std::vector<BYTE> keys = letterKeys();
    keys.push_back(VK_TAB);
    for (BYTE key : keys) {
        UnregisterHotKey(g_window, LETTER_ID + key);
        UnregisterHotKey(g_window, LETTER_ID2 + key);
    }
}

BOOL CALLBACK findInnerProgram(HWND child, LPARAM lParam) {
    DWORD processId = 0;
    GetWindowThreadProcessId(child, &processId);
    const std::wstring path = programPath(processId);
    if (path.empty() || sameProgram(path, L"ApplicationFrameHost.exe")) return TRUE;
    *reinterpret_cast<DWORD*>(lParam) = processId;
    return FALSE;
}

DWORD windowProcess(HWND window) {
    DWORD processId = 0;
    GetWindowThreadProcessId(window, &processId);
    // Apps from the Microsoft Store are inside a window of another program.
    if (sameProgram(programPath(processId), L"ApplicationFrameHost.exe")) {
        EnumChildWindows(window, findInnerProgram, reinterpret_cast<LPARAM>(&processId));
    }
    return processId;
}

std::wstring windowProgram(HWND window) { return programPath(windowProcess(window)); }

// Collects the windows you would also see in Alt+Tab, the last used one first.
BOOL CALLBACK collectSwitchable(HWND window, LPARAM lParam) {
    if (!IsWindowVisible(window) || GetWindowTextLengthW(window) == 0) return TRUE;
    LONG_PTR extra = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if (extra & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) return TRUE;
    if (GetWindow(window, GW_OWNER) && !(extra & WS_EX_APPWINDOW)) return TRUE; // a dialog
    wchar_t type[64] = L"";
    GetClassNameW(window, type, ARRAYSIZE(type));
    if (lstrcmpW(type, L"Progman") == 0 || isCloaked(window)) return TRUE;
    reinterpret_cast<std::vector<HWND>*>(lParam)->push_back(window);
    return TRUE;
}

std::vector<HWND> switchableWindows() {
    std::vector<HWND> windows;
    EnumWindows(collectSwitchable, reinterpret_cast<LPARAM>(&windows));
    return windows;
}

void activateWindow(HWND window) {
    if (IsIconic(window)) ShowWindow(window, SW_RESTORE);
    SetForegroundWindow(window);
    if (GetForegroundWindow() == window) return;
    // Windows sometimes refuses this to protect you from programs that push
    // themselves to the front. It allows it from the thread that's in front now.
    DWORD front = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
    DWORD ours = GetCurrentThreadId();
    if (front == 0 || !AttachThreadInput(ours, front, TRUE)) return;
    BringWindowToTop(window);
    SetForegroundWindow(window);
    AttachThreadInput(ours, front, FALSE);
}

bool readScreen(HMONITOR monitor, Screen& screen) {
    MONITORINFO info = {};
    info.cbSize = sizeof(info);
    if (!monitor || !GetMonitorInfoW(monitor, &info)) return false;
    screen.monitor = monitor;
    screen.all = info.rcMonitor;
    screen.work = info.rcWork;
    return true;
}

bool coversScreen(HWND window, const Screen& screen) {
    RECT r = {};
    GetWindowRect(window, &r);
    return r.left <= screen.all.left && r.top <= screen.all.top &&
           r.right >= screen.all.right && r.bottom >= screen.all.bottom;
}

bool canMaximize(HWND window) {
    return (GetWindowLongPtrW(window, GWL_STYLE) & WS_MAXIMIZEBOX) != 0;
}

// Puts a window maximized on a screen, and in front.
void bringToScreen(HWND window, HMONITOR monitor) {
    if (IsHungAppWindow(window)) return;
    if (IsIconic(window)) ShowWindow(window, SW_RESTORE);

    Screen from, to;
    if (readScreen(monitor, to)) {
        HMONITOR now = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
        if (now != monitor && readScreen(now, from)) moveToScreen(window, from, to);
        if (canMaximize(window) && !coversScreen(window, to) && !IsZoomed(window)) ShowWindow(window, SW_MAXIMIZE);
    }
    activateWindow(window);
}

// Is this window as big as it gets on this screen?
bool fillsScreen(HWND window, HMONITOR monitor) {
    Screen screen;
    return readScreen(monitor, screen) && (IsZoomed(window) || !canMaximize(window) || coversScreen(window, screen));
}

// The window of a program. If you're already in it and it has more windows, the
// one you used longest ago, so that pressing again goes through all of them.
HWND findProgramWindow(const std::wstring& path, bool mustMaximize) {
    std::vector<HWND> found;
    for (HWND window : switchableWindows()) {
        if (mustMaximize && !(GetWindowLongPtrW(window, GWL_STYLE) & WS_MAXIMIZEBOX)) continue;
        if (sameProgram(windowProgram(window), path)) found.push_back(window);
    }
    if (found.empty()) return nullptr;
    return found[0] == GetForegroundWindow() ? found.back() : found[0];
}

// If an update moved a program from "app-1.0" to "app-1.1", finds the new one.
std::wstring currentPath(const std::wstring& path) {
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return path;
    size_t slash = path.rfind(L'\\');
    size_t parent = slash == std::wstring::npos || slash == 0 ? slash : path.rfind(L'\\', slash - 1);
    if (slash == std::wstring::npos || parent == std::wstring::npos) return path;

    std::wstring base = path.substr(0, parent + 1), best = path;
    FILETIME newest = {};
    WIN32_FIND_DATAW entry = {};
    HANDLE search = FindFirstFileW((base + L"app-*").c_str(), &entry);
    if (search == INVALID_HANDLE_VALUE) return path;
    do {
        std::wstring candidate = base + entry.cFileName + path.substr(slash);
        if (GetFileAttributesW(candidate.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        if (CompareFileTime(&entry.ftLastWriteTime, &newest) > 0) {
            newest = entry.ftLastWriteTime;
            best = candidate;
        }
    } while (FindNextFileW(search, &entry));
    FindClose(search);
    return best;
}

// The window you're in, if it's of this program and on this screen.
HWND activeWindowOf(const std::wstring& path, HMONITOR monitor) {
    HWND active = GetForegroundWindow();
    for (HWND window : switchableWindows()) {
        if (window == active && sameProgram(windowProgram(window), path) &&
            MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST) == monitor) return window;
    }
    return nullptr;
}

struct SwitchRequest {
    HWND window;       // go to this window,
    std::wstring path; // or else to this program,
                       // or if both are empty: to the window you had before
    HMONITOR monitor;  // the screen it should be on
    std::wstring id;   // how to start it, if it's from the Microsoft Store
    bool clicked;      // in the menu, so not with its keybind
};

// On its own thread, because other programs can be slow to react.
DWORD WINAPI switchThread(void* parameter) {
    auto* request = static_cast<SwitchRequest*>(parameter);
    usePhysicalPixels();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    if (!request->window && request->path.empty()) {
        HWND active = GetForegroundWindow();
        for (HWND window : switchableWindows()) {
            if (window == active || IsIconic(window)) continue;
            activateWindow(window);
            break;
        }
    } else {
        HWND window = request->window;
        bool minimize = false;
        if (!window && !request->clicked) { // you pressed its keybind
            window = activeWindowOf(request->path, request->monitor);
            minimize = window && fillsScreen(window, request->monitor); // pressed again
        }
        if (!window) window = findProgramWindow(request->path, false);
        if (!window) {
            const std::wstring start = request->id.empty() ? currentPath(request->path) : L"shell:AppsFolder\\" + request->id;
            ShellExecuteW(nullptr, L"open", start.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            for (int i = 0; i < 75 && !window; i++) { // give it 15 seconds to open
                Sleep(200);
                window = findProgramWindow(request->path, true);
            }
        }
        if (minimize) {
            if (!IsHungAppWindow(window)) ShowWindow(window, SW_MINIMIZE);
        } else if (window) {
            bringToScreen(window, request->monitor);
        }
    }
    CoUninitialize();
    delete request;
    g_switching = false;
    return 0;
}

void switchTo(HWND window, const std::wstring& path, const std::wstring& id = L"", bool clicked = false) {
    if (g_switching.exchange(true)) return; // still busy with the last one
    POINT mouse = {};
    GetCursorPos(&mouse);
    // Look now, because you can move the mouse while a program is still opening.
    auto* request = new SwitchRequest{window, path, MonitorFromPoint(mouse, MONITOR_DEFAULTTOPRIMARY), id, clicked};
    HANDLE thread = CreateThread(nullptr, 0, switchThread, request, 0, nullptr);
    if (thread) {
        CloseHandle(thread);
    } else {
        delete request;
        g_switching = false;
    }
}

// ---------- recent folders ----------

// Windows has no complete list of folders you opened. So once a second we look
// whether File Explorer is in front, and remember the folder it shows.

constexpr size_t MAX_FOLDERS = 10;

const GUID ID_SHELL_WINDOWS   = {0x9BA05972, 0xF6A8, 0x11CF, {0xA4, 0x42, 0x00, 0xA0, 0xC9, 0x0A, 0x8F, 0x39}};
const GUID IID_SHELL_WINDOWS  = {0x85CB6900, 0x4D95, 0x11CF, {0x96, 0x0C, 0x00, 0x80, 0xC7, 0xF4, 0xEE, 0x85}};
const GUID IID_WEB_BROWSER2   = {0xD30C1661, 0xCDAF, 0x11D0, {0x8A, 0x3E, 0x00, 0xC0, 0x4F, 0xC9, 0xE2, 0x6E}};
const GUID ID_SHELL_LINK      = {0x00021401, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
const GUID IID_SHELL_LINK     = {0x000214F9, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
const GUID IID_PERSIST_FILE   = {0x0000010B, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

// The folder that a File Explorer window shows, or an empty text for places that
// aren't real folders, like This PC.
std::wstring explorerFolder(HWND explorer) {
    static HRESULT (WINAPI* pathFromUrl)(const wchar_t*, wchar_t*, DWORD*, DWORD) = nullptr;
    static void (WINAPI* freeText)(wchar_t*) = nullptr;
    static bool ready = loadFunction(LoadLibraryW(L"shlwapi.dll"), "PathCreateFromUrlW", pathFromUrl) &&
                        loadFunction(LoadLibraryW(L"oleaut32.dll"), "SysFreeString", freeText);
    Object windows;
    if (!ready || FAILED(CoCreateInstance(ID_SHELL_WINDOWS, nullptr, CLSCTX_ALL, IID_SHELL_WINDOWS,
                                          reinterpret_cast<void**>(&windows.pointer)))) return L"";
    LONG count = 0;
    callSlot(windows.pointer, 7, &count); // get_Count
    for (LONG i = 0; i < count; i++) {
        VARIANT index = {};
        V_VT(&index) = VT_I4;
        V_I4(&index) = i;
        Object item, browser;
        if (!callSlot(windows.pointer, 8, index, &item.pointer) || !item.pointer) continue; // Item
        if (FAILED(item.pointer->QueryInterface(IID_WEB_BROWSER2, reinterpret_cast<void**>(&browser.pointer)))) continue;
        LONG_PTR handle = 0;
        if (!callSlot(browser.pointer, 37, &handle) || reinterpret_cast<HWND>(handle) != explorer) continue; // get_HWND

        wchar_t* url = nullptr;
        if (!callSlot(browser.pointer, 30, &url) || !url) return L""; // get_LocationURL
        wchar_t path[MAX_PATH] = L"";
        DWORD size = MAX_PATH;
        bool ok = url[0] && SUCCEEDED(pathFromUrl(url, path, &size, 0));
        freeText(url);
        return ok && isFolder(path) ? path : L"";
    }
    return L"";
}

void saveFolders(const std::vector<std::wstring>& folders) {
    for (size_t i = 0; i < MAX_FOLDERS; i++) {
        writeText(L"Folders", std::to_wstring(i + 1).c_str(), i < folders.size() ? folders[i] : L"");
    }
}

std::vector<std::wstring> loadFolders() {
    std::vector<std::wstring> folders;
    for (size_t i = 0; i < MAX_FOLDERS; i++) {
        wchar_t path[MAX_PATH] = L"";
        GetPrivateProfileStringW(L"Folders", std::to_wstring(i + 1).c_str(), L"", path, MAX_PATH, SETTINGS_FILE);
        if (path[0]) folders.push_back(path);
    }
    return folders;
}

// Puts a folder at the top. Returns false if it already was.
bool rememberFolder(std::vector<std::wstring>& folders, const std::wstring& path) {
    if (path.empty() || (!folders.empty() && lstrcmpiW(folders[0].c_str(), path.c_str()) == 0)) return false;
    for (size_t i = 0; i < folders.size(); i++) {
        if (lstrcmpiW(folders[i].c_str(), path.c_str()) == 0) {
            folders.erase(folders.begin() + i);
            break;
        }
    }
    folders.insert(folders.begin(), path);
    if (folders.size() > MAX_FOLDERS) folders.resize(MAX_FOLDERS);
    return true;
}

// The very first time, fill the list from Windows' own list of recent items.
std::vector<std::wstring> foldersFromWindows() {
    std::vector<std::wstring> folders;
    wchar_t recent[MAX_PATH] = L"";
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_RECENT, nullptr, 0, recent))) return folders;
    std::wstring base = std::wstring(recent) + L"\\";

    std::multimap<ULONGLONG, std::wstring> links; // sorted by time
    WIN32_FIND_DATAW entry = {};
    HANDLE search = FindFirstFileW((base + L"*.lnk").c_str(), &entry);
    if (search == INVALID_HANDLE_VALUE) return folders;
    do {
        ULONGLONG time = (static_cast<ULONGLONG>(entry.ftLastWriteTime.dwHighDateTime) << 32) |
                         entry.ftLastWriteTime.dwLowDateTime;
        links.insert({time, base + entry.cFileName});
    } while (FindNextFileW(search, &entry));
    FindClose(search);

    for (const auto& link : links) { // oldest first, so the newest ends up on top
        Com<IShellLinkW> shortcut;
        Com<IPersistFile> file;
        wchar_t target[MAX_PATH] = L"";
        if (FAILED(CoCreateInstance(ID_SHELL_LINK, nullptr, CLSCTX_ALL, IID_SHELL_LINK, shortcut.any())) ||
            FAILED(shortcut->QueryInterface(IID_PERSIST_FILE, file.any())) ||
            FAILED(file->Load(link.second.c_str(), 0)) ||
            FAILED(shortcut->GetPath(target, MAX_PATH, nullptr, 0))) continue;
        if (target[0] && target[0] != L'\\' && isFolder(target)) rememberFolder(folders, target); // no network paths
    }
    return folders;
}

// ---------- recent apps ----------

// Once a second we look which app you're in, just like with the folders.

constexpr size_t MAX_APPS = 30;

struct UsedApp {
    std::wstring path;
    std::wstring id; // only for apps from the Microsoft Store, because you start those by their id
};

// The id of an app from the Microsoft Store, or an empty text for a normal program.
std::wstring storeId(DWORD processId) {
    static LONG (WINAPI* getId)(HANDLE, UINT32*, wchar_t*) = nullptr;
    static bool ready = loadFunction(LoadLibraryW(L"kernel32.dll"), "GetApplicationUserModelId", getId);
    HANDLE process = ready ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId) : nullptr;
    if (!process) return L"";
    wchar_t id[200] = L"";
    UINT32 size = ARRAYSIZE(id);
    const bool ok = getId(process, &size, id) == ERROR_SUCCESS;
    CloseHandle(process);
    return ok ? id : L"";
}

// Parts of Windows itself, like the Start menu, and CTools aren't apps you use.
bool isUsefulApp(const std::wstring& path) {
    return !path.empty() && path.find(L"\\SystemApps\\") == std::wstring::npos &&
           !sameProgram(path, L"ApplicationFrameHost.exe") && !sameProgram(path, INSTALLED_EXE);
}

// Puts an app at the front. Returns false if it already was.
bool rememberApp(std::vector<UsedApp>& apps, const UsedApp& app) {
    if (!isUsefulApp(app.path)) return false;
    if (!apps.empty() && apps[0].path == app.path && apps[0].id == app.id) return false;
    apps.erase(std::remove_if(apps.begin(), apps.end(), [&](const UsedApp& old) { return sameProgram(old.path, app.path); }),
               apps.end());
    apps.insert(apps.begin(), app);
    if (apps.size() > MAX_APPS) apps.resize(MAX_APPS);
    return true;
}

// One line: path>id|path>id. A path can't contain those two characters.
void saveApps(const std::vector<UsedApp>& apps) {
    std::wstring line;
    for (const UsedApp& app : apps) line += (line.empty() ? L"" : L"|") + app.path + (app.id.empty() ? L"" : L">" + app.id);
    writeText(L"Apps", L"Recent", line);
}

std::vector<UsedApp> loadApps() {
    std::vector<wchar_t> buffer(32000);
    GetPrivateProfileStringW(L"Apps", L"Recent", L"", buffer.data(), static_cast<DWORD>(buffer.size()), SETTINGS_FILE);
    std::vector<UsedApp> apps;
    std::wstring line = buffer.data();
    while (!line.empty() && apps.size() < MAX_APPS) {
        const size_t end = line.find(L'|');
        const std::wstring one = line.substr(0, end);
        const size_t middle = one.find(L'>');
        if (middle != 0 && !one.empty()) {
            apps.push_back({one.substr(0, middle), middle == std::wstring::npos ? L"" : one.substr(middle + 1)});
        }
        line = end == std::wstring::npos ? L"" : line.substr(end + 1);
    }
    return apps;
}

// Windows writes "chrome.exe" as "puebzr.rkr" in its list: every letter moves 13 places.
std::wstring moveLetters(std::wstring text) {
    for (wchar_t& c : text) {
        if (c >= L'a' && c <= L'z') c = L'a' + (c - L'a' + 13) % 26;
        else if (c >= L'A' && c <= L'Z') c = L'A' + (c - L'A' + 13) % 26;
    }
    return text;
}

// The very first time, fill the list from Windows' own list of programs you started.
std::vector<UsedApp> appsFromWindows() {
    std::vector<UsedApp> apps;
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\UserAssist\\{CEBFF5CD-ACE2-4F4F-9178-9926F41749EA}\\Count",
                      0, KEY_READ, &key) != ERROR_SUCCESS) return apps;
    std::multimap<ULONGLONG, std::wstring> programs; // sorted by time
    std::vector<wchar_t> name(1024);
    std::vector<BYTE> data(1024);
    for (DWORD i = 0; i < 5000; i++) {
        DWORD length = static_cast<DWORD>(name.size()), size = static_cast<DWORD>(data.size()), type = 0;
        const LSTATUS status = RegEnumValueW(key, i, name.data(), &length, nullptr, &type, data.data(), &size);
        if (status == ERROR_NO_MORE_ITEMS) break;
        if (status != ERROR_SUCCESS || type != REG_BINARY || size < 68) continue;
        ULONGLONG time = 0;
        memcpy(&time, data.data() + 60, sizeof(time)); // when you used it last
        std::wstring path = moveLetters(name.data());
        if (time == 0 || path.size() < 5 || lstrcmpiW(path.substr(path.size() - 4).c_str(), L".exe") != 0) continue;
        if (path[0] == L'{') { // it starts with a code for a folder, like Program Files
            const size_t end = path.find(L'}');
            GUID folder = {};
            wchar_t* start = nullptr;
            if (end == std::wstring::npos || FAILED(CLSIDFromString(path.substr(0, end + 1).c_str(), &folder)) ||
                FAILED(SHGetKnownFolderPath(folder, 0, nullptr, &start))) continue;
            path = start + path.substr(end + 1);
            CoTaskMemFree(start);
        }
        programs.insert({time, path});
    }
    RegCloseKey(key);
    for (const auto& program : programs) { // oldest first, so the newest ends up in front
        if (GetFileAttributesW(program.second.c_str()) != INVALID_FILE_ATTRIBUTES) rememberApp(apps, {program.second, L""});
    }
    return apps;
}

HICON loadAppIcon(const UsedApp& app) {
    if (!app.id.empty()) {
        PIDLIST_ABSOLUTE item = nullptr;
        if (SUCCEEDED(SHParseDisplayName((L"shell:AppsFolder\\" + app.id).c_str(), nullptr, &item, 0, nullptr))) {
            SHFILEINFOW info = {};
            const bool ok = SHGetFileInfoW(reinterpret_cast<const wchar_t*>(item), 0, &info, sizeof(info),
                                           SHGFI_PIDL | SHGFI_ICON | SHGFI_LARGEICON) != 0;
            CoTaskMemFree(item);
            if (ok && info.hIcon) return info.hIcon;
        }
    }
    HICON icon = nullptr;
    ExtractIconExW(app.path.c_str(), 0, &icon, nullptr, 1);
    return icon;
}

// ---------- collecting what the menu shows ----------

struct OpenWindow {
    HWND window; // nullptr = this program is closed
    std::wstring path;
    std::wstring title;
    HICON icon;
};

struct AppRow {
    UsedApp app;
    HICON icon;
    bool open; // it has a window now
};

struct MenuData {
    std::vector<std::wstring> folders;
    std::vector<OpenWindow> windows;
    std::vector<AppRow> apps;
};

HANDLE g_menuWork = nullptr; // "on" when the menu needs its lists

constexpr size_t MAX_WINDOWS = 10;

DWORD WINAPI menuThread(void*) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::vector<std::wstring> folders = loadFolders();
    if (folders.empty()) {
        folders = foldersFromWindows();
        if (!folders.empty()) saveFolders(folders);
    }
    std::vector<UsedApp> apps = loadApps();
    if (apps.empty()) {
        apps = appsFromWindows();
        if (!apps.empty()) saveApps(apps);
    }
    std::map<std::wstring, HICON> icons, bigIcons;
    HWND lastFront = nullptr;
    std::wstring lastTitle;
    HWND lastExplorer = nullptr;

    while (true) {
        bool asked = WaitForSingleObject(g_menuWork, 1000) == WAIT_OBJECT_0;

        HWND front = GetForegroundWindow();
        wchar_t type[64] = L"", title[300] = L"";
        if (front) GetClassNameW(front, type, ARRAYSIZE(type));
        if (lstrcmpW(type, L"CabinetWClass") == 0) { // File Explorer
            GetWindowTextW(front, title, ARRAYSIZE(title));
            if (front != lastExplorer || lastTitle != title) {
                std::wstring folder = explorerFolder(front);
                if (rememberFolder(folders, folder)) saveFolders(folders);
                lastExplorer = front;
                lastTitle = title;
            }
        }
        if (front && front != lastFront) {
            std::vector<HWND> usable;
            collectSwitchable(front, reinterpret_cast<LPARAM>(&usable)); // not the taskbar and such
            const DWORD processId = usable.empty() ? 0 : windowProcess(front);
            const std::wstring path = usable.empty() ? L"" : programPath(processId);
            if (isUsefulApp(path)) {
                lastFront = front;
                if (rememberApp(apps, {path, storeId(processId)})) saveApps(apps);
            }
        }
        if (!asked) { // get the icons one by one, so the menu doesn't have to wait for them
            for (const UsedApp& app : apps) {
                if (bigIcons.count(app.path)) continue;
                bigIcons[app.path] = loadAppIcon(app);
                break;
            }
            continue;
        }

        auto* data = new MenuData;
        const std::vector<HWND> windows = switchableWindows();
        std::vector<std::wstring> programs; // of each window
        for (HWND window : windows) programs.push_back(windowProgram(window));
        for (UsedApp app : apps) {
            if (app.id.empty()) {
                app.path = currentPath(app.path);
                if (GetFileAttributesW(app.path.c_str()) == INVALID_FILE_ATTRIBUTES) continue; // removed
            }
            if (!bigIcons.count(app.path)) bigIcons[app.path] = loadAppIcon(app);
            const bool open = std::any_of(programs.begin(), programs.end(),
                                          [&](const std::wstring& path) { return sameProgram(path, app.path); });
            data->apps.push_back({app, bigIcons[app.path], open});
        }
        data->folders = folders;
        for (size_t i = 0; i < windows.size(); i++) {
            if (data->windows.size() == MAX_WINDOWS) break;
            const HWND window = windows[i];
            const std::wstring& path = programs[i];
            if (path.empty()) continue;
            if (!icons.count(path)) {
                HICON icon = nullptr;
                ExtractIconExW(path.c_str(), 0, nullptr, &icon, 1);
                icons[path] = icon;
            }
            GetWindowTextW(window, title, ARRAYSIZE(title));
            data->windows.push_back({window, path, title, icons[path]});
        }
        if (!PostMessageW(g_window, WM_MENU, 0, reinterpret_cast<LPARAM>(data))) delete data;
    }
}

// ---------- Spotify's queue: reading JSON ----------

// Windows doesn't know which songs come next. Spotify's website does, and answers
// in JSON. This reads JSON into a tree.
struct Json {
    std::string text;                              // a text or a number
    std::vector<Json> items;                       // of a list
    std::vector<std::pair<std::string, Json>> fields; // of an object

    const Json& operator[](const char* name) const {
        static const Json nothing;
        for (const auto& field : fields) {
            if (field.first == name) return field.second;
        }
        return nothing;
    }
};

class JsonReader {
public:
    explicit JsonReader(const std::string& source) : text(source) {}

    bool read(Json& result) { return value(result, 0); }

private:
    const std::string& text;
    size_t at = 0;

    char next() { // skips spaces and looks at the next character
        while (at < text.size() && (text[at] == ' ' || text[at] == '\n' || text[at] == '\r' || text[at] == '\t')) at++;
        return at < text.size() ? text[at] : '\0';
    }

    bool value(Json& result, int depth) {
        if (depth > 50) return false;
        char c = next();
        if (c == '"') return string(result.text);
        if (c == '{' || c == '[') {
            const char end = c == '{' ? '}' : ']';
            at++;
            if (next() == end) { at++; return true; }
            while (true) {
                if (c == '{') {
                    result.fields.emplace_back();
                    if (next() != '"' || !string(result.fields.back().first) || next() != ':') return false;
                    at++;
                    if (!value(result.fields.back().second, depth + 1)) return false;
                } else {
                    result.items.emplace_back();
                    if (!value(result.items.back(), depth + 1)) return false;
                }
                char separator = next();
                at++;
                if (separator == end) return true;
                if (separator != ',') return false;
            }
        }
        size_t start = at; // a number, true, false or null
        while (at < text.size() && std::string(",]} \r\n\t").find(text[at]) == std::string::npos) at++;
        result.text = text.substr(start, at - start);
        return at > start;
    }

    bool hex(unsigned& result) {
        if (at + 4 > text.size()) return false;
        result = 0;
        for (int i = 0; i < 4; i++) {
            char c = text[at++];
            int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
                      : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (digit < 0) return false;
            result = result * 16 + digit;
        }
        return true;
    }

    static void addUtf8(std::string& out, unsigned c) {
        if (c < 0x80) out += static_cast<char>(c);
        else if (c < 0x800) { out += static_cast<char>(0xC0 | c >> 6); out += static_cast<char>(0x80 | (c & 63)); }
        else if (c < 0x10000) {
            out += static_cast<char>(0xE0 | c >> 12);
            out += static_cast<char>(0x80 | (c >> 6 & 63));
            out += static_cast<char>(0x80 | (c & 63));
        } else {
            out += static_cast<char>(0xF0 | c >> 18);
            out += static_cast<char>(0x80 | (c >> 12 & 63));
            out += static_cast<char>(0x80 | (c >> 6 & 63));
            out += static_cast<char>(0x80 | (c & 63));
        }
    }

    bool string(std::string& result) {
        at++; // the opening quote
        while (at < text.size()) {
            char c = text[at++];
            if (c == '"') return true;
            if (c != '\\') { result += c; continue; }
            if (at >= text.size()) return false;
            c = text[at++];
            unsigned code = 0, second = 0;
            switch (c) {
            case 'n': result += '\n'; break;
            case 't': result += '\t'; break;
            case 'r': case 'b': case 'f': break;
            case 'u':
                if (!hex(code)) return false;
                // Emoji and rare letters are written as two codes.
                if (code >= 0xD800 && code < 0xDC00 && text.compare(at, 2, "\\u") == 0) {
                    at += 2;
                    if (!hex(second)) return false;
                    code = 0x10000 + ((code - 0xD800) << 10) + (second - 0xDC00);
                }
                addUtf8(result, code);
                break;
            default: result += c; // \" \\ \/
            }
        }
        return false;
    }
};

std::wstring widen(const std::string& text) { // UTF-8 to Windows' own kind of text
    int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring result(length, L'\0');
    if (length > 0) MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), &result[0], length);
    return result;
}

std::string narrow(const std::wstring& text) { // only for plain ASCII, like tokens
    std::string result;
    for (wchar_t c : text) result += static_cast<char>(c);
    return result;
}

struct QueuedSong {
    std::wstring title;
    std::wstring artist;
    std::string cover; // the web address of the album cover
    std::string uri;   // like spotify:track:4aebBr4JAihzJQR0CiIZJv, or empty for a podcast
};

// Only real songs can be liked. The rest gives an empty text.
std::string trackUri(const std::string& uri) {
    const std::string start = "spotify:track:";
    if (uri.size() <= start.size() || uri.compare(0, start.size(), start) != 0) return "";
    for (char c : uri.substr(start.size())) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) return "";
    }
    return uri;
}

QueuedSong readTrack(const Json& item) {
    const std::vector<Json>& artists = item["artists"].items;
    // A podcast has no artist and album but a show.
    std::string artist = artists.empty() ? item["show"]["name"].text : artists[0]["name"].text;
    const std::vector<Json>& pictures = item["album"]["images"].items.empty() ? item["images"].items
                                                                              : item["album"]["images"].items;
    // There are several sizes. Take the smallest that is big enough.
    std::string cover;
    int best = 0;
    for (const Json& picture : pictures) {
        int width = std::atoi(picture["width"].text.c_str());
        bool better = cover.empty() || (width >= COVER_SIZE && (best < COVER_SIZE || width < best));
        if (!better) continue;
        cover = picture["url"].text;
        best = width;
    }
    return {widen(item["name"].text), widen(artist), cover, trackUri(item["uri"].text)};
}

// The next songs, and in "current" the one that's playing according to Spotify.
std::vector<QueuedSong> songsFromQueue(const std::string& answer, QueuedSong& current) {
    std::vector<QueuedSong> songs;
    Json root;
    if (!JsonReader(answer).read(root)) return songs;
    current = readTrack(root["currently_playing"]);
    for (const Json& item : root["queue"].items) {
        if (songs.size() == 4) break; // one spare: see visibleQueue
        songs.push_back(readTrack(item));
    }
    return songs;
}

// ---------- Spotify's queue: talking to Spotify ----------

// You log in once in your browser. Spotify then gives us a "refresh token", with
// which we can ask for an "access token" that works for an hour. We only ask
// permission to see what's playing and what you played, and to start a playlist.

const char* const REDIRECT = "http%3A%2F%2F127.0.0.1%3A8898%2Fcallback";
constexpr unsigned short LOGIN_PORT = 8898;

SRWLOCK g_spotifyLock = SRWLOCK_INIT; // protects the four below
std::string g_clientId;
std::string g_refreshToken;
std::string g_playRequest; // the playlist you clicked
QueuedSong g_skipRequest;  // the next song you clicked
HANDLE g_queueWork = nullptr;
std::atomic<bool> g_moreAllowed{true};   // false = you connected before CTools could show all playlists
std::atomic<bool> g_justConnected{false}; // then get all playlists again, without waiting
std::atomic<bool> g_likeAllowed{true};   // false = you connected before CTools could like songs
std::atomic<int> g_playlistStatus{0};     // what Spotify answered about them: 200 = OK, 0 = not asked
std::atomic<bool> g_loggingIn{false};

enum class QueueState { NotConnected, Loading, Failed, Ready };

struct QueueResult {
    QueueState state = QueueState::Failed;
    QueuedSong current;
    std::vector<QueuedSong> songs;
    std::wstring playlist; // the name of the one that is playing, or empty
    int liked = -1;        // 1 = yes, 0 = no, -1 = we don't know
    int likesDone = 0;     // how many of your likes this includes
    bool toggled = false;  // your keybind has just changed it
    bool likeFailed = false;
    bool skipFailed = false; // the song you clicked didn't start
};

struct LikeRequest {
    std::string uri;
    bool like;
};

// These are protected by g_spotifyLock.
std::vector<LikeRequest> g_likeRequests; // you clicked the heart
int g_likesMade = 0;
bool g_toggleLike = false;               // your keybind: first find out if you like it already
std::wstring g_likeTitle;                // what Spotify's window said at that moment

std::string libraryPath(const char* page, const std::string& uri) {
    std::string path = std::string("/v1/me/library") + page + "?uris=";
    for (char c : uri) path += c == ':' ? std::string("%3A") : std::string(1, c);
    return path;
}

// Spotify's window is called "Artist - Song". Right after a skip, its website can
// still be at the old song, and then you'd like the wrong one.
bool isSong(const std::wstring& window, const std::wstring& title) {
    const std::wstring end = L" - " + title;
    if (window.find(L" - ") == std::wstring::npos) return true; // paused: it doesn't say
    return window.size() >= end.size() && window.compare(window.size() - end.size(), end.size(), end) == 0;
}

constexpr size_t MAX_COVERS = 30; // how many we keep

struct Cover {
    std::string address;
    HBITMAP picture;
};

std::string toHex(const BYTE* data, size_t size) {
    std::string result;
    for (size_t i = 0; i < size; i++) {
        result += "0123456789abcdef"[data[i] >> 4];
        result += "0123456789abcdef"[data[i] & 15];
    }
    return result;
}

std::vector<BYTE> fromHex(const std::string& text) {
    std::vector<BYTE> result;
    auto digit = [](char c) { return c >= 'a' ? c - 'a' + 10 : c - '0'; };
    for (size_t i = 0; i + 1 < text.size(); i += 2) {
        result.push_back(static_cast<BYTE>(digit(text[i]) * 16 + digit(text[i + 1])));
    }
    return result;
}

// The token is encrypted with your Windows account, so that nobody can use it by
// copying settings.ini.
std::string lockText(const std::string& text) {
    DATA_BLOB in = {static_cast<DWORD>(text.size()), reinterpret_cast<BYTE*>(const_cast<char*>(text.data()))};
    DATA_BLOB out = {};
    if (!CryptProtectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return "";
    std::string result = toHex(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return result;
}

std::string unlockText(const std::string& locked) {
    std::vector<BYTE> data = fromHex(locked);
    DATA_BLOB in = {static_cast<DWORD>(data.size()), data.data()};
    DATA_BLOB out = {};
    if (data.empty() || !CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return "";
    std::string result(reinterpret_cast<char*>(out.pbData), out.cbData);
    LocalFree(out.pbData);
    return result;
}

void loadSpotifyLogin() {
    static wchar_t text[8192];
    GetPrivateProfileStringW(L"Spotify", L"ClientId", L"", text, ARRAYSIZE(text), SETTINGS_FILE);
    g_clientId = narrow(text);
    GetPrivateProfileStringW(L"Spotify", L"Login", L"", text, ARRAYSIZE(text), SETTINGS_FILE);
    g_refreshToken = unlockText(narrow(text));
}

void saveRefreshToken(const std::string& token) {
    AcquireSRWLockExclusive(&g_spotifyLock);
    g_refreshToken = token;
    ReleaseSRWLockExclusive(&g_spotifyLock);
    writeText(L"Spotify", L"Login", widen(lockText(token)));
}

// Asks a website something over https. Returns the status, like 200 for OK, or 0
// if there was no answer.
int askWebsite(const wchar_t* verb, const wchar_t* host, const wchar_t* path, const std::wstring& headers,
               const std::string& body, std::string& answer) {
    answer.clear();
    DWORD status = 0;
    HINTERNET session = WinHttpOpen(L"CTools", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
    HINTERNET connection = session ? WinHttpConnect(session, host, INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr;
    HINTERNET request = connection ? WinHttpOpenRequest(connection, verb, path, nullptr, nullptr, nullptr,
                                                        WINHTTP_FLAG_SECURE) : nullptr;
    if (request) {
        WinHttpSetTimeouts(request, 5000, 5000, 5000, 5000);
        DWORD size = sizeof(status);
        if (WinHttpSendRequest(request, headers.empty() ? nullptr : headers.c_str(),
                               headers.empty() ? 0 : static_cast<DWORD>(-1), const_cast<char*>(body.data()),
                               static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0) &&
            WinHttpReceiveResponse(request, nullptr) &&
            WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr,
                                &status, &size, nullptr)) {
            char part[8192];
            DWORD read = 0;
            while (WinHttpReadData(request, part, sizeof(part), &read) && read > 0 && answer.size() < 20000000) {
                answer.append(part, read);
            }
        }
    }
    if (request) WinHttpCloseHandle(request);
    if (connection) WinHttpCloseHandle(connection);
    if (session) WinHttpCloseHandle(session);
    return static_cast<int>(status);
}

// Gets an access token, and stores the refresh token if there is a new one.
std::string askToken(const std::string& body, int& status) {
    std::string answer;
    status = askWebsite(L"POST", L"accounts.spotify.com", L"/api/token",
                        L"Content-Type: application/x-www-form-urlencoded\r\n", body, answer);
    Json root;
    if (status != 200 || !JsonReader(answer).read(root)) return "";
    if (!root["refresh_token"].text.empty()) saveRefreshToken(root["refresh_token"].text);
    const std::string& allowed = root["scope"].text;
    g_moreAllowed = allowed.empty() || allowed.find("playlist-read-private") != std::string::npos;
    g_likeAllowed = allowed.empty() || allowed.find("user-library-modify") != std::string::npos;
    return root["access_token"].text;
}

// Asks Spotify things as you, and takes care of the access token. Only used by the
// queue thread.
class SpotifySession {
public:
    QueueState state = QueueState::Failed; // why the last question had no answer

    // Returns false if you're not connected.
    bool begin() {
        std::string old = refresh;
        readLogin();
        if (refresh != old) access.clear(); // you connected again: the old one may do less
        state = client.empty() || refresh.empty() ? QueueState::NotConnected : QueueState::Failed;
        return state != QueueState::NotConnected;
    }

    int ask(const wchar_t* verb, const std::string& path, const std::string& body, std::string& answer) {
        int status = 0;
        for (int attempt = 0; attempt < 2; attempt++) {
            if (access.empty() || GetTickCount64() >= accessUntil) {
                access = askToken("grant_type=refresh_token&refresh_token=" + refresh + "&client_id=" + client, status);
                accessUntil = GetTickCount64() + 50 * 60 * 1000; // it works for an hour
                if (access.empty()) {
                    // 400 means that the login was withdrawn or is too old.
                    if (status == 400) state = QueueState::NotConnected;
                    return 0;
                }
                readLogin(); // there may be a new refresh token
            }
            status = askWebsite(verb, L"api.spotify.com", widen(path).c_str(),
                                L"Authorization: Bearer " + widen(access) + L"\r\nContent-Type: application/json\r\n",
                                body, answer);
            if (status != 401) return status;
            access.clear(); // the token was refused: get a new one and try again
        }
        return status;
    }

private:
    void readLogin() {
        AcquireSRWLockShared(&g_spotifyLock);
        client = g_clientId;
        refresh = g_refreshToken;
        ReleaseSRWLockShared(&g_spotifyLock);
    }

    std::string client, refresh, access;
    ULONGLONG accessUntil = 0;
};

// ---------- Spotify's playlists ----------

struct Playlist {
    std::string id;
    std::wstring name;
};

constexpr size_t MAX_PLAYLISTS = 5; // how many you played last we remember

std::vector<Playlist> loadPlaylists() {
    std::vector<Playlist> playlists;
    for (size_t i = 0; i < MAX_PLAYLISTS; i++) {
        wchar_t text[400] = L"";
        GetPrivateProfileStringW(L"Playlists", std::to_wstring(i + 1).c_str(), L"", text, ARRAYSIZE(text), SETTINGS_FILE);
        std::wstring line = text; // like 37i9dQZF1DX|My playlist
        size_t bar = line.find(L'|');
        if (bar != std::wstring::npos) playlists.push_back({narrow(line.substr(0, bar)), line.substr(bar + 1)});
    }
    return playlists;
}

void savePlaylists(const std::vector<Playlist>& playlists) {
    for (size_t i = 0; i < MAX_PLAYLISTS; i++) {
        writeText(L"Playlists", std::to_wstring(i + 1).c_str(),
                  i < playlists.size() ? widen(playlists[i].id) + L"|" + playlists[i].name : L"");
    }
}

// "spotify:playlist:abc" gives "abc". Anything else, like an album, gives nothing.
std::string playlistId(const std::string& uri) {
    const std::string start = "spotify:playlist:";
    if (uri.compare(0, start.size(), start) != 0) return "";
    std::string id = uri.substr(start.size());
    for (char c : id) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) return "";
    }
    return id;
}

// Spotify tells which songs you played last, and from which playlist. That's only 50
// songs, so we remember older playlists ourselves. Returns true if the list changed.
bool updatePlaylists(std::vector<Playlist>& playlists, const std::string& answer) {
    Json root;
    if (!JsonReader(answer).read(root)) return false;
    std::vector<std::string> ids; // the last played one first
    auto add = [&](const std::string& id) {
        if (!id.empty() && ids.size() < MAX_PLAYLISTS && std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
    };
    for (const Json& item : root["items"].items) add(playlistId(item["context"]["uri"].text));
    for (const Playlist& known : playlists) add(known.id);

    std::vector<Playlist> updated;
    bool changed = ids.size() != playlists.size();
    for (size_t i = 0; i < ids.size(); i++) {
        changed = changed || playlists[i].id != ids[i];
        std::wstring name;
        for (const Playlist& known : playlists) {
            if (known.id == ids[i]) name = known.name;
        }
        updated.push_back({ids[i], name});
    }
    playlists = updated;
    return changed;
}

// Gets one page of your own and saved playlists. Returns how many were on it.
size_t readLibrary(const std::string& answer, std::vector<Playlist>& library) {
    Json root;
    if (!JsonReader(answer).read(root)) return 0;
    for (const Json& item : root["items"].items) {
        std::string id = playlistId("spotify:playlist:" + item["id"].text);
        if (!id.empty()) library.push_back({id, widen(item["name"].text)});
    }
    return root["items"].items.size();
}

// The ones you played last come first, and then the rest in Spotify's order.
std::vector<Playlist> allPlaylists(const std::vector<Playlist>& played, const std::vector<Playlist>& library) {
    std::vector<Playlist> all = played;
    for (const Playlist& playlist : library) {
        bool known = false;
        for (size_t i = 0; i < played.size(); i++) {
            if (played[i].id != playlist.id) continue;
            known = true;
            if (!playlist.name.empty()) all[i].name = playlist.name; // you may have renamed it
        }
        if (!known) all.push_back(playlist);
    }
    return all;
}

bool samePlaylists(const std::vector<Playlist>& a, const std::vector<Playlist>& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const Playlist& x, const Playlist& y) {
        return x.id == y.id && x.name == y.name;
    });
}

// The Spotify app on this PC, or an empty text if Spotify doesn't see it.
std::string deviceId(const std::string& answer, const std::wstring& computer) {
    Json root;
    if (!JsonReader(answer).read(root)) return "";
    std::string other;
    for (const Json& device : root["devices"].items) {
        if (device["type"].text != "Computer") continue;
        if (lstrcmpiW(widen(device["name"].text).c_str(), computer.c_str()) == 0) return device["id"].text;
        if (other.empty()) other = device["id"].text;
    }
    return other;
}

void startPlaylist(SpotifySession& session, const std::string& id) {
    wchar_t computer[MAX_COMPUTERNAME_LENGTH + 1] = L"";
    DWORD size = ARRAYSIZE(computer);
    GetComputerNameW(computer, &size);
    std::string answer, body = "{\"context_uri\":\"spotify:playlist:" + id + "\"}";
    for (int i = 0; i < 12; i++) {
        std::string device;
        int status = session.ask(L"GET", "/v1/me/player/devices", "", answer);
        if (status == 200) device = deviceId(answer, computer);
        if (!device.empty()) {
            status = session.ask(L"PUT", "/v1/me/player/play?device_id=" + device, body, answer);
            if (status >= 200 && status < 300) return;
        }
        // Spotify is closed or was idle for long. This link opens it at the playlist;
        // then try again until it's ready.
        if (i == 0) {
            ShellExecuteW(nullptr, L"open", widen("spotify:playlist:" + id).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        if (session.state == QueueState::NotConnected) return;
        Sleep(1500);
    }
}

// ---------- album covers ----------

// Turns a JPEG into a small picture that we can draw.
HBITMAP decodeCover(const std::string& jpeg) {
    HBITMAP result = nullptr;
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, jpeg.size());
    if (!memory) return nullptr;
    void* target = GlobalLock(memory);
    if (target) memcpy(target, jpeg.data(), jpeg.size());
    GlobalUnlock(memory);
    Com<IStream> stream;
    if (target && SUCCEEDED(CreateStreamOnHGlobal(memory, FALSE, &stream.pointer))) {
        Gdiplus::Bitmap source(stream.pointer);
        Gdiplus::Bitmap small_(COVER_SIZE, COVER_SIZE, PixelFormat32bppRGB);
        Gdiplus::Graphics graphics(&small_);
        graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        if (source.GetLastStatus() == Gdiplus::Ok &&
            graphics.DrawImage(&source, 0, 0, COVER_SIZE, COVER_SIZE) == Gdiplus::Ok) {
            small_.GetHBITMAP(Gdiplus::Color(24, 24, 24), &result);
        }
    }
    if (stream.pointer) { // has to let go before we free the memory
        stream.pointer->Release();
        stream.pointer = nullptr;
    }
    GlobalFree(memory);
    return result;
}

HBITMAP downloadCover(const std::string& address) {
    const std::string start = "https://";
    size_t slash = address.find('/', start.size());
    if (address.compare(0, start.size(), start) != 0 || slash == std::string::npos) return nullptr;
    std::string host = address.substr(start.size(), slash - start.size());
    // Only from Spotify's own servers.
    bool trusted = false;
    for (const std::string& end : {std::string(".scdn.co"), std::string(".spotifycdn.com")}) {
        trusted = trusted || (host.size() > end.size() && host.compare(host.size() - end.size(), end.size(), end) == 0);
    }
    std::string answer;
    if (!trusted || askWebsite(L"GET", widen(host).c_str(), widen(address.substr(slash)).c_str(), L"", "", answer) != 200 ||
        answer.empty()) return nullptr;
    return decodeCover(answer);
}

// ---------- the thread that talks to Spotify ----------

// Spotify can't jump to a song in the queue, so press "next" until it's there.
bool skipTo(SpotifySession& session, const QueuedSong& song) {
    std::string answer;
    if (session.ask(L"GET", "/v1/me/player/queue", "", answer) != 200) return false;
    QueuedSong current;
    const std::vector<QueuedSong> songs = songsFromQueue(answer, current); // the menu can be a little behind
    size_t place = 0;
    while (place < songs.size() && (songs[place].title != song.title || songs[place].artist != song.artist)) place++;
    if (place == songs.size()) return current.title == song.title && current.artist == song.artist;
    for (size_t i = 0; i <= place; i++) {
        if (i > 0) Sleep(300); // otherwise Spotify can miss one
        const int status = session.ask(L"POST", "/v1/me/player/next", "", answer);
        if (status < 200 || status >= 300) return false;
    }
    return true;
}

bool setLiked(SpotifySession& session, const std::string& uri, bool like) {
    std::string answer;
    int status = session.ask(like ? L"PUT" : L"DELETE", libraryPath("", uri), "", answer);
    return status >= 200 && status < 300;
}

int askLiked(SpotifySession& session, const std::string& uri) {
    std::string answer;
    Json list;
    if (uri.empty() || !g_likeAllowed) return -1;
    if (session.ask(L"GET", libraryPath("/contains", uri), "", answer) != 200 ||
        !JsonReader(answer).read(list) || list.items.size() != 1) return -1;
    return list.items[0].text == "true" ? 1 : 0;
}

// The name of the playlist that is playing, or an empty text. "known" are the ones
// we have a name of, and "asked" remembers the names of others.
std::wstring playingFrom(SpotifySession& session, const std::vector<Playlist>& known, std::vector<Playlist>& asked) {
    std::string answer;
    Json player;
    if (session.ask(L"GET", "/v1/me/player", "", answer) != 200 || !JsonReader(answer).read(player)) return L"";
    const std::string id = playlistId(player["context"]["uri"].text);
    if (id.empty()) return L""; // an album, an artist or your liked songs
    for (const std::vector<Playlist>* list : {&known, static_cast<const std::vector<Playlist>*>(&asked)}) {
        for (const Playlist& playlist : *list) {
            if (playlist.id == id && !playlist.name.empty()) return playlist.name;
        }
    }
    int status = session.ask(L"GET", "/v1/playlists/" + id + "?fields=name", "", answer);
    if (status != 200 && status != 404) return L""; // try again next time
    Json details;
    std::wstring name;
    if (status == 200 && JsonReader(answer).read(details)) name = widen(details["name"].text);
    if (name.empty()) name = L"Playlist by Spotify"; // it hides the names of some it makes itself
    asked.push_back({id, name});
    return name;
}

DWORD WINAPI queueThread(void*) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SpotifySession session;
    std::vector<Playlist> playlists = loadPlaylists();
    std::vector<std::string> covers; // the addresses of the covers we already sent
    std::vector<Playlist> library, shown = playlists, asked;
    ULONGLONG checkedAt = 0, libraryAt = 0;
    bool skipFailed = false;
    while (true) {
        WaitForSingleObject(g_queueWork, INFINITE);
        ResetEvent(g_queueWork);
        bool connected = session.begin();
        if (g_justConnected.exchange(false)) checkedAt = libraryAt = 0;

        AcquireSRWLockExclusive(&g_spotifyLock);
        std::string play;
        play.swap(g_playRequest);
        QueuedSong skip;
        std::swap(skip, g_skipRequest);
        std::vector<LikeRequest> likes;
        likes.swap(g_likeRequests);
        const int likesDone = g_likesMade;
        const bool toggle = g_toggleLike;
        const std::wstring likeTitle = g_likeTitle;
        g_toggleLike = false;
        ReleaseSRWLockExclusive(&g_spotifyLock);
        bool likeFailed = false;
        for (const LikeRequest& request : likes) {
            if (!connected || !setLiked(session, request.uri, request.like)) likeFailed = true;
        }
        if (!play.empty()) {
            if (connected) startPlaylist(session, play);
            SetEvent(g_queueWork); // now get its songs
            continue;
        }
        if (!skip.title.empty()) {
            skipFailed = !connected || !skipTo(session, skip);
            SetEvent(g_queueWork);
            continue;
        }

        auto* result = new QueueResult;
        std::string answer;
        if (connected && session.ask(L"GET", "/v1/me/player/queue", "", answer) == 200) {
            result->state = QueueState::Ready;
            result->songs = songsFromQueue(answer, result->current);
            for (int i = 0; toggle && i < 4 && !isSong(likeTitle, result->current.title); i++) {
                Sleep(700);
                if (session.ask(L"GET", "/v1/me/player/queue", "", answer) == 200) result->songs = songsFromQueue(answer, result->current);
            }
            result->playlist = playingFrom(session, shown, asked);
            result->liked = askLiked(session, result->current.uri);
            for (const LikeRequest& request : likes) { // Spotify may need a moment to know it
                if (!likeFailed && request.uri == result->current.uri) result->liked = request.like;
            }
            if (toggle) {
                result->toggled = result->liked >= 0 && setLiked(session, result->current.uri, result->liked == 0);
                if (result->toggled) result->liked = result->liked == 0;
                else likeFailed = true;
            }
        } else {
            result->state = session.state;
            likeFailed = likeFailed || toggle;
        }
        result->likesDone = likesDone;
        result->likeFailed = likeFailed;
        result->skipFailed = skipFailed;
        skipFailed = false;
        bool ready = result->state == QueueState::Ready;
        // Also the cover of the next song, so that it's already there when you skip.
        std::vector<std::string> wanted = {result->current.cover};
        if (!result->songs.empty()) wanted.push_back(result->songs[0].cover);
        if (!PostMessageW(g_window, WM_QUEUE, 0, reinterpret_cast<LPARAM>(result))) delete result;

        for (const std::string& address : wanted) {
            if (address.empty() || std::find(covers.begin(), covers.end(), address) != covers.end()) continue;
            HBITMAP picture = downloadCover(address);
            if (!picture) continue;
            covers.push_back(address);
            if (covers.size() > MAX_COVERS) covers.erase(covers.begin()); // like the main thread does
            auto* cover = new Cover{address, picture};
            if (!PostMessageW(g_window, WM_COVER, 0, reinterpret_cast<LPARAM>(cover))) {
                DeleteObject(picture);
                delete cover;
            }
        }

        // The playlists don't change that often.
        if (!ready || (checkedAt != 0 && GetTickCount64() - checkedAt < 30000)) continue;
        int status = session.ask(L"GET", "/v1/me/player/recently-played?limit=50", "", answer);
        bool changed = g_playlistStatus.exchange(status) != status;
        // After an error it tries again the next time.
        if (status == 200) {
            checkedAt = GetTickCount64();
            changed = updatePlaylists(playlists, answer) || changed;
        }
        // All your playlists, at most once every 5 minutes. A page has 50 of them.
        if (libraryAt == 0 || GetTickCount64() - libraryAt >= 5 * 60 * 1000) {
            std::vector<Playlist> fresh;
            bool complete = false;
            for (int page = 0; page < 20 && !complete; page++) {
                if (session.ask(L"GET", "/v1/me/playlists?limit=50&offset=" + std::to_string(page * 50), "", answer) != 200) break;
                complete = readLibrary(answer, fresh) < 50;
            }
            if (complete || !fresh.empty()) {
                library = fresh;
                libraryAt = GetTickCount64();
            }
        }

        std::vector<Playlist> all = allPlaylists(playlists, library);
        for (size_t i = 0; i < playlists.size(); i++) {
            std::wstring& name = all[i].name;
            Json details;
            if (name.empty() &&
                session.ask(L"GET", "/v1/playlists/" + playlists[i].id + "?fields=name", "", answer) == 200 &&
                JsonReader(answer).read(details)) name = widen(details["name"].text);
            // Spotify hides the names of some playlists it makes itself.
            if (name.empty()) name = L"Playlist by Spotify";
            if (name != playlists[i].name) {
                playlists[i].name = name;
                changed = true;
            }
        }
        if (changed) savePlaylists(playlists);
        if (!changed && samePlaylists(all, shown)) continue;
        shown = all;
        auto* copy = new std::vector<Playlist>(all);
        if (!PostMessageW(g_window, WM_PLAYLISTS, 0, reinterpret_cast<LPARAM>(copy))) delete copy;
    }
}

// ---------- Spotify's queue: logging in ----------

std::string base64Url(const BYTE* data, size_t size) {
    const char* letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string result;
    for (size_t i = 0; i < size; i += 3) {
        unsigned bits = data[i] << 16 | (i + 1 < size ? data[i + 1] << 8 : 0) | (i + 2 < size ? data[i + 2] : 0);
        result += letters[bits >> 18 & 63];
        result += letters[bits >> 12 & 63];
        if (i + 1 < size) result += letters[bits >> 6 & 63];
        if (i + 2 < size) result += letters[bits & 63];
    }
    return result;
}

bool sha256(const std::string& text, BYTE (&hash)[32]) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE handle = nullptr;
    bool ok = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0 &&
              BCryptCreateHash(algorithm, &handle, nullptr, 0, nullptr, 0, 0) >= 0 &&
              BCryptHashData(handle, reinterpret_cast<BYTE*>(const_cast<char*>(text.data())),
                             static_cast<ULONG>(text.size()), 0) >= 0 &&
              BCryptFinishHash(handle, hash, 32, 0) >= 0;
    if (handle) BCryptDestroyHash(handle);
    if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    return ok;
}

// Takes one value out of "GET /callback?code=abc&state=xyz HTTP/1.1".
std::string valueFromRequest(const std::string& request, const std::string& name) {
    size_t lineEnd = request.find_first_of("\r\n");
    std::string line = request.substr(0, lineEnd);
    for (const char* before : {"?", "&"}) {
        size_t start = line.find(before + name + "=");
        if (start == std::string::npos) continue;
        start += name.size() + 2;
        return line.substr(start, line.find_first_of("& ", start) - start);
    }
    return "";
}

// Waits (at most 3 minutes) until your browser comes back from Spotify, and
// returns the code that Spotify gave it.
std::string waitForBrowser(SOCKET server, const std::string& state) {
    ULONGLONG end = GetTickCount64() + 180000;
    while (GetTickCount64() < end) {
        fd_set waiting;
        FD_ZERO(&waiting);
        FD_SET(server, &waiting);
        timeval second = {1, 0};
        if (select(0, &waiting, nullptr, nullptr, &second) <= 0) continue;
        SOCKET browser = accept(server, nullptr, nullptr);
        if (browser == INVALID_SOCKET) continue;
        DWORD timeout = 3000;
        setsockopt(browser, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
        char buffer[4096];
        int length = recv(browser, buffer, sizeof(buffer), 0);
        std::string request(buffer, length > 0 ? length : 0);
        bool callback = request.compare(0, 14, "GET /callback?") == 0;
        // Check that this is the answer to our own question.
        bool ours = callback && valueFromRequest(request, "state") == state;
        std::string code = ours ? valueFromRequest(request, "code") : "";

        std::string page = !code.empty() ? "<h2>Done! You can close this tab.</h2>"
                                         : "<h2>That didn't work. Go back to CTools and try again.</h2>";
        std::string answer = std::string(callback ? "HTTP/1.1 200 OK" : "HTTP/1.1 404 Not Found") +
                             "\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\nContent-Length: " +
                             std::to_string(page.size()) + "\r\n\r\n" + page;
        send(browser, answer.data(), static_cast<int>(answer.size()), 0);
        shutdown(browser, SD_SEND);
        closesocket(browser);
        if (ours) return code; // empty if you clicked Cancel
    }
    return "";
}

bool logIn(const std::string& client) {
    // PKCE: we send Spotify the hash of a secret first and the secret itself later.
    // So a code that someone else catches is useless.
    BYTE random[64], hash[32];
    if (BCryptGenRandom(nullptr, random, sizeof(random), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return false;
    std::string secret = base64Url(random, 48), state = toHex(random + 48, 16);
    if (!sha256(secret, hash)) return false;

    WSADATA data;
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return false;
    std::string code;
    SOCKET server = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (server != INVALID_SOCKET) {
        sockaddr_in address = {};
        address.sin_family = AF_INET;
        address.sin_port = htons(LOGIN_PORT);
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // only this PC can connect
        if (bind(server, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 && listen(server, 5) == 0) {
            std::string url = "https://accounts.spotify.com/authorize?response_type=code&client_id=" + client +
                              "&scope=user-read-playback-state%20user-read-currently-playing"
                              "%20user-read-recently-played%20user-modify-playback-state%20user-library-read%20user-library-modify"
                              "%20playlist-read-private%20playlist-read-collaborative&redirect_uri=" + REDIRECT +
                              "&code_challenge_method=S256&code_challenge=" + base64Url(hash, 32) + "&state=" + state;
            ShellExecuteW(nullptr, L"open", widen(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            code = waitForBrowser(server, state);
        }
        closesocket(server);
    }
    WSACleanup();
    if (code.empty()) return false;

    int status = 0;
    return !askToken("grant_type=authorization_code&code=" + code + "&redirect_uri=" + REDIRECT +
                     "&client_id=" + client + "&code_verifier=" + secret, status).empty();
}

DWORD WINAPI loginThread(void*) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    AcquireSRWLockShared(&g_spotifyLock);
    std::string client = g_clientId;
    ReleaseSRWLockShared(&g_spotifyLock);
    bool ok = logIn(client);
    g_loggingIn = false;
    PostMessageW(g_window, WM_LOGIN, ok, 0);
    return 0;
}

// ---------- searching with Everything ----------

// Everything (voidtools.com) keeps a list of all files on your PC and answers
// immediately. We send it a question and it sends the results back. Without
// Everything, the search bar only does math.

constexpr int SEARCH_BAR = 44;
constexpr int SEARCH_ROW = 28;
constexpr int SEARCH_ROWS = 8;
constexpr UINT_PTR SEARCH_TIMER = 1; // a timer of the search window itself

// What Everything expects and sends back. All numbers are 4 bytes.
constexpr DWORD EVERYTHING_QUERY = 18;
constexpr DWORD EVERYTHING_FULL_PATH = 4;
constexpr DWORD EVERYTHING_NEWEST_FIRST = 14;
struct EverythingQuery {
    DWORD replyWindow, replyId, flags, offset, maximum, wanted, sorting; // then the text
};
struct EverythingList {
    DWORD total, count, offset, wanted, sorting; // then an EverythingItem for each result
};
struct EverythingItem {
    DWORD flags, dataOffset; // the data is the length, and then the path
};

struct SearchResult {
    std::wstring path;
    bool folder;
};

HWND g_search = nullptr;
HWND g_searchBox = nullptr;
WNDPROC g_searchBoxProc = nullptr;
bool g_searchOn = false;      // Everything is running
bool g_everythingStarting = false; // we started it, so it may still come
bool g_searchFocused = false; // you are typing in the search bar
bool g_ctrlCombo = false;     // you used Ctrl for something like Ctrl+V
HWND g_focusBefore = nullptr; // the window you were in before the menu
std::vector<SearchResult> g_results;
int g_resultRow = 0;
DWORD g_queryId = 0;
bool g_searchWaits = false;   // you typed something that isn't looked up yet
std::wstring g_searchText;    // the text that the results belong to

void closeMenu();
void showSearch();

HWND everythingWindow() {
    for (const wchar_t* name : {L"EVERYTHING_TASKBAR_NOTIFICATION", L"EVERYTHING_TASKBAR_NOTIFICATION_(1.5a)"}) {
        HWND window = FindWindowW(name, nullptr);
        if (window) return window;
    }
    return nullptr;
}

std::wstring everythingPath() {
    for (int place : {CSIDL_PROGRAM_FILES, CSIDL_PROGRAM_FILESX86}) {
        wchar_t folder[MAX_PATH] = L"";
        if (FAILED(SHGetFolderPathW(nullptr, place, nullptr, 0, folder))) continue;
        for (const wchar_t* file : {L"\\Everything\\Everything.exe", L"\\Everything 1.5a\\Everything64.exe"}) {
            std::wstring path = std::wstring(folder) + file;
            if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return path;
        }
    }
    return L"";
}

// Checked every time the menu opens. The search bar only shows if Everything is
// really running, because without it a search finds nothing.
void checkEverything() {
    g_searchOn = everythingWindow() != nullptr;
    g_everythingStarting = false;
    if (g_searchOn) return;
    std::wstring path = everythingPath();
    if (path.empty()) return;
    g_everythingStarting = true; // installed but not running: start it without its window
    ShellExecuteW(nullptr, L"open", path.c_str(), L"-startup", nullptr, SW_SHOWNORMAL);
}

// ---------- math in the search bar ----------

// One line above the files. Enter copies its text.
struct Answer {
    std::wstring text;
    double number = 0;     // for "ans"
    bool isColor = false;
    COLORREF color = 0;
};

double g_lastAnswer = 0;   // the last one you copied

// Reads something like "2 * (3 + 4)^2" from left to right.
class Calculator {
public:
    bool calculated = false; // there was something to do, so it isn't just a number
    bool otherBase = false;  // you typed a hexadecimal or binary number
    bool comma = false;      // you write 3,5 instead of 3.5

    explicit Calculator(const std::wstring& source) : text(source) {}

    bool run(double& result) {
        Value value;
        if (!sum(value, 0)) return false;
        skipSpaces();
        result = value.number;
        return at == text.size() && std::isfinite(result);
    }

private:
    struct Value {
        double number = 0;
        bool percent = false; // 10% is 0.1, but "50 + 10%" is 55
    };
    std::wstring text;
    size_t at = 0;

    static bool isDigit(wchar_t c) { return c >= L'0' && c <= L'9'; }
    static int digitOf(wchar_t c) {
        return isDigit(c) ? c - L'0' : c >= L'a' && c <= L'f' ? c - L'a' + 10 : 99;
    }
    wchar_t peek(size_t further = 0) const { return at + further < text.size() ? text[at + further] : L'\0'; }
    void skipSpaces() {
        while (peek() == L' ') at++;
    }
    bool take(wchar_t c) {
        skipSpaces();
        if (peek() != c) return false;
        at++;
        return true;
    }
    bool takeWord(const wchar_t* word) {
        skipSpaces();
        const size_t length = lstrlenW(word);
        if (text.compare(at, length, word) != 0 || (peek(length) >= L'a' && peek(length) <= L'z')) return false;
        at += length;
        return true;
    }

    bool sum(Value& left, int depth) {
        if (depth > 40 || !product(left, depth)) return false;
        while (true) {
            int sign = take(L'+') ? 1 : take(L'-') ? -1 : 0;
            if (sign == 0) return true;
            Value right;
            if (!product(right, depth)) return false;
            left.number += sign * (right.percent ? left.number * right.number : right.number);
            left.percent = false;
            calculated = true;
        }
    }

    bool product(Value& left, int depth) {
        if (!signedValue(left, depth)) return false;
        while (true) {
            bool divide = false;
            if (take(L'/') || take(L'\u00F7')) divide = true;
            else if (!take(L'*') && !take(L'\u00D7') && !take(L'x') && !takeWord(L"of")) {
                skipSpaces();
                if (peek() != L'(') return true; // 2(3 + 4) is a product too
            }
            Value right;
            if (!signedValue(right, depth)) return false;
            left.number = divide ? left.number / right.number : left.number * right.number;
            left.percent = false;
            calculated = true;
        }
    }

    bool signedValue(Value& value, int depth) {
        if (depth > 40) return false;
        if (take(L'-')) {
            if (!signedValue(value, depth + 1)) return false;
            value.number = -value.number;
            return true;
        }
        return power(value, depth);
    }

    bool power(Value& value, int depth) {
        if (!single(value, depth)) return false;
        if (take(L'^')) {
            Value exponent;
            if (!signedValue(exponent, depth + 1)) return false; // 2^3^2 is 2^9
            value.number = std::pow(value.number, exponent.number);
            value.percent = false;
            calculated = true;
        }
        return true;
    }

    bool single(Value& value, int depth) {
        skipSpaces();
        if (take(L'(')) {
            if (!sum(value, depth + 1) || !take(L')')) return false;
            value.percent = false;
        } else if (takeWord(L"sqrt")) {
            if (!single(value, depth + 1)) return false;
            value.number = std::sqrt(value.number);
            calculated = true;
        } else if (takeWord(L"pi")) {
            value.number = 3.14159265358979323846;
        } else if (takeWord(L"ans")) {
            value.number = g_lastAnswer;
        } else if (!number(value.number)) {
            return false;
        }
        if (take(L'%')) {
            value.number /= 100;
            value.percent = true;
        }
        return true;
    }

    bool number(double& result) {
        const int base = peek() == L'0' && peek(1) == L'x' ? 16 : peek() == L'0' && peek(1) == L'b' ? 2 : 10;
        if (base != 10 && digitOf(peek(2)) < base) {
            result = 0;
            for (at += 2; digitOf(peek()) < base; at++) result = result * base + digitOf(peek());
            otherBase = true;
            return true;
        }
        std::string digits;
        bool point = false, any = false;
        for (; isDigit(peek()) || peek() == L'.' || peek() == L','; at++) {
            if (isDigit(peek())) {
                digits += static_cast<char>(peek());
                any = true;
                continue;
            }
            if (point) return false; // 1.2.3 is a version, not a number
            point = true;
            if (peek() == L',') comma = true;
            digits += '.';
        }
        result = std::strtod(digits.c_str(), nullptr);
        return any;
    }
};

bool isWhole(double number) { return number >= 0 && number <= 9007199254740992.0 && std::floor(number) == number; }

std::wstring numberText(double number, bool comma) {
    char text[64];
    if (number == 0) number = 0; // not "-0"
    std::snprintf(text, sizeof(text), std::fabs(number) < 1e15 && std::floor(number) == number ? "%.0f" : "%.12g", number);
    std::wstring result = widen(text);
    if (comma) std::replace(result.begin(), result.end(), L'.', L',');
    return result;
}

std::wstring baseText(double number, unsigned base) {
    unsigned long long rest = static_cast<unsigned long long>(number);
    std::wstring digits;
    do {
        digits.insert(digits.begin(), L"0123456789ABCDEF"[rest % base]);
        rest /= base;
    } while (rest > 0);
    return (base == 16 ? L"0x" : L"0b") + digits;
}

// 2024-12-28, 28/12/2024 and 28-12 (without spaces) are dates that you search for.
bool looksLikeDate(const std::wstring& text) {
    std::vector<int> parts = {0};
    wchar_t separator = 0;
    for (wchar_t c : text) {
        if (c >= L'0' && c <= L'9') { parts.back()++; continue; }
        if ((c != L'-' && c != L'/') || (separator && c != separator) || parts.back() == 0) return false;
        separator = c;
        parts.push_back(0);
    }
    if (parts.size() == 3) return (parts[0] == 4 || parts[2] == 4) && parts[1] <= 2;
    return parts.size() == 2 && separator == L'-' && parts[0] == 4 && parts[1] == 2; // 2024-12
}

// #A413E1, #fff, rgb(164, 19, 225) or 164, 19, 225.
bool readColorText(const std::wstring& text, COLORREF& color, bool& wasHex) {
    wasHex = !text.empty() && text[0] == L'#';
    if (wasHex) {
        std::wstring digits;
        for (wchar_t c : text.substr(1)) {
            if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f'))) return false;
            digits += c;
            if (text.size() == 4) digits += c; // #fff is short for #ffffff
        }
        if (digits.size() != 6) return false;
        const unsigned long value = std::wcstoul(digits.c_str(), nullptr, 16);
        color = RGB(value >> 16 & 255, value >> 8 & 255, value & 255);
        return true;
    }
    std::wstring inside = text;
    if (inside.compare(0, 4, L"rgb(") == 0 && inside.back() == L')') inside = inside.substr(4, inside.size() - 5);
    int values[3] = {}, count = 0, digits = 0;
    for (wchar_t c : inside + L",") {
        if (c == L' ') continue;
        if (c == L',') {
            if (digits == 0 || count == 3 || values[count] > 255) return false;
            count++;
            digits = 0;
        } else {
            if (c < L'0' || c > L'9' || count == 3 || ++digits > 3) return false;
            values[count] = values[count] * 10 + (c - L'0');
        }
    }
    if (count != 3) return false;
    color = RGB(values[0], values[1], values[2]);
    return true;
}

std::wstring colorCode(COLORREF color, bool rgb);

// What you typed, worked out. Empty if it's just something to search for.
std::vector<Answer> calculate(std::wstring text) {
    for (wchar_t& c : text) {
        if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
    }
    while (!text.empty() && (text.back() == L' ' || text.back() == L'=')) text.pop_back();
    const size_t start = text.find_first_not_of(L" =");
    if (start == std::wstring::npos || text.size() > 200) return {};
    text = text.substr(start);

    auto answer = [](const std::wstring& line, double number) {
        Answer result;
        result.text = line;
        result.number = number;
        return result;
    };
    COLORREF color = 0;
    bool wasHex = false;
    if (readColorText(text, color, wasHex)) {
        Answer result = answer(colorCode(color, wasHex), 0);
        result.isColor = true;
        result.color = color;
        return {result};
    }
    if (looksLikeDate(text)) return {};

    unsigned target = 0; // "255 to hex"
    const struct { const wchar_t* word; unsigned base; } bases[] = {
        {L"hex", 16}, {L"bin", 2}, {L"binary", 2}, {L"dec", 10}, {L"decimal", 10}};
    for (const auto& base : bases) {
        for (const wchar_t* between : {L" to ", L" in ", L" as "}) {
            const std::wstring end = std::wstring(between) + base.word;
            if (target != 0 || text.size() <= end.size() ||
                text.compare(text.size() - end.size(), end.size(), end) != 0) continue;
            text.resize(text.size() - end.size());
            target = base.base;
        }
    }

    Calculator calculator(text);
    double number = 0;
    if (!calculator.run(number) || (!calculator.calculated && !calculator.otherBase && target == 0)) return {};
    const std::wstring decimal = numberText(number, calculator.comma);
    if (target == 16 || target == 2) {
        if (!isWhole(number)) return {};
        return {answer(baseText(number, target), number)};
    }
    std::vector<Answer> answers = {answer(decimal, number)};
    if (calculator.otherBase && target == 0 && isWhole(number)) {
        answers.push_back(answer(baseText(number, 16), number));
        answers.push_back(answer(baseText(number, 2), number));
    }
    return answers;
}

std::vector<Answer> g_answers;

void updateAnswers() {
    wchar_t text[300] = L"";
    GetWindowTextW(g_searchBox, text, ARRAYSIZE(text));
    g_answers = calculate(text);
}

int searchRows() { return static_cast<int>(g_answers.size() + g_results.size()); }

void showSearch();
int searchBarTop();
int resultsTop();
int resultAt(int y);

int searchHeight() {
    int rows = searchRows();
    if (rows == 0 && !g_searchText.empty()) rows = 1; // "Nothing found"
    return SEARCH_BAR + (rows > 0 ? rows * SEARCH_ROW + 8 : 0);
}

void sendSearch() {
    wchar_t text[300] = L"";
    GetWindowTextW(g_searchBox, text, ARRAYSIZE(text));
    g_queryId++; // answers to older questions are ignored
    updateAnswers();
    g_resultRow = 0;
    HWND everything = everythingWindow();
    if (!text[0] || !everything) {
        g_results.clear();
        g_searchText.clear();
        showSearch();
        return;
    }
    showSearch(); // the math doesn't have to wait for the files
    size_t textBytes = (lstrlenW(text) + 1) * sizeof(wchar_t);
    std::vector<BYTE> data(sizeof(EverythingQuery) + textBytes);
    EverythingQuery query = {static_cast<DWORD>(reinterpret_cast<UINT_PTR>(g_search)), g_queryId, 0, 0, 300,
                             EVERYTHING_FULL_PATH, EVERYTHING_NEWEST_FIRST};
    memcpy(data.data(), &query, sizeof(query));
    memcpy(data.data() + sizeof(query), text, textBytes);
    COPYDATASTRUCT message = {EVERYTHING_QUERY, static_cast<DWORD>(data.size()), data.data()};
    DWORD_PTR result = 0;
    SendMessageTimeoutW(everything, WM_COPYDATA, reinterpret_cast<WPARAM>(g_search),
                        reinterpret_cast<LPARAM>(&message), SMTO_ABORTIFHUNG, 200, &result);
}

// Programs and names that start with what you typed are most likely what you want.
int scoreOf(const SearchResult& result, const std::wstring& text) {
    std::wstring name = fileName(result.path);
    int score = 0;
    if (lstrcmpiW(name.substr(0, text.size()).c_str(), text.c_str()) == 0) score += 4;
    size_t dot = name.rfind(L'.');
    std::wstring bare = dot == std::wstring::npos ? name : name.substr(0, dot);
    if (lstrcmpiW(bare.c_str(), text.c_str()) == 0) score += 4;
    if (result.folder) score += 2;
    if (dot != std::wstring::npos && lstrcmpiW(name.c_str() + dot, L".exe") == 0) score += 2;
    if (result.path.find(L"\\Start Menu\\") != std::wstring::npos) return score + 6; // your programs
    for (const wchar_t* junk : {L"\\AppData\\", L":\\Windows\\", L"\\$Recycle.Bin\\", L"\\node_modules\\", L"\\.git\\"}) {
        if (result.path.find(junk) != std::wstring::npos) score -= 5;
    }
    return score;
}

// Reads the answer. It comes from another program, so check every number.
std::vector<SearchResult> readResults(const BYTE* data, size_t size) {
    std::vector<SearchResult> results;
    EverythingList list;
    if (size < sizeof(list)) return results;
    memcpy(&list, data, sizeof(list));
    for (DWORD i = 0; i < list.count; i++) {
        size_t at = sizeof(list) + static_cast<size_t>(i) * sizeof(EverythingItem);
        EverythingItem item;
        if (at + sizeof(item) > size) break;
        memcpy(&item, data + at, sizeof(item));
        DWORD length = 0;
        size_t start = static_cast<size_t>(item.dataOffset) + sizeof(length);
        if (start > size) break;
        memcpy(&length, data + item.dataOffset, sizeof(length));
        if (length > 32767 || start + length * sizeof(wchar_t) > size) break;
        std::wstring path(length, L'\0');
        if (length > 0) memcpy(&path[0], data + start, length * sizeof(wchar_t));
        results.push_back({path, (item.flags & 1) != 0});
    }
    return results;
}

void searchArrived(const COPYDATASTRUCT& message) {
    if (message.dwData != g_queryId || !g_mixerOpen) return;
    wchar_t text[300] = L"";
    GetWindowTextW(g_searchBox, text, ARRAYSIZE(text));
    g_searchText = text;
    g_results = readResults(static_cast<const BYTE*>(message.lpData), message.cbData);
    // With the same score, the newest stays first.
    std::stable_sort(g_results.begin(), g_results.end(), [](const SearchResult& a, const SearchResult& b) {
        return scoreOf(a, g_searchText) > scoreOf(b, g_searchText);
    });
    if (g_results.size() > SEARCH_ROWS) g_results.resize(SEARCH_ROWS);
    g_resultRow = 0;
    showSearch();
}

void moveResult(int steps) {
    int last = searchRows() - 1;
    if (last < 0) return;
    g_resultRow += steps;
    if (g_resultRow < 0) g_resultRow = 0;
    if (g_resultRow > last) g_resultRow = last;
    refresh(BLOCK_SEARCH);
}

// Opens a result, or with Ctrl the folder it is in.
bool copyText(const std::wstring& text);

void openResult(bool showInFolder) {
    if (g_resultRow < 0 || g_resultRow >= searchRows()) return;
    const int answers = static_cast<int>(g_answers.size());
    if (g_resultRow < answers) {
        const Answer answer = g_answers[g_resultRow];
        if (!copyText(answer.text)) return;
        if (!answer.isColor) g_lastAnswer = answer.number;
        closeMenu(); // you go back to where you were, so you can paste it right away
        return;
    }
    std::wstring path = g_results[g_resultRow - answers].path;
    if (showInFolder) {
        ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"/select,\"" + path + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
    } else {
        ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    g_searchFocused = false; // don't go back to the old window: you want to see this one
    closeMenu();
}

void focusSearch() {
    activateWindow(g_search);
    SetFocus(g_searchBox);
    g_searchFocused = GetForegroundWindow() == g_search;
    g_ctrlCombo = true; // letting go of the Ctrl that brought you here isn't a new tap
}

void leaveSearch() {
    if (!g_searchFocused) return;
    g_searchFocused = false;
    if (g_focusBefore) SetForegroundWindow(g_focusBefore);
}

HFONT searchFont() {
    static HFONT font = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                    ANTIALIASED_QUALITY, 0, L"Segoe UI");
    return font;
}

bool g_caretOn = true; // it blinks
constexpr UINT_PTR CARET_TIMER = 2;

// Windows doesn't draw text boxes in see-through windows. So the real one only does
// the typing, and this shows what's in it.
void drawTyped(HDC dc, int top) {
    const RECT area = {18, top + 12, MIXER_WIDTH - 18, top + 33};
    fill(dc, {10, top + 7, MIXER_WIDTH - 10, top + 37}, TEXT_BOX);
    SetBkMode(dc, TRANSPARENT);
    wchar_t buffer[300] = L"";
    GetWindowTextW(g_searchBox, buffer, ARRAYSIZE(buffer));
    std::wstring text = buffer;
    if (text.empty()) {
        drawText(dc, searchFont(), RGB(140, 140, 140), g_searchOn ? L"Search or calculate" : L"Calculate something",
                 {area.left + 3, area.top, area.right, area.bottom}, DT_LEFT);
    }
    // A long text can be scrolled to the side.
    const size_t hidden = (std::min)(static_cast<size_t>(SendMessageW(g_searchBox, EM_GETFIRSTVISIBLELINE, 0, 0)), text.size());
    text = text.substr(hidden);
    SelectObject(dc, searchFont());
    auto xOf = [&](DWORD letter) { // where this letter starts
        const size_t count = letter <= hidden ? 0 : (std::min)(static_cast<size_t>(letter) - hidden, text.size());
        SIZE size = {};
        GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(count), &size);
        return (std::min)(static_cast<int>(area.left + size.cx), static_cast<int>(area.right));
    };
    DWORD from = 0, to = 0; // what you selected
    SendMessageW(g_searchBox, EM_GETSEL, reinterpret_cast<WPARAM>(&from), reinterpret_cast<LPARAM>(&to));
    if (g_searchFocused && from < to) fill(dc, {xOf(from), area.top, xOf(to), area.bottom}, RGB(50, 95, 165));
    RECT place = area;
    SetTextColor(dc, RGB(255, 255, 255));
    if (!text.empty()) DrawTextW(dc, text.c_str(), -1, &place, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
    if (g_searchFocused && g_caretOn && from == to) {
        const int x = xOf(to);
        fill(dc, {x, area.top + 1, x + 1, area.bottom - 1}, RGB(255, 255, 255));
    }
}

void drawSearch(HDC dc) {
    static HFONT font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                    ANTIALIASED_QUALITY, 0, L"Segoe UI");
    const COLORREF white = RGB(255, 255, 255), grey = RGB(160, 160, 160);
    fill(dc, {0, 0, MIXER_WIDTH, searchHeight()}, BACKGROUND);
    drawTyped(dc, searchBarTop());
    SetBkMode(dc, TRANSPARENT);
    int y = resultsTop();
    int row = 0;
    for (const Answer& answer : g_answers) {
        if (row == g_resultRow) {
            fill(dc, {6, y + 1, MIXER_WIDTH - 6, y + SEARCH_ROW - 1}, RGB(60, 60, 60));
            drawText(dc, font, grey, L"Enter copies it", {MIXER_WIDTH - 130, y, MIXER_WIDTH - 14, y + SEARCH_ROW}, DT_RIGHT | DT_VCENTER);
        }
        int left = 16;
        if (answer.isColor) {
            fill(dc, {16, y + 6, 32, y + 22}, answer.color);
            left = 42;
        }
        drawText(dc, font, white, (L"= " + answer.text).c_str(), {left, y, MIXER_WIDTH - 140, y + SEARCH_ROW}, DT_LEFT | DT_VCENTER);
        row++;
        y += SEARCH_ROW;
    }
    if (g_results.empty()) {
        if (row == 0 && !g_searchText.empty()) {
            drawText(dc, font, grey, L"Nothing found", {16, y, MIXER_WIDTH - 16, y + SEARCH_ROW}, DT_LEFT | DT_VCENTER);
        }
        return;
    }
    for (const SearchResult& result : g_results) {
        const std::wstring& path = result.path;
        std::wstring name = fileName(path);
        if (row == g_resultRow) fill(dc, {6, y + 1, MIXER_WIDTH - 6, y + SEARCH_ROW - 1}, RGB(60, 60, 60));
        drawText(dc, font, white, name.empty() ? path.c_str() : name.c_str(), {16, y, 210, y + SEARCH_ROW}, DT_LEFT | DT_VCENTER);
        drawText(dc, font, grey, path.c_str(), {220, y, MIXER_WIDTH - 14, y + SEARCH_ROW}, DT_LEFT | DT_VCENTER);
        row++;
        y += SEARCH_ROW;
    }
}


// The text box itself: a few keys do something special.
LRESULT CALLBACK searchBoxProc(HWND box, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_SETFOCUS:
        g_searchFocused = true;
        SetTimer(g_search, CARET_TIMER, 530, nullptr);
        break;
    case WM_KILLFOCUS:
        KillTimer(g_search, CARET_TIMER);
        break;
    case WM_KEYDOWN: {
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (ctrl && wParam != VK_CONTROL) g_ctrlCombo = true;
        if (wParam == VK_RETURN) {
            if (g_searchWaits) { // you pressed it right after typing
                updateAnswers();
                g_resultRow = 0;
            }
            openResult(ctrl);
            return 0;
        }
        if (wParam == VK_ESCAPE) { closeMenu(); return 0; }
        if (wParam == VK_DOWN)   { moveResult(1); return 0; }
        if (wParam == VK_UP)     { moveResult(-1); return 0; }
        break;
    }
    case WM_CHAR:
        // Otherwise Windows beeps, or types a strange character for Ctrl+Backspace.
        if (wParam == VK_RETURN || wParam == 10 || wParam == VK_ESCAPE || wParam == VK_TAB || wParam == 127) return 0;
        break;
    }
    const LRESULT result = CallWindowProcW(g_searchBoxProc, box, message, wParam, lParam);
    const bool typed = message == WM_KEYDOWN || message == WM_CHAR || message == WM_SETTEXT || message == WM_PASTE;
    const bool clicked = message >= WM_LBUTTONDOWN && message <= WM_LBUTTONDBLCLK;
    if (typed || clicked || message == WM_SETFOCUS || (message == WM_MOUSEMOVE && (wParam & MK_LBUTTON))) {
        g_caretOn = true;
        refresh(BLOCK_SEARCH);
    }
    return result;
}

LRESULT CALLBACK searchProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (g_preview) return blockMessage(BLOCK_SEARCH, window, message, wParam, lParam);
    const int y = static_cast<short>(HIWORD(lParam)); // for the mouse
    switch (message) {
    case WM_COMMAND:
        // Wait until you stop typing for a moment.
        if (HIWORD(wParam) == EN_CHANGE && g_mixerOpen) {
            refresh(BLOCK_SEARCH);
            g_searchWaits = true;
            SetTimer(window, SEARCH_TIMER, 50, nullptr);
        }
        return 0;
    case WM_TIMER:
        if (wParam == CARET_TIMER) {
            g_caretOn = !g_caretOn;
            refresh(BLOCK_SEARCH);
            return 0;
        }
        KillTimer(window, SEARCH_TIMER);
        g_searchWaits = false;
        if (g_mixerOpen) sendSearch();
        return 0;
    case WM_COPYDATA:
        searchArrived(*reinterpret_cast<COPYDATASTRUCT*>(lParam));
        return TRUE;
    case WM_MOUSEMOVE: {
        const int row = resultAt(y);
        if (row >= 0 && row != g_resultRow) {
            g_resultRow = row;
            refresh(BLOCK_SEARCH);
        }
        return 0;
    }
    case WM_LBUTTONDOWN:
        if (resultAt(y) >= 0) {
            g_resultRow = resultAt(y);
            openResult((wParam & MK_CONTROL) != 0);
        }
        else SetFocus(g_searchBox);
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wParam) != WA_INACTIVE) {
            SetFocus(g_searchBox);
        } else if (g_searchFocused && g_mixerOpen) { // you clicked somewhere else
            g_searchFocused = false;
            closeMenu();
        }
        return 0;
    }
    return blockMessage(BLOCK_SEARCH, window, message, wParam, lParam);
}

void createSearch(HINSTANCE instance) {
    g_search = createTopWindow(instance, L"CToolsSearch", searchProc, MIXER_WIDTH, SEARCH_BAR, true);
    if (!g_search) return;
    g_searchBox = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 18, 12,
                                  MIXER_WIDTH - 36, 20, g_search, nullptr, instance, nullptr);
    if (!g_searchBox) return;
    SendMessageW(g_searchBox, WM_SETFONT, reinterpret_cast<WPARAM>(searchFont()), TRUE);
    SendMessageW(g_searchBox, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    g_searchBoxProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(g_searchBox, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(searchBoxProc)));
}

// ---------- the CTools menu ----------

// Top middle: the volume mixer and the search bar. Top right: recent folders and open windows. Top
// left: Spotify. Go through it with Ctrl or the mouse.

constexpr int LISTS_WIDTH = 400;
constexpr int SPOTIFY_WIDTH = OVERLAY_WIDTH;
constexpr int PLAYLISTS_TOP = 242; // where the first playlist is
constexpr int VISIBLE_PLAYLISTS = 8; // scroll to see more
constexpr int QUEUE_TOP = 130;     // where the first of the next songs is
constexpr int QUEUE_ROW = 24;
constexpr int APP_COLUMNS = 5;
constexpr int APP_ROWS = 6;
constexpr int APP_SIZE = 48;       // an icon with the space around it
constexpr int APPS_HEADING = 34;
constexpr int APPS_WIDTH = APP_COLUMNS * APP_SIZE + 20;
constexpr int LIST_ROW = 28;
constexpr int LIST_HEADING = 30;
constexpr int MENU_MARGIN = 20;
constexpr int ENTER_ID = 900;
constexpr int MUTE_ID = 901; // space
constexpr int ESCAPE_ID = 902;

HWND g_lists = nullptr;
HWND g_spotifyPanel = nullptr;
std::vector<std::wstring> g_folderRows;
std::vector<OpenWindow> g_windowRows;
std::vector<AppRow> g_appRows;
HWND g_apps = nullptr; // the window with their icons
bool g_enterOn = false;
bool g_spaceOn = false;
int g_mousePanel = -1; // what the mouse is on, or -1
int g_mouseRow = -1;
QueueState g_queueState = QueueState::NotConnected;
std::vector<QueuedSong> g_queue;
QueuedSong g_queueCurrent;     // what Spotify thinks is playing
int g_queueTries = 0;
std::vector<Cover> g_covers;
std::vector<Playlist> g_playlists;
std::vector<Playlist> g_newPlaylists; // waits while you're choosing one
bool g_newPlaylistsWait = false;
int g_playlistScroll = 0; // which playlist is at the top
bool g_spotifyShown = false;

// The heart belongs to the song that Spotify's website told us about.
bool heartVisible() {
    return g_spotifyShown && g_song.title[0] && !g_queueCurrent.uri.empty() && g_queueCurrent.title == g_song.title &&
           (g_liked >= 0 || !g_likeAllowed);
}

bool heartSelected() { return g_panel == PANEL_HEART; }

bool heartAt(int x, int y) {
    return heartVisible() && x >= OVERLAY_WIDTH - 44 && x < OVERLAY_WIDTH - 6 && y >= 4 && y < 36;
}

int visibleApps();
std::vector<QueuedSong> visibleQueue();
int spotifyHeight();

int rowsIn(int panel) {
    switch (panel) {
    case PANEL_VOLUME:  return static_cast<int>(g_mixerRows.size());
    case PANEL_SEARCH:  return g_search ? 1 : 0;
    case PANEL_FOLDERS: return static_cast<int>(g_folderRows.size());
    case PANEL_WINDOWS: return static_cast<int>(g_windowRows.size());
    case PANEL_HEART:   return heartVisible() ? 1 : 0;
    case PANEL_APPS:    return visibleApps();
    case PANEL_QUEUE:   return g_spotifyShown && g_queueState == QueueState::Ready && spotifyHeight() > OVERLAY_HEIGHT
                                   ? static_cast<int>(visibleQueue().size()) : 0;
    case PANEL_PLAYLISTS: return g_spotifyShown ? static_cast<int>(g_playlists.size()) : 0;
    }
    return 0;
}

int spotifyHeight() {
    if (!g_mixerOpen && !g_settings.overlayMore) return OVERLAY_HEIGHT; // only the song
    int rows = (std::min)(static_cast<int>(g_playlists.size()), VISIBLE_PLAYLISTS);
    if (g_playlistStatus != 0 && rows == 0) rows = 1; // a line that says why
    if (rows > 0) return PLAYLISTS_TOP + rows * LIST_ROW + 8;
    // Without a connection, a skip shows only the song. The menu explains the rest.
    return g_queueState == QueueState::NotConnected && !g_mixerOpen ? OVERLAY_HEIGHT : 212;
}

HBITMAP currentCover() {
    std::string address;
    if (g_queueCurrent.title == g_song.title) address = g_queueCurrent.cover;
    for (const QueuedSong& song : g_queue) { // just after a skip, it's still in the queue
        if (address.empty() && song.title == g_song.title) address = song.cover;
    }
    for (const Cover& cover : g_covers) {
        if (!address.empty() && cover.address == address) return cover.picture;
    }
    return nullptr;
}

void coverArrived(const Cover& cover) {
    g_covers.push_back(cover);
    if (g_covers.size() > MAX_COVERS) {
        DeleteObject(g_covers.front().picture);
        g_covers.erase(g_covers.begin());
    }
    if (g_spotifyShown) refresh(BLOCK_SPOTIFY);
}

// The next 3 songs. Just after a skip, Spotify still says that the song you hear now
// is the next one, so leave that out.
std::vector<QueuedSong> visibleQueue() {
    std::vector<QueuedSong> songs = g_queue;
    if (!songs.empty() && songs[0].title == g_song.title) songs.erase(songs.begin());
    if (songs.size() > 3) songs.resize(3);
    return songs;
}

// Where the first row of a list is. An empty list has room for one line of text.
int listTop(int panel) {
    int top = 8 + LIST_HEADING;
    if (panel == PANEL_FOLDERS) return top;
    int folders = rowsIn(PANEL_FOLDERS) > 0 ? rowsIn(PANEL_FOLDERS) : 1;
    return top + folders * LIST_ROW + 10 + LIST_HEADING;
}

int listsHeight() {
    int windows = rowsIn(PANEL_WINDOWS) > 0 ? rowsIn(PANEL_WINDOWS) : 1;
    return listTop(PANEL_WINDOWS) + windows * LIST_ROW + 30;
}

HFONT menuFont(bool bold) {
    static HFONT normal = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                      ANTIALIASED_QUALITY, 0, L"Segoe UI");
    static HFONT heavy = CreateFontW(-15, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                     ANTIALIASED_QUALITY, 0, L"Segoe UI");
    return bold ? heavy : normal;
}

void drawLists(HDC dc) {
    const COLORREF white = RGB(255, 255, 255), grey = RGB(160, 160, 160), accent = look().accentColor;
    const int right = LISTS_WIDTH - 14;
    const UINT leftAlign = DT_LEFT | DT_VCENTER, rightAlign = DT_RIGHT | DT_VCENTER;
    fill(dc, {0, 0, LISTS_WIDTH, listsHeight()}, BACKGROUND);
    SetBkMode(dc, TRANSPARENT);

    for (int panel : {PANEL_FOLDERS, PANEL_WINDOWS}) {
        int y = listTop(panel);
        bool folders = panel == PANEL_FOLDERS;
        drawText(dc, menuFont(true), accent, folders ? L"Recent folders" : L"Windows",
                 {14, y - LIST_HEADING, right, y}, leftAlign);
        if (rowsIn(panel) == 0) {
            drawText(dc, menuFont(false), grey, folders ? L"Open a folder and it appears here" : L"No open windows",
                     {14, y, right, y + LIST_ROW}, leftAlign);
        }
        for (int i = 0; i < rowsIn(panel); i++, y += LIST_ROW) {
            if (g_panel == panel && g_row == i) fill(dc, {6, y + 1, LISTS_WIDTH - 6, y + LIST_ROW - 1}, RGB(60, 60, 60));
            if (folders) {
                const std::wstring& path = g_folderRows[i];
                std::wstring name = fileName(path);
                drawText(dc, menuFont(false), white, name.empty() ? path.c_str() : name.c_str(),
                         {14, y, 190, y + LIST_ROW}, leftAlign);
                drawText(dc, menuFont(false), grey, path.c_str(), {200, y, right, y + LIST_ROW}, leftAlign);
            } else {
                const OpenWindow& row = g_windowRows[i];
                if (row.icon) DrawIconEx(dc, 14, y + 6, row.icon, 16, 16, 0, nullptr, DI_NORMAL);
                drawText(dc, menuFont(false), row.window ? white : grey, row.title.c_str(),
                         {40, y, right - 30, y + LIST_ROW}, leftAlign);
                BYTE key = keyOf(row.path);
                if (key) drawText(dc, menuFont(true), accent, std::wstring(1, key).c_str(),
                                  {right - 26, y, right, y + LIST_ROW}, rightAlign);
            }
        }
    }
    int bottom = listsHeight();
    drawText(dc, menuFont(false), grey, L"Side button 1 + letter: set a key. Right-click: remove it",
             {14, bottom - 28, right, bottom - 4}, leftAlign);
}

void drawQueue(HDC dc) {
    const COLORREF white = RGB(255, 255, 255), grey = RGB(160, 160, 160);
    const int right = SPOTIFY_WIDTH - 16;
    const std::vector<QueuedSong> queue = visibleQueue();
    const wchar_t* message = nullptr;
    if (g_queueState == QueueState::NotConnected) message = L"Connect Spotify in the CTools settings";
    if (g_queueState == QueueState::Loading) message = L"Loading...";
    if (g_queueState == QueueState::Failed) message = L"Spotify didn't answer";
    if (g_queueState == QueueState::Ready && queue.empty()) message = L"Nothing in the queue";
    if (message) {
        drawText(dc, menuFont(false), grey, message, {16, QUEUE_TOP, right, QUEUE_TOP + QUEUE_ROW}, DT_LEFT | DT_VCENTER);
        return;
    }
    int y = QUEUE_TOP, row = 0;
    for (const QueuedSong& song : queue) {
        if (g_panel == PANEL_QUEUE && g_row == row++) fill(dc, {6, y + 1, SPOTIFY_WIDTH - 6, y + QUEUE_ROW - 1}, RGB(60, 60, 60));
        drawText(dc, menuFont(false), white, song.title.c_str(), {16, y, 206, y + QUEUE_ROW}, DT_LEFT | DT_VCENTER);
        drawText(dc, menuFont(false), grey, song.artist.c_str(), {216, y, right, y + QUEUE_ROW}, DT_LEFT | DT_VCENTER);
        y += QUEUE_ROW;
    }
}

void drawSpotifyPanel(HDC dc) {
    const COLORREF white = RGB(255, 255, 255), grey = RGB(160, 160, 160), accent = look().accentColor;
    const int right = SPOTIFY_WIDTH - 16;
    fill(dc, {0, 0, SPOTIFY_WIDTH, spotifyHeight()}, BACKGROUND);
    SetBkMode(dc, TRANSPARENT);
    if (g_song.title[0]) drawSong(dc);
    else drawText(dc, menuFont(false), grey, L"Nothing is playing", {16, 10, right, 90}, DT_LEFT | DT_VCENTER);
    if (spotifyHeight() == OVERLAY_HEIGHT) return;
    drawText(dc, menuFont(true), accent, L"Next", {16, 104, right, 128}, DT_LEFT | DT_VCENTER);
    drawQueue(dc);
    if (g_playlists.empty() && g_playlistStatus == 0) return;

    drawText(dc, menuFont(true), accent, L"Playlists", {16, PLAYLISTS_TOP - 26, right, PLAYLISTS_TOP}, DT_LEFT | DT_VCENTER);
    int y = PLAYLISTS_TOP;
    if (g_playlists.empty()) {
        wchar_t why[100] = L"You don't have any playlists yet";
        if (g_playlistStatus == 403) { // this login doesn't allow it
            lstrcpynW(why, L"Click Connect in the settings once more to see these", ARRAYSIZE(why));
        } else if (g_playlistStatus != 200) {
            wsprintfW(why, L"Spotify gave an error: %d", g_playlistStatus.load());
        }
        drawText(dc, menuFont(false), grey, why, {16, y, right, y + LIST_ROW}, DT_LEFT | DT_VCENTER);
    }
    if (!g_moreAllowed && !g_playlists.empty()) {
        drawText(dc, menuFont(false), grey, L"Connect again in the settings to see all",
                 {100, PLAYLISTS_TOP - 26, right, PLAYLISTS_TOP}, DT_RIGHT | DT_VCENTER);
    }
    const int total = static_cast<int>(g_playlists.size());
    if (total > VISIBLE_PLAYLISTS) { // a scroll bar
        const int height = VISIBLE_PLAYLISTS * LIST_ROW;
        const int top = y + height * g_playlistScroll / total;
        fill(dc, {SPOTIFY_WIDTH - 5, top, SPOTIFY_WIDTH - 2, top + height * VISIBLE_PLAYLISTS / total}, RGB(110, 110, 110));
    }
    for (int i = g_playlistScroll; i < (std::min)(total, g_playlistScroll + VISIBLE_PLAYLISTS); i++, y += LIST_ROW) {
        if (g_panel == PANEL_PLAYLISTS && g_row == i) {
            fill(dc, {6, y + 1, SPOTIFY_WIDTH - 6, y + LIST_ROW - 1}, RGB(60, 60, 60));
        }
        drawText(dc, menuFont(false), white, g_playlists[i].name.c_str(), {16, y, right, y + LIST_ROW}, DT_LEFT | DT_VCENTER);
    }
}

LRESULT CALLBACK listsProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    return blockMessage(BLOCK_LISTS, window, message, wParam, lParam);
}

LRESULT CALLBACK spotifyProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    return blockMessage(BLOCK_SPOTIFY, window, message, wParam, lParam);
}

LRESULT CALLBACK appsProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

void createMenu(HINSTANCE instance) {
    g_lists = createTopWindow(instance, L"CToolsLists", listsProc, LISTS_WIDTH, 100);
    g_spotifyPanel = createTopWindow(instance, L"CToolsSpotify", spotifyProc, SPOTIFY_WIDTH, 100);
    g_apps = createTopWindow(instance, L"CToolsApps", appsProc, APPS_WIDTH, 100);
    g_playlists = loadPlaylists();
    g_menuWork = CreateEventW(nullptr, FALSE, FALSE, nullptr); // switches itself off
    g_queueWork = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    for (LPTHREAD_START_ROUTINE work : {menuThread, queueThread}) {
        HANDLE thread = g_menuWork && g_queueWork ? CreateThread(nullptr, 0, work, nullptr, 0, nullptr) : nullptr;
        if (thread) CloseHandle(thread); // the thread itself keeps running
    }
    if (!g_refreshToken.empty() && g_queueWork) { // get everything now, so the menu is complete at once
        g_queueState = QueueState::Loading;
        SetEvent(g_queueWork);
    }
}

Place toPlace(const RECT& area, const RECT& screen) {
    const int middle = (area.left + area.right) / 2 - screen.left, third = (screen.right - screen.left) / 3;
    Place place;
    place.own = true;
    place.side = middle < third ? 0 : middle < 2 * third ? 1 : 2;
    place.x = place.side == 0 ? area.left - screen.left
            : place.side == 2 ? screen.right - area.right
                              : area.left - (screen.left + screen.right - (area.right - area.left)) / 2;
    place.low = (area.top + area.bottom) / 2 > (screen.top + screen.bottom) / 2;
    place.y = place.low ? screen.bottom - area.bottom : area.top - screen.top;
    return place;
}

int workBottom() { // of the screen with the menu: above the taskbar
    Screen screen;
    const bool ok = readScreen(MonitorFromPoint({g_mixerMonitor.left, g_mixerMonitor.top}, MONITOR_DEFAULTTOPRIMARY), screen);
    return ok ? screen.work.bottom : g_mixerMonitor.bottom;
}

// The apps are at the bottom left. Without enough space for all rows, there are fewer.
int appRows() {
    if (!g_mixerOpen) return 0;
    // Normally they are below Spotify.
    const int space = look().places[BLOCK_APPS].own
                          ? g_mixerMonitor.bottom - g_mixerMonitor.top
                          : workBottom() - g_mixerMonitor.top - PLAYLISTS_TOP - VISIBLE_PLAYLISTS * LIST_ROW - 32;
    const int fit = (std::max)(0, (std::min)((space - APPS_HEADING - 10) / APP_SIZE, APP_ROWS));
    return (std::min)(fit, (static_cast<int>(g_appRows.size()) + APP_COLUMNS - 1) / APP_COLUMNS);
}

int visibleApps() { return (std::min)(static_cast<int>(g_appRows.size()), appRows() * APP_COLUMNS); }

HWND blockWindow(int block) {
    const HWND windows[BLOCK_COUNT] = {g_mixer, g_search, g_lists, g_spotifyPanel, g_apps};
    return windows[block];
}

SIZE blockSize(int block) {
    switch (block) {
    case BLOCK_VOLUME:  return {MIXER_WIDTH, mixerHeight()};
    case BLOCK_SEARCH:  return {MIXER_WIDTH, SEARCH_BAR}; // without the results
    case BLOCK_LISTS:   return {LISTS_WIDTH, listsHeight()};
    case BLOCK_SPOTIFY: return {SPOTIFY_WIDTH, spotifyHeight()};
    }
    return {APPS_WIDTH, APPS_HEADING + appRows() * APP_SIZE + 10};
}

// Where a part of the menu is. The search results aren't included.
RECT baseArea(int block) {
    const RECT screen = block == BLOCK_SPOTIFY && !g_mixerOpen ? g_overlayScreen : g_mixerMonitor;
    const SIZE size = blockSize(block);
    const Place& place = look().places[block];
    const int middle = (screen.left + screen.right - size.cx) / 2;
    int left = middle, top = screen.top + 8;
    if (place.own) {
        left = place.side == 0 ? screen.left + place.x : place.side == 1 ? middle + place.x : screen.right - size.cx - place.x;
        top = place.low ? screen.bottom - size.cy - place.y : screen.top + place.y;
    } else if (block == BLOCK_SEARCH) { // next to the volumes
        const RECT volumes = baseArea(BLOCK_VOLUME);
        left = volumes.left;
        top = volumes.bottom + 8;
        if (top + size.cy > screen.bottom) top = volumes.top - 8 - size.cy;
    } else if (block == BLOCK_LISTS) {
        left = screen.right - size.cx - MENU_MARGIN;
    } else if (block == BLOCK_SPOTIFY) {
        left = screen.left + MENU_MARGIN;
        if (!g_mixerOpen) top = screen.top + OVERLAY_MARGIN;
    } else if (block == BLOCK_APPS) {
        left = screen.left + MENU_MARGIN;
        top = workBottom() - 8 - size.cy;
    }
    // Always completely on the screen, also if it's smaller than the last one.
    left = (std::max)(static_cast<int>(screen.left), (std::min)(left, static_cast<int>(screen.right - size.cx)));
    top = (std::max)(static_cast<int>(screen.top), (std::min)(top, static_cast<int>(screen.bottom - size.cy)));
    return {left, top, left + size.cx, top + size.cy};
}

// Low on the screen, the results come above the search bar.
bool resultsAbove() {
    const RECT bar = baseArea(BLOCK_SEARCH);
    return bar.bottom + (SEARCH_ROWS + 3) * SEARCH_ROW + 8 > g_mixerMonitor.bottom &&
           bar.top - g_mixerMonitor.top > g_mixerMonitor.bottom - bar.bottom;
}

int searchBarTop() { return resultsAbove() ? searchHeight() - SEARCH_BAR : 0; }
int resultsTop()   { return resultsAbove() ? 8 : SEARCH_BAR; }

int resultAt(int y) { // or -1
    const int row = y >= resultsTop() ? (y - resultsTop()) / SEARCH_ROW : -1;
    return row < searchRows() ? row : -1;
}

RECT blockArea(int block) {
    RECT area = baseArea(block);
    if (block == BLOCK_SEARCH) {
        if (resultsAbove()) area.top = area.bottom - searchHeight();
        else area.bottom = area.top + searchHeight();
    }
    return area;
}

// Keeps the scroll position within the list.
void scrollPlaylists(int first) {
    g_playlistScroll = (std::max)(0, (std::min)(first, static_cast<int>(g_playlists.size()) - VISIBLE_PLAYLISTS));
    if (g_spotifyShown) refresh(BLOCK_SPOTIFY);
}

// ---------- which row is where ----------

int queueAt(int y) { // like playlistAt, but for the next songs
    const int row = y >= QUEUE_TOP ? (y - QUEUE_TOP) / QUEUE_ROW : -1;
    return row < rowsIn(PANEL_QUEUE) ? row : -1;
}

int appAt(int x, int y) { // from the top left corner of the apps
    x -= 10;
    y -= APPS_HEADING;
    if (x < 0 || y < 0 || x >= APP_COLUMNS * APP_SIZE) return -1;
    const int row = y / APP_SIZE * APP_COLUMNS + x / APP_SIZE;
    return row < visibleApps() ? row : -1;
}

void drawApps(HDC dc) {
    fill(dc, {0, 0, APPS_WIDTH, blockSize(BLOCK_APPS).cy}, BACKGROUND);
    SetBkMode(dc, TRANSPARENT);
    std::wstring heading = L"Recent apps";
    const int count = visibleApps();
    if (g_panel == PANEL_APPS && g_row >= 0 && g_row < count) { // the name of the one you point at
        heading = fileName(g_appRows[g_row].app.path);
        heading = heading.substr(0, heading.rfind(L'.'));
    }
    drawText(dc, menuFont(true), look().accentColor, heading.c_str(), {14, 4, APPS_WIDTH - 14, APPS_HEADING - 2}, DT_LEFT | DT_VCENTER);
    for (int i = 0; i < count; i++) {
        const int x = 10 + i % APP_COLUMNS * APP_SIZE, y = APPS_HEADING + i / APP_COLUMNS * APP_SIZE;
        const bool chosen = g_panel == PANEL_APPS && g_row == i;
        if (g_appRows[i].open) fill(dc, {x + 2, y + 2, x + APP_SIZE - 2, y + APP_SIZE - 2}, look().accentColor); // the border
        if (g_appRows[i].open || chosen) {
            fill(dc, {x + 4, y + 4, x + APP_SIZE - 4, y + APP_SIZE - 4}, chosen ? RGB(60, 60, 60) : BACKGROUND);
        }
        HICON icon = g_appRows[i].icon ? g_appRows[i].icon : LoadIconW(nullptr, reinterpret_cast<LPCWSTR>(IDI_APPLICATION));
        DrawIconEx(dc, x + 8, y + 8, icon, 32, 32, 0, nullptr, DI_NORMAL);
    }
}

LRESULT CALLBACK appsProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    return blockMessage(BLOCK_APPS, window, message, wParam, lParam);
}

// ---------- drawing the parts of the menu ----------

// Combines the three pictures from drawBlock. "text" and "background" are how solid
// they are, from 0 to 255. Windows wants colors that are already multiplied by that.
void mixPixels(DWORD* result, const DWORD* normal, const DWORD* black, const DWORD* white, size_t count, int text, int background) {
    for (size_t i = 0; i < count; i++) {
        int through = 0; // how much of the background you see here, from 0 to 3 * 255
        for (int shift : {0, 8, 16}) {
            through += (std::max)(0, static_cast<int>(white[i] >> shift & 255) - static_cast<int>(black[i] >> shift & 255));
        }
        through /= 3;
        const int solid = (through * background + (255 - through) * text + 127) / 255;
        DWORD pixel = static_cast<DWORD>(solid) << 24;
        for (int shift : {0, 8, 16}) {
            const int front = black[i] >> shift & 255, all = normal[i] >> shift & 255;
            const int color = (front * text + (std::max)(0, all - front) * background + 127) / 255;
            pixel |= static_cast<DWORD>((std::min)(color, solid)) << shift;
        }
        result[i] = pixel;
    }
}

struct Block {
    bool shown = false;
    bool waiting = false; // it's going to be drawn soon
    SIZE size = {};       // what was drawn last
};
Block g_blocks[BLOCK_COUNT];
int g_mouseBlock = -1; // the one your mouse is on, while you can move them

// Round corners, and a border around the one you can drag now.
void drawEdge(DWORD* pixels, int width, int height, bool border) {
    constexpr float RADIUS = 8;
    const COLORREF accent = look().accentColor;
    const float red = GetRValue(accent), green = GetGValue(accent), blue = GetBValue(accent);
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            const float dx = (std::min)(x, width - 1 - x) + 0.5f, dy = (std::min)(y, height - 1 - y) + 0.5f;
            if (dx > RADIUS && dy > RADIUS) { // not near an edge
                x = (std::max)(x, width - static_cast<int>(RADIUS) - 2);
                continue;
            }
            float inside = (std::min)(dx, dy); // how far from the edge
            if (dx < RADIUS && dy < RADIUS) inside = RADIUS - std::hypot(RADIUS - dx, RADIUS - dy);
            DWORD& pixel = pixels[y * width + x];
            auto mix = [&](float b, float g, float r, float a, float part) { // over what's there
                const float values[] = {b, g, r, a};
                DWORD result = 0;
                for (int i = 0; i < 4; i++) {
                    result |= static_cast<DWORD>((pixel >> (8 * i) & 255) * (1 - part) + values[i] * part + 0.5f) << (8 * i);
                }
                pixel = result;
            };
            if (border && inside < 2.5f) mix(blue, green, red, 255, (std::min)(1.0f, 2.5f - inside));
            if (inside < 0.5f) mix(0, 0, 0, 0, (std::min)(1.0f, 0.5f - inside)); // outside the corner
        }
    }
}

void drawBlock(int block) {
    static void (* const DRAW[BLOCK_COUNT])(HDC) = {drawMixer, drawSearch, drawLists, drawSpotifyPanel, drawApps};
    const RECT area = blockArea(block);
    SIZE size = {area.right - area.left, area.bottom - area.top};
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = size.cx;
    info.bmiHeader.biHeight = -size.cy; // the first row is at the top
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* data = nullptr;
    HDC memory = CreateCompatibleDC(nullptr);
    HBITMAP picture = memory ? CreateDIBSection(memory, &info, DIB_RGB_COLORS, &data, nullptr, 0) : nullptr;
    if (picture && data) {
        auto* pixels = static_cast<DWORD*>(data);
        const size_t count = static_cast<size_t>(size.cx) * size.cy;
        HGDIOBJ oldPicture = SelectObject(memory, picture);
        HGDIOBJ oldFont = GetCurrentObject(memory, OBJ_FONT);
        auto draw = [&](int matte) {
            g_matte = matte;
            DRAW[block](memory);
            GdiFlush(); // Windows may still be busy with it
            g_matte = 0;
            return std::vector<DWORD>(pixels, pixels + count);
        };
        const std::vector<DWORD> normal = draw(0), black = draw(1), white = draw(2);
        // A little of the background always stays, because you can't click on nothing.
        mixPixels(pixels, normal.data(), black.data(), white.data(), count, opacityByte(look().textOpacity),
                  (std::max)(1, static_cast<int>(opacityByte(look().backgroundOpacity))));
        drawEdge(pixels, size.cx, size.cy, g_preview && block == g_mouseBlock);
        POINT start = {};
        BLENDFUNCTION blend = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        UpdateLayeredWindow(blockWindow(block), nullptr, nullptr, &size, memory, &start, 0, &blend, ULW_ALPHA);
        SelectObject(memory, oldFont);
        SelectObject(memory, oldPicture);
    }
    if (picture) DeleteObject(picture);
    if (memory) DeleteDC(memory);
    g_blocks[block].size = size;
}

// Draws it again soon. Asking for it ten times in a row still draws it once.
void refresh(int block) {
    if (!g_blocks[block].shown || g_blocks[block].waiting) return;
    g_blocks[block].waiting = true;
    if (!PostMessageW(g_window, WM_DRAW_BLOCK, block, 0)) g_blocks[block].waiting = false;
}

void refreshAll() {
    for (int block = 0; block < BLOCK_COUNT; block++) refresh(block);
}

// Puts it at its place, without drawing it again if that isn't needed.
void placeBlock(int block) {
    const HWND window = blockWindow(block);
    if (!window) return;
    const RECT area = blockArea(block);
    const int width = area.right - area.left, height = area.bottom - area.top;
    Block& now = g_blocks[block];
    if (!now.shown || now.size.cx != width || now.size.cy != height) drawBlock(block); // before you see it
    now.shown = true;
    // Around the settings it's a normal window behind them, otherwise above everything.
    SetWindowPos(window, g_preview ? g_window : HWND_TOPMOST, area.left, area.top, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void showBlock(int block) { // shows it, or adjusts it to its new contents
    const bool wasShown = g_blocks[block].shown;
    placeBlock(block);
    if (wasShown) refresh(block);
}

void hideBlock(int block) {
    g_blocks[block].shown = false;
    if (blockWindow(block)) ShowWindow(blockWindow(block), SW_HIDE);
}

void showApps() {
    if (visibleApps() > 0) showBlock(BLOCK_APPS);
    else hideBlock(BLOCK_APPS);
}

// ---------- moving the parts of the menu ----------

// While the settings are open, you can drag them around.

int g_dragBlock = -1;
POINT g_dragFrom = {}; // where you hold it, from its top left corner

void placeSearchBox() { // the text box in the search bar
    if (g_searchBox) SetWindowPos(g_searchBox, nullptr, 18, searchBarTop() + 12, MIXER_WIDTH - 36, 20, SWP_NOZORDER | SWP_NOACTIVATE);
}

void placeAll() {
    for (int block = 0; block < BLOCK_COUNT; block++) {
        if (g_blocks[block].shown && block != BLOCK_APPS) placeBlock(block);
    }
    if (g_mixerOpen && !g_appRows.empty()) showApps(); // there can be space for more rows now
    placeSearchBox();
}

// The nearest of these places, if you're close to one.
int snap(int value, const std::vector<int>& places) {
    int best = value, distance = 11;
    for (int place : places) {
        if (std::abs(place - value) < distance) {
            best = place;
            distance = std::abs(place - value);
        }
    }
    return best;
}

void dragTo(POINT mouse) {
    const RECT screen = g_mixerMonitor;
    const SIZE size = blockSize(g_dragBlock);
    std::vector<int> lefts, tops;
    for (int left : {screen.left + MENU_MARGIN, screen.right - MENU_MARGIN - size.cx, (screen.left + screen.right - size.cx) / 2}) lefts.push_back(left);
    for (int top : {screen.top + 8, screen.bottom - 8 - size.cy, workBottom() - 8 - size.cy, (screen.top + screen.bottom - size.cy) / 2}) tops.push_back(top);
    for (int other = 0; other < BLOCK_COUNT; other++) { // in line with the others, or right next to them
        if (other == g_dragBlock || !g_blocks[other].shown) continue;
        // The search bar moves along with the volumes, as long as you haven't moved it.
        if (g_dragBlock == BLOCK_VOLUME && other == BLOCK_SEARCH && !g_chosen.places[other].own) continue;
        const RECT area = baseArea(other);
        for (int left : {area.left, area.right - size.cx, area.right + 8, area.left - 8 - size.cx}) lefts.push_back(left);
        for (int top : {area.top, area.bottom - size.cy, area.bottom + 8, area.top - 8 - size.cy}) tops.push_back(top);
    }
    int left = snap(mouse.x - g_dragFrom.x, lefts), top = snap(mouse.y - g_dragFrom.y, tops);
    left = (std::max)(static_cast<int>(screen.left), (std::min)(left, static_cast<int>(screen.right - size.cx)));
    top = (std::max)(static_cast<int>(screen.top), (std::min)(top, static_cast<int>(screen.bottom - size.cy)));
    g_chosen.places[g_dragBlock] = toPlace({left, top, left + size.cx, top + size.cy}, screen);
    placeAll();
}

void findMouseBlock() { // which one gets the border
    POINT mouse = {};
    GetCursorPos(&mouse);
    const HWND window = WindowFromPoint(mouse);
    int block = g_dragBlock;
    for (int i = 0; i < BLOCK_COUNT && block < 0; i++) {
        if (window && window == blockWindow(i)) block = i;
    }
    if (block == g_mouseBlock) return;
    const int before = g_mouseBlock;
    g_mouseBlock = block;
    if (before >= 0) refresh(before);
    if (block >= 0) refresh(block);
}

// Normally clicks go through the menu, and the mouse hook gets them.
void setClickThrough(bool on) {
    for (HWND window : {g_mixer, g_lists, g_spotifyPanel, g_apps}) {
        if (!window) continue;
        const LONG_PTR style = GetWindowLongPtrW(window, GWL_EXSTYLE);
        SetWindowLongPtrW(window, GWL_EXSTYLE, on ? style | WS_EX_TRANSPARENT : style & ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT));
    }
    if (g_searchBox) EnableWindow(g_searchBox, on); // so you can drag the search bar too
}

LRESULT blockMessage(int block, HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_PAINT) {
        PAINTSTRUCT paint;
        BeginPaint(window, &paint);
        EndPaint(window, &paint);
        drawBlock(block);
        return 0;
    }
    if (g_preview) {
        POINT mouse = {};
        switch (message) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE; // the settings stay the active window
        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_SIZEALL)));
            return TRUE;
        case WM_LBUTTONDOWN: {
            GetCursorPos(&mouse);
            const RECT area = baseArea(block);
            g_dragBlock = block;
            g_dragFrom = {mouse.x - area.left, mouse.y - area.top};
            SetCapture(window);
            return 0;
        }
        case WM_MOUSEMOVE:
            GetCursorPos(&mouse);
            if (g_dragBlock == block) dragTo(mouse);
            return 0;
        case WM_LBUTTONUP:
            if (g_dragBlock == block) ReleaseCapture();
            g_dragBlock = -1;
            return 0;
        case WM_CAPTURECHANGED:
            g_dragBlock = -1;
            return 0;
        }
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

// Which playlist is at this height in the panel, or -1.
int playlistAt(int y) {
    int line = y >= PLAYLISTS_TOP ? (y - PLAYLISTS_TOP) / LIST_ROW : -1;
    int row = line + g_playlistScroll;
    return line >= 0 && line < VISIBLE_PLAYLISTS && row < rowsIn(PANEL_PLAYLISTS) ? row : -1;
}

void showSpotify() {
    if (!g_spotifyPanel) return;
    if (g_newPlaylistsWait && g_panel != PANEL_PLAYLISTS) {
        g_playlists = g_newPlaylists;
        g_newPlaylistsWait = false;
        scrollPlaylists(g_playlistScroll);
    }
    if (!g_spotifyShown) g_playlistScroll = 0;
    g_spotifyShown = true;
    showBlock(BLOCK_SPOTIFY);
}

void stopUnusedHook() {
    // Also until you let go: otherwise the program under the mouse gets half a click.
    bool needed = g_mixerOpen || g_picking || g_leftSwallowed || g_rightSwallowed || switchButtonWanted(); // are there keybinds with mouse buttons?
    for (DWORD keybind : g_mouseBinds) needed = needed || keybind != 0;
    for (DWORD keybind : g_keyCombos) needed = needed || hasHeldButton(keybind);
    if (!needed) stopMouseHook();
}

void hideSpotify() {
    if (!g_spotifyShown) return;
    g_spotifyShown = false;
    g_panel = g_row = g_mousePanel = g_mouseRow = -1;
    hideBlock(BLOCK_SPOTIFY);
    stopUnusedHook();
}

void showMixer() {
    showBlock(BLOCK_VOLUME);
    g_mixerShown = true;
    showSearch();
}

void showSearch() {
    if (!g_mixerOpen || !g_search) return;
    showBlock(BLOCK_SEARCH);
    placeSearchBox();
}

void redrawMenu() {
    if (g_mixerShown) refresh(BLOCK_VOLUME);
    if (g_lists) refresh(BLOCK_LISTS);
    if (g_apps) refresh(BLOCK_APPS);
    if (g_spotifyShown) refresh(BLOCK_SPOTIFY);
}

// Enter opens what you selected with Ctrl. It's only ours at that moment.
void updateKey(bool wanted, bool& on, int id, UINT key) {
    if (wanted == on) return;
    on = wanted;
    if (wanted) RegisterHotKey(g_window, id, MOD_NOREPEAT, key);
    else UnregisterHotKey(g_window, id);
}

void updateKeys() {
    updateKey(g_mixerOpen && g_ctrlSelected && g_panel >= PANEL_FOLDERS, g_enterOn, ENTER_ID, VK_RETURN);
    // Not while you type in the search bar, because then you need spaces.
    updateKey(g_mixerOpen && g_panel == PANEL_VOLUME && !g_searchFocused, g_spaceOn, MUTE_ID, VK_SPACE);
}

void selectRow(int panel, int row) {
    if (panel != g_panel || row != g_row) {
        g_panel = panel;
        g_row = row;
        g_wheelRest = 0;
        // Keep it in sight.
        if (panel == PANEL_PLAYLISTS && row < g_playlistScroll) scrollPlaylists(row);
        if (panel == PANEL_PLAYLISTS && row >= g_playlistScroll + VISIBLE_PLAYLISTS) scrollPlaylists(row - VISIBLE_PLAYLISTS + 1);
        redrawMenu();
    }
    updateKeys();
}

// "preview" = around the settings: you see everything, but can only move it.
void openMenu(bool preview = false) {
    if (g_mixerOpen || !g_mixer || !g_mixerWork) return;
    hideOverlay(); // the menu shows the song itself
    g_mixerRows.clear();
    g_folderRows.clear();
    g_windowRows.clear();
    g_appRows.clear();
    g_mixerShown = g_spotifyShown = false;
    g_panel = g_row = g_mousePanel = g_mouseRow = -1;
    g_ctrlSelected = false;
    g_ctrlWasDown = true; // Ctrl is part of the keybind: only count new presses
    g_wheelRest = 0;
    g_mixerOpenedAt = g_mixerUsedAt = GetTickCount64();

    CURSORINFO cursor = {};
    cursor.cbSize = sizeof(cursor);
    g_mouseHidden = GetCursorInfo(&cursor) && !(cursor.flags & CURSOR_SHOWING);

    // The screen your mouse is on, or the one with the game that has hidden it.
    g_mixerMonitor = freeScreen(
        g_mouseHidden ? MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY)
                      : MonitorFromPoint(cursor.ptScreenPos, MONITOR_DEFAULTTOPRIMARY));
    if (preview) g_mixerMonitor = monitorArea(MonitorFromWindow(g_window, MONITOR_DEFAULTTOPRIMARY));

    g_focusBefore = GetForegroundWindow();
    g_searchFocused = false;
    g_results.clear();
    g_answers.clear();
    g_searchText.clear();
    if (g_searchBox) SetWindowTextW(g_searchBox, L"");
    if (preview) {
        g_searchOn = everythingWindow() != nullptr;
        g_everythingStarting = false;
        g_preview = true;
        setClickThrough(false);
    } else {
        checkEverything();
        startMouseHook(); // to get the scroll wheel and clicks
    }
    g_mixerOpen = true;
    g_song = Song();
    if (g_queueState != QueueState::Ready) g_queueState = QueueState::Loading;
    for (HANDLE work : {g_mixerWork, g_menuWork, g_queueWork, g_wantSong}) {
        if (work) SetEvent(work);
    }
    if (!g_playlists.empty()) showSpotify(); // also useful if nothing is playing yet
    SetTimer(g_window, MIXER_TIMER, 15, nullptr);
}

void closeMenu() {
    if (!g_mixerOpen) return;
    KillTimer(g_window, MIXER_TIMER);
    g_mixerOpen = false;
    updateKeys();
    leaveSearch();
    g_spotifyShown = false;
    if (g_wantSong) ResetEvent(g_wantSong);
    for (int block = 0; block < BLOCK_COUNT; block++) hideBlock(block);
    if (g_preview) {
        if (g_dragBlock >= 0) ReleaseCapture();
        g_dragBlock = g_mouseBlock = -1;
        g_preview = false;
        setClickThrough(true);
    }

    stopUnusedHook();
}

// Goes to the next row, and from the last row of a list to the next list.
void selectNext() {
    int panel = g_ctrlSelected ? g_panel : PANEL_VOLUME;
    int row = g_ctrlSelected ? g_row + 1 : 0;
    for (int i = 0; i <= PANEL_COUNT; i++) {
        if (row < rowsIn(panel)) {
            g_ctrlSelected = true;
            selectRow(panel, row);
            if (panel == PANEL_SEARCH) focusSearch();
            else leaveSearch();
            return;
        }
        panel = (panel + 1) % PANEL_COUNT;
        row = 0;
    }
}

void checkCtrl() {
    bool down = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    bool tapped = down && !g_ctrlWasDown;
    bool released = !down && g_ctrlWasDown;
    g_ctrlWasDown = down;
    if (g_searchFocused) {
        // Here Ctrl is also for things like Ctrl+V. So it's only a tap if you let
        // go without pressing something else.
        if (tapped) g_ctrlCombo = false;
        if (released && !g_ctrlCombo) selectNext();
        return;
    }
    if (!tapped) return;
    g_mixerUsedAt = GetTickCount64();
    selectNext();
}

void updateHover() {
    if (g_mouseHidden) return;
    POINT mouse = {};
    GetCursorPos(&mouse);
    int panel = -1, row = -1, x = 0, y = 0;
    auto isOn = [&](int block) {
        const RECT area = blockArea(block);
        x = mouse.x - area.left; // from its top left corner
        y = mouse.y - area.top;
        return PtInRect(&area, mouse) != 0;
    };

    bool inside = true;
    if (g_mixerShown && isOn(BLOCK_VOLUME)) {
        if (y >= MIXER_PADDING) { panel = PANEL_VOLUME; row = (y - MIXER_PADDING) / MIXER_ROW; }
    } else if (g_mixerShown && g_search && isOn(BLOCK_SEARCH)) {
        // its window gets the mouse itself
    } else if (isOn(BLOCK_LISTS)) {
        for (int list : {PANEL_FOLDERS, PANEL_WINDOWS}) {
            if (y >= listTop(list)) { panel = list; row = (y - listTop(list)) / LIST_ROW; }
        }
    } else if (g_spotifyShown && isOn(BLOCK_SPOTIFY)) {
        if ((row = playlistAt(y)) >= 0) panel = PANEL_PLAYLISTS;
        else if ((row = queueAt(y)) >= 0) panel = PANEL_QUEUE;
        else if (heartAt(x, y)) { panel = PANEL_HEART; row = 0; }
    } else if (visibleApps() > 0 && isOn(BLOCK_APPS)) {
        if ((row = appAt(x, y)) >= 0) panel = PANEL_APPS;
    } else {
        inside = false;
    }
    if (row >= rowsIn(panel)) panel = row = -1;
    if (inside) g_mixerUsedAt = GetTickCount64(); // stays open while you point at it

    if (panel == g_mousePanel && row == g_mouseRow) return; // the mouse didn't go to another row
    g_mousePanel = panel;
    g_mouseRow = row;
    if (row < 0 && g_ctrlSelected) return; // moving away keeps what Ctrl selected
    g_ctrlSelected = false;
    selectRow(panel, row);
}

// Every 30 ms while the overlay shows, so that you can click a playlist in it.
void overlayTick() {
    if (g_mixerOpen || !g_spotifyShown) return;
    CURSORINFO cursor = {};
    cursor.cbSize = sizeof(cursor);
    POINT mouse = {};
    GetCursorPos(&mouse);
    const RECT area = blockArea(BLOCK_SPOTIFY);
    int x = mouse.x - area.left, y = mouse.y - area.top, row = -1;
    // If a game has hidden the mouse, your clicks are for the game.
    bool inside = GetCursorInfo(&cursor) && (cursor.flags & CURSOR_SHOWING) &&
                  PtInRect(&area, mouse);
    if (inside) SetTimer(g_window, OVERLAY_TIMER, OVERLAY_TIME, nullptr); // stays while you point at it
    int panel = -1;
    if (inside && heartAt(x, y)) { panel = PANEL_HEART; row = 0; }
    else if (inside && (row = playlistAt(y)) >= 0) panel = PANEL_PLAYLISTS;
    else if (inside && (row = queueAt(y)) >= 0) panel = PANEL_QUEUE;
    if (row >= 0) startMouseHook(); // to get clicks and scrolling
    g_mousePanel = panel;
    g_ctrlSelected = false;
    g_mouseRow = row;
    selectRow(g_mousePanel, row);
}

void menuTick() { // every 15 ms while the menu is open
    // Give the list a moment before saying that nothing makes sound.
    if (!g_mixerShown && GetTickCount64() - g_mixerOpenedAt >= 300) showMixer();
    if (g_everythingStarting && everythingWindow()) {
        g_everythingStarting = false;
        g_searchOn = true;
        refresh(BLOCK_SEARCH); // it says something else now
        if (GetWindowTextLengthW(g_searchBox) > 0) SetTimer(g_search, SEARCH_TIMER, 50, nullptr);
    }
    if (g_preview) {
        findMouseBlock();
        return;
    }
    updateHover();
    checkCtrl();
    if (g_searchFocused) g_mixerUsedAt = GetTickCount64(); // take your time to type
    updateKeys(); // you may have clicked in the search bar
    if (GetTickCount64() - g_mixerUsedAt >= MIXER_IDLE) closeMenu();
}

// Gives the thread the new volume of this app.
void applyVolume(const MixerApp& app) {
    AcquireSRWLockExclusive(&g_mixerLock);
    g_volumeChanges.push_back({app.key, app.volume, app.muted});
    g_changesMade++;
    ReleaseSRWLockExclusive(&g_mixerLock);
    SetEvent(g_mixerWork);
    refresh(BLOCK_VOLUME);
}

void changeVolume(MixerApp& app, int steps) {
    app.volume += steps * MIXER_STEP;
    if (app.volume < 0.001f) app.volume = 0; // also catches rounding errors
    if (app.volume > 1) app.volume = 1;
    if (steps > 0) app.muted = false; // louder means you want to hear it
    applyVolume(app);
}

// Space: mutes the selected app, or lets you hear it again at the same volume.
void toggleMute() {
    if (!g_mixerOpen || g_panel != PANEL_VOLUME || g_row < 0 || g_row >= static_cast<int>(g_mixerRows.size())) return;
    g_mixerUsedAt = GetTickCount64();
    g_mixerRows[g_row].muted = !g_mixerRows[g_row].muted;
    applyVolume(g_mixerRows[g_row]);
}

bool menuWheel(int delta) {
    if (!g_mixerOpen && (!g_spotifyShown || g_mousePanel != PANEL_PLAYLISTS)) return false;
    if (g_row < 0 || g_row >= rowsIn(g_panel)) return false;
    if ((g_panel == PANEL_HEART || g_panel == PANEL_QUEUE) && !g_ctrlSelected) return false; // nothing to scroll there
    g_mixerUsedAt = GetTickCount64();
    g_wheelRest += delta;
    int steps = g_wheelRest / WHEEL_DELTA;
    g_wheelRest -= steps * WHEEL_DELTA;
    if (steps == 0) return true;
    if (g_panel == PANEL_VOLUME) {
        changeVolume(g_mixerRows[g_row], steps);
        return true;
    }
    if (g_panel == PANEL_PLAYLISTS && !g_ctrlSelected) { // the list moves under your mouse
        int line = g_row - g_playlistScroll;
        scrollPlaylists(g_playlistScroll - steps * 2);
        g_mouseRow = g_playlistScroll + line;
        selectRow(PANEL_PLAYLISTS, g_mouseRow);
        return true;
    }
    if (g_panel == PANEL_SEARCH) {
        moveResult(-steps);
        return true;
    }

    // In the lists, scrolling goes up and down. That's faster than tapping Ctrl.
    std::vector<std::pair<int, int>> places; // every row, as part of the menu + row
    int place = 0;
    for (int panel = PANEL_FOLDERS; panel < PANEL_COUNT; panel++) {
        for (int row = 0; row < rowsIn(panel); row++) {
            if (panel == g_panel && row == g_row) place = static_cast<int>(places.size());
            places.push_back({panel, row});
        }
    }
    place -= steps;
    if (place < 0) place = 0;
    if (place >= static_cast<int>(places.size())) place = static_cast<int>(places.size()) - 1;
    g_ctrlSelected = true;
    selectRow(places[place].first, places[place].second);
    return true;
}

// A click of the left or middle mouse button. The left one opens what you point at,
// the middle one (the scroll wheel) what you selected with Ctrl.
bool menuClick(bool middle) {
    if (!g_mixerOpen && (middle || !g_spotifyShown)) return false;
    int panel = middle ? g_panel : g_mousePanel, row = middle ? g_row : g_mouseRow;
    if (panel < PANEL_FOLDERS || row < 0 || row >= rowsIn(panel)) return false;
    PostMessageW(g_window, WM_MENU_OPEN, panel, row);
    return true;
}

// Right-clicking a window takes its key away.
bool menuRightClick() {
    if (!g_mixerOpen || g_mousePanel != PANEL_WINDOWS || g_mouseRow < 0 || g_mouseRow >= rowsIn(PANEL_WINDOWS)) return false;
    PostMessageW(g_window, WM_REMOVE_KEY, g_mouseRow, 0);
    return true;
}

void removeKey(int row) {
    if (!g_mixerOpen || row < 0 || row >= rowsIn(PANEL_WINDOWS)) return;
    g_mixerUsedAt = GetTickCount64();
    BYTE key = keyOf(g_windowRows[row].path);
    if (key == 0) return;
    setAppKey(key, L"");
    if (!g_windowRows[row].window) { // a closed program was only in the list for its key
        g_windowRows.erase(g_windowRows.begin() + row);
        g_mousePanel = g_mouseRow = -1; // look again what the mouse is on
        g_ctrlSelected = false;
        selectRow(-1, -1);
        showBlock(BLOCK_LISTS);
    }
    redrawMenu();
}

void notify(const wchar_t* title, const std::wstring& text);

// Likes the current song, or takes the like away.
void toggleLike() {
    AcquireSRWLockShared(&g_spotifyLock);
    const bool connected = !g_refreshToken.empty();
    ReleaseSRWLockShared(&g_spotifyLock);
    if (!connected || !g_likeAllowed) {
        notify(L"Connect Spotify", connected ? L"Click Connect in the CTools settings once more to like songs."
                                             : L"Click Connect in the CTools settings to like songs.");
        return;
    }
    const bool known = heartVisible();
    if (known) g_liked = g_liked != 1; // show it right away
    wchar_t title[300] = L"";
    HWND spotify = findSpotify();
    if (spotify) GetWindowTextW(spotify, title, ARRAYSIZE(title));

    AcquireSRWLockExclusive(&g_spotifyLock);
    if (known) {
        g_likeRequests.push_back({g_queueCurrent.uri, g_liked == 1});
        g_likesMade++;
    } else {
        g_toggleLike = true; // the thread looks up the song first
        g_likeTitle = title;
    }
    ReleaseSRWLockExclusive(&g_spotifyLock);
    SetEvent(g_queueWork);
    if (g_spotifyShown) refresh(BLOCK_SPOTIFY);
}

void openRow(int panel, int row) {
    if ((!g_mixerOpen && !g_spotifyShown) || row < 0 || row >= rowsIn(panel)) return;
    if (panel == PANEL_FOLDERS) {
        ShellExecuteW(nullptr, L"open", g_folderRows[row].c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else if (panel == PANEL_WINDOWS) {
        switchTo(g_windowRows[row].window, g_windowRows[row].path);
    } else if (panel == PANEL_PLAYLISTS) {
        AcquireSRWLockExclusive(&g_spotifyLock);
        g_playRequest = g_playlists[row].id;
        ReleaseSRWLockExclusive(&g_spotifyLock);
        SetEvent(g_queueWork);
        const RECT screen = g_mixerOpen ? g_mixerMonitor : g_overlayScreen;
        closeMenu();
        showChosen(screen, L""); // so you see which song it starts with
        return;
    } else if (panel == PANEL_QUEUE) {
        const QueuedSong song = visibleQueue()[row];
        AcquireSRWLockExclusive(&g_spotifyLock);
        g_skipRequest = song;
        ReleaseSRWLockExclusive(&g_spotifyLock);
        SetEvent(g_queueWork);
        const RECT screen = g_mixerOpen ? g_mixerMonitor : g_overlayScreen;
        closeMenu();
        showChosen(screen, song.title);
        return;
    } else if (panel == PANEL_APPS) {
        switchTo(nullptr, g_appRows[row].app.path, g_appRows[row].app.id, true);
    } else if (panel == PANEL_HEART) {
        g_mixerUsedAt = GetTickCount64();
        toggleLike();
        return; // the menu stays open
    } else {
        return;
    }
    closeMenu();
}

// You pressed a letter, a digit or Tab while holding the button.
void letterPressed(BYTE key) {
    g_letterUsed = true;
    if (key == VK_TAB) {
        switchTo(nullptr, L"");
        closeMenu();
    } else if (g_mixerOpen && g_panel == PANEL_WINDOWS && g_row >= 0 && g_row < rowsIn(PANEL_WINDOWS)) {
        g_mixerUsedAt = GetTickCount64();
        assignKey(key, g_windowRows[g_row].path);
        redrawMenu();
    } else if (g_appKeys.count(key)) {
        switchTo(nullptr, g_appKeys[key]);
        closeMenu();
    }
}

// Not Windows itself, and not a program that has just closed: those have no exe path.
bool isOpenProgram(const MixerApp& app) { return app.key.find(L'\\') != std::wstring::npos; }

void mixerArrived(const MixerSnapshot& snapshot) {
    if (!g_mixerOpen) return;
    const ULONGLONG now = GetTickCount64();
    size_t before = g_mixerRows.size();
    for (const MixerApp& app : snapshot.apps) {
        MixerApp* row = nullptr;
        for (MixerApp& existing : g_mixerRows) {
            if (existing.key == app.key) row = &existing;
        }
        if (row) {
            // Skip a volume from before your last change: the bar would jump back.
            if (snapshot.changesDone == g_changesMade) {
                row->volume = app.volume;
                row->muted = app.muted;
            }
            if (app.audible) row->heardAt = now;
        } else if (app.audible || (g_mixerRows.size() < MIXER_MAX_ROWS && isOpenProgram(app))) {
            // The silent ones are programs that used sound before and are still open.
            g_mixerRows.push_back(app);
            g_mixerRows.back().heardAt = app.audible ? now : 0;
        }
    }
    // Silent apps go at the bottom. Only at the start, and not once you selected
    // something: after that nothing may move while you're pointing at it.
    if (now - g_mixerOpenedAt < 300 && g_panel != PANEL_VOLUME) {
        std::stable_sort(g_mixerRows.begin(), g_mixerRows.end(), [](const MixerApp& a, const MixerApp& b) {
            return !isSilent(a) && isSilent(b);
        });
    }
    if (g_mixerRows.size() != before) showMixer();
    else if (g_mixerShown) refresh(BLOCK_VOLUME);
}

void listsArrived(const MenuData& data) {
    // Programs that were updated can have a new path.
    for (const OpenWindow& window : data.windows) {
        BYTE key = keyOf(window.path);
        if (key && g_appKeys[key] != window.path) setAppKey(key, window.path);
    }
    if (!g_mixerOpen) return;
    g_folderRows = data.folders;
    g_windowRows = data.windows;
    for (const auto& entry : g_appKeys) { // programs with a key that are closed now
        bool open = false;
        for (const OpenWindow& window : data.windows) open = open || sameProgram(window.path, entry.second);
        if (open) continue;
        std::wstring name = fileName(entry.second);
        g_windowRows.push_back({nullptr, entry.second, name.substr(0, name.rfind(L'.')) + L" (closed)", nullptr});
    }
    showBlock(BLOCK_LISTS);
    g_appRows = data.apps;
    showApps();
}

void newSong(const Song& song) {
    if (lstrcmpW(song.title, g_song.title) != 0) { // another song, another queue
        g_queueTries = 0;
        SetEvent(g_queueWork);
    }
    g_song = song;
    if (g_mixerOpen) showSpotify();
}

void queueArrived(const QueueResult& result) {
    g_queueState = result.state;
    g_queue = result.songs;
    // Skip an answer from before your last click: the heart would jump back.
    if (result.likesDone == g_likesMade) g_liked = result.liked;
    else if (result.current.uri != g_queueCurrent.uri) g_liked = -1;
    g_queueCurrent = result.current;
    if (result.likeFailed) notify(L"Spotify", L"That like didn't work. Try again.");
    else if (result.skipFailed) notify(L"Spotify", L"It couldn't go to that song. Try again.");
    else if (result.toggled && !g_spotifyShown) {
        notify(result.liked == 1 ? L"Added to your Liked Songs" : L"Removed from your Liked Songs", result.current.title);
    }
    g_fromPlaylist = result.playlist;
    // Just after a skip, Spotify's website can still be at the old song.
    if (g_spotifyShown && g_song.title[0] && result.state == QueueState::Ready &&
        result.current.title != g_song.title && g_queueTries < 3) {
        g_queueTries++;
        SetTimer(g_window, QUEUE_TIMER, 1000, nullptr);
    }
    if (g_spotifyShown) showSpotify(); // it can have another size now
}

void playlistsArrived(const std::vector<Playlist>& playlists) {
    // Don't move the rows while you're choosing one.
    if (g_spotifyShown && g_panel == PANEL_PLAYLISTS) {
        g_newPlaylists = playlists;
        g_newPlaylistsWait = true;
        return;
    }
    g_newPlaylistsWait = false;
    g_playlists = playlists;
    scrollPlaylists(g_playlistScroll);
    if (g_spotifyShown) showSpotify();
}

// ---------- opening Spotify first ----------

bool    g_opening = false;
Command g_openCommand = Command::Play; // what to do once Spotify is ready
int     g_openTicks = 0;               // half seconds since we opened it
int     g_nextTry = 0;                 // tick of the next attempt to play
int     g_tries = 0;

void openSpotify(Command command) {
    // "spotify:" is a link that Windows opens with Spotify, wherever it's installed.
    auto result = reinterpret_cast<INT_PTR>(
        ShellExecuteW(nullptr, L"open", L"spotify:", nullptr, nullptr, SW_SHOWNORMAL));
    if (result <= 32) { // that's how ShellExecute reports an error
        MessageBoxW(nullptr, L"Could not open Spotify. Is the desktop app installed?",
                    APP_NAME, MB_OK | MB_ICONWARNING);
        return;
    }
    g_opening = true;
    g_openCommand = command;
    g_openTicks = g_nextTry = g_tries = 0;
    SetTimer(g_window, OPEN_TIMER, 500, nullptr);
}

void stopOpening() {
    g_opening = false;
    KillTimer(g_window, OPEN_TIMER);
}

// Runs every half second. Spotify's window appears before its player is ready,
// so press play, look whether music started, and try again if it didn't.
void continueOpening() {
    if (!g_opening) return; // one last timer message can still be waiting
    g_openTicks++;
    if (g_openTicks > 120) { // give up after a minute
        stopOpening();
        return;
    }
    HWND spotify = findSpotify();
    if (!spotify) return;
    if (g_nextTry == 0) g_nextTry = g_openTicks + 6; // window is there, wait 3 seconds

    if (isPlaying(spotify) && (g_changedAt == 0 || GetTickCount64() - g_changedAt >= 1500)) {
        showOverlay(spotify, g_openCommand == Command::Next || g_openCommand == Command::Previous ? 1000 : 0);
        if (g_openCommand == Command::Next) sendToSpotify(spotify, APPCOMMAND_MEDIA_NEXTTRACK);
        if (g_openCommand == Command::Previous) sendToSpotify(spotify, APPCOMMAND_MEDIA_PREVIOUSTRACK);
        stopOpening();
    } else if (g_openTicks >= g_nextTry) {
        if (g_tries == 5) {
            stopOpening();
            return;
        }
        g_tries++;
        g_nextTry = g_openTicks + 10; // look again for 5 seconds
        setPlaying(spotify, true);
    }
}

void run(Command command) {
    if (g_opening) {
        if (command == Command::Stop) stopOpening(); // changed your mind
        return; // already starting, so extra presses do nothing
    }

    HWND spotify = findSpotify();
    if (!spotify) {
        if (command != Command::Stop && command != Command::Like) openSpotify(command); // nothing to stop
        return;
    }

    showOverlay(spotify, command == Command::Next || command == Command::Previous ? 1000 : 0);
    switch (command) {
    case Command::Toggle:   setPlaying(spotify, !isPlaying(spotify)); break;
    case Command::Play:     setPlaying(spotify, true);  break;
    case Command::Stop:     setPlaying(spotify, false); break;
    case Command::Next:     sendToSpotify(spotify, APPCOMMAND_MEDIA_NEXTTRACK); break;
    case Command::Previous: sendToSpotify(spotify, APPCOMMAND_MEDIA_PREVIOUSTRACK); break;
    case Command::Like:     toggleLike(); break;
    case Command::Mixer:
    case Command::Swap:
    case Command::Hold:
    case Command::Pick:     break; // not for Spotify
    }
}

void pressPending() {
    for (Action& action : g_actions) {
        for (; action.pending > 0; action.pending--) run(action.command);
    }
}

// ---------- screenshots ----------

// This runs on its own thread, because making a PNG can take a moment and the
// main thread must stay fast for the mouse hook.

struct ScreenshotConfig {
    bool enabled;
    std::wstring folder;
};

HWND g_clipboardWindow = nullptr; // made by the screenshot thread
std::wstring g_lastScreenshot;    // opened when you click the notification

bool makeFolder(const std::wstring& path) {
    if (path.empty()) return false;
    SHCreateDirectoryExW(nullptr, path.c_str(), nullptr); // also makes the folders above it
    return isFolder(path);
}

// Your folder, or Pictures\AutoScreenshots if that's not available (for example
// when the drive isn't connected).
std::wstring screenshotFolder(const std::wstring& wanted) {
    if (makeFolder(wanted)) return wanted;
    wchar_t pictures[MAX_PATH] = L"";
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_MYPICTURES, nullptr, 0, pictures))) return L"";
    std::wstring folder = std::wstring(pictures) + L"\\AutoScreenshots";
    return makeFolder(folder) ? folder : L"";
}

bool findPngEncoder(CLSID& id) {
    UINT count = 0, bytes = 0;
    Gdiplus::GetImageEncodersSize(&count, &bytes);
    if (bytes == 0) return false;
    std::vector<BYTE> buffer(bytes);
    auto* encoders = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buffer.data());
    Gdiplus::GetImageEncoders(count, bytes, encoders);
    for (UINT i = 0; i < count; i++) {
        if (lstrcmpW(encoders[i].MimeType, L"image/png") == 0) {
            id = encoders[i].Clsid;
            return true;
        }
    }
    return false;
}

// A number that is practically unique for the image on the clipboard.
unsigned long long hashClipboardImage() {
    HANDLE data = GetClipboardData(CF_DIB);
    if (!data) return 0;
    SIZE_T size = GlobalSize(data);
    const BYTE* bytes = static_cast<const BYTE*>(GlobalLock(data));
    if (!bytes) return 0;
    unsigned long long hash = 14695981039346656037ULL;
    for (SIZE_T i = 0; i < size; i++) {
        hash ^= bytes[i];
        hash *= 1099511628211ULL;
    }
    GlobalUnlock(data);
    return hash;
}

// Returns the path of the saved file, or an empty text if nothing was saved.
std::wstring saveClipboardImage(HWND window, const std::wstring& wantedFolder, const CLSID& png) {
    if (!IsClipboardFormatAvailable(CF_BITMAP)) return L""; // not an image

    // An image copied from a browser comes with HTML. A screenshot doesn't.
    static UINT html = RegisterClipboardFormatW(L"HTML Format");
    if (IsClipboardFormatAvailable(html)) return L"";

    bool opened = false; // another program may still be using the clipboard
    for (int i = 0; i < 10 && !opened; i++) {
        opened = OpenClipboard(window) != 0;
        if (!opened) Sleep(50);
    }
    if (!opened) return L"";

    // Win+Shift+S puts the same image on the clipboard twice: save it once.
    static unsigned long long lastHash = 0;
    unsigned long long hash = hashClipboardImage();
    std::wstring saved;
    if (hash == 0 || hash != lastHash) {
        std::wstring folder = screenshotFolder(wantedFolder);
        // The clipboard owns this picture, so we must not delete it.
        HBITMAP picture = static_cast<HBITMAP>(GetClipboardData(CF_BITMAP));
        if (picture && !folder.empty()) {
            SYSTEMTIME t;
            GetLocalTime(&t);
            wchar_t name[80];
            wsprintfW(name, L"\\Screenshot_%04d-%02d-%02d_%02d-%02d-%02d-%03d.png", t.wYear, t.wMonth,
                      t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
            std::wstring path = folder + name;
            Gdiplus::Bitmap image(picture, nullptr);
            if (image.Save(path.c_str(), &png, nullptr) == Gdiplus::Ok) {
                saved = path;
                lastHash = hash;
            }
        }
    }
    CloseClipboard();
    return saved;
}

LRESULT CALLBACK clipboardProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    static ScreenshotConfig config = {false, L""};
    static DWORD lastChange = 0;
    static CLSID png = {};
    static bool havePng = findPngEncoder(png);

    if (message == WM_NEW_CONFIG) {
        auto* received = reinterpret_cast<ScreenshotConfig*>(lParam);
        config = *received;
        delete received;
        return 0;
    }
    if (message == WM_CLIPBOARDUPDATE) {
        DWORD change = GetClipboardSequenceNumber();
        if (!config.enabled || !havePng || change == lastChange) return 0;
        lastChange = change;
        std::wstring path = saveClipboardImage(window, config.folder, png);
        if (!path.empty()) {
            // The main thread shows the notification and deletes the text.
            auto* text = new std::wstring(path);
            if (!PostMessageW(g_window, WM_SAVED, 0, reinterpret_cast<LPARAM>(text))) delete text;
        }
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

DWORD WINAPI screenshotThread(void* readyEvent) {
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token = 0;
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok) {
        WNDCLASSW windowClass = {};
        windowClass.lpfnWndProc = clipboardProc;
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.lpszClassName = L"CToolsClipboard";
        RegisterClassW(&windowClass);
        // HWND_MESSAGE: a window that is never visible and only gets messages.
        HWND window = CreateWindowExW(0, windowClass.lpszClassName, L"", 0, 0, 0, 0, 0,
                                      HWND_MESSAGE, nullptr, windowClass.hInstance, nullptr);
        if (window && AddClipboardFormatListener(window)) g_clipboardWindow = window;
    }
    SetEvent(static_cast<HANDLE>(readyEvent)); // the main thread waits for this
    if (!g_clipboardWindow) return 1;

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) DispatchMessageW(&message);
    return 0;
}

bool startScreenshots() {
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ready) return false;
    HANDLE thread = CreateThread(nullptr, 0, screenshotThread, ready, 0, nullptr);
    if (thread) {
        WaitForSingleObject(ready, INFINITE);
        CloseHandle(thread); // the thread itself keeps running
    }
    CloseHandle(ready);
    return g_clipboardWindow != nullptr;
}

void configureScreenshots() {
    if (!g_clipboardWindow) return;
    auto* config = new ScreenshotConfig{g_settings.screenshots, g_settings.folder};
    if (!PostMessageW(g_clipboardWindow, WM_NEW_CONFIG, 0, reinterpret_cast<LPARAM>(config))) {
        delete config;
    }
}

void openScreenshotFolder() {
    std::wstring folder = screenshotFolder(g_settings.folder);
    ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void showLastScreenshot() {
    if (g_lastScreenshot.empty()) return;
    std::wstring arguments = L"/select,\"" + g_lastScreenshot + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", arguments.c_str(), nullptr, SW_SHOWNORMAL);
}

// ---------- tray icon ----------

// Our own icon, from ctools.rc. "size" is SM_CXICON or SM_CXSMICON.
HICON ownIcon(int size) {
    const int pixels = GetSystemMetrics(size);
    HICON icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ICON_ID), IMAGE_ICON,
                                               pixels, pixels, LR_DEFAULTCOLOR));
    return icon ? icon : LoadIconW(nullptr, reinterpret_cast<LPCWSTR>(IDI_APPLICATION));
}

void addTrayIcon() {
    NOTIFYICONDATAW icon = {};
    icon.cbSize = sizeof(icon);
    icon.hWnd = g_window;
    icon.uID = 1;
    icon.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    icon.uCallbackMessage = WM_TRAY;
    static HICON own = ownIcon(SM_CXSMICON);
    icon.hIcon = own;
    lstrcpynW(icon.szTip, L"CTools - click for settings", ARRAYSIZE(icon.szTip));
    Shell_NotifyIconW(NIM_ADD, &icon);
}

void removeTrayIcon() {
    NOTIFYICONDATAW icon = {};
    icon.cbSize = sizeof(icon);
    icon.hWnd = g_window;
    icon.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &icon);
}

void notify(const wchar_t* title, const std::wstring& text) {
    NOTIFYICONDATAW icon = {};
    icon.cbSize = sizeof(icon);
    icon.hWnd = g_window;
    icon.uID = 1;
    icon.uFlags = NIF_INFO;
    icon.dwInfoFlags = NIIF_INFO;
    lstrcpynW(icon.szInfoTitle, title, ARRAYSIZE(icon.szInfoTitle));
    lstrcpynW(icon.szInfo, text.c_str(), ARRAYSIZE(icon.szInfo));
    Shell_NotifyIconW(NIM_MODIFY, &icon);
}

void notifySaved(const std::wstring& path) {
    g_lastScreenshot = path;
    if (g_settings.notify) notify(L"Screenshot saved", path);
}

void showTrayMenu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, MENU_SETTINGS, L"Settings...");
    AppendMenuW(menu, MF_STRING, MENU_FOLDER, L"Open screenshots folder");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, MENU_QUIT, L"Quit");

    POINT mouse;
    GetCursorPos(&mouse);
    SetForegroundWindow(g_window); // otherwise the menu won't close when you click away
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, mouse.x, mouse.y, 0, g_window, nullptr);
    DestroyMenu(menu);
}

// ---------- the box where you press a keybind ----------

std::wstring keyName(BYTE key, bool extended) {
    if (key == VK_MBUTTON)  return L"Middle mouse button";
    if (key == VK_XBUTTON1) return L"Mouse side button 1";
    if (key == VK_XBUTTON2) return L"Mouse side button 2";
    LONG scanCode = static_cast<LONG>(MapVirtualKeyW(key, MAPVK_VK_TO_VSC)) << 16;
    if (extended) scanCode |= 1 << 24; // e.g. arrows, not the numpad
    wchar_t name[50] = L"";
    if (GetKeyNameTextW(scanCode, name, 50) == 0) wsprintfW(name, L"Key %d", key);
    return name;
}

void showKeybind(HWND box, DWORD keybind) {
    const BYTE key = LOBYTE(keybind), flags = HIBYTE(keybind);
    std::wstring text;
    if (flags & HOTKEYF_CONTROL) text += L"Ctrl + ";
    if (flags & HOTKEYF_SHIFT)   text += L"Shift + ";
    if (flags & HOTKEYF_ALT)     text += L"Alt + ";
    for (BYTE other : {LOBYTE(HIWORD(keybind)), HIBYTE(HIWORD(keybind))}) {
        if (other != 0) text += keyName(other, other >= VK_PRIOR && other <= VK_DELETE) + L" + ";
    }
    text += keyName(key, (flags & HOTKEYF_EXT) != 0);
    // Two mouse buttons don't fit in the box with their full names.
    if (isCombination(keybind)) {
        for (const wchar_t* part : {L"Mouse side", L"Middle mouse"}) {
            size_t place = 0;
            while ((place = text.find(part, place)) != std::wstring::npos) {
                if (part[1] == L'o') text.replace(place, 10, L"Side");
                else text.replace(place, 12, L"Middle");
            }
        }
    }
    SetWindowTextW(box, key != 0 ? text.c_str() : L"Not set");
}

// The keybind you make by pressing this key now, with everything you're holding.
DWORD pressedKeybind(BYTE key, BYTE extra) {
    BYTE others[2] = {};
    int count = 0;
    for (int other = VK_MBUTTON; other < 0xE5 && count < 2; other++) {
        const bool modifier = (other >= VK_SHIFT && other <= VK_MENU) || (other >= VK_LSHIFT && other <= VK_RMENU) ||
                              other == VK_LWIN || other == VK_RWIN;
        if (!modifier && other != key && (GetAsyncKeyState(other) & 0x8000)) others[count++] = static_cast<BYTE>(other);
    }
    return MAKELONG(MAKEWORD(key, heldModifiers() | extra), MAKEWORD(others[0], others[1]));
}

void chooseKeybind(HWND box, DWORD keybind) {
    for (Action& action : g_actions) {
        if (action.keyBox == box) action.chosen = keybind;
    }
    showKeybind(box, keybind);
}

// A normal text box, except that pressing something shows its name.
LRESULT CALLBACK keyBoxProc(HWND box, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_GETDLGCODE:
        return DLGC_WANTALLKEYS; // also Tab, Enter and Escape

    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: { // SYSKEYDOWN is used when Alt is held
        BYTE key = static_cast<BYTE>(wParam);
        if (key == VK_CONTROL || key == VK_SHIFT || key == VK_MENU ||
            key == VK_LWIN || key == VK_RWIN) return 0; // wait for the real key
        if (lParam & (1 << 30)) return 0; // you're still holding it
        chooseKeybind(box, pressedKeybind(key, lParam & (1 << 24) ? HOTKEYF_EXT : 0));
        return 0;
    }

    case WM_MBUTTONDOWN:
        SetFocus(box);
        chooseKeybind(box, pressedKeybind(VK_MBUTTON, 0));
        return 0;

    case WM_XBUTTONDOWN:
        SetFocus(box);
        chooseKeybind(box, pressedKeybind(HIWORD(wParam) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2, 0));
        return TRUE;

    case WM_LBUTTONDOWN:
        SetFocus(box);
        return 0;

    // Block everything else a text box does with keys and clicks.
    case WM_CHAR:
    case WM_SYSCHAR:
    case WM_SYSKEYUP:
    case WM_MBUTTONUP:
    case WM_XBUTTONUP:
    case WM_LBUTTONDBLCLK:
    case WM_CONTEXTMENU:
    case WM_PASTE:
        return 0;
    }
    return CallWindowProcW(g_editProc, box, message, wParam, lParam);
}

// ---------- color picker ----------

// Your keybind shows a magnifier next to the mouse. A click copies the color in
// the middle of it.

constexpr int PICK_PIXELS = 11; // how many pixels it shows next to each other
constexpr int PICK_ZOOM = 13;   // how big each of them is
constexpr int PICK_MARGIN = 12;
constexpr int PICK_WIDTH = PICK_PIXELS * PICK_ZOOM + 2 * PICK_MARGIN;
constexpr int PICK_HEIGHT = PICK_WIDTH + 28;

HWND g_picker = nullptr;
HDC g_pickPixels = nullptr; // a copy of the screen around the mouse
COLORREF g_pickColor = 0;
bool g_pickDone = false;    // copied: it still shows that for a moment

bool copyText(const std::wstring& text);
bool startMouseHook();

// Windows pretends that a screen with 125% or 150% scaling has fewer pixels, unless
// you ask for the real ones. This does that for as long as it exists.
struct RealPixels {
    HANDLE (WINAPI* setAwareness)(HANDLE) = nullptr;
    HANDLE before = nullptr;
    RealPixels() {
        if (loadFunction(LoadLibraryW(L"user32.dll"), "SetThreadDpiAwarenessContext", setAwareness)) {
            before = setAwareness(reinterpret_cast<HANDLE>(static_cast<INT_PTR>(-4)));
        }
    }
    ~RealPixels() {
        if (before) setAwareness(before);
    }
};

std::wstring colorCode(COLORREF color, bool rgb) {
    if (!rgb) return L"#" + colorToText(color);
    return L"rgb(" + std::to_wstring(GetRValue(color)) + L", " + std::to_wstring(GetGValue(color)) + L", " +
           std::to_wstring(GetBValue(color)) + L")";
}

void drawPicker(HDC dc) {
    fill(dc, {0, 0, PICK_WIDTH, PICK_HEIGHT}, BACKGROUND);
    SetBkMode(dc, TRANSPARENT);
    const int size = PICK_PIXELS * PICK_ZOOM, middle = PICK_MARGIN + PICK_PIXELS / 2 * PICK_ZOOM;
    SetStretchBltMode(dc, COLORONCOLOR);
    StretchBlt(dc, PICK_MARGIN, PICK_MARGIN, size, size, g_pickPixels, 0, 0, PICK_PIXELS, PICK_PIXELS, SRCCOPY);
    // A white and a black square, so that you can see it on every color.
    fill(dc, {middle - 2, middle - 2, middle + PICK_ZOOM + 2, middle + PICK_ZOOM + 2}, RGB(0, 0, 0));
    fill(dc, {middle - 1, middle - 1, middle + PICK_ZOOM + 1, middle + PICK_ZOOM + 1}, RGB(255, 255, 255));
    fill(dc, {middle, middle, middle + PICK_ZOOM, middle + PICK_ZOOM}, g_pickColor);

    const int top = PICK_MARGIN + size + 8;
    fill(dc, {PICK_MARGIN, top, PICK_MARGIN + 20, top + 20}, g_pickColor);
    drawText(dc, menuFont(true), RGB(255, 255, 255),
             g_pickDone ? L"Copied" : colorCode(g_pickColor, g_settings.pickRgb).c_str(),
             {PICK_MARGIN + 28, top, PICK_WIDTH, top + 20}, DT_LEFT | DT_VCENTER);
}

LRESULT CALLBACK pickerProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_PAINT) {
        paintWindow(window, PICK_WIDTH, PICK_HEIGHT, drawPicker);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void createPicker(HINSTANCE instance) {
    RealPixels real; // the window keeps this
    g_picker = createTopWindow(instance, L"CToolsPicker", pickerProc, PICK_WIDTH, PICK_HEIGHT);
    if (g_picker) SetLayeredWindowAttributes(g_picker, 0, opacityByte(98), LWA_ALPHA);
}

void closePicker() {
    if (!g_picking && !g_pickDone) return;
    KillTimer(g_window, PICK_TIMER);
    UnregisterHotKey(g_window, ESCAPE_ID);
    g_picking = g_pickDone = false;
    ShowWindow(g_picker, SW_HIDE);
    stopUnusedHook();
}

// Every 15 ms: follows the mouse and looks at the pixels around it.
void pickTick() {
    if (!g_picking) { // it has shown "Copied" long enough
        closePicker();
        return;
    }
    RealPixels real;
    POINT mouse = {};
    GetCursorPos(&mouse);
    HDC screen = GetDC(nullptr);
    if (!g_pickPixels) {
        g_pickPixels = CreateCompatibleDC(screen);
        SelectObject(g_pickPixels, CreateCompatibleBitmap(screen, PICK_PIXELS, PICK_PIXELS));
    }
    const int half = PICK_PIXELS / 2;
    BitBlt(g_pickPixels, 0, 0, PICK_PIXELS, PICK_PIXELS, screen, mouse.x - half, mouse.y - half, SRCCOPY);
    ReleaseDC(nullptr, screen);
    g_pickColor = GetPixel(g_pickPixels, half, half) & 0xFFFFFF;

    // Next to the mouse, but always completely on the same screen.
    MONITORINFO info = {};
    info.cbSize = sizeof(info);
    GetMonitorInfoW(MonitorFromPoint(mouse, MONITOR_DEFAULTTONEAREST), &info);
    int left = mouse.x + 24, top = mouse.y + 24;
    if (left + PICK_WIDTH > info.rcMonitor.right) left = mouse.x - 24 - PICK_WIDTH;
    if (top + PICK_HEIGHT > info.rcMonitor.bottom) top = mouse.y - 24 - PICK_HEIGHT;
    SetWindowPos(g_picker, HWND_TOPMOST, left, top, PICK_WIDTH, PICK_HEIGHT, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_picker, nullptr, FALSE);
}

void startPicking() {
    closePicker(); // it can still say "Copied"
    if (!g_picker || !startMouseHook()) return;
    closeMenu();
    g_picking = true;
    RegisterHotKey(g_window, ESCAPE_ID, MOD_NOREPEAT, VK_ESCAPE);
    pickTick();
    SetTimer(g_window, PICK_TIMER, 15, nullptr);
}

// You clicked: copies the color that the magnifier shows.
void finishPicking() {
    if (!g_picking) return;
    if (!copyText(colorCode(g_pickColor, g_settings.pickRgb))) {
        closePicker();
        notify(L"Color picker", L"The color couldn't be copied. Try again.");
        return;
    }
    g_picking = false; // so your next click is normal again
    g_pickDone = true;
    UnregisterHotKey(g_window, ESCAPE_ID);
    InvalidateRect(g_picker, nullptr, FALSE);
    SetTimer(g_window, PICK_TIMER, 900, nullptr);
}

// ---------- updates ----------

// CTools looks at the newest release on its own GitHub page. If that is newer, it
// downloads ctools.exe, checks it, and starts it once you're not using CTools.

enum class UpdateResult { Newest, Failed, Found, Ready };

HANDLE g_updateWork = nullptr;          // you clicked "Check for updates"
std::wstring g_readyVersion;            // installed, but not started yet
bool g_updateAsked = false;             // you clicked the button, so you're waiting for it
HWND g_updateButton, g_updateText;      // in the settings window

std::wstring oldExe() { return std::wstring(INSTALLED_EXE) + L".old"; }

// "1.4" or "v1.4" becomes {1, 4}. Anything else gives an empty list.
std::vector<int> readVersion(const std::string& text) {
    std::vector<int> parts;
    size_t at = !text.empty() && text[0] == 'v' ? 1 : 0;
    while (true) {
        size_t start = at;
        int number = 0;
        while (at < text.size() && text[at] >= '0' && text[at] <= '9' && at - start < 5) number = number * 10 + (text[at++] - '0');
        if (at == start || parts.size() == 4) return {};
        parts.push_back(number);
        if (at == text.size()) return parts;
        if (text[at++] != '.') return {};
    }
}

bool isNewer(const std::string& version, const std::string& than) {
    std::vector<int> a = readVersion(version), b = readVersion(than);
    if (a.empty()) return false;
    a.resize(4);
    b.resize(4);
    return a > b;
}

std::string hashText(const std::string& data) {
    BYTE hash[32] = {};
    if (!sha256(data, hash)) return "";
    std::string text;
    for (BYTE part : hash) {
        text += "0123456789abcdef"[part >> 4];
        text += "0123456789abcdef"[part & 15];
    }
    return text;
}

// Windows doesn't let you overwrite a program that runs, but you may rename it.
bool replaceExe(const std::string& data) {
    const std::wstring fresh = std::wstring(INSTALLED_EXE) + L".new";
    HANDLE file = CreateFileW(fresh.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(file, data.data(), static_cast<DWORD>(data.size()), &written, nullptr) &&
              written == data.size() && FlushFileBuffers(file);
    CloseHandle(file);
    if (ok && MoveFileExW(INSTALLED_EXE, oldExe().c_str(), MOVEFILE_REPLACE_EXISTING)) {
        if (MoveFileExW(fresh.c_str(), INSTALLED_EXE, MOVEFILE_REPLACE_EXISTING)) return true;
        MoveFileExW(oldExe().c_str(), INSTALLED_EXE, MOVEFILE_REPLACE_EXISTING); // put it back
    }
    DeleteFileW(fresh.c_str());
    return false;
}

UpdateResult checkForUpdate(std::wstring& version) {
    std::string answer;
    Json release;
    if (askWebsite(L"GET", L"api.github.com", GITHUB_LATEST, L"Accept: application/vnd.github+json\r\n", "", answer) != 200 ||
        !JsonReader(answer).read(release)) return UpdateResult::Failed;

    const std::string tag = release["tag_name"].text;
    if (!isNewer(tag, narrow(VERSION))) return UpdateResult::Newest;
    // If a release has the wrong version number inside, don't install it over and over.
    wchar_t last[40] = L"";
    GetPrivateProfileStringW(L"Updates", L"Installed", L"", last, ARRAYSIZE(last), SETTINGS_FILE);
    if (widen(tag) == last) return UpdateResult::Newest;

    std::string expected; // GitHub's own fingerprint of the file
    for (const Json& file : release["assets"].items) {
        if (file["name"].text == "ctools.exe") expected = file["digest"].text;
    }
    if (expected.size() != 71 || expected.compare(0, 7, "sha256:") != 0) return UpdateResult::Failed;

    auto* found = new std::wstring(widen(tag));
    if (!PostMessageW(g_window, WM_UPDATE, static_cast<WPARAM>(UpdateResult::Found), reinterpret_cast<LPARAM>(found))) delete found;

    // The address is made here, so it can't point to another website.
    std::string exe;
    const std::wstring path = GITHUB_DOWNLOAD + widen(tag) + L"/ctools.exe";
    if (askWebsite(L"GET", L"github.com", path.c_str(), L"", "", exe) != 200) return UpdateResult::Failed;
    if (exe.size() < 100000 || exe.compare(0, 2, "MZ") != 0 || "sha256:" + hashText(exe) != expected) return UpdateResult::Failed;
    if (!replaceExe(exe)) return UpdateResult::Failed;
    writeText(L"Updates", L"Installed", widen(tag));
    version = widen(tag);
    return UpdateResult::Ready;
}

DWORD WINAPI updateThread(void*) {
    DWORD wait = 30 * 1000; // right after starting, Windows is busy enough
    while (true) {
        bool asked = WaitForSingleObject(g_updateWork, wait) == WAIT_OBJECT_0;
        wait = 6 * 60 * 60 * 1000;
        if (!asked && readNumber(L"Updates", L"Automatic", 1) == 0) continue;
        auto* version = new std::wstring;
        UpdateResult result = checkForUpdate(*version);
        if (!PostMessageW(g_window, WM_UPDATE, static_cast<WPARAM>(result), reinterpret_cast<LPARAM>(version))) delete version;
        if (result == UpdateResult::Ready) return 0; // the new version goes on from here
    }
}

void startUpdates() {
    g_updateWork = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HANDLE thread = g_updateWork ? CreateThread(nullptr, 0, updateThread, nullptr, 0, nullptr) : nullptr;
    if (thread) CloseHandle(thread);
}

// You aren't doing anything with CTools now, so you won't notice that it restarts.
bool isQuiet() {
    return !IsWindowVisible(g_window) && !g_mixerOpen && !g_overlayActive && !g_swapping && !g_loggingIn && !g_opening && !g_picking;
}

bool hasChanges();
extern int g_page;

void startNewVersion() {
    if (g_readyVersion.empty()) return;
    KillTimer(g_window, UPDATE_TIMER);
    std::wstring arguments = L"--updated";
    if (IsWindowVisible(g_window)) { // then the new version opens them again, at the same place
        RECT place = {};
        GetWindowRect(g_window, &place);
        arguments += L" --settings " + std::to_wstring(g_page) + L" " + std::to_wstring(place.left) + L" " + std::to_wstring(place.top);
    }
    AllowSetForegroundWindow(ASFW_ANY); // so its window may come to the front
    HINSTANCE result = ShellExecuteW(nullptr, L"open", INSTALLED_EXE, arguments.c_str(), SETTINGS_FOLDER, SW_SHOWNORMAL);
    // If that fails, the new version starts together with Windows next time.
    if (reinterpret_cast<INT_PTR>(result) > 32) DestroyWindow(g_window);
}

void updateArrived(UpdateResult result, const std::wstring& version) {
    if (result == UpdateResult::Found) {
        EnableWindow(g_updateButton, FALSE);
        SetWindowTextW(g_updateText, (L"Downloading version " + version + L"...").c_str());
        return;
    }
    EnableWindow(g_updateButton, TRUE);
    const bool asked = g_updateAsked;
    g_updateAsked = false;
    if (result != UpdateResult::Ready) {
        SetWindowTextW(g_updateText, result == UpdateResult::Newest ? L"You have the newest version."
                                                                    : L"Couldn't get the update. Try again later.");
        return;
    }
    g_readyVersion = version;
    if (asked && !hasChanges()) {
        startNewVersion();
        return;
    }
    SetWindowTextW(g_updateButton, L"Restart now");
    SetWindowTextW(g_updateText, (L"Version " + version + (asked ? L" is ready. Save or cancel your changes, then CTools restarts."
                                                                 : L" is ready. CTools restarts when you close this window.")).c_str());
    SetTimer(g_window, UPDATE_TIMER, 1000, nullptr);
}

void updateClicked() {
    if (!g_readyVersion.empty()) {
        if (hasChanges() && MessageBoxW(g_window, L"Your changes aren't saved yet. Restart without them?", APP_NAME,
                                        MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return;
        startNewVersion();
        return;
    }
    if (!g_updateWork) return;
    g_updateAsked = true;
    EnableWindow(g_updateButton, FALSE);
    SetWindowTextW(g_updateText, L"Checking...");
    SetEvent(g_updateWork);
}

// ---------- settings window ----------

// Windows draws old-fashioned buttons for a program like this, so we draw our own.

constexpr int SETTINGS_WIDTH = 680;
constexpr int SETTINGS_HEIGHT = 535;
constexpr int HEADER = 64;
constexpr int SIDEBAR = 160;
constexpr COLORREF DARK = RGB(24, 24, 24);       // the background
constexpr COLORREF SIDEBAR_COLOR = RGB(32, 32, 32);
constexpr COLORREF FIELD_COLOR = RGB(45, 45, 45); // text boxes
constexpr COLORREF BUTTON_COLOR = RGB(58, 58, 58);

constexpr int PAGE_ALWAYS = -1; // on every page
constexpr int PAGE_SPOTIFY = 0;
constexpr int PAGE_MENU = 1;
constexpr int PAGE_LAYOUT = 2;
constexpr int PAGE_SCREENSHOTS = 3;
constexpr int PAGE_TOOLS = 4;
constexpr int PAGE_GENERAL = 5;
constexpr int PAGE_COUNT = 6;

enum class Look { Label, Hint, Field, Toggle, Button, MainButton, Choice, Tab, Slider };

struct Control {
    HWND window;
    int page;
    Look look;
    RECT area;
    bool on;  // for a toggle
};
std::vector<Control> g_controls;
int g_page = PAGE_SPOTIFY;

HWND g_startupCheck, g_updatesCheck, g_spotifyCheck, g_overlayCheck, g_overlayMoreCheck, g_mixerCheck, g_screenshotsCheck, g_notifyCheck;
HWND g_hexChoice, g_rgbChoice;
HWND g_folderBox;
HWND g_colorExample;
HWND g_windowsColorCheck, g_textSlider, g_backgroundSlider;
WNDPROC g_buttonProc = nullptr;

int& sliderValue(HWND slider) { return slider == g_textSlider ? g_chosen.textOpacity : g_chosen.backgroundOpacity; }
int sliderLowest(HWND slider) { return slider == g_textSlider ? MIN_TEXT : 0; }

// The line of the slider, inside its control.
int sliderLeft(const RECT& area)  { return area.left + 10; }
int sliderRight(const RECT& area) { return area.right - 60; } // the percentage is next to it

HWND g_clientBox;
HWND g_spotifyText, g_everythingText, g_everythingButton, g_recheckButton;

Control* findControl(HWND window) {
    for (Control& control : g_controls) {
        if (control.window == window) return &control;
    }
    return nullptr;
}

int pageOf(HWND window) {
    const Control* control = findControl(window);
    return control ? control->page : PAGE_SPOTIFY;
}

void setCheck(HWND toggle, bool on) {
    Control* control = findControl(toggle);
    if (!control) return;
    control->on = on;
    InvalidateRect(toggle, nullptr, FALSE);
}

bool isChecked(HWND toggle) {
    const Control* control = findControl(toggle);
    return control && control->on;
}

void showPage(int page) {
    g_page = page;
    for (const Control& control : g_controls) {
        if (control.page != PAGE_ALWAYS) ShowWindow(control.window, control.page == page ? SW_SHOWNA : SW_HIDE);
        if (control.look == Look::Tab) InvalidateRect(control.window, nullptr, FALSE);
    }
    InvalidateRect(g_window, nullptr, FALSE);
}

// Switches off what does nothing with your other choices.
void chooseOpacity(HWND slider, int percent) {
    percent = (std::max)(sliderLowest(slider), (std::min)(percent, 100));
    if (percent == sliderValue(slider)) return;
    sliderValue(slider) = percent;
    InvalidateRect(slider, nullptr, FALSE);
    refreshAll(); // you see it around the settings right away
}

LRESULT CALLBACK sliderProc(HWND slider, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        SetFocus(slider);
        SetCapture(slider); // also follow the mouse outside of it
        [[fallthrough]];
    case WM_MOUSEMOVE:
        if (GetCapture() == slider) {
            RECT area = {};
            GetClientRect(slider, &area);
            const int left = sliderLeft(area), width = sliderRight(area) - left;
            if (width > 0) {
                const int lowest = sliderLowest(slider);
                chooseOpacity(slider, lowest + ((static_cast<short>(LOWORD(lParam)) - left) * (100 - lowest) + width / 2) / width);
            }
        }
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == slider) ReleaseCapture();
        return 0;
    case WM_KEYDOWN:
        if (wParam == VK_LEFT || wParam == VK_DOWN) { chooseOpacity(slider, sliderValue(slider) - 5); return 0; }
        if (wParam == VK_RIGHT || wParam == VK_UP)  { chooseOpacity(slider, sliderValue(slider) + 5); return 0; }
        break;
    }
    return CallWindowProcW(g_buttonProc, slider, message, wParam, lParam);
}

void enableChoices() {
    EnableWindow(g_overlayMoreCheck, isChecked(g_overlayCheck));
    InvalidateRect(g_overlayMoreCheck, nullptr, FALSE);
}

HFONT settingsFont(int size, bool bold) {
    static std::map<std::pair<int, bool>, HFONT> fonts;
    HFONT& font = fonts[{size, bold}];
    if (!font) font = CreateFontW(-size, 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                  CLEARTYPE_QUALITY, 0, L"Segoe UI");
    return font;
}

void fillRound(HDC dc, const RECT& area, int radius, COLORREF color) {
    const int size = radius * 2, x = area.left, y = area.top;
    const int right = area.right - size - 1, bottom = area.bottom - size - 1;
    Gdiplus::GraphicsPath path;
    path.AddArc(x, y, size, size, 180, 90);
    path.AddArc(right, y, size, size, 270, 90);
    path.AddArc(right, bottom, size, size, 0, 90);
    path.AddArc(x, bottom, size, size, 90, 90);
    path.CloseFigure();
    Gdiplus::Graphics graphics(dc);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    Gdiplus::SolidBrush brush(Gdiplus::Color(GetRValue(color), GetGValue(color), GetBValue(color)));
    graphics.FillPath(&brush, &path);
}

// A heart as wide as the area: filled if you like the song, otherwise only a line.
void drawHeart(HDC dc, const RECT& area, bool filled, COLORREF color) {
    using Gdiplus::REAL;
    const REAL x = static_cast<REAL>(area.left), y = static_cast<REAL>(area.top);
    const REAL w = static_cast<REAL>(area.right - area.left - 1), h = static_cast<REAL>(area.bottom - area.top - 1);
    Gdiplus::GraphicsPath path;
    path.AddBezier(x + w * 0.5f, y + h * 0.27f, x + w * 0.38f, y - h * 0.05f, x, y - h * 0.02f, x, y + h * 0.34f);
    path.AddBezier(x, y + h * 0.34f, x, y + h * 0.62f, x + w * 0.3f, y + h * 0.8f, x + w * 0.5f, y + h);
    path.AddBezier(x + w * 0.5f, y + h, x + w * 0.7f, y + h * 0.8f, x + w, y + h * 0.62f, x + w, y + h * 0.34f);
    path.AddBezier(x + w, y + h * 0.34f, x + w, y - h * 0.02f, x + w * 0.62f, y - h * 0.05f, x + w * 0.5f, y + h * 0.27f);
    path.CloseFigure();
    Gdiplus::Graphics graphics(dc);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    const Gdiplus::Color paint(GetRValue(color), GetGValue(color), GetBValue(color));
    if (filled) {
        Gdiplus::SolidBrush brush(paint);
        graphics.FillPath(&brush, &path);
    } else {
        Gdiplus::Pen pen(paint, 1.6f);
        graphics.DrawPath(&pen, &path);
    }
}

// Black or white, whichever is easier to read on this color.
COLORREF textOn(COLORREF color) {
    int brightness = (GetRValue(color) * 299 + GetGValue(color) * 587 + GetBValue(color) * 114) / 1000;
    return brightness > 140 ? RGB(0, 0, 0) : RGB(255, 255, 255);
}

// What is behind the buttons: the top with the name, the pages and the text boxes.
void drawSettings(HDC dc) {
    SetBkMode(dc, TRANSPARENT);
    fill(dc, {0, 0, SETTINGS_WIDTH, SETTINGS_HEIGHT}, DARK);
    fill(dc, {0, HEADER, SIDEBAR, SETTINGS_HEIGHT}, SIDEBAR_COLOR);
    fill(dc, {0, HEADER, SETTINGS_WIDTH, HEADER + 1}, FIELD_COLOR);
    drawText(dc, settingsFont(24, true), RGB(255, 255, 255), APP_NAME, {20, 14, 110, 50}, DT_LEFT | DT_VCENTER);
    drawText(dc, settingsFont(15, false), RGB(160, 160, 160), (std::wstring(L"Version ") + VERSION).c_str(),
             {112, 17, 206, 51}, DT_LEFT | DT_VCENTER);
    for (const Control& control : g_controls) {
        if (control.look != Look::Field || control.page != g_page) continue;
        fillRound(dc, control.area, 6, FIELD_COLOR);
    }
}

void drawControl(const DRAWITEMSTRUCT& item) {
    const Control* control = findControl(item.hwndItem);
    if (!control) return;
    const RECT area = item.rcItem;
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool focus = (item.itemState & ODS_FOCUS) != 0;
    const COLORREF accent = g_chosen.accentColor;
    wchar_t text[100] = L"";
    GetWindowTextW(item.hwndItem, text, ARRAYSIZE(text));
    SetBkMode(item.hDC, TRANSPARENT);
    fill(item.hDC, area, control->look == Look::Tab ? SIDEBAR_COLOR : DARK);

    if (control->look == Look::Toggle) {
        drawText(item.hDC, settingsFont(15, false), disabled ? RGB(110, 110, 110) : RGB(255, 255, 255), text,
                 {area.left, area.top, area.right - 56, area.bottom}, DT_LEFT | DT_VCENTER);
        const int top = (area.top + area.bottom) / 2 - 11;
        RECT pill = {area.right - 44, top, area.right - 2, top + 22};
        if (focus) { // a thin ring, for if you use Tab
            fillRound(item.hDC, {pill.left - 2, pill.top - 2, pill.right + 2, pill.bottom + 2}, 13, RGB(200, 200, 200));
            fillRound(item.hDC, {pill.left - 1, pill.top - 1, pill.right + 1, pill.bottom + 1}, 12, DARK);
        }
        fillRound(item.hDC, pill, 11, disabled ? RGB(45, 45, 45) : control->on ? accent : RGB(85, 85, 85));
        const int knob = control->on ? pill.right - 19 : pill.left + 3;
        fillRound(item.hDC, {knob, top + 3, knob + 16, top + 19}, 8, disabled ? RGB(90, 90, 90) : RGB(255, 255, 255));
        return;
    }
    if (control->look == Look::Slider) {
        const int left = sliderLeft(area), right = sliderRight(area), middle = (area.top + area.bottom) / 2;
        const int value = sliderValue(item.hwndItem), lowest = sliderLowest(item.hwndItem);
        const int knob = left + (right - left) * (value - lowest) / (100 - lowest);
        fillRound(item.hDC, {left - 3, middle - 3, right + 3, middle + 3}, 3, RGB(85, 85, 85));
        fillRound(item.hDC, {left - 3, middle - 3, knob + 3, middle + 3}, 3, accent);
        if (focus) fillRound(item.hDC, {knob - 10, middle - 10, knob + 10, middle + 10}, 10, accent);
        fillRound(item.hDC, {knob - 8, middle - 8, knob + 8, middle + 8}, 8, RGB(255, 255, 255));
        drawText(item.hDC, settingsFont(15, false), RGB(255, 255, 255), (std::to_wstring(value) + L"%").c_str(),
                 {right + 12, area.top, area.right, area.bottom}, DT_RIGHT | DT_VCENTER);
        return;
    }
    if (control->look == Look::Tab) {
        const bool chosen = GetDlgCtrlID(item.hwndItem) == ID_TAB + g_page;
        if (chosen || focus) fillRound(item.hDC, area, 6, chosen ? BUTTON_COLOR : FIELD_COLOR);
        if (chosen) fillRound(item.hDC, {area.left + 4, area.top + 8, area.left + 8, area.bottom - 8}, 2, accent);
        drawText(item.hDC, settingsFont(15, chosen), chosen ? RGB(255, 255, 255) : RGB(180, 180, 180), text,
                 {area.left + 18, area.top, area.right, area.bottom}, DT_LEFT | DT_VCENTER);
        return;
    }
    const bool colored = control->look == Look::MainButton || (control->look == Look::Choice && control->on);
    COLORREF color = colored ? accent : BUTTON_COLOR;
    if (disabled) color = FIELD_COLOR;
    else if (pressed) color = RGB(GetRValue(color) * 3 / 4, GetGValue(color) * 3 / 4, GetBValue(color) * 3 / 4);
    fillRound(item.hDC, area, 6, focus ? RGB(200, 200, 200) : color);
    if (focus) fillRound(item.hDC, {area.left + 1, area.top + 1, area.right - 1, area.bottom - 1}, 5, color);
    drawText(item.hDC, settingsFont(15, colored),
             disabled ? RGB(130, 130, 130) : textOn(color), text, area, DT_CENTER | DT_VCENTER);
}

// The colors of texts and text boxes.
LRESULT colorControl(HDC dc, HWND window, bool edit) {
    static HBRUSH dark = CreateSolidBrush(DARK), field = CreateSolidBrush(FIELD_COLOR);
    const Control* control = findControl(window);
    COLORREF color = RGB(255, 255, 255);
    if (window == g_colorExample) color = g_chosen.accentColor;
    else if (control && control->look == Look::Hint) color = RGB(160, 160, 160);
    SetTextColor(dc, color);
    SetBkColor(dc, edit ? FIELD_COLOR : DARK);
    return reinterpret_cast<LRESULT>(edit ? field : dark);
}

void darkTitleBar(HWND window) {
    HRESULT (WINAPI* setAttribute)(HWND, DWORD, const void*, DWORD) = nullptr;
    HMODULE library = LoadLibraryW(L"dwmapi.dll");
    BOOL on = TRUE;
    if (library && loadFunction(library, "DwmSetWindowAttribute", setAttribute)) setAttribute(window, 20, &on, sizeof(on));
}

void openLink(const wchar_t* link) {
    ShellExecuteW(nullptr, L"open", link, nullptr, nullptr, SW_SHOWNORMAL);
}

void showSpotifyStatus() {
    AcquireSRWLockShared(&g_spotifyLock);
    bool connected = !g_refreshToken.empty();
    ReleaseSRWLockShared(&g_spotifyLock);
    SetWindowTextW(g_spotifyText, connected && !(g_likeAllowed && g_moreAllowed)
                                      ? L"Connected, but click Connect once more to like songs and see all playlists."
                                  : connected ? L"Next songs, playlists and likes: connected. Your Client ID:"
                                            : L"Next songs, playlists and likes: not connected. Click Connect to start.");
}

// The search bar needs Everything, so say it if you don't have it.
void showEverythingStatus() {
    const bool running = everythingWindow() != nullptr;
    const bool found = running || !everythingPath().empty();
    SetWindowTextW(g_everythingText, running ? L"On. It finds files with Everything, and it does math."
                                   : found ? L"Everything is installed. It starts when you open the menu."
                                           : L"Off for files, only math: you don't have Everything, a free program.");
    EnableWindow(g_everythingButton, !found);
    EnableWindow(g_recheckButton, !found);
}

void centerSettings() { // on the screen with your mouse, a bit low because the volumes are at the top
    POINT mouse = {};
    GetCursorPos(&mouse);
    Screen screen;
    RECT size = {};
    if (!readScreen(MonitorFromPoint(mouse, MONITOR_DEFAULTTOPRIMARY), screen) || !GetWindowRect(g_window, &size)) return;
    const int spaceX = screen.work.right - screen.work.left - (size.right - size.left);
    const int spaceY = screen.work.bottom - screen.work.top - (size.bottom - size.top);
    SetWindowPos(g_window, nullptr, screen.work.left + spaceX / 2, screen.work.top + (std::max)(0, spaceY * 2 / 3), 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// You moved the settings to another screen: the menu comes along.
void followSettings() {
    if (!g_preview) return;
    const RECT screen = monitorArea(MonitorFromWindow(g_window, MONITOR_DEFAULTTOPRIMARY));
    if (screen.left == g_mixerMonitor.left && screen.top == g_mixerMonitor.top) return;
    closeMenu();
    openMenu(true);
}

void showSettings() {
    closeMenu();
    closePicker();
    showPage(PAGE_SPOTIFY);
    // Switch the keybinds off meanwhile, so you can press the same keys again.
    unregisterAll();
    for (const Action& action : g_actions) chooseKeybind(action.keyBox, action.keybind);
    setCheck(g_startupCheck, g_settings.startup);
    setCheck(g_updatesCheck, g_settings.updates);
    setCheck(g_spotifyCheck, g_settings.spotify);
    setCheck(g_overlayCheck, g_settings.overlay);
    setCheck(g_overlayMoreCheck, g_settings.overlayMore);
    setCheck(g_mixerCheck, g_settings.mixer);
    g_chosen = g_settings;
    InvalidateRect(g_colorExample, nullptr, TRUE);
    setCheck(g_windowsColorCheck, g_settings.windowsColor);
    InvalidateRect(g_textSlider, nullptr, FALSE);
    InvalidateRect(g_backgroundSlider, nullptr, FALSE);
    setCheck(g_screenshotsCheck, g_settings.screenshots);
    setCheck(g_notifyCheck, g_settings.notify);
    setCheck(g_hexChoice, !g_settings.pickRgb);
    setCheck(g_rgbChoice, g_settings.pickRgb);
    SetWindowTextW(g_folderBox, g_settings.folder.c_str());
    SetWindowTextW(g_clientBox, widen(g_clientId).c_str());
    enableChoices();
    showSpotifyStatus();
    showEverythingStatus();
    if (!IsWindowVisible(g_window)) centerSettings();
    ShowWindow(g_window, SW_SHOWNORMAL);
    SetForegroundWindow(g_window);
    openMenu(true); // around it, so you see what you change
    for (const Control& control : g_controls) { // not in a key box, because that takes every key
        if (control.look == Look::Tab) { SetFocus(control.window); break; }
    }
}

void warn(const wchar_t* text) {
    MessageBoxW(g_window, text, APP_NAME, MB_OK | MB_ICONWARNING);
}

// Same, but names the action it is about and puts the cursor in its box.
void warnAbout(int index, const wchar_t* text) {
    wchar_t message[300];
    wsprintfW(message, L"%s: %s", g_actions[index].label, text);
    warn(message);
    showPage(pageOf(g_actions[index].keyBox));
    SetFocus(g_actions[index].keyBox);
}

void chooseColor() {
    static COLORREF own[16] = {}; // the "custom colors" in the window that opens
    CHOOSECOLORW info = {};
    info.lStructSize = sizeof(info);
    info.hwndOwner = g_window;
    info.rgbResult = g_chosen.accentColor;
    info.lpCustColors = own;
    info.Flags = CC_RGBINIT | CC_FULLOPEN;
    if (!ChooseColorW(&info)) return; // cancelled
    g_chosen.accentColor = info.rgbResult;
    refreshAll();
    InvalidateRect(g_window, nullptr, FALSE);
    for (const Control& control : g_controls) InvalidateRect(control.window, nullptr, FALSE); // the switches have this color too
    InvalidateRect(g_colorExample, nullptr, TRUE);
}

void browseFolder() {
    BROWSEINFOW info = {};
    info.hwndOwner = g_window;
    info.lpszTitle = L"Save screenshots in:";
    info.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST chosen = SHBrowseForFolderW(&info);
    if (!chosen) return; // cancelled
    wchar_t path[MAX_PATH] = L"";
    if (SHGetPathFromIDListW(chosen, path)) SetWindowTextW(g_folderBox, path);
    CoTaskMemFree(chosen);
}

bool copyText(const std::wstring& text) {
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory) return false;
    void* target = GlobalLock(memory);
    if (target) memcpy(target, text.c_str(), bytes);
    GlobalUnlock(memory);
    bool ok = false;
    if (target && OpenClipboard(g_window)) {
        EmptyClipboard();
        ok = SetClipboardData(CF_UNICODETEXT, memory) != nullptr; // the clipboard owns it from now on
        CloseClipboard();
    }
    if (!ok) GlobalFree(memory);
    return ok;
}

// Spotify only lets a few people use one app, so everyone makes their own.
void explainConnecting() {
    int answer = MessageBoxW(g_window,
        L"To show the next songs and your playlists, Spotify wants you to make a free \"app\" first. You need Spotify Premium, and it's only once:\n\n"
        L"1. Click OK. Spotify's website opens. Log in and click Create app.\n"
        L"2. Give it any name and description.\n"
        L"3. At Redirect URI, press Ctrl+V. CTools has already copied the right address:\n"
        L"    http://127.0.0.1:8898/callback\n"
        L"4. Choose Web API, accept the terms and save.\n"
        L"5. Copy the Client ID (not the Client Secret), paste it in CTools and click Connect again.\n\n"
        L"Everything else in CTools works without this.",
        APP_NAME, MB_OKCANCEL | MB_ICONINFORMATION);
    if (answer != IDOK) return;
    copyText(L"http://127.0.0.1:8898/callback");
    ShellExecuteW(nullptr, L"open", L"https://developer.spotify.com/dashboard", nullptr, nullptr, SW_SHOWNORMAL);
}

// Logs in to Spotify in your browser, to be able to see the next songs.
void connectSpotify() {
    wchar_t text[100] = L"";
    GetWindowTextW(g_clientBox, text, ARRAYSIZE(text));
    std::string client;
    bool valid = true;
    for (const wchar_t* c = text; *c; c++) {
        if (*c == L' ') continue;
        valid = valid && ((*c >= L'0' && *c <= L'9') || (*c >= L'a' && *c <= L'f'));
        client += static_cast<char>(*c);
    }
    if (client.empty()) {
        explainConnecting();
        return;
    }
    if (!valid || client.size() != 32) {
        warn(L"That's not a Client ID. It has 32 letters and digits. Empty the box and click Connect to see how to get one.");
        return;
    }
    if (g_loggingIn.exchange(true)) {
        warn(L"Your browser is still waiting for you to log in to Spotify.");
        return;
    }
    AcquireSRWLockExclusive(&g_spotifyLock);
    g_clientId = client;
    ReleaseSRWLockExclusive(&g_spotifyLock);
    writeText(L"Spotify", L"ClientId", widen(client));
    HANDLE thread = CreateThread(nullptr, 0, loginThread, nullptr, 0, nullptr);
    if (thread) CloseHandle(thread);
    else g_loggingIn = false;
}

// Checks the keybinds of the tools that are on. Shows what's wrong and returns
// false if they can't be used.
bool checkKeybinds(const DWORD (&chosen)[ACTION_COUNT], const Settings& settings) {
    bool anySpotify = false;
    std::wstring doubts; // allowed, but maybe not what you meant
    int first = -1;      // the first action with one
    auto doubt = [&](int action, const std::wstring& text) {
        doubts += text + L"\n";
        if (first < 0) first = action;
    };
    for (int i = 0; i < ACTION_COUNT; i++) {
        if (chosen[i] == 0) continue; // empty box: this action gets no keybind
        if (i < MIXER_ACTION || i == LIKE_ACTION) anySpotify = true;
        for (int j = 0; j < i; j++) {
            // A mouse button can do both: its action happens when you let go without a letter.
            if ((i == HOLD_ACTION || j == HOLD_ACTION) && isMouseButton(LOBYTE(chosen[i]))) continue;
            if (chosen[j] == chosen[i]) {
                warnAbout(i, L"you already use that keybind for something else.");
                return false;
            }
        }
        // Only ask about new ones: you already said yes to the rest.
        if (blocksTyping(chosen[i]) && chosen[i] != g_actions[i].keybind) {
            wchar_t name[100] = L"";
            GetWindowTextW(g_actions[i].keyBox, name, ARRAYSIZE(name));
            doubt(i, std::wstring(g_actions[i].label) + L" uses " + name + L". That key then no longer works in other programs.");
        }
    }
    if (settings.spotify && !anySpotify) doubt(0, L"The Spotify keybinds are on, but you haven't set one.");
    if (settings.mixer && chosen[MIXER_ACTION] == 0) doubt(MIXER_ACTION, L"The CTools menu is on, but has no keybind to open it.");
    if (doubts.empty()) return true;

    if (MessageBoxW(g_window, (doubts + L"\nSave it anyway?").c_str(), APP_NAME, MB_OKCANCEL | MB_ICONWARNING) == IDOK) return true;
    showPage(pageOf(g_actions[first].keyBox));
    SetFocus(g_actions[first].keyBox);
    return false;
}

// What the settings window shows now.
Settings readChoices() {
    Settings changed;
    changed.startup     = isChecked(g_startupCheck);
    changed.updates     = isChecked(g_updatesCheck);
    changed.spotify     = isChecked(g_spotifyCheck);
    changed.overlay     = isChecked(g_overlayCheck);
    changed.overlayMore = isChecked(g_overlayMoreCheck);
    changed.mixer       = isChecked(g_mixerCheck);
    changed.accentColor = g_chosen.accentColor;
    changed.windowsColor = isChecked(g_windowsColorCheck);
    changed.textOpacity = g_chosen.textOpacity;
    changed.backgroundOpacity = g_chosen.backgroundOpacity;
    changed.places      = g_chosen.places;
    changed.screenshots = isChecked(g_screenshotsCheck);
    changed.notify      = isChecked(g_notifyCheck);
    changed.pickRgb     = isChecked(g_rgbChoice);
    wchar_t folder[MAX_PATH] = L"";
    GetWindowTextW(g_folderBox, folder, MAX_PATH);
    changed.folder = folder;
    return changed;
}

// Is there something in the settings window that isn't saved yet?
bool hasChanges() {
    if (!IsWindowVisible(g_window)) return false;
    const Settings now = readChoices(), &old = g_settings;
    wchar_t client[100] = L"";
    GetWindowTextW(g_clientBox, client, ARRAYSIZE(client));
    bool same = now.startup == old.startup && now.updates == old.updates && now.spotify == old.spotify &&
                now.overlay == old.overlay && now.overlayMore == old.overlayMore && now.mixer == old.mixer &&
                now.accentColor == old.accentColor && now.windowsColor == old.windowsColor &&
                now.textOpacity == old.textOpacity && now.backgroundOpacity == old.backgroundOpacity && now.places == old.places && now.screenshots == old.screenshots &&
                now.notify == old.notify && now.pickRgb == old.pickRgb && now.folder == old.folder && widen(g_clientId) == client;
    for (const Action& action : g_actions) same = same && action.chosen == action.keybind;
    return !same;
}

// ---------- the color of Windows ----------

// Windows has no function for this, so it's done where the Windows settings keep it.

const wchar_t* const DWM_KEY = L"Software\\Microsoft\\Windows\\DWM";
const wchar_t* const ACCENT_KEY = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent";
const wchar_t* const DESKTOP_KEY = L"Control Panel\\Desktop";

struct RegistryValue {
    const wchar_t* key;
    const wchar_t* name;
    DWORD type;
};
const RegistryValue WINDOWS_COLORS[] = {
    {DWM_KEY,     L"AccentColor",           REG_DWORD},
    {DWM_KEY,     L"ColorizationColor",     REG_DWORD},
    {DWM_KEY,     L"ColorizationAfterglow", REG_DWORD},
    {ACCENT_KEY,  L"AccentPalette",         REG_BINARY},
    {ACCENT_KEY,  L"AccentColorMenu",       REG_DWORD},
    {ACCENT_KEY,  L"StartColorMenu",        REG_DWORD},
    {DESKTOP_KEY, L"AutoColorization",      REG_DWORD}, // 1 = follows your wallpaper
};

std::vector<BYTE> readRegistry(const RegistryValue& value) {
    std::vector<BYTE> data(64);
    DWORD size = static_cast<DWORD>(data.size());
    const DWORD kind = value.type == REG_BINARY ? RRF_RT_REG_BINARY : RRF_RT_REG_DWORD;
    if (RegGetValueW(HKEY_CURRENT_USER, value.key, value.name, kind, nullptr, data.data(), &size) != ERROR_SUCCESS) return {};
    data.resize(size);
    return data;
}

bool writeRegistry(const RegistryValue& value, const std::vector<BYTE>& data) {
    return RegSetKeyValueW(HKEY_CURRENT_USER, value.key, value.name, value.type, data.data(),
                           static_cast<DWORD>(data.size())) == ERROR_SUCCESS;
}

std::vector<BYTE> numberBytes(DWORD number) {
    return {static_cast<BYTE>(number), static_cast<BYTE>(number >> 8), static_cast<BYTE>(number >> 16), static_cast<BYTE>(number >> 24)};
}

// Tells all programs to look again. Some answer slowly, so not on the main thread.
DWORD WINAPI announceColor(void*) {
    DWORD_PTR result = 0;
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"ImmersiveColorSet"),
                        SMTO_ABORTIFHUNG, 500, &result);
    return 0;
}

void announceWindowsColor() {
    HANDLE thread = CreateThread(nullptr, 0, announceColor, nullptr, 0, nullptr);
    if (thread) CloseHandle(thread);
}

// Towards white (positive) or black (negative), from -100 to 100.
COLORREF shade(COLORREF color, int amount) {
    auto part = [amount](int value) { return amount > 0 ? value + (255 - value) * amount / 100 : value * (100 + amount) / 100; };
    return RGB(part(GetRValue(color)), part(GetGValue(color)), part(GetBValue(color)));
}

bool windowsColorSaved() { return readNumber(L"WindowsColor", L"Saved", 0) != 0; }

bool setWindowsColor(COLORREF color) {
    if (!windowsColorSaved()) { // remember yours, to put it back later
        bool ok = true;
        for (const RegistryValue& value : WINDOWS_COLORS) {
            const std::vector<BYTE> old = readRegistry(value);
            ok = writeText(L"WindowsColor", value.name, widen(toHex(old.data(), old.size()))) && ok;
        }
        if (!ok || !writeText(L"WindowsColor", L"Saved", L"1")) return false; // then don't touch it
    }
    const DWORD bgr = 0xFF000000 | color; // a COLORREF is already blue, green, red
    const DWORD rgb = 0xC4000000 | GetRValue(color) << 16 | GetGValue(color) << 8 | GetBValue(color);
    std::vector<BYTE> palette = readRegistry(WINDOWS_COLORS[3]);
    if (palette.size() != 32) { // 8 colors, from light to dark; the last one is something else
        palette.assign(32, 0);
        for (int i = 0; i < 3; i++) palette[28 + i] = static_cast<BYTE>(color >> (8 * i));
    }
    const int shades[] = {60, 40, 20, 0, -15, -30, -50};
    for (int i = 0; i < 7; i++) {
        const COLORREF one = shade(color, shades[i]);
        palette[i * 4] = GetRValue(one);
        palette[i * 4 + 1] = GetGValue(one);
        palette[i * 4 + 2] = GetBValue(one);
        palette[i * 4 + 3] = 0;
    }
    const std::vector<BYTE> values[] = {numberBytes(bgr), numberBytes(rgb), numberBytes(rgb), palette, numberBytes(bgr),
                                        numberBytes(0xFF000000 | shade(color, -15)), numberBytes(0)};
    bool ok = true;
    for (size_t i = 0; i < ARRAYSIZE(WINDOWS_COLORS); i++) ok = writeRegistry(WINDOWS_COLORS[i], values[i]) && ok;
    announceWindowsColor();
    return ok;
}

// "ours" is the color that CTools gave to Windows.
void restoreWindowsColor(COLORREF ours) {
    if (!windowsColorSaved()) return;
    writeText(L"WindowsColor", L"Saved", L"0");
    // If you picked another color in Windows since then, keep that one.
    bool stillOurs = false;
    for (int i : {0, 4}) {
        std::vector<BYTE> now = readRegistry(WINDOWS_COLORS[i]);
        now.resize(3);
        stillOurs = stillOurs || (now[0] == GetRValue(ours) && now[1] == GetGValue(ours) && now[2] == GetBValue(ours));
    }
    if (!stillOurs) return;
    for (const RegistryValue& value : WINDOWS_COLORS) {
        wchar_t text[200] = L"";
        GetPrivateProfileStringW(L"WindowsColor", value.name, L"", text, ARRAYSIZE(text), SETTINGS_FILE);
        const std::vector<BYTE> old = fromHex(narrow(text));
        if (old.empty()) RegDeleteKeyValueW(HKEY_CURRENT_USER, value.key, value.name); // it wasn't there
        else writeRegistry(value, old);
    }
    announceWindowsColor();
}

// ---------- saving the settings ----------

void saveSettings() {
    const Settings changed = readChoices();

    DWORD active[ACTION_COUNT]; // only the keybinds of tools that are on
    for (int i = 0; i < ACTION_COUNT; i++) {
        active[i] = isTurnedOn(i, changed) ? g_actions[i].chosen : 0;
    }

    // First check everything, so that a mistake changes nothing.
    if (!checkKeybinds(active, changed)) return;
    if (changed.screenshots && !makeFolder(changed.folder)) {
        warn(L"That screenshots folder can't be used. Pick a different one.");
        showPage(PAGE_SCREENSHOTS);
        SetFocus(g_folderBox);
        return;
    }
    int failed = registerAll(active);
    if (failed >= 0) {
        warnAbout(failed, L"another program already uses that keybind. Pick a different one.");
        return;
    }

    const Settings old = g_settings;
    g_settings = changed;
    closeMenu();
    for (Action& action : g_actions) action.keybind = action.chosen;
    ShowWindow(g_window, SW_HIDE);
    configureScreenshots();
    if (!writeSettings()) {
        warn(L"The settings work now, but could not be saved in C:\\ctools\\settings.ini.");
    }
    if (changed.windowsColor && (!old.windowsColor || changed.accentColor != old.accentColor)) {
        if (!setWindowsColor(changed.accentColor)) warn(L"Could not change the color of Windows.");
    } else if (!changed.windowsColor && old.windowsColor) {
        restoreWindowsColor(old.accentColor);
    }
    if (startupEnabled() != g_settings.startup && !setStartup(g_settings.startup)) {
        warn(L"Could not change the startup setting.");
    }
}

// Switches the saved keybinds on, or opens the settings if one is taken.
void activateKeybinds() {
    int failed = registerCurrent();
    if (failed >= 0) {
        showSettings();
        warnAbout(failed, L"another program already uses that keybind. Pick a different one.");
    }
}

void cancelSettings() {
    closeMenu();
    ShowWindow(g_window, SW_HIDE);
    activateKeybinds();
}

void createControls(HWND window) {
    HINSTANCE instance = GetModuleHandleW(nullptr);
    g_controls.clear();
    int page = PAGE_ALWAYS;
    auto add = [&](Look look, const wchar_t* text, int x, int y, int width, int height, int id) {
        const bool field = look == Look::Field, label = look == Look::Label || look == Look::Hint;
        DWORD style = WS_CHILD | (page == PAGE_ALWAYS || page == g_page ? WS_VISIBLE : 0);
        if (field) style |= WS_TABSTOP | ES_AUTOHSCROLL;
        else if (!label) style |= WS_TABSTOP | BS_OWNERDRAW;
        RECT area = {x, y, x + width, y + height};
        // A text box is smaller than its field, so that its text is in the middle.
        HWND control = CreateWindowExW(0, field ? L"EDIT" : label ? L"STATIC" : L"BUTTON", text, style,
                                       field ? x + 10 : x, field ? y + 5 : y, field ? width - 20 : width,
                                       field ? height - 9 : height, window,
                                       reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(settingsFont(look == Look::Hint ? 13 : 15, false)), TRUE);
        g_controls.push_back({control, page, look, area, false});
        return control;
    };
    constexpr int LEFT = 184, WIDE = 472, MIDDLE = 318, LAST = 576;
    auto addKeyBox = [&](int action, const wchar_t* label, int y) {
        add(Look::Label, label, LEFT, y + 5, 130, 20, 0);
        HWND box = add(Look::Field, L"", MIDDLE, y, 248, 30, ID_KEYBOX + action);
        g_editProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(box, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(keyBoxProc)));
        g_actions[action].keyBox = box;
        add(Look::Button, L"Clear", LAST, y, 80, 30, ID_CLEAR + action);
    };

    g_updateButton = add(Look::Button, L"Check for updates", 212, 18, 150, 30, ID_UPDATE);
    g_updateText = add(Look::Hint, L"", 374, 17, 290, 34, 0);
    const wchar_t* pages[PAGE_COUNT] = {L"Spotify", L"Menu", L"Layout", L"Screenshots", L"Tools", L"General"};
    for (int i = 0; i < PAGE_COUNT; i++) add(Look::Tab, pages[i], 12, HEADER + 16 + i * 40, SIDEBAR - 24, 34, ID_TAB + i);

    page = PAGE_SPOTIFY;
    g_spotifyCheck = add(Look::Toggle, L"Use the Spotify keybinds", LEFT, 78, WIDE, 30, ID_TOGGLE);
    add(Look::Hint, L"Click a box, then press a key, a mouse button or a combination.", LEFT, 110, WIDE, 18, 0);
    for (int i = 0; i < MIXER_ACTION; i++) addKeyBox(i, g_actions[i].label, 134 + i * 35);
    addKeyBox(LIKE_ACTION, g_actions[LIKE_ACTION].label, 309);
    g_overlayCheck = add(Look::Toggle, L"Show the song when you skip or pause", LEFT, 349, WIDE, 30, ID_TOGGLE);
    g_overlayMoreCheck = add(Look::Toggle, L"Also show the next songs and playlists", LEFT, 381, WIDE, 30, ID_TOGGLE);
    g_spotifyText = add(Look::Hint, L"", LEFT, 419, WIDE, 18, 0);
    g_clientBox = add(Look::Field, L"", LEFT, 439, 356, 30, 0);
    add(Look::Button, L"Connect", 550, 439, 106, 30, ID_CONNECT);

    page = PAGE_MENU;
    g_mixerCheck = add(Look::Toggle, L"Use the CTools menu", LEFT, 78, WIDE, 30, ID_TOGGLE);
    add(Look::Hint, L"Volumes, search, folders, windows and your Spotify song.", LEFT, 110, WIDE, 18, 0);
    addKeyBox(MIXER_ACTION, L"Open / close", 134);
    addKeyBox(HOLD_ACTION, g_actions[HOLD_ACTION].label, 169);
    add(Look::Hint, L"Hold that and press a letter to open a program.", LEFT, 202, WIDE, 18, 0);
    add(Look::Label, L"Search bar", LEFT, 245, WIDE, 20, 0);
    g_everythingText = add(Look::Hint, L"", LEFT, 267, WIDE, 18, 0);
    g_everythingButton = add(Look::Button, L"Download Everything", LEFT, 293, 170, 30, ID_EVERYTHING);
    g_recheckButton = add(Look::Button, L"Check again", 364, 293, 110, 30, ID_RECHECK);

    page = PAGE_LAYOUT;
    add(Look::Label, L"Accent color", LEFT, 83, 130, 20, 0);
    g_colorExample = add(Look::Label, L"Bars and headings", MIDDLE + 10, 83, 238, 20, 0);
    add(Look::Button, L"Change", LAST, 78, 80, 30, ID_COLOR);
    g_windowsColorCheck = add(Look::Toggle, L"Give Windows the same color", LEFT, 114, WIDE, 30, ID_TOGGLE);
    add(Look::Label, L"Opacity", LEFT, 170, WIDE, 20, 0);
    auto addSlider = [&](const wchar_t* label, int y, int id) {
        add(Look::Label, label, LEFT, y + 5, 130, 20, 0);
        HWND slider = add(Look::Slider, label, MIDDLE, y, 338, 30, id);
        g_buttonProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(slider, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(sliderProc)));
        return slider;
    };
    g_textSlider = addSlider(L"Text and icons", 194, ID_TEXT);
    g_backgroundSlider = addSlider(L"Background", 228, ID_BACKGROUND);
    add(Look::Label, L"Position", LEFT, 290, WIDE, 20, 0);
    add(Look::Hint, L"Drag the parts of the menu around this window to move them.", LEFT, 312, WIDE, 18, 0);
    add(Look::Button, L"Reset positions", LEFT, 338, 140, 30, ID_RESET);

    page = PAGE_SCREENSHOTS;
    g_screenshotsCheck = add(Look::Toggle, L"Save screenshots automatically", LEFT, 78, WIDE, 30, ID_TOGGLE);
    g_notifyCheck = add(Look::Toggle, L"Show a notification", LEFT, 110, WIDE, 30, ID_TOGGLE);
    add(Look::Label, L"Save them in", LEFT, 156, WIDE, 20, 0);
    g_folderBox = add(Look::Field, L"", LEFT, 180, 356, 30, 0);
    add(Look::Button, L"Browse...", 550, 180, 106, 30, ID_BROWSE);
    add(Look::Button, L"Open folder", LEFT, 222, 120, 30, ID_OPEN_FOLDER);

    page = PAGE_TOOLS;
    addKeyBox(PICK_ACTION, g_actions[PICK_ACTION].label, 80);
    add(Look::Hint, L"Press it, then click a color on your screen to copy it. Right-click or Escape stops.", LEFT, 113, WIDE, 18, 0);
    add(Look::Label, L"Copy it as", LEFT, 147, 130, 20, 0);
    g_hexChoice = add(Look::Choice, L"#1ED760", MIDDLE, 142, 110, 30, ID_HEX);
    g_rgbChoice = add(Look::Choice, L"rgb(30, 215, 96)", 436, 142, 150, 30, ID_RGB);
    addKeyBox(SWAP_ACTION, g_actions[SWAP_ACTION].label, 206);
    add(Look::Hint, L"Swaps everything on your two monitors.", LEFT, 239, WIDE, 18, 0);

    page = PAGE_GENERAL;
    g_startupCheck = add(Look::Toggle, L"Start together with Windows", LEFT, 78, WIDE, 30, ID_TOGGLE);
    g_updatesCheck = add(Look::Toggle, L"Install updates automatically", LEFT, 110, WIDE, 30, ID_TOGGLE);
    add(Look::Hint, L"Updates only come from the CTools page on GitHub.", LEFT, 142, WIDE, 18, 0);
    add(Look::Button, L"CTools on GitHub", LEFT, 176, 150, 30, ID_GITHUB);
    add(Look::Button, L"Open settings folder", 344, 176, 170, 30, ID_OPEN_SETTINGS);

    page = PAGE_ALWAYS;
    add(Look::Button, L"Cancel", 466, 489, 90, 32, ID_CANCEL);
    add(Look::MainButton, L"Save", 566, 489, 90, 32, ID_SAVE);
}

// ---------- window messages ----------

// We kept this click, but it wasn't for a combination. So other programs get it now.
void clickAgain(BYTE button) {
    INPUT clicks[2] = {};
    for (INPUT& click : clicks) {
        click.type = INPUT_MOUSE;
        click.mi.dwExtraInfo = OUR_CLICK;
        if (button != VK_MBUTTON) click.mi.mouseData = button == VK_XBUTTON1 ? XBUTTON1 : XBUTTON2;
    }
    clicks[0].mi.dwFlags = button == VK_MBUTTON ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_XDOWN;
    clicks[1].mi.dwFlags = button == VK_MBUTTON ? MOUSEEVENTF_MIDDLEUP : MOUSEEVENTF_XUP;
    SendInput(2, clicks, sizeof(INPUT));
}

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == g_taskbarCreated && g_taskbarCreated != 0) {
        addTrayIcon();
        return 0;
    }

    switch (message) {
    case WM_CREATE:
        createControls(window);
        return 0;

    case WM_HOTKEY: { // wParam is the index of the action
        int index = static_cast<int>(wParam);
        if (index == ENTER_ID) {
            openRow(g_panel, g_row);
            return 0;
        }
        if (index == ESCAPE_ID) {
            closePicker();
            return 0;
        }
        if (index == MUTE_ID) {
            toggleMute();
            return 0;
        }
        if (index == HOLD_ACTION) { // a keyboard key; a mouse button goes through the hook
            startLetters();
            SetTimer(window, HOLD_TIMER, 15, nullptr);
            return 0;
        }
        if (index >= LETTER_ID) {
            letterPressed(static_cast<BYTE>(index - (index >= LETTER_ID2 ? LETTER_ID2 : LETTER_ID)));
            return 0;
        }
        if (index < 0 || index >= ACTION_COUNT) return 0;
        if (index == MIXER_ACTION) {
            if (g_mixerOpen) closeMenu(); // the same keybind closes it again
            else openMenu();
            return 0;
        }
        if (index == SWAP_ACTION) {
            swapScreens();
            return 0;
        }
        if (index == PICK_ACTION) {
            if (g_picking) closePicker(); // the same keybind stops it again
            else startPicking();
            return 0;
        }
        g_actions[index].pending++;
        // With Ctrl or Alt still down, Spotify could see "Ctrl+Play" and ignore
        // it. So check every 10 ms and send the command once they are released.
        if (modifierHeld()) SetTimer(window, TIMER_ID, 10, nullptr);
        else pressPending();
        return 0;
    }

    case WM_TIMER:
        if (wParam == OPEN_TIMER) continueOpening();
        else if (wParam == OVERLAY_TIMER) hideOverlay();
        else if (wParam == HOVER_TIMER) overlayTick();
        else if (wParam == QUEUE_TIMER) {
            KillTimer(window, QUEUE_TIMER);
            SetEvent(g_queueWork);
        }
        else if (wParam == MIXER_TIMER) menuTick();
        else if (wParam == PICK_TIMER) pickTick();
        else if (wParam == UPDATE_TIMER) {
            if (isQuiet()) startNewVersion();
        }
        else if (wParam == HOLD_TIMER) {
            if (isDown(g_holdKey)) return 0;
            KillTimer(window, HOLD_TIMER);
            stopLetters();
        }
        else if (!modifierHeld()) {
            KillTimer(window, TIMER_ID);
            pressPending();
        }
        return 0;

    case WM_SONG: {
        Song* song = reinterpret_cast<Song*>(lParam);
        songArrived(*song);
        delete song;
        return 0;
    }

    case WM_MIXER: {
        auto* snapshot = reinterpret_cast<MixerSnapshot*>(lParam);
        mixerArrived(*snapshot);
        delete snapshot;
        return 0;
    }

    case WM_RELEASED: { // wParam is the mouse button, lParam the index of its action
        if (wParam == 0) { // left or right: maybe that was the last thing to wait for
            stopUnusedHook();
            return 0;
        }
        if (lParam == NORMAL_CLICK) {
            clickAgain(static_cast<BYTE>(wParam));
            return 0;
        }
        bool switched = wParam == g_holdKey && g_letterUsed;
        if (wParam == g_holdKey) {
            if (!g_swallowed[g_holdKey]) stopLetters();
            g_letterUsed = false;
        }
        if (!switched && lParam >= 0) SendMessageW(window, WM_HOTKEY, lParam, 0); // same route as a key
        return 0;
    }

    case WM_MENU: {
        auto* data = reinterpret_cast<MenuData*>(lParam);
        listsArrived(*data);
        delete data;
        return 0;
    }

    case WM_PICKED:
        if (wParam) finishPicking();
        else closePicker();
        return 0;

    case WM_REMOVE_KEY:
        removeKey(static_cast<int>(wParam));
        return 0;

    case WM_MENU_OPEN:
        openRow(static_cast<int>(wParam), static_cast<int>(lParam));
        return 0;

    case WM_QUEUE: {
        auto* result = reinterpret_cast<QueueResult*>(lParam);
        queueArrived(*result);
        delete result;
        return 0;
    }

    case WM_COVER: {
        auto* cover = reinterpret_cast<Cover*>(lParam);
        coverArrived(*cover);
        delete cover;
        return 0;
    }

    case WM_PLAYLISTS: {
        auto* playlists = reinterpret_cast<std::vector<Playlist>*>(lParam);
        playlistsArrived(*playlists);
        delete playlists;
        return 0;
    }

    case WM_PAINT:
        paintWindow(window, SETTINGS_WIDTH, SETTINGS_HEIGHT, drawSettings);
        return 0;

    case WM_DRAWITEM:
        drawControl(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam));
        return TRUE;

    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
        return colorControl(reinterpret_cast<HDC>(wParam), reinterpret_cast<HWND>(lParam), message == WM_CTLCOLOREDIT);

    case WM_ACTIVATEAPP: // the menu around the settings shouldn't cover other programs
        if (wParam && IsWindowVisible(window)) openMenu(true);
        else if (!wParam && g_preview) closeMenu();
        break;

    case WM_EXITSIZEMOVE:
        followSettings();
        return 0;

    case WM_DRAW_BLOCK: {
        const int block = static_cast<int>(wParam);
        g_blocks[block].waiting = false;
        if (g_blocks[block].shown) drawBlock(block);
        return 0;
    }

    case WM_ACTIVATE: // you may just have installed Everything
        if (LOWORD(wParam) != WA_INACTIVE && IsWindowVisible(window)) showEverythingStatus();
        break;

    case WM_UPDATE: {
        auto* version = reinterpret_cast<std::wstring*>(lParam);
        updateArrived(static_cast<UpdateResult>(wParam), *version);
        delete version;
        return 0;
    }

    case WM_LOGIN:
        if (wParam) g_justConnected = true;
        showSpotifyStatus();
        if (wParam && g_queueWork) SetEvent(g_queueWork); // get the queue and playlists right away
        MessageBoxW(window, wParam ? L"Connected! The CTools menu now shows the next 3 songs and your playlists."
                                   : L"Connecting to Spotify didn't work. Check the Client ID and the Redirect URI, and try again.",
                    APP_NAME, MB_OK | (wParam ? UINT{MB_ICONINFORMATION} : UINT{MB_ICONWARNING}));
        return 0;

    case WM_SAVED: {
        auto* path = reinterpret_cast<std::wstring*>(lParam);
        notifySaved(*path);
        delete path;
        return 0;
    }

    case WM_TRAY:
        if (LOWORD(lParam) == NIN_BALLOONUSERCLICK) showLastScreenshot();
        if (LOWORD(lParam) == WM_LBUTTONUP || LOWORD(lParam) == WM_RBUTTONUP) showTrayMenu();
        return 0;

    case WM_SHOW_SETTINGS:
        showSettings();
        return 0;

    case WM_COMMAND:
        if (LOWORD(wParam) >= ID_TAB && LOWORD(wParam) < ID_TAB + PAGE_COUNT) showPage(LOWORD(wParam) - ID_TAB);
        if (LOWORD(wParam) >= ID_CLEAR && LOWORD(wParam) < ID_CLEAR + ACTION_COUNT) {
            chooseKeybind(g_actions[LOWORD(wParam) - ID_CLEAR].keyBox, 0);
        }
        switch (LOWORD(wParam)) {
        case ID_TOGGLE:
            setCheck(reinterpret_cast<HWND>(lParam), !isChecked(reinterpret_cast<HWND>(lParam)));
            enableChoices();
            break;
        case ID_UPDATE:     updateClicked(); break;
        case ID_EVERYTHING: openLink(L"https://www.voidtools.com/downloads/"); break;
        case ID_HEX:
        case ID_RGB:
            setCheck(g_hexChoice, LOWORD(wParam) == ID_HEX);
            setCheck(g_rgbChoice, LOWORD(wParam) == ID_RGB);
            break;
        case ID_RECHECK:    showEverythingStatus(); break;
        case ID_OPEN_SETTINGS: openLink(SETTINGS_FOLDER); break;
        case ID_GITHUB:     openLink(GITHUB_PAGE); break;
        case ID_OPEN_FOLDER: openScreenshotFolder(); break;
        case ID_SAVE:     saveSettings();   break;
        case ID_CANCEL:   cancelSettings(); break;
        case ID_BROWSE:     browseFolder(); break;
        case ID_CONNECT:    connectSpotify(); break;
        case ID_COLOR:      chooseColor(); break;
        case ID_RESET:
            g_chosen.places = {};
            placeAll();
            break;
        case MENU_SETTINGS: showSettings(); break;
        case MENU_FOLDER:   openScreenshotFolder(); break;
        case MENU_QUIT:     DestroyWindow(window); break;
        }
        return 0;

    case WM_CLOSE: // the X only hides the window, the program keeps running
        cancelSettings();
        return 0;

    case WM_DESTROY:
        unregisterAll();
        removeTrayIcon();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

// ---------- installing ----------

std::wstring ownPath() {
    wchar_t path[MAX_PATH] = L"";
    DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    return length < MAX_PATH ? path : L"";
}

bool isInstalledCopy() { return lstrcmpiW(ownPath().c_str(), INSTALLED_EXE) == 0; }

// Asks a CTools that is running to quit, and waits until it's gone. Otherwise its
// exe can't be replaced.
void closeRunningCTools() {
    HWND running = FindWindowW(L"CToolsWindow", nullptr);
    if (!running) return;
    DWORD processId = 0;
    GetWindowThreadProcessId(running, &processId);
    HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, processId);
    PostMessageW(running, WM_COMMAND, MENU_QUIT, 0);
    if (process) {
        WaitForSingleObject(process, 5000);
        CloseHandle(process);
    }
}

bool writeWholeFile(HANDLE from, HANDLE to) {
    std::vector<BYTE> part(65536);
    while (true) {
        DWORD read = 0, written = 0;
        if (!ReadFile(from, part.data(), static_cast<DWORD>(part.size()), &read, nullptr)) return false;
        if (read == 0) return true; // the end
        if (!WriteFile(to, part.data(), read, &written, nullptr) || written != read) return false;
    }
}

bool copyExe(const std::wstring& from, const std::wstring& to) {
    // First to a temporary file, so that a full disk can't leave half a program.
    std::wstring temporary = to + L".new";
    HANDLE source = CreateFileW(from.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    if (source == INVALID_HANDLE_VALUE) return false;
    HANDLE target = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    bool ok = target != INVALID_HANDLE_VALUE && writeWholeFile(source, target);
    if (target != INVALID_HANDLE_VALUE) CloseHandle(target);
    CloseHandle(source);
    if (ok) ok = MoveFileExW(temporary.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    if (!ok) DeleteFileW(temporary.c_str());
    return ok;
}

// Puts CTools in the Windows list of apps, where you can uninstall it.
void addToAppList() {
    auto set = [](const wchar_t* name, const std::wstring& text) {
        RegSetKeyValueW(HKEY_CURRENT_USER, APPS_KEY, name, REG_SZ, text.c_str(),
                        static_cast<DWORD>((text.size() + 1) * sizeof(wchar_t)));
    };
    set(L"DisplayName", APP_NAME);
    set(L"DisplayVersion", VERSION);
    set(L"DisplayIcon", INSTALLED_EXE);
    set(L"InstallLocation", SETTINGS_FOLDER);
    set(L"UninstallString", std::wstring(L"\"") + INSTALLED_EXE + L"\" --uninstall");
    DWORD one = 1; // there is nothing to change or repair
    RegSetKeyValueW(HKEY_CURRENT_USER, APPS_KEY, L"NoModify", REG_DWORD, &one, sizeof(one));
    RegSetKeyValueW(HKEY_CURRENT_USER, APPS_KEY, L"NoRepair", REG_DWORD, &one, sizeof(one));
}

// Also used for updating: your settings stay.
void install() {
    int answer = MessageBoxW(nullptr,
        L"Install CTools in C:\\ctools?\n\nIt will start together with Windows. You can turn that off in its settings.\n"
        L"If you already have CTools, this updates it and keeps your settings.",
        APP_NAME, MB_OKCANCEL | MB_ICONQUESTION);
    if (answer != IDOK) return;

    closeRunningCTools();
    CreateDirectoryW(SETTINGS_FOLDER, nullptr); // does nothing if it exists
    if (!copyExe(ownPath(), INSTALLED_EXE)) {
        warn(L"Installing didn't work: C:\\ctools\\ctools.exe could not be written.");
        return;
    }
    addToAppList();
    // The installed one adds itself to startup and opens its settings the first time.
    ShellExecuteW(nullptr, L"open", INSTALLED_EXE, nullptr, SETTINGS_FOLDER, SW_SHOWNORMAL);
}

void uninstall() {
    if (MessageBoxW(nullptr, L"Remove CTools from this PC?", APP_NAME, MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return;
    closeRunningCTools();
    RegDeleteKeyValueW(HKEY_CURRENT_USER, STARTUP_KEY, APP_NAME);
    RegDeleteTreeW(HKEY_CURRENT_USER, APPS_KEY);
    restoreWindowsColor(readColor(L"Menu", L"AccentColor", ACCENT_COLOR));
    writeText(L"Menu", L"WindowsColor", L"0");
    if (MessageBoxW(nullptr, L"Also delete your CTools settings and keybinds?\n\nYour screenshots always stay.",
                    APP_NAME, MB_YESNO | MB_ICONQUESTION) == IDYES) {
        DeleteFileW(SETTINGS_FILE);
    }
    MessageBoxW(nullptr, L"CTools is removed.", APP_NAME, MB_OK | MB_ICONINFORMATION);
    // A program can't delete itself while it runs, so the command prompt does it two
    // seconds later. rmdir only removes the folder if nothing else is in it.
    ShellExecuteW(nullptr, L"open", L"cmd.exe",
                  L"/c ping -n 3 127.0.0.1 >nul & del \"C:\\ctools\\ctools.exe\" & rmdir \"C:\\ctools\"",
                  L"C:\\", SW_HIDE);
}

// ---------- start ----------

// After an update: "--settings 1 300 200" is the page and the place it had.
void openSettingsAgain(const char* arguments) {
    int page = PAGE_SPOTIFY, x = 0, y = 0;
    const bool complete = std::sscanf(arguments, "--settings %d %d %d", &page, &x, &y) == 3;
    showSettings();
    if (complete && MonitorFromPoint({x + 50, y + 20}, MONITOR_DEFAULTTONULL)) {
        SetWindowPos(g_window, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        followSettings();
    }
    if (complete && page >= 0 && page < PAGE_COUNT) showPage(page);
    SetWindowTextW(g_updateText, (std::wstring(L"Updated to version ") + VERSION + L".").c_str());
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR commandLine, int) {
    if (commandLine && std::strstr(commandLine, "--uninstall")) {
        uninstall();
        return 0;
    }
    if (!isInstalledCopy()) {
        install();
        return 0;
    }

    // The old version started this one after an update, and quits now.
    const bool updated = commandLine && std::strstr(commandLine, "--updated");
    if (updated) closeRunningCTools();

    // Only one copy may run. Starting it again just opens the settings window.
    bool alone = false;
    for (int i = 0; !alone && i < (updated ? 50 : 1); i++) {
        if (i > 0) Sleep(100);
        HANDLE mutex = CreateMutexW(nullptr, FALSE, L"CTools_single_instance");
        alone = GetLastError() != ERROR_ALREADY_EXISTS;
        if (!alone && mutex) CloseHandle(mutex);
    }
    if (!alone) {
        HWND running = FindWindowW(L"CToolsWindow", nullptr);
        if (running) {
            DWORD process = 0;
            GetWindowThreadProcessId(running, &process);
            AllowSetForegroundWindow(process);
            PostMessageW(running, WM_SHOW_SETTINGS, 0, 0);
        }
        return 0;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); // for the "Browse..." window
    replaceOldPrograms();
    DeleteFileW(oldExe().c_str()); // from the last update
    if (updated) addToAppList();   // shows the new version there

    // For drawing round corners in the settings.
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token = 0;
    Gdiplus::GdiplusStartup(&token, &input, nullptr);

    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSW windowClass = {};
    windowClass.lpfnWndProc = windowProc;
    windowClass.hInstance = instance;
    windowClass.hIcon = ownIcon(SM_CXICON);
    windowClass.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    windowClass.hbrBackground = CreateSolidBrush(DARK);
    windowClass.lpszClassName = L"CToolsWindow";
    RegisterClassW(&windowClass);

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    RECT size = {0, 0, SETTINGS_WIDTH, SETTINGS_HEIGHT}; // the inside; this adds the title bar and borders
    AdjustWindowRect(&size, style, FALSE);
    g_window = CreateWindowExW(0, windowClass.lpszClassName, APP_NAME,
                               style, CW_USEDEFAULT, CW_USEDEFAULT,
                               size.right - size.left, size.bottom - size.top,
                               nullptr, nullptr, instance, nullptr);
    if (!g_window) return 1;
    darkTitleBar(g_window);
    addTrayIcon();
    startReader();
    createMixer(instance);

    bool firstRun = !settingsFileExists();
    if (firstRun) {
        importMusicKey();
        // Not everyone has a D: drive.
        std::wstring folder = screenshotFolder(g_settings.folder);
        if (!folder.empty()) g_settings.folder = folder;
        if (!writeSettings()) warn(L"Could not create C:\\ctools\\settings.ini.");
    } else {
        loadSettings();
    }
    // Done at every start, so it stays right if you move the exe.
    if (g_settings.startup) setStartup(true);

    if (!startScreenshots()) warn(L"Saving screenshots doesn't work right now.");
    configureScreenshots();

    loadAppKeys();
    loadSpotifyLogin();
    createMenu(instance);
    createSearch(instance);
    createPicker(instance);

    if (firstRun) showSettings();
    else activateKeybinds();
    startUpdates();
    const char* reopen = updated ? std::strstr(commandLine, "--settings") : nullptr;
    if (reopen) openSettingsAgain(reopen);
    else if (updated) notify(L"CTools is updated", std::wstring(L"You now have version ") + VERSION + L".");

    // GetMessage sleeps until something happens, so this uses no CPU while waiting.
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (IsDialogMessageW(g_window, &message)) continue; // Tab, Enter, Escape
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    // Stops the other threads at once. A new version waits until we're gone.
    ExitProcess(0);
    return 0;
}
