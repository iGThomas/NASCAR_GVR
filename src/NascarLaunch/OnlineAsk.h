// The first-start question about online play. A new install has [Multiplayer] Mode = ask. The answer
// replaces it with lobby or off, so the question comes once. Any other Mode is never touched.
#pragma once
#include <windows.h>
#include <string.h>

typedef int (*AskFn)(const char* text, const char* title);     // returns IDYES or IDNO

enum OnlineAnswer { ONLINE_NOT_ASKED, ONLINE_YES, ONLINE_NO, ONLINE_NOT_SAVED };

inline OnlineAnswer online_first_start(const char* ini, const char* title, AskFn ask, char* mode, size_t n)
{
    char v[32] = "";
    GetPrivateProfileStringA("Multiplayer", "Mode", "off", v, sizeof v, ini);
    if (_stricmp(v, "ask") != 0) return ONLINE_NOT_ASKED;
    GetPrivateProfileStringA("General", "Mode", "game", v, sizeof v, ini);
    if (_stricmp(v, "cabinet") == 0) { strcpy_s(mode, n, "off"); return ONLINE_NOT_ASKED; }   // nobody there to answer
    bool yes = ask("Play online with other players?\n\n"
                   "Yes: players online can join you in the menus, and you race together. Alone you race as usual.\n"
                   "No: you race against the computer only.\n\n"
                   "Windows may ask to let the game through the firewall. Choose Allow.\n\n"
                   "You can change this later in nascar_settings.ini, under [Multiplayer]:\n"
                   "Mode = lobby (online) or off.", title) == IDYES;
    strcpy_s(mode, n, yes ? "lobby" : "off");
    if (!WritePrivateProfileStringA("Multiplayer", "Mode", yes ? " lobby" : " off", ini)) return ONLINE_NOT_SAVED;
    return yes ? ONLINE_YES : ONLINE_NO;
}
