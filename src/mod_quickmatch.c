/*
 * mod_quickmatch.c -- a quick start for testing (SDL builds): the game starts straight into a match.
 *
 *   SWOS_QUICK_MATCH=BRAZIL:FIJI ./SWOS.x86_64
 *
 * The first time the main menu is shown, a friendly is played at once: the first team player 1's,
 * the second the computer's (the owner, 2026-12-31: "I start the game and straight start with
 * Brazil (me) vs Fiji (CPU)"). A team is a national team's name (case and spaces as you like) or a
 * team number in hex (country << 8 | ordinal: BRAZIL is 5202, FIJI 5501). Straight onto the pitch,
 * no stadium or PLAY MATCH screen; REPLAY / EXIT after it, then the main menu as ever -- once a run.
 * Indoors, on LINOLEUM (SWOS_INDOOR=<floor> another, =0 outdoors): a mod's match is otherwise
 * always outdoors (indoor.c, QuickMatch_Active).
 * SWOS_QUICK_MATCH_LENGTH=0..3 the game length (the friendly's 0..3; default 0).
 */
#ifdef SWOS_SDL_BUILD
#include "mod_api.h"
#include "game_types.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int32_t s_done, s_active;

int32_t QuickMatch_Active(void)
{
    return s_active;
}

/* A national team by its name, or a team number in hex; 0 none. */
static uint16_t find_team(const char *want)
{
    char key[24], name[24];
    int32_t k = 0;
    char *end;
    const unsigned long hex = strtoul(want, &end, 16);
    if (*want && !*end && hex > 0xFF && hex <= 0xFFFF)
        return (uint16_t)hex;
    for (const char *p = want; *p && k < (int32_t)sizeof key - 1; p++)
        if (*p != ' ' && *p != '_')
            key[k++] = (char)toupper((unsigned char)*p);
    key[k] = 0;
    for (int32_t file = 80; file <= 85; file++)         /* (the national teams' files) */
        for (int32_t ord = 0; ord < 64; ord++) {
            TeamFileEx t;
            if (!ModApi_TeamRecord((uint16_t)(file << 8 | ord), &t))
                continue;
            k = 0;
            for (int32_t i = 0; i < 17 && t.team.teamName[i] && k < (int32_t)sizeof name - 1; i++)
                if (t.team.teamName[i] != ' ')
                    name[k++] = (char)toupper((unsigned char)t.team.teamName[i]);
            name[k] = 0;
            if (!strcmp(name, key))
                return (uint16_t)(file << 8 | ord);
        }
    return 0;
}

void QuickMatch_MenuDrawn(void)     /* (mod_hooks.c ModHooks_MenuDrawn: no mod to switch on) */
{
    const char *e = getenv("SWOS_QUICK_MATCH");
    char a[32], b[32];
    const char *colon;
    ModMatchSetup setup;
    ModMatchResult r;
    if (s_done || !e || !ModApi_IsMainMenu())
        return;
    s_done = 1;
    colon = strchr(e, ':');
    if (!colon || colon - e >= (int32_t)sizeof a || strlen(colon + 1) >= sizeof b) {
        fprintf(stderr, "[quickmatch] SWOS_QUICK_MATCH=<team>:<team> (yours, the computer's)\n");
        return;
    }
    memcpy(a, e, (size_t)(colon - e));
    a[colon - e] = 0;
    strcpy(b, colon + 1);
    ModApi_DefaultSetup(&setup);
    setup.team[0] = find_team(a);
    setup.team[1] = find_team(b);
    if (!setup.team[0] || !setup.team[1]) {
        fprintf(stderr, "[quickmatch] no national team \"%s\"\n", setup.team[0] ? b : a);
        return;
    }
    setup.side[0] = MODSIDE_PLAYER1;
    setup.side[1] = MODSIDE_CPU;
    setup.stadium = 0;
    setup.playMatchScreen = 0;
    setup.replayMenu = 1;
    if (getenv("SWOS_INDOOR_TEST_PENS")) {  /* (with the shoot-out test: a draw goes to penalties,
                                             *  the computer kicks off -- nobody waits at the stick) */
        setup.penalties = 1;
        setup.kickOff = 1;
    }
    if (getenv("SWOS_QUICK_MATCH_LENGTH"))
        setup.length = (uint8_t)(atoi(getenv("SWOS_QUICK_MATCH_LENGTH")) & 3);
    fprintf(stderr, "[quickmatch] %s (%04X, you) v %s (%04X, the computer)\n", a, setup.team[0], b, setup.team[1]);
    s_active = 1;
    ModApi_PlayMatch("quickmatch", &setup, &r);
    s_active = 0;
}
#endif
