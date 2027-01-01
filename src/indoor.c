/* indoor.c -- INDOOR: a friendly played six a side in a hall (include/indoor.h,
 * docs/INDOOR.md). */
/* Size over speed: nothing here is hot (kick-off and two tiny per-frame loops), and at
 * -O2 the m68k compiler unrolled and inlined it to over 5 KB. */
#pragma GCC optimize ("Os")
#include "indoor.h"
#include "swos_types.h"
#include "game_types.h"
#include "menu_system.h"
#include "display.h"            /* AGA, the frontbuffer's geometry (the glass) */
#include "endian_helpers.h"
#include "swos_sections.h"     /* the glass sources in chip RAM */
#ifdef SWOS_SDL_BUILD
#include <stdio.h>
#include <stdlib.h>
#include "netplay_match.h"
#endif
#include <string.h>             /* memcpy, memset: the USER tactics (both targets, as menus.c) */

int16_t _gIndoor;
#ifdef SWOS_SDL_BUILD
static uint32_t s_glassPalHash;         /* the glass: the palette its colour table was built for (0 = none) */
#endif
int16_t _gIndoorFloor = INDOOR_LINOLEUM;
int16_t _gIndoorFriendlyFloor = INDOOR_OFF;
int16_t _gIndoorOnlineFloor = INDOOR_OFF;
int16_t _gIndoorNoHalf;
int16_t _gIndoorFriendlyNoHalf;
int16_t _gIndoorOnlineNoHalf;

/* What an indoor match changes as it is played, in the rollback registry (sim_state.c):
 * a time penalty, the keeper's throw, the glass marker. */
IndoorSimState g_indoorSim = { .markKind = -1 };

extern const char _aOff[];
extern char _aWood[], _aLinoleum[], _aStone[], _aBeachSand[], _aLinoleumNoHalf[];
extern char _aAsphalt[], _aTurf[];

extern uint16_t _gameType;
extern uint16_t _trainingGame;
extern uint16_t _gamePitchTypeOrSeason;
extern uint16_t _gamePitchType;

/* SWOS's pitch types, as _gamePitchType counts them. */
enum { PITCH_FROZEN = 0, PITCH_MUDDY = 1, PITCH_NORMAL = 4, PITCH_HARD = 6 };

int16_t Indoor_PitchTypeForFloor(int16_t floor)
{
    switch (floor) {
    case INDOOR_STONE: return PITCH_FROZEN;     /* polished stone plays like ice */
    case INDOOR_ASPHALT: return PITCH_FROZEN;   /* fast and skidding (the owner, 2026-12-01) */
    case INDOOR_TURF:  return PITCH_NORMAL;     /* artificial grass: a normal pitch */
    case INDOOR_SAND:  return PITCH_MUDDY;      /* the ball dies in it */
    default:           return PITCH_HARD;       /* wood, linoleum */
    }
}

const char *Indoor_FloorName(int16_t floor)
{
    switch (floor) {
    case INDOOR_WOOD:     return _aWood;
    case INDOOR_LINOLEUM: return _aLinoleum;
    case INDOOR_STONE:    return _aStone;
    case INDOOR_SAND:     return _aBeachSand;
    case INDOOR_ASPHALT:  return _aAsphalt;
    case INDOOR_TURF:     return _aTurf;
    default:              return _aOff;
    }
}

const char *Indoor_FloorLabel(int16_t floor, int16_t noHalf)
{
    if (noHalf && floor == INDOOR_LINOLEUM)
        return _aLinoleumNoHalf;
    return Indoor_FloorName(floor);
}

int16_t Indoor_FloorDrawn(int16_t floor)
{
    return floor == INDOOR_LINOLEUM || floor == INDOOR_ASPHALT || floor == INDOOR_TURF;
}

const char *Indoor_HallMap(int16_t floor)
{
#ifdef SWOS_SDL_BUILD
    return floor == INDOOR_ASPHALT ? "grafs_indoor/ASPH.MAP" :
           floor == INDOOR_TURF    ? "grafs_indoor/TURF.MAP" : "grafs_indoor/LINO.MAP";
#else
    return floor == INDOOR_ASPHALT ? "grafs_indoor/ASPH_A.MAP" :
           floor == INDOOR_TURF    ? "grafs_indoor/TURF_A.MAP" : "grafs_indoor/LINO_A.MAP";
#endif
}

/* The drawn floors in the button's order: OFF, LINOLEUM, ASPHALT, ARTIFICIAL GRASS, OFF (each
 * with its NO HALF step between: the menus). Adding a floor is adding it here once its map
 * exists. */
int16_t Indoor_NextFriendlyFloor(int16_t floor)
{
    switch (floor) {
    case INDOOR_OFF:      return INDOOR_LINOLEUM;
    case INDOOR_LINOLEUM: return INDOOR_ASPHALT;
    case INDOOR_ASPHALT:  return INDOOR_TURF;
    default:              return INDOOR_OFF;
    }
}

/* The menus play the hall's music (SDL: TryPlayMusic, sound_indoor/menu.mp3; the Amiga keeps
 * its menu song) while the FRIENDLY screen's INDOOR row shows a floor -- from that screen on,
 * through its team screens and its matches, until the main menu is shown again -- and while an
 * online lobby is under the host's indoor floor, on both sides. The main menu always plays the
 * game's own music (the owner, 2026-11-19). */
static int16_t s_friendlyMusic;     /* the FRIENDLY screen has been shown since the main menu */

int32_t Indoor_MenuMusic(void)
{
    if (s_friendlyMusic && _gIndoorFriendlyFloor != INDOOR_OFF)
        return 1;
#ifdef SWOS_NETPLAY
    {
        extern int32_t NetplayLobby_IsOpen(void);
        extern int16_t NetplayLobby_IndoorFloor(void);
        if (NetplayLobby_IsOpen() && NetplayLobby_IndoorFloor() != INDOOR_OFF)
            return 1;
    }
#endif
    return 0;
}

void Indoor_FriendlyScreenShown(void)
{
    s_friendlyMusic = 1;
}

/* Each menu frame (ModHooks_MenuDrawn): the main menu ends the FRIENDLY screen's music, and the
 * music is switched when what is wanted changed -- the INDOOR row, the lobby's floor, the main
 * menu. SwitchMenuMusic does nothing while no music plays; TryPlayMusic asks again when it next
 * starts. */
void Indoor_MenuMusicFrame(void)
{


#ifdef SWOS_SDL_BUILD
    static int32_t s_wanted = -1;
    extern int32_t Menu_IsMainMenu(void);
    extern void SwitchMenuMusic(void);
    int32_t wanted;

    if (Menu_IsMainMenu())
        s_friendlyMusic = 0;
    wanted = Indoor_MenuMusic();
    if (s_wanted >= 0 && wanted != s_wanted) {
        fprintf(stderr, "[indoor] menu music: %s\n", wanted ? "the hall's" : "the game's own");
        SwitchMenuMusic();
    }
    s_wanted = wanted;
#endif
}

static void install_tactics(TeamFileEx *team1, TeamFileEx *team2);

/* An online match's two sides come from the lobby already in their indoor line-up -- each
 * player's own, arranged on the lobby's team screen (Indoor_LobbyScreenBegin) or sorted
 * there for them (netplay_lobby.c indoor_line_up) -- and the setup carries it to both
 * machines: the match keeps it. Offline the friendly sorts here, before its team screen. */
static int16_t s_keepLineUps;
static void release_tactics(void);
static void install_court(void);
static void release_court(void);
static void time_penalties_clear(void);
static void ball_colours(int16_t yellow);
static void online_user_tactics(TeamFileEx *team1, TeamFileEx *team2);
static void online_user_tactics_back(void);

void Indoor_BeginMatch(TeamFileEx *team1, TeamFileEx *team2)
{
    int16_t floor = _gIndoorFriendlyFloor;
    int16_t noHalf = _gIndoorFriendlyNoHalf;

    _gIndoor = 0;
#ifdef SWOS_SDL_BUILD
    {
        /* SWOS_INDOOR=1 plays every friendly indoors (on linoleum, the one floor
         * there is), =0 none, without the key presses the FRIENDLY screen costs a
         * test. */
        const char *force = getenv("SWOS_INDOOR");
        if (force && force[0] == '1' && force[1] == '\0')
            floor = INDOOR_LINOLEUM;
        else if (force && force[0] == '0' && force[1] == '\0')
            floor = INDOOR_OFF;
        if (force)                      /* SWOS_INDOOR_NO_HALF=1: without the halfway rule */
            noHalf = getenv("SWOS_INDOOR_NO_HALF") != NULL;
    }
    extern int _gArcadeMode;
    /* An online match plays the host's floor (the lobby's PITCH TYPE row, carried in the
     * match setup: netplay_setup.c version 10), never this machine's own choice. */
    if (NetplayMatch_Enabled()) {
        floor = _gIndoorOnlineFloor;
        noHalf = _gIndoorOnlineNoHalf;
    }
    s_keepLineUps = NetplayMatch_Enabled() ? 1 : 0;
    if (_gArcadeMode)
        floor = INDOOR_OFF;
#endif
    /* (a mod's match -- a challenge, a speedrun -- is played by its own setup, on its own pitch;
     *  not the quick start's, a friendly for testing: mod_quickmatch.c) */
    extern int32_t ModMatch_Active(void);
    int32_t quick = 0;
#ifdef SWOS_SDL_BUILD
    { extern int32_t QuickMatch_Active(void); quick = QuickMatch_Active(); }
    if (quick && !getenv("SWOS_INDOOR"))
        floor = INDOOR_LINOLEUM;        /* (no FRIENDLY screen chose one: the hall's floor) */
#endif
    if (_gameType != 0 || _trainingGame != 0 || (ModMatch_Active() && !quick))
        floor = INDOOR_OFF;
    if (!Indoor_FloorDrawn(floor))      /* (the floors drawn: LINOLEUM, ASPHALT, ARTIFICIAL GRASS) */
        return;

    _gIndoor = 1;
    _gIndoorFloor = floor;
    _gIndoorNoHalf = noHalf ? 1 : 0;
#ifdef SWOS_SDL_BUILD
    s_glassPalHash = 0;                 /* (another floor, other colours: its own glass table) */
#endif
    Indoor_BuildMarkSprites();
    ball_colours(0);                    /* (the match loads its sprites afresh: Indoor_KeepPlayersInside) */
    Indoor_ClearMarker();
    time_penalties_clear();
    g_indoorSim.teamFouls[0] = g_indoorSim.teamFouls[1] = 0;
    g_indoorSim.tenMetre = 0;
    {   /* five red cards and injuries a team (INDOOR_ALLOWED_OFF; the friendly's 4 were set before
         * this, with the stadium screen between: here it is sure the match is indoors) */
        extern uint16_t _team1NumAllowedInjuries, _team2NumAllowedInjuries;
        _team1NumAllowedInjuries = _team2NumAllowedInjuries = INDOOR_ALLOWED_OFF;
    }
#ifdef SWOS_SDL_BUILD
    if (getenv("SWOS_INDOOR_TEST_FOULS"))   /* (a test: both teams start on this many fouls) */
        g_indoorSim.teamFouls[0] = g_indoorSim.teamFouls[1] = (int16_t)atoi(getenv("SWOS_INDOOR_TEST_FOULS"));
    if (NetplayMatch_Enabled())
        online_user_tactics(team1, team2);
#endif
    install_tactics(team1, team2);
    install_court();
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[indoor] this friendly is played indoors: %s, pitch type %d, halfway rule %s\n",
            Indoor_FloorName(floor), Indoor_PitchTypeForFloor(floor), _gIndoorNoHalf ? "off" : "on");
#endif
}

void Indoor_PinPitch(void)
{
    if (!_gIndoor)
        return;
    /* The floor decides the pitch, whatever the screen's PITCH TYPE said. */
    _gamePitchTypeOrSeason = 0;
    _gamePitchType = (uint16_t)Indoor_PitchTypeForFloor(_gIndoorFloor);
}

void Indoor_EndMatch(void)
{
    Indoor_ClearMarker();
    time_penalties_clear();
    release_court();
    release_tactics();
    online_user_tactics_back();
    _gIndoor = 0;
    _gIndoorNoHalf = 0;
    _gIndoorOnlineFloor = INDOOR_OFF;   /* (set again by the next online match's start) */
    _gIndoorOnlineNoHalf = 0;
}

/* ---- Tactics -------------------------------------------------------------------- */

extern TeamTactics *_teamTacticsTable[];
extern void        *_tacticsStringTable[];
extern void        *_sidePitchSurnamePositionsTable[];
extern char _aIndoor221[], _aIndoor212[], _aIndoor122[], _aIndoor311[], _aIndoor131[], _aIndoor113[];

static int16_t      s_tacticsInstalled;
static TeamTactics *s_outdoorTactics[INDOOR_ALL_TACTICS];
static void        *s_outdoorNames[INDOOR_ALL_TACTICS];
static void        *s_outdoorSidePitch[INDOOR_ALL_TACTICS];
static TeamTactics  s_indoorUser[INDOOR_USER_TACTICS];     /* USER A-F indoors (indoor.h) */
static int16_t      s_indoorUserMade;

/* USER A-F start as copies of 2-2-1, each its own ball-out-of-play tactic. */
static void indoor_user_make(void)
{
    if (s_indoorUserMade)
        return;
    for (int16_t i = 0; i < INDOOR_USER_TACTICS; i++) {
        TeamTactics *t = &s_indoorUser[i];
        memcpy(t, &_indoorTactics[0], sizeof *t);
        memset(t->name, 0, sizeof t->name);
        memcpy(t->name, "USER A", 6);
        t->name[5] = (int8_t)('A' + i);
        t->ballOutOfPlayTactics = (uint8_t)(INDOOR_TACTICS + i);
    }
    s_indoorUserMade = 1;
}

int16_t Indoor_IsUserTactic(int32_t tactic)
{
    return tactic >= INDOOR_TACTICS && tactic < INDOOR_ALL_TACTICS;
}

TeamTactics *Indoor_UserTactic(int32_t tactic)
{
    indoor_user_make();
    return &s_indoorUser[Indoor_IsUserTactic(tactic) ? tactic - INDOOR_TACTICS : 0];
}

/* An online match: indoor USER A-F are the match setup's six USER slots, the same on both
 * machines -- A player 1's own tactic, B player 2's, the rest the host's (netplay_lobby.c
 * assemble_match: SWOS United's rule outdoors). Until 2026-12-28 only A and B were, for a side
 * that brought its own, and C-F (and the other of A/B) were each machine's own: a switch to one
 * during the match played two different tactics, and the games went out of step (crom1).
 * This player's own six kept, and given back after the match. */
static TeamTactics s_ownUser[INDOOR_USER_TACTICS];
static int16_t     s_ownUserKept;

static void online_user_tactics(TeamFileEx *team1, TeamFileEx *team2)
{
    extern uint8_t _teamTacticsUSERA[], _teamTacticsUSERB[], _teamTacticsUSERC[], _teamTacticsUSERD[],
                   _teamTacticsUSERE[], _teamTacticsUSERF[];
    uint8_t *carried[INDOOR_USER_TACTICS] = { _teamTacticsUSERA, _teamTacticsUSERB, _teamTacticsUSERC,
                                              _teamTacticsUSERD, _teamTacticsUSERE, _teamTacticsUSERF };
    (void)team1; (void)team2;
    indoor_user_make();
    if (!s_ownUserKept) {
        memcpy(s_ownUser, s_indoorUser, sizeof s_ownUser);
        s_ownUserKept = 1;
    }
    for (int16_t p = 0; p < INDOOR_USER_TACTICS; p++) {
        memcpy(&s_indoorUser[p], carried[p], sizeof s_indoorUser[p]);
        s_indoorUser[p].ballOutOfPlayTactics = (uint8_t)(INDOOR_TACTICS + p);
    }
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[indoor] online: USER A-F from the match setup: %.9s, %.9s, %.9s, %.9s, %.9s, %.9s\n",
            (const char *)s_indoorUser[0].name, (const char *)s_indoorUser[1].name, (const char *)s_indoorUser[2].name,
            (const char *)s_indoorUser[3].name, (const char *)s_indoorUser[4].name, (const char *)s_indoorUser[5].name);
#endif
}

static void online_user_tactics_back(void)
{
    if (!s_ownUserKept)
        return;
    memcpy(s_indoorUser, s_ownUser, sizeof s_ownUser);
    s_ownUserKept = 0;
}

static TeamTactics *indoor_tactic(int16_t i)
{
    return i < INDOOR_TACTICS ? &_indoorTactics[i] : &s_indoorUser[i - INDOOR_TACTICS];
}
static TeamFileEx  *s_teams[2];
static uint8_t      s_teamTactics[2];
static uint8_t      s_outdoorOrder[2][16];  /* each team's line-up before the indoor one */

/* A player's place on the pitch from his position in the team file: 0 keeper, 1 defence
 * (RB LB CD), 2 midfield (RW LW MF), 3 attack (ST). */
static int16_t position_group(const TeamFileEx *t, uint8_t fileIndex)
{
    int16_t pos = (int16_t)((t->players[fileIndex].positionAndFace & PF_POSITION_MASK) >> PF_POSITION_SHIFT);
    if (pos == 0) return 0;
    if (pos <= 3) return 1;
    if (pos <= 6) return 2;
    return 3;
}

/* The indoor line-up (phase 5.3; by value since the owner's correction): the tactic's
 * places filled in order -- the keeper, then its outfield places back to front -- each by
 * the BEST player left who plays that position (his SWIS's rule, getStartingFiveAccording-
 * ToTactic, picked the first in the team's order; that left Germany's Sammer and Moller
 * out), best meaning the highest market value (PlayerFile.price, which SWOS derives from
 * the skills), the team's own order deciding a tie; failing one of that position, the best
 * outfield player left. Then the bench, everyone else, by position (keepers, defence,
 * midfield, attack) and within one by value. Given back at the end of the match
 * (release_tactics). */
static int16_t best_left(const TeamFileEx *t, const uint8_t *used, int16_t group, int16_t anyOutfield)
{
    int16_t i, best = -1, bestPrice = -1;
    for (i = 0; i < 16; i++) {
        uint8_t f = t->team.playerNumbers[i];
        int16_t g = position_group(t, f);
        int16_t price = (int16_t)(uint8_t)t->players[f].price;
        if (used[i] || (anyOutfield ? g == 0 : g != group))
            continue;
        if (price > bestPrice) {
            bestPrice = price;
            best = i;
        }
    }
    return best;
}

/* A player's side from his position: 0 right (RB RW), 2 left (LB LW), 1 the middle. */
static int16_t position_side(const TeamFileEx *t, uint8_t fileIndex)
{
    int16_t pos = (int16_t)((t->players[fileIndex].positionAndFace & PF_POSITION_MASK) >> PF_POSITION_SHIFT);
    if (pos == 1 || pos == 4) return 0;
    if (pos == 2 || pos == 5) return 2;
    return 1;
}

static int16_t slot_price(const TeamFileEx *t, int16_t slot)
{
    return (int16_t)(uint8_t)t->players[t->team.playerNumbers[slot]].price;
}

/* How much more a forward must be worth to take a midfield place (phase 5.4: the owner,
 * "Davor Suker must start for Croatia -- he could replace an offensive midfielder"; 49 of
 * the 1,711 teams). */
#define FORWARD_FOR_MIDFIELDER 5

static void sort_line_up(TeamFileEx *t)
{
    /* The outfield places of each indoor tactic, ordinals 2-6 (make_indoor_tactics.py's
     * ROLES): 1 defence, 2 midfield, 3 attack; and the side each stands on, from its
     * average x on the tactics grid (0 right, x < 6; 2 left, x > 8; 1 the middle). */
    static const uint8_t kPlaces[INDOOR_TACTICS][INDOOR_PLAYERS - 1] = {
        { 1, 1, 2, 2, 3 },      /* 2-2-1 */
        { 1, 1, 2, 3, 3 },      /* 2-1-2 */
        { 1, 2, 2, 3, 3 },      /* 1-2-2 */
        { 1, 1, 1, 2, 3 },      /* 3-1-1 */
        { 1, 2, 2, 2, 3 },      /* 1-3-1 */
        { 1, 2, 3, 3, 3 },      /* 1-1-3 */
    };
    static const uint8_t kSides[INDOOR_TACTICS][INDOOR_PLAYERS - 1] = {
        { 0, 2, 0, 2, 1 },
        { 0, 2, 1, 0, 2 },
        { 1, 0, 2, 0, 2 },
        { 0, 1, 2, 1, 1 },
        { 1, 0, 1, 2, 1 },
        { 1, 1, 0, 1, 2 },
    };
    uint8_t order[16], used[16];
    int16_t place[INDOOR_PLAYERS];      /* the slot (in the team's order) on each place */
    int16_t n = 0, i, j, k, g;
    uint8_t tactic = t->team.tactics < INDOOR_TACTICS ? t->team.tactics : 0;

    for (i = 0; i < 16; i++)
        used[i] = 0;
    for (k = 0; k < INDOOR_PLAYERS; k++) {
        int16_t want = k == 0 ? 0 : kPlaces[tactic][k - 1];
        int16_t pick = best_left(t, used, want, 0);
        if (pick < 0)
            pick = best_left(t, used, 0, 1);    /* none of that position left */
        if (pick < 0)
            for (pick = 0; used[pick]; pick++)
                ;
        used[pick] = 1;
        place[k] = pick;
    }
    /* A forward on the bench clearly better than a midfielder takes his place. */
    for (k = 1; k < INDOOR_PLAYERS; k++) {
        int16_t fw;
        if (kPlaces[tactic][k - 1] != 2 || (fw = best_left(t, used, 3, 0)) < 0)
            continue;
        if (slot_price(t, fw) >= slot_price(t, place[k]) + FORWARD_FOR_MIDFIELDER) {
            used[place[k]] = 0;
            used[fw] = 1;
            place[k] = fw;
        }
    }
    /* Each line's players onto its places by side (the owner: a left winger played on the
     * right): its places and its players both put in side order, right to left, and paired
     * off; players of one side keep their order by value. */
    for (g = 1; g <= 3; g++) {
        int16_t pl[INDOOR_PLAYERS], ps[INDOOR_PLAYERS], np = 0, tmp;
        for (k = 1; k < INDOOR_PLAYERS; k++)
            if (kPlaces[tactic][k - 1] == g)
                pl[np++] = k;
        for (j = 0; j < np; j++)
            ps[j] = place[pl[j]];
        for (i = 1; i < np; i++)            /* (insertion sorts of two or three) */
            for (j = i; j > 0 && kSides[tactic][pl[j - 1] - 1] > kSides[tactic][pl[j] - 1]; j--) {
                tmp = pl[j]; pl[j] = pl[j - 1]; pl[j - 1] = tmp;
            }
        for (i = 1; i < np; i++)
            for (j = i; j > 0 && position_side(t, t->team.playerNumbers[ps[j - 1]]) >
                                 position_side(t, t->team.playerNumbers[ps[j]]); j--) {
                tmp = ps[j]; ps[j] = ps[j - 1]; ps[j - 1] = tmp;
            }
        for (j = 0; j < np; j++)
            place[pl[j]] = ps[j];
    }
    for (k = 0; k < INDOOR_PLAYERS; k++)
        order[n++] = t->team.playerNumbers[place[k]];
    for (g = 0; g <= 3; g++) {
        int16_t pick;
        while ((pick = best_left(t, used, g, 0)) >= 0) {
            used[pick] = 1;
            order[n++] = t->team.playerNumbers[pick];
        }
    }
    for (i = 0; i < 16; i++)
        t->team.playerNumbers[i] = order[i];
    t->team.playerValuesDirty = TEAM_VALUES_DIRTY;  /* as the line-up screen's swap does */
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[indoor] %.17s line-up (tactic %d):", (const char *)t->team.teamName, tactic);
    for (k = 0; k < INDOOR_PLAYERS; k++)
        fprintf(stderr, "%s %.23s", k ? "," : "", (const char *)t->players[order[k]].playerName);
    fprintf(stderr, "\n");
#endif
}

static char *const kTacticNames[INDOOR_TACTICS] = {
    _aIndoor221, _aIndoor212, _aIndoor122, _aIndoor311, _aIndoor131, _aIndoor113
};

const char *Indoor_TacticName(int16_t tactic)
{
    if (tactic >= INDOOR_TACTICS && tactic < INDOOR_ALL_TACTICS) {
        indoor_user_make();
        return (const char *)s_indoorUser[tactic - INDOOR_TACTICS].name;
    }
    return kTacticNames[tactic >= 0 && tactic < INDOOR_TACTICS ? tactic : 0];
}

uint16_t Indoor_UserTacticSlot(uint16_t outdoorSlot)
{
    return _gIndoor && outdoorSlot >= 12 && outdoorSlot < 12 + INDOOR_USER_TACTICS
           ? (uint16_t)(INDOOR_TACTICS + outdoorSlot - 12) : outdoorSlot;
}

uintptr_t Indoor_UserTacticName(int16_t user, uintptr_t outdoorName)
{
    if (!_gIndoor || user < 0 || user >= INDOOR_USER_TACTICS)
        return outdoorName;
    indoor_user_make();
    return (uintptr_t)s_indoorUser[user].name;
}

uint16_t Indoor_EditPlayers(void)
{
    return _gIndoor ? (uint16_t)(INDOOR_PLAYERS - 1) : 10;
}

uint32_t Indoor_TacticsExt(void)
{
    return _gIndoor ? INDOOR_TAC_EXT : 0x2E544143u;
}

/* The import list (IMPORT on the tactic editor), entries 1..18: the eleven indoor tactics,
 * the rest hidden -- ImportTacticsSelectTactics copies _teamTacticsTable[entry - 1]. */
void Indoor_ImportTacticsMenu(struct MenuEntry *first)
{
    MenuEntry *e = first;
    if (!_gIndoor)
        return;
    for (int16_t i = 0; i < 18; i++, e++) {
        if (i < INDOOR_ALL_TACTICS)
            e->fg = (uintptr_t)Indoor_TacticName(i);
        else
            e->isInvisible = 1;
    }
}

void Indoor_SortLineUp(TeamFileEx *team)
{
    if (team->team.tactics >= INDOOR_ALL_TACTICS)
        team->team.tactics = 0;
    sort_line_up(team);
}

/* _plPositions (match_sim.c) is left by a match's init pointing into the tactic it read
 * last, and it is match state (sim_state.c, SIM_PTR_TACTICS: a byte of a _teamTacticsTable
 * record). Swapping a slot's record leaves it pointing into one the table no longer holds --
 * a pointer with no identity, so the lobby could not send its kick-off state and a rematch
 * after an indoor match (or an indoor one after an outdoor match) kicked off from each
 * side's own state, out of step from frame 1 (the owner, 2026-11-19). Move it with the slot:
 * same slot, same byte, in the record that slot holds now. */
static void move_pl_positions(TeamTactics *const *from, TeamTactics *const *to)
{
    extern uintptr_t _plPositions;
    for (int16_t i = 0; i < INDOOR_ALL_TACTICS; i++) {
        uintptr_t lo = (uintptr_t)from[i];
        if (from[i] && _plPositions >= lo && _plPositions < lo + sizeof(TeamTactics)) {
            _plPositions = (uintptr_t)to[i] + (_plPositions - lo);
            return;
        }
    }
}

static void install_tactics(TeamFileEx *team1, TeamFileEx *team2)
{
    char *const *names = kTacticNames;

    if (s_tacticsInstalled)
        return;
    indoor_user_make();
    for (int16_t i = 0; i < INDOOR_ALL_TACTICS; i++) {
        s_outdoorTactics[i] = _teamTacticsTable[i];
        s_outdoorNames[i] = _tacticsStringTable[i];
        s_outdoorSidePitch[i] = _sidePitchSurnamePositionsTable[i];
        _teamTacticsTable[i] = indoor_tactic(i);
        _tacticsStringTable[i] = i < INDOOR_TACTICS ? names[i] : (char *)s_indoorUser[i - INDOOR_TACTICS].name;
        _sidePitchSurnamePositionsTable[i] = _indoorSidePitch[i < INDOOR_TACTICS ? i : 0];   /* (a USER: 2-2-1's picture) */
    }
    move_pl_positions(s_outdoorTactics, _teamTacticsTable);
    /* A team on a tactic past the built-in ones plays 2-2-1 for this match: its record's
     * tactic is an outdoor one (5-17 are other formations there). Only an online start
     * brings an indoor USER tactic -- the lobby marks it (Indoor_IsUserTactic). */
    s_teams[0] = team1;
    s_teams[1] = team2;
    for (int16_t t = 0; t < 2; t++) {
        if (!s_teams[t])
            continue;
        s_teamTactics[t] = s_teams[t]->team.tactics;
        if (s_teams[t]->team.tactics >= INDOOR_TACTICS &&
            !(s_keepLineUps && Indoor_IsUserTactic(s_teams[t]->team.tactics)))
            s_teams[t]->team.tactics = 0;
        for (int16_t i = 0; i < 16; i++)
            s_outdoorOrder[t][i] = s_teams[t]->team.playerNumbers[i];
        if (!s_keepLineUps)
            sort_line_up(s_teams[t]);
    }
    s_tacticsInstalled = 1;
}

/* The lobby's team screen (online_menus.c lineup_screen) under the host's indoor floor:
 * the screen a friendly shows before an indoor kick-off -- the five tactics, the six who
 * start, the little court -- over the lobby's sides as they are (already in their indoor
 * line-up: nothing is sorted or given back here). */
void Indoor_LobbyScreenBegin(int16_t floor)
{
    if (!Indoor_FloorDrawn(floor) || s_tacticsInstalled)
        return;
    _gIndoor = 1;
    _gIndoorFloor = floor;
    install_tactics(NULL, NULL);
}

void Indoor_LobbyScreenEnd(void)
{
    if (!_gIndoor)
        return;
    release_tactics();
    _gIndoor = 0;
}

static void release_tactics(void)
{
    if (!s_tacticsInstalled)
        return;
    move_pl_positions(_teamTacticsTable, s_outdoorTactics);
    for (int16_t i = 0; i < INDOOR_ALL_TACTICS; i++) {
        _teamTacticsTable[i] = s_outdoorTactics[i];
        _tacticsStringTable[i] = s_outdoorNames[i];
        _sidePitchSurnamePositionsTable[i] = s_outdoorSidePitch[i];
    }
    for (int16_t t = 0; t < 2; t++)
        if (s_teams[t]) {
            s_teams[t]->team.tactics = s_teamTactics[t];
            for (int16_t i = 0; i < 16; i++)
                s_teams[t]->team.playerNumbers[i] = s_outdoorOrder[t][i];
        }
    s_tacticsInstalled = 0;
}

int16_t Indoor_TacticsCount(void)
{
    return _gIndoor ? INDOOR_ALL_TACTICS : 18;
}

int16_t Indoor_TakeOutdoorTactic(int16_t slot, TeamTactics *t)
{
    if (!s_tacticsInstalled || slot < 0 || slot >= INDOOR_ALL_TACTICS)
        return 0;
    s_outdoorTactics[slot] = t;
    return 1;
}

/* ---- Five a side ---------------------------------------------------------------- */

extern Sprite **_team1SpritesTable;
extern Sprite **_team2SpritesTable;
extern uint16_t _gameStatePl;

/* Where the parked players stand: beside the left touchline, as far out as a
 * sent-off player walks (SendPlayerAway: -20) and then some, so not even a sprite's
 * edge shows at the camera's leftmost position. */
enum { kParkX = -40, kParkY = 449 };

static void park(Sprite *s)
{
    s->sentAway = 1;
    s->x.s.i = kParkX;
    s->x.s.frac = 0;
    s->y.s.i = kParkY;
    s->y.s.frac = 0;
    s->z.raw = 0;
    s->destX = kParkX;
    s->destY = kParkY;
    s->speed = 0;
    s->deltaX.raw = 0;
    s->deltaY.raw = 0;
    s->deltaZ.raw = 0;
}

static void keeper_rule_disarm(void);
static void time_penalties_end(void);


static void award_free_kick(TeamGeneralInfo *offender, int16_t x, int16_t y);
static int32_t isqrt32(int32_t v);

/* The 10 m kick just struck (Indoor_TeamFoul): a shot at the goal, as futsal's -- no pass. Its
 * line carried on to the goal line must meet the goal (the posts' 296..372, a margin for the
 * swerve); else a free kick to the defenders from the spot (the owner's testers, 2026-12-29). */
static void ten_metre_aimed(void)
{
    /* at the goal: the kick's way within 40 degrees of the way to the nearest point of the goal
     * mouth -- a vector, not forward: from beside the box, near the corner, at the goal is across
     * the court (the owner, 2027-01-01) */
    extern Sprite _ballSprite;
    extern TeamGeneralInfo _topTeamData, _bottomTeamData;
    extern int16_t _foulXCoordinate, _foulYCoordinate;
    const int16_t top = _foulYCoordinate <= 449;        /* (the goal it is kicked at) */
    const int32_t bx = _ballSprite.x.s.i, by = _ballSprite.y.s.i;
    const int32_t dx = _ballSprite.destX - bx, dy = _ballSprite.destY - by;
    const int32_t gx = (bx < 304 ? 304 : bx > 368 ? 368 : bx) - bx;
    const int32_t gy = (top ? INDOOR_TOP : INDOOR_BOTTOM) - by;
    const int32_t dot = dx * gx + dy * gy;
    const int32_t ld = isqrt32(dx * dx + dy * dy), lg = isqrt32(gx * gx + gy * gy);
    /* within 40 degrees (70 was too loose, the owner 2027-01-01); cos 40 deg = 0.766:
     * dot / |d| >= 0.766 |g| (in whole numbers: both targets) */
    if (dot > 0 && ld > 0 && (dot / ld) * 1000 >= 766 * lg)
        return;
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[indoor] 10 m kick not at the goal (ball %d,%d to %d,%d): a free kick to the defenders\n",
            (int)bx, (int)by, (int)_ballSprite.destX, (int)_ballSprite.destY);
#endif
    award_free_kick(top ? &_bottomTeamData : &_topTeamData,       /* (the kicker's team broke it) */
                    _foulXCoordinate, _foulYCoordinate);
}


void Indoor_ParkPlayers(void)
{
    extern uint16_t _playingPenalties;
    extern Sprite *_penaltyShooterSprite;
    if (!_gIndoor)
        return;
    if (_gameStatePl != ST_GAME_IN_PROGRESS)
        keeper_rule_disarm();       /* any stoppage ends it: a goal, a foul, half time */
    else if (g_indoorSim.tenMetre) {
        g_indoorSim.tenMetre = 0;   /* (the 10 m kick taken: Indoor_TeamFoul) */
#ifdef SWOS_SDL_BUILD
        {   /* where everyone stood: the ball at the mark, the rest behind it */
            extern int16_t _foulXCoordinate, _foulYCoordinate;
            extern TeamGeneralInfo _topTeamData, _bottomTeamData;
            TeamGeneralInfo *teams[2] = { &_topTeamData, &_bottomTeamData };
            char line[320];
            int32_t at = snprintf(line, sizeof line, "[indoor] 10 m kick from %d,%d:", (int)_foulXCoordinate,
                                  (int)_foulYCoordinate);
            for (int16_t t = 0; t < 2 && at < (int32_t)sizeof line - 12; t++)
                for (int16_t i = 0; i < INDOOR_PLAYERS && at < (int32_t)sizeof line - 12; i++) {
                    const Sprite *p = teams[t]->spritesTable[i];
                    if (!p->sentAway)
                        at += snprintf(line + at, sizeof line - (size_t)at, " %c%d:%d,%d", t ? 'b' : 't', (int)i, (int)p->x.s.i, (int)p->y.s.i);
                }
            fprintf(stderr, "%s\n", line);
        }
#endif
        ten_metre_aimed();
    }
    time_penalties_end();
    for (int16_t i = INDOOR_PLAYERS; i < 11; i++) {
        /* (a shoot-out's taker from the bench: on the court for his kick, Indoor_ShootoutTaker) */
        if (!(_playingPenalties && _team1SpritesTable[i] == _penaltyShooterSprite))
            park(_team1SpritesTable[i]);
        if (!(_playingPenalties && _team2SpritesTable[i] == _penaltyShooterSprite))
            park(_team2SpritesTable[i]);
    }
}

/* ---- The penalty shoot-out (indoor.h) ---- */

extern void Bench_IndoorSwapPlaces(TeamGeneralInfo *team, int16_t a, int16_t b);
extern TeamGeneralInfo _topTeamData, _bottomTeamData;

/* The team sheet place (0..15) of the player with this index; -1 not there. */
static int16_t place_of(const TeamGeneralInfo *team, int16_t playerIndex)
{
    const TeamGame *tg = team->inGameTeamPtr;
    for (int16_t i = 0; i < 16; i++)
        if (tg->players[i].playerIndex == playerIndex)
            return i;
    return -1;
}

void Indoor_ShootoutStart(void)
{
    TeamGeneralInfo *teams[2] = { &_topTeamData, &_bottomTeamData };
    if (!_gIndoor)
        return;
    for (int16_t t = 0; t < 2; t++) {
        TeamGeneralInfo *team = teams[t];
        const TeamGame *tg = team->inGameTeamPtr;
        const int16_t n = (int16_t)(team->teamNumber == 2 ? 1 : 0);
        uint16_t out = 0;
        int16_t k = 0, i;
        /* who is out: a sprite on the court sent off or sitting out (its sentAway, before
         * StartPenalties clears it) -- the parked ones are bench players, never out */
        for (i = 0; i < INDOOR_PLAYERS; i++) {
            const int16_t idx = tg->players[i].playerIndex;
            if (team->spritesTable[i]->sentAway && idx >= 0 && idx < 16)
                out |= (uint16_t)(1u << idx);
        }
        /* and anyone on the sheet with a red: futsal's sends him to the bench when his place is
         * filled (red_fill), where he was not out -- no card beside him in the list (the owner,
         * 2027-01-01) */
        for (i = 0; i < 16; i++) {
            const int16_t idx = tg->players[i].playerIndex;
            if ((uint8_t)tg->players[i].numYellowCards >= 2 && idx >= 0 && idx < 16)
                out |= (uint16_t)(1u << idx);
        }
        g_indoorSim.takersOut[n] = out;
#ifdef SWOS_SDL_BUILD
        fprintf(stderr, "[indoor] shoot-out: team %d may not kick: %04X\n", (int)team->teamNumber, (unsigned)out);
#endif
        /* the five: the court's outfield players in slot order, then the bench, the keeper
         * last (until they are nominated) */
        for (i = 0; i < 5; i++)
            g_indoorSim.takers[n][i] = -1;
        g_indoorSim.keeperKicks[n] = 0;
        for (int16_t pass = 0; pass < 2 && k < 5; pass++)
            for (i = pass ? 0 : 1; i < (pass ? 1 : 16) && k < 5; i++) {
                const int16_t idx = tg->players[i].playerIndex;
                if (idx < 0 || idx >= 16 || (out & (1u << idx)) || tg->players[i].skip)
                    continue;
                g_indoorSim.takers[n][k++] = idx;
            }
#ifdef SWOS_SDL_BUILD
        {   /* SWOS_INDOOR_TEST_TAKERS=a,b,c,d,e: both teams nominate these team sheet places
             * (0..15), as the nomination will (a test) */
            const char *v = getenv("SWOS_INDOOR_TEST_TAKERS");
            int16_t pl[5], m = v ? (int16_t)sscanf(v, "%hd,%hd,%hd,%hd,%hd", &pl[0], &pl[1], &pl[2], &pl[3], &pl[4]) : 0;
            for (i = 0; i < m && i < 5; i++)
                if (pl[i] >= 0 && pl[i] < 16)
                    g_indoorSim.takers[n][i] = tg->players[pl[i]].playerIndex;
        }
        fprintf(stderr, "[indoor] shoot-out: team %d's takers (player index) %d %d %d %d %d, out %04x\n",
                (int)team->teamNumber, g_indoorSim.takers[n][0], g_indoorSim.takers[n][1],
                g_indoorSim.takers[n][2], g_indoorSim.takers[n][3], g_indoorSim.takers[n][4], (unsigned)out);
#endif
    }
    /* the players nominate theirs (Indoor_Nominate); the computer's five stand */
    g_indoorSim.nominating = 0;
#ifdef SWOS_SDL_BUILD
    if (getenv("SWOS_INDOOR_TEST_TAKERS"))
        return;                         /* (a test's five: no nomination) */
#endif
    for (int16_t t = 0; t < 2; t++) {
        const TeamGeneralInfo *team = teams[t];
        const int16_t n = (int16_t)(team->teamNumber == 2 ? 1 : 0);
        if (team->playerNumber == 0)
            continue;
        for (int16_t i = 0; i < 5; i++)
            g_indoorSim.takers[n][i] = -1;
        g_indoorSim.nomCount[n] = 0;
        g_indoorSim.nomCursor[n] = 0;
        g_indoorSim.nomFire[n] = 1;     /* (a fire still held from the whistle is no pick) */
        g_indoorSim.nomDir[n] = -1;
        g_indoorSim.nomHeld[n] = 0;
        g_indoorSim.nominating = 1;
    }
}

/* ---- The nomination (indoor.h) ---- */

static int16_t nominable(const TeamGeneralInfo *team, int16_t place)
{
    const int16_t n = (int16_t)(team->teamNumber == 2 ? 1 : 0);
    const PlayerInfo *pi = &team->inGameTeamPtr->players[place];
    return (int16_t)(place >= 0 && place < 16 && !pi->skip && pi->playerIndex >= 0 && pi->playerIndex < 16 &&
                     !(g_indoorSim.takersOut[n] & (1u << pi->playerIndex)));
}

/* `team`'s pick at `place`: the next number, or the last one taken back. */
static void nominate_place(const TeamGeneralInfo *team, int16_t place)
{
    const int16_t n = (int16_t)(team->teamNumber == 2 ? 1 : 0);
    const int16_t idx = team->inGameTeamPtr->players[place].playerIndex;
    int16_t *count = &g_indoorSim.nomCount[n];
    if (!nominable(team, place))
        return;
    for (int16_t i = 0; i < *count; i++)
        if (g_indoorSim.takers[n][i] == idx) {
            if (i == *count - 1)
                g_indoorSim.takers[n][--*count] = -1;
            return;
        }
    if (*count < 5)
        g_indoorSim.takers[n][(*count)++] = idx;
}

int16_t Indoor_Nominate(void)
{
    extern uint16_t _pl1Direction, _pl2Direction;
    extern uint8_t _pl1Fire, _pl2Fire;
    extern void Player1StatusProc(void);
    extern void Player2StatusProc(void);
    TeamGeneralInfo *teams[2] = { &_topTeamData, &_bottomTeamData };
    int16_t open = 0;
    if (!_gIndoor || !g_indoorSim.nominating)
        return 0;
    for (int16_t t = 0; t < 2; t++) {
        TeamGeneralInfo *team = teams[t];
        const int16_t n = (int16_t)(team->teamNumber == 2 ? 1 : 0);
        int16_t dir, fire;
        if (team->playerNumber == 0 || g_indoorSim.nomCount[n] >= 5)
            continue;
        if (team->playerNumber == 1) {
            Player1StatusProc();
            dir = (int16_t)_pl1Direction;
            fire = _pl1Fire != 0;
        } else {
            Player2StatusProc();
            dir = (int16_t)_pl2Direction;
            fire = _pl2Fire != 0;
        }
#ifdef SWOS_SDL_BUILD
        {   /* SWOS_INDOOR_TEST_NOMINATE=a,b,c,d,e: both players pick these places, one every 25
             * frames, through the nomination itself (a test: no stick, no fire) */
            const char *v = getenv("SWOS_INDOOR_TEST_NOMINATE");
            int16_t pl[5];
            if (v && sscanf(v, "%hd,%hd,%hd,%hd,%hd", &pl[0], &pl[1], &pl[2], &pl[3], &pl[4]) == 5) {
                dir = -1;
                fire = 0;
                if (++g_indoorSim.nomHeld[n] >= 25) {
                    g_indoorSim.nomHeld[n] = 0;
                    g_indoorSim.nomCursor[n] = pl[g_indoorSim.nomCount[n]];
                    nominate_place(team, g_indoorSim.nomCursor[n]);
                }
                open |= g_indoorSim.nomCount[n] < 5;
                continue;
            }
        }
#endif
        /* UP / DOWN: a step at the press, then one every 3 frames while held after 8 */
        if (dir == 0 || dir == 4) {
            const int16_t step = dir == 0 ? -1 : 1;
            int16_t move = dir != g_indoorSim.nomDir[n];
            g_indoorSim.nomHeld[n] = move ? 0 : (int16_t)(g_indoorSim.nomHeld[n] + 1);
            if (!move && g_indoorSim.nomHeld[n] >= 8 && (g_indoorSim.nomHeld[n] - 8) % 3 == 0)
                move = 1;
            if (move) {
                int16_t c = g_indoorSim.nomCursor[n];
                if (c + step >= 0 && c + step < 16)
                    g_indoorSim.nomCursor[n] = (int16_t)(c + step);
            }
        }
        g_indoorSim.nomDir[n] = dir;
        if (fire && !g_indoorSim.nomFire[n])
            nominate_place(team, g_indoorSim.nomCursor[n]);
        g_indoorSim.nomFire[n] = fire;
        open |= g_indoorSim.nomCount[n] < 5;
    }
    if (!open) {
        g_indoorSim.nominating = 0;
#ifdef SWOS_SDL_BUILD
        for (int16_t n = 0; n < 2; n++)
            fprintf(stderr, "[indoor] shoot-out: team %d nominated (player index) %d %d %d %d %d\n", (int)n + 1,
                    g_indoorSim.takers[n][0], g_indoorSim.takers[n][1], g_indoorSim.takers[n][2],
                    g_indoorSim.takers[n][3], g_indoorSim.takers[n][4]);
#endif
    }
    return g_indoorSim.nominating;
}

const PlayerInfo *Indoor_ShootoutTakerInfo(const TeamGeneralInfo *team, int16_t k)
{
    const int16_t n = (int16_t)(team->teamNumber == 2 ? 1 : 0);
    const int16_t idx = k >= 0 && k < 5 ? g_indoorSim.takers[n][k] : -1;
    const int16_t place = idx >= 0 ? place_of(team, idx) : -1;
    return place >= 0 ? &team->inGameTeamPtr->players[place] : 0;
}

Sprite *Indoor_ShootoutTaker(TeamGeneralInfo *team, int16_t attempt)
{
    const int16_t n = (int16_t)(team->teamNumber == 2 ? 1 : 0);
    int16_t idx = -1, place, i;
    if (!_gIndoor || attempt < 0)
        return 0;
    /* the keepers back in goal: either of them may have kicked from a parked slot */
    {
        TeamGeneralInfo *teams[2] = { &_topTeamData, &_bottomTeamData };
        for (i = 0; i < 2; i++) {
            const int16_t m = (int16_t)(teams[i]->teamNumber == 2 ? 1 : 0);
            if (g_indoorSim.keeperKicks[m]) {
                Bench_IndoorSwapPlaces(teams[i], 0, g_indoorSim.keeperKicks[m]);
                g_indoorSim.keeperKicks[m] = 0;
            }
        }
    }
    for (i = 0; i < 5 && idx < 0; i++)          /* (his turn; a gap left by none: the next) */
        idx = g_indoorSim.takers[n][(attempt + i) % 5];
    place = idx >= 0 ? place_of(team, idx) : -1;
    if (place < 0)
        return 0;                               /* (no taker: the game's own order) */
    if (place > 10 || place == 0) {
        /* on the bench without a sprite: into the parked slot whose player takes none, the
         * last such -- slot 10 unless he is one of the five. The keeper too: slot 0 is the
         * keeper's to the game, which never walks him to the spot -- he goes back in goal
         * before the next kick (above). */
        int16_t slot = -1;
        for (i = 10; i >= INDOOR_PLAYERS && slot < 0; i--) {
            const int16_t other = team->inGameTeamPtr->players[i].playerIndex;
            int16_t taker = 0;
            for (int16_t j = 0; j < 5; j++)
                taker |= g_indoorSim.takers[n][j] == other;
            if (!taker)
                slot = i;
        }
        if (slot < 0)
            slot = 10;
        Bench_IndoorSwapPlaces(team, slot, place);
        if (place == 0)
            g_indoorSim.keeperKicks[n] = slot;
        place = slot;
    }
    if (place >= INDOOR_PLAYERS) {              /* a parked sprite: onto the court for his kick */
        Sprite *s = team->spritesTable[place];
        s->sentAway = 0;
        s->x.s.i = s->destX = 336;              /* (with the others, in the centre circle) */
        s->y.s.i = s->destY = 449;
        s->x.s.frac = s->y.s.frac = 0;
    }
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[indoor] shoot-out: team %d, kick %d by player index %d (place %d)\n",
            (int)team->teamNumber, (int)attempt + 1, (int)idx, (int)place);
#endif
    return team->spritesTable[place];
}

/* The outdoor player whose place an indoor one takes at a restart (kick-off, free kick,
 * penalty): 2 and 3 the full backs 2 and 5 (phase 5.4; the centre backs 3 and 4 until then
 * stood beside the keeper), 4 the middle, 5 and 6 the forwards who take the kick-off. */
/* The owner's table (2026-12-21), by price id: 31 = 1.5M, 36 = 2.25M, 39 = 3.5M, 41 = 5M.
 * About what an outfield player of the price has (the database's average, skill & 7) in
 * passing, ball control, tackling and speed -- a keeper with the ball at his feet -- less
 * in shooting, little heading and finishing. The three dearest rows more (the owner: "good
 * keepers should be good footballers"): 6, 5 and 4 in those four. 86% of the database's
 * keepers are below 19.
 *            Pa Ve He Ta Co Sp Fi */
static const struct { int8_t minPrice; uint8_t s[7]; } s_keeperSkills[] = {
    { 39, { 6, 4, 2, 6, 6, 6, 1 } },      /* 3.5M and more */
    { 36, { 5, 3, 2, 5, 5, 5, 1 } },      /* 2.25M - 3M */
    { 31, { 4, 3, 1, 4, 4, 4, 1 } },      /* 1.5M - 2M */
    { 28, { 3, 2, 1, 2, 3, 2, 0 } },
    { 19, { 2, 2, 1, 2, 2, 2, 0 } },
    { 13, { 2, 1, 1, 2, 1, 2, 0 } },
    {  7, { 1, 0, 1, 2, 1, 1, 0 } },
    {  0, { 0, 0, 0, 1, 0, 0, 0 } },
};

uint32_t Indoor_KeeperSkills(int16_t priceId)
{
    uint16_t row = 0;
    while (row + 1 < sizeof s_keeperSkills / sizeof s_keeperSkills[0] &&
           priceId < s_keeperSkills[row].minPrice)
        row++;
    uint32_t packed = 0;
    for (int16_t i = 0; i < 7; i++)
        packed = (packed << 4) | s_keeperSkills[row].s[i];
    return packed;              /* 0x0PVHTCSF, as the file's four bytes; the top nibble unused */
}

int16_t Indoor_RestartOrdinal(int16_t ordinal)
{
    static const int16_t kRole[INDOOR_PLAYERS + 1] = { 0, 1, 2, 5, 8, 10, 11 };
    if (!_gIndoor || ordinal < 1 || ordinal > INDOOR_PLAYERS)
        return ordinal;
    return kRole[ordinal];
}

static int32_t isqrt32(int32_t v)
{
    int32_t r = 0, bit = 1L << 30;
    while (bit > v)
        bit >>= 2;
    while (bit) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

#define WALL_GAP 5                      /* half the space between the two, as outdoors */

__attribute__((noinline)) void Indoor_WallSpot(int16_t ballX, int16_t ballY, int16_t goalY, int16_t slot,
                                               int16_t inWall, int16_t *x, int16_t *y)
{
    const int32_t vx = 336 - ballX, vy = goalY - ballY;
    const int32_t d = INDOOR_FREE_KICK_DISTANCE + 2;    /* (outside the distance kept) */
    int32_t len = isqrt32(vx * vx + vy * vy), side;
    if (len < 1)
        len = 1;
    side = inWall < 2 ? 0 : (slot ? WALL_GAP : -WALL_GAP);
    *x = (int16_t)(ballX + (vx * d - vy * side) / len);
    *y = (int16_t)(ballY + (vy * d + vx * side) / len);
    /* On the court: with the ball on the goal line the line to the goal runs along it, and one
     * man's spot was behind the glass -- he walked into it for ever, the kick never taken
     * (Bernix's match, 2026-12-29) */
    if (*y < INDOOR_TOP + 2)    *y = INDOOR_TOP + 2;
    if (*y > INDOOR_BOTTOM - 2) *y = INDOOR_BOTTOM - 2;
    if (*x < INDOOR_LEFT + 2)   *x = INDOOR_LEFT + 2;
    if (*x > INDOOR_RIGHT - 2)  *x = INDOOR_RIGHT - 2;
}

int16_t Indoor_IsParkedSlot(uint16_t slot)
{
    return (_gIndoor && slot >= INDOOR_PLAYERS && slot < 11) ? 1 : 0;
}

int16_t Indoor_BenchSize(void)
{
    return _gIndoor ? (int16_t)(16 - INDOOR_PLAYERS) : 5;
}

uint16_t Indoor_FirstBenchSlot(void)
{
    return _gIndoor ? INDOOR_PLAYERS : 11;
}

uint16_t Indoor_BenchSlot(uint16_t index)
{
    return (uint16_t)(index - 1 + Indoor_FirstBenchSlot());
}

const uint8_t *Indoor_ListOrder(const uint8_t *rolesOrder)
{
    static const uint8_t kSlotOrder[11] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
    return _gIndoor ? kSlotOrder : rolesOrder;
}

void Indoor_TacticsButtons(struct MenuEntry *first)
{
    MenuEntry *e = first;
    for (int16_t i = 0; i < 18; i++, e++) {
        if (i < INDOOR_ALL_TACTICS)
            e->fg = (uintptr_t)_tacticsStringTable[i];
        else
            e->isInvisible = 1;
    }
}

void Indoor_StadiumRows(struct MenuEntry *first)
{
    MenuEntry *e = first;
    if (!_gIndoor)
        return;
    /* Left: shirts 5-15, names 16-26, substitutes 27-31; right: 32-42, 43-53, 54-58. */
    for (int16_t i = INDOOR_PLAYERS; i < 11; i++) {
        e[5 + i].isInvisible = 1;
        e[16 + i].isInvisible = 1;
        e[32 + i].isInvisible = 1;
        e[43 + i].isInvisible = 1;
    }
    for (int16_t k = 0; k < 5; k++) {
        e[27 + k].isInvisible = 1;
        e[54 + k].isInvisible = 1;
    }
}

#define SPR_SIDE_PITCH 225              /* the line-up screen's little pitch */
extern uint8_t *_spriteGraphicsPtr;

static int16_t s_sidePitchBlue;         /* sprite 225 is the hall's (its court mixed, no arcs) */


/* A pixel of sprite `idx`: one byte on the PC (chunky), bit planes on the Amiga. */
static uint8_t *sprite_pixel_at(SpriteGraphics *spr, uint16_t idx, int16_t x, int16_t y, uint16_t *bit,
                                int16_t *planes)
{
    uint16_t wq = (uint16_t)spr->wquads;
#ifdef SWOS_SDL_BUILD
    (void)idx;
    *bit = 0; *planes = 0;
    return (uint8_t *)spr->sprData + (int32_t)y * wq * 16 + x;
#else
    *planes = (int16_t)spriteNumPlanes(idx);
    *bit = (uint16_t)(0x8000u >> (x & 15));
    return (uint8_t *)spr->sprData + (int32_t)y * wq * 2 * *planes + (x >> 4) * 2;
#endif
}

static uint8_t sprite_pixel(SpriteGraphics *spr, uint16_t idx, int16_t x, int16_t y)
{
    uint16_t bit; int16_t planes;
    uint8_t *p = sprite_pixel_at(spr, idx, x, y, &bit, &planes);
#ifdef SWOS_SDL_BUILD
    return *p;
#else
    uint8_t c = 0;
    for (int16_t pl = 0; pl < planes; pl++)
        if (*(uint16_t *)(p + pl * spr->wquads * 2) & bit)
            c |= (uint8_t)(1 << pl);
    return c;
#endif
}

static void set_sprite_pixel(SpriteGraphics *spr, uint16_t idx, int16_t x, int16_t y, uint8_t c)
{
    uint16_t bit; int16_t planes;
    uint8_t *p = sprite_pixel_at(spr, idx, x, y, &bit, &planes);
#ifdef SWOS_SDL_BUILD
    *p = c;
#else
    for (int16_t pl = 0; pl < planes; pl++) {
        uint16_t *w = (uint16_t *)(p + pl * spr->wquads * 2);
        *w = (c & (1 << pl)) ? (uint16_t)(*w | bit) : (uint16_t)(*w & ~bit);
    }
#endif
}

static uint8_t side_pixel(SpriteGraphics *spr, int16_t x, int16_t y)
{
    return sprite_pixel(spr, SPR_SIDE_PITCH, x, y);
}

static void set_side_pixel(SpriteGraphics *spr, int16_t x, int16_t y, uint8_t c)
{
    set_sprite_pixel(spr, SPR_SIDE_PITCH, x, y, c);
}

/* The ball yellow indoors (a tester, 2026-11-21: "and the ball yellow", as in futsal): in its
 * four images (rolling 1065-1067, still 1068) the white (palette 2, 0xFFF) becomes the sprite
 * palette's own yellow (15, 0xFF0) and its grey shading (1, 0x999) the dark yellow (9, 0x550).
 * A match loads its sprites afresh after Indoor_BeginMatch (they are not there yet), so it is
 * done in the first frame (Indoor_KeepPlayersInside) and never given back: the next match
 * loads them white again. Drawing only. */
/* The goals red and white indoors (the owner and a tester, 2026-11-21): the bottom goal's
 * frame (sprite 1092: the crossbar its row 0, the posts its columns 0 and 72, down to row 14,
 * all white, palette 2) in bands, red (10, 0xF00) and white -- 6 px along the bar, 4 down a
 * post, red at the corners. The top goal's posts are the hall map's (make_indoor_hall.py),
 * its crossbar the white row 5 of its net strip (sprite 1091), drawn over the map's.
 * Like the ball: the match's sprites are loaded afresh, so it is done once a match. */
#define SPR_GOAL_TOP    1091
#define SPR_GOAL_BOTTOM 1092
#define GOAL_POST_ROWS  15
#define GOAL_TOP_BAR_ROW 5
static void goal_stripes(void)
{
    SpriteGraphics *spr = ((SpriteGraphics **)_spriteGraphicsPtr)[SPR_GOAL_TOP];
    int16_t w;
    if (spr && spr->sprData && spr->nlines > GOAL_TOP_BAR_ROW) {
        w = (int16_t)(spr->wquads * 16);
        for (int16_t x = 0; x < w; x++)
            if (sprite_pixel(spr, SPR_GOAL_TOP, x, GOAL_TOP_BAR_ROW) == 2 && ((x / 6) & 1) == 0)
                set_sprite_pixel(spr, SPR_GOAL_TOP, x, GOAL_TOP_BAR_ROW, 10);
    }
    spr = ((SpriteGraphics **)_spriteGraphicsPtr)[SPR_GOAL_BOTTOM];
    if (!spr || !spr->sprData)
        return;
    w = (int16_t)(spr->wquads * 16);
    for (int16_t x = 0; x < w; x++)                     /* the crossbar */
        if (sprite_pixel(spr, SPR_GOAL_BOTTOM, x, 0) == 2 && ((x / 6) & 1) == 0)
            set_sprite_pixel(spr, SPR_GOAL_BOTTOM, x, 0, 10);
    for (int16_t y = 1; y < GOAL_POST_ROWS && y < spr->nlines; y++)    /* the posts */
        for (int16_t x = 0; x < w; x++)
            if ((x == 0 || x == 72) && sprite_pixel(spr, SPR_GOAL_BOTTOM, x, y) == 2 && ((y / 4) & 1) == 0)
                set_sprite_pixel(spr, SPR_GOAL_BOTTOM, x, y, 10);
}

#define SPR_BALL_FIRST 1065
#define SPR_BALL_LAST  1068
static int16_t s_ballYellow;            /* this match's ball images are yellow */

static void ball_colours(int16_t yellow)
{
    if (!yellow) {                      /* a new match: its sprites come afresh, white */
        s_ballYellow = 0;
        return;
    }
    if (s_ballYellow)
        return;
    for (uint16_t idx = SPR_BALL_FIRST; idx <= SPR_BALL_LAST; idx++) {
        SpriteGraphics *spr = ((SpriteGraphics **)_spriteGraphicsPtr)[idx];
        if (!spr || !spr->sprData)
            return;                     /* (not loaded yet: the next frame) */
    }
    for (uint16_t idx = SPR_BALL_FIRST; idx <= SPR_BALL_LAST; idx++) {
        SpriteGraphics *spr = ((SpriteGraphics **)_spriteGraphicsPtr)[idx];
        for (int16_t y = 0; y < spr->nlines; y++)
            for (int16_t x = 0; x < spr->wquads * 16; x++) {
                uint8_t c = sprite_pixel(spr, idx, x, y);
                if (c == 2 || c == 1)
                    set_sprite_pixel(spr, idx, x, y, c == 2 ? 15 : 9);
            }
    }
    s_ballYellow = 1;
    goal_stripes();
}

/* hide: clear the arcs (saving what was there); else put it back. */
/* The menus' pitches (the line-up screen's little one, sprite 225; the tactic editor's,
 * 226) as the hall's court indoors (phase 5.4, the owner; 2026-11-21 the editor's too):
 *  - the end zones' markings cleared -- the corner arcs, the arcs on the penalty areas, the
 *    goal areas (no 5 m box in a hall) and the penalty spots -- and the penalty area drawn
 *    in the court's own proportions (indoor.h: 148 x 75 of 318 x 482, the spot at 71);
 *  - the grass (14, green) checkered with blue (11): the menus have 16 colours and no teal,
 *    and the two read as teal at that size (the owner's idea).
 * The outer lines, the halfway line and the centre circle stay. Every pixel is kept before
 * (`saved`), so outdoors gets the sprite back exactly. */
typedef struct {
    uint16_t idx;
    int16_t  w, h;                  /* the part of the sprite kept and changed */
    int16_t  fx0, fx1, fy0, fy1;    /* the field's outer lines */
    int16_t  zone;                  /* rows inside each goal line cleared */
    int16_t  bx0, bx1, depth;       /* the new penalty area: its sides, its line's distance */
    int16_t  spotX, spotY;          /* the new spot's top-left (2 x 2), the top end's */
} MenuPitch;

static void menu_pitch(const MenuPitch *m, uint8_t *saved, int16_t indoor)
{
    SpriteGraphics *spr = ((SpriteGraphics **)_spriteGraphicsPtr)[m->idx];
    if (!spr || !spr->sprData || spr->wquads * 16 < m->w || spr->nlines < m->h)
        return;
    if (!indoor) {
        for (int16_t y = 0; y < m->h; y++)
            for (int16_t x = 0; x < m->w; x++)
                set_sprite_pixel(spr, m->idx, x, y, saved[(int32_t)y * m->w + x]);
        return;
    }
    for (int16_t y = 0; y < m->h; y++)
        for (int16_t x = 0; x < m->w; x++)
            saved[(int32_t)y * m->w + x] = sprite_pixel(spr, m->idx, x, y);
    {
        const uint8_t line = sprite_pixel(spr, m->idx, m->fx0, (int16_t)((m->fy0 + m->fy1) / 2));
        const uint8_t court = 14;
        for (int16_t end = 0; end < 2; end++) {
            /* a row `d` inside the goal line, at this end */
#define ROW(d) (end ? (int16_t)(m->fy1 - (d)) : (int16_t)(m->fy0 + (d)))
            for (int16_t d = 1; d <= m->zone; d++)
                for (int16_t x = (int16_t)(m->fx0 + 1); x < m->fx1; x++)
                    if (sprite_pixel(spr, m->idx, x, ROW(d)) == line)
                        set_sprite_pixel(spr, m->idx, x, ROW(d), court);
            for (int16_t x = m->bx0; x <= m->bx1; x++)
                set_sprite_pixel(spr, m->idx, x, ROW(m->depth), line);
            for (int16_t d = 1; d < m->depth; d++) {
                set_sprite_pixel(spr, m->idx, m->bx0, ROW(d), line);
                set_sprite_pixel(spr, m->idx, m->bx1, ROW(d), line);
            }
            for (int16_t d = 0; d < 2; d++)
                for (int16_t x = m->spotX; x < m->spotX + 2; x++)
                    set_sprite_pixel(spr, m->idx, x, ROW(m->spotY - m->fy0 + d), line);
#undef ROW
        }
    }
    for (int16_t y = 0; y < m->h; y++)
        for (int16_t x = 0; x < m->w; x++)
            if (((x + y) & 1) && sprite_pixel(spr, m->idx, x, y) == 14)
                set_sprite_pixel(spr, m->idx, x, y, 11);
}

/* Measured from the sprites (the original art; DOS's has the same layout). */
static const MenuPitch kSidePitch = { SPR_SIDE_PITCH, 132, 115, 1, 130, 1, 113, 26, 36, 95, 17, 65, 15 };
#define SPR_TACTICS_PITCH 226
static const MenuPitch kTacPitch  = { SPR_TACTICS_PITCH, 130, 200, 1, 128, 1, 198, 29, 35, 94, 31, 64, 29 };
static uint8_t s_sideSaved[132 * 115];
static uint8_t s_tacSaved[130 * 200];
static int16_t s_tacPitchBlue;

void Indoor_TacticsPitchColours(void)
{
    if (s_tacPitchBlue == (_gIndoor != 0))
        return;
    menu_pitch(&kTacPitch, s_tacSaved, _gIndoor != 0);
    s_tacPitchBlue = (_gIndoor != 0);
}

void Indoor_SidePitchColours(void)
{
    if (s_sidePitchBlue == (_gIndoor != 0))
        return;
    menu_pitch(&kSidePitch, s_sideSaved, _gIndoor != 0);
    s_sidePitchBlue = (_gIndoor != 0);
}

/* The court's colours (2026-11-04: teal, the owner -- the blue hid blue kits). LINO.MAP draws
 * the court in palette entry 75 and its penalty areas and centre circle in 76 (blue there,
 * 0x22C and 0x66E); in an indoor match they are teal instead. Nothing else in an indoor
 * match draws in them: the players, the ball, the referee and the HUD are 16-colour sprites
 * (0-15), and the crowd tiles taken from the player's pitch use 0-15 too (measured in the
 * Amiga, PC and 2020 styles). Set with the pitch type's colours (ApplyPitchPaletteAndFactors,
 * live and in the replay viewer), given back outdoors; the PC styles that build their own
 * palette each frame get them too (Indoor_CourtPaletteRGB). */
/* The PC's glass sees the floor through a colour table (nearest entry to 40 % grey over each
 * colour, glass_table): the palette has no grey teal, so the court behind the bottom wall
 * came out plain grey. Two entries no indoor match draws in (77, 82: not in the hall map,
 * the crowd or a sprite; not 16-31, the Amiga's sprite colours) hold the court's and the
 * areas' teal through the glass, and the table finds them. The PC only: the Amiga's glass
 * is a checkerboard, the floor's own colour between. */
#ifdef SWOS_SDL_BUILD
#define COURT_ENTRIES 4
#else
#define COURT_ENTRIES 2
#endif
static const uint8_t  kCourtEntry[4] = { 75, 76, 77, 82 };
static const uint16_t kCourtTeal[4]  = { 0x188,     /* the court, #118888 */
                                         0x3AA,     /* its areas, #33AAAA */
                                         0x477,     /* the court through the glass, and */
                                         0x699 };   /* the areas: what 60 % glass gave; now
                                                     * computed from GLASS_PCT (court_teal),
                                                     * the areas two steps brighter so the
                                                     * bottom penalty area stands out (the
                                                     * owner, 2026-11-20) */
/* ARTIFICIAL GRASS (2026-12-01, the owner: "a nice green"): its map draws the mowing stripes in
 * the same two entries (make_indoor_hall.py), retinted to these greens. ASPHALT draws in the
 * palette's own greys and needs none (75/76 are not in its map). */
static const uint16_t kCourtTurf[2] = { 0x394,      /* the darker stripe, #339944 */
                                        0x4A5 };    /* the lighter one, #44AA55 */
static uint16_t court_base(int16_t k)
{
    return _gIndoorFloor == INDOOR_TURF && k < 2 ? kCourtTurf[k] : kCourtTeal[k];
}
static uint16_t s_courtSaved[4];
static int16_t  s_courtTeal;

#ifdef SWOS_SDL_BUILD
/* The PC glass's strength: how much of its grey (98) covers what is behind it, in %. 60 until
 * 2026-11-21, then 40 -- a tester felt hemmed in by the bottom wall ("one feels restricted in
 * one's view"); the owner chose it from four variants (40 or 60 %, 56 or 80 px high), the
 * height kept. */
#define GLASS_PCT 40
static int16_t glass_pct(void) { return GLASS_PCT; }
/* A 12-bit colour seen through the glass: each channel glass_pct % of the glass's grey (98). */
static uint16_t glass_mix12(uint16_t c)
{
    uint16_t out = 0;
    for (int16_t sh = 8; sh >= 0; sh -= 4) {
        int32_t v = ((c >> sh) & 15) * 17;
        int32_t m = (v * (100 - glass_pct()) + 98 * glass_pct()) / 100;
        int32_t n = (m + 8) / 17;
        out |= (uint16_t)((n > 15 ? 15 : n) << sh);
    }
    return out;
}
#endif

/* The court's colours: through the glass computed from its strength (the areas' two steps
 * brighter, so the bottom penalty area stands out: 60 % gave 0x477 and 0x699). */
static uint16_t court_teal(int16_t k)
{
#ifdef SWOS_SDL_BUILD
    if (k == 2)
        return glass_mix12(court_base(0));
    if (k == 3) {
        uint16_t c = glass_mix12(court_base(1)), out = 0;
        for (int16_t sh = 8; sh >= 0; sh -= 4) {
            int16_t n = (int16_t)(((c >> sh) & 15) + (sh == 8 ? 1 : 2));
            out |= (uint16_t)((n > 15 ? 15 : n) << sh);
        }
        return out;
    }
#endif
    return court_base(k);
}

void Indoor_CourtPalette(uint16_t *pal)
{
    if (_gIndoor) {
        for (int16_t k = 0; k < COURT_ENTRIES; k++) {
            if (!s_courtTeal)
                s_courtSaved[k] = pal[kCourtEntry[k]];
            pal[kCourtEntry[k]] = court_teal(k);
        }
        s_courtTeal = 1;
    } else if (s_courtTeal) {
        for (int16_t k = 0; k < COURT_ENTRIES; k++)
            pal[kCourtEntry[k]] = s_courtSaved[k];
        s_courtTeal = 0;
    }
}

#ifdef SWOS_SDL_BUILD
void Indoor_CourtPaletteRGB(uint8_t *rgb)
{
    const uint8_t *e = kCourtEntry;
    if (!_gIndoor)
        return;
    for (int16_t k = 0; k < COURT_ENTRIES; k++) {
        uint16_t c = court_teal(k);
        rgb[e[k] * 3 + 0] = (uint8_t)(((c >> 8) & 15) * 17);
        rgb[e[k] * 3 + 1] = (uint8_t)(((c >> 4) & 15) * 17);
        rgb[e[k] * 3 + 2] = (uint8_t)((c & 15) * 17);
    }
}
#endif

void Indoor_MenuSpritesReloaded(void)
{
    s_sidePitchBlue = 0;
    s_tacPitchBlue = 0;
}


/* ---- The court (phase 4) ------------------------------------------------------------ */

/* Linear between two fixed points (a0 -> b0, a1 -> b1). */
static int16_t lerp_seg(int16_t v, int16_t a0, int16_t a1, int16_t b0, int16_t b1)
{
    return (int16_t)(b0 + (int32_t)(v - a0) * (b1 - b0) / (a1 - a0));
}

__attribute__((noinline)) int16_t Indoor_MapX(int16_t x)
{
    const int16_t boxL = 336 - INDOOR_BOX_HALF_WIDTH, boxR = 336 + INDOOR_BOX_HALF_WIDTH;
    if (x < 81)   return (int16_t)(x + (INDOOR_LEFT - 81));
    if (x > 590)  return (int16_t)(x - (590 - INDOOR_RIGHT));
    if (x < 193)  return lerp_seg(x, 81, 193, INDOOR_LEFT, boxL);
    if (x <= 478) return lerp_seg(x, 193, 478, boxL, boxR);
    return lerp_seg(x, 478, 590, boxR, INDOOR_RIGHT);
}

__attribute__((noinline)) int16_t Indoor_MapY(int16_t y)
{
    const int16_t boxT = INDOOR_TOP + INDOOR_BOX_DEPTH, boxB = INDOOR_BOTTOM - INDOOR_BOX_DEPTH;
    if (y < 129)  return (int16_t)(y + (INDOOR_TOP - 129));
    if (y > 769)  return (int16_t)(y - (769 - INDOOR_BOTTOM));
    if (y < 216)  return lerp_seg(y, 129, 216, INDOOR_TOP, boxT);
    if (y <= 682) return lerp_seg(y, 216, 682, boxT, boxB);
    return lerp_seg(y, 682, 769, boxB, INDOOR_BOTTOM);
}

__attribute__((noinline)) int16_t Indoor_GoalY(int16_t y)
{
    return (int16_t)(y <= 449 ? y + (INDOOR_TOP - 129) : y - (769 - INDOOR_BOTTOM));
}


extern void ResetBothTeamSpinTimers(void);

/* How much of its speed the ball keeps off the glass: 15/16 (phase 5.2; a post keeps 3/4). */
#define INDOOR_WALL_KEEP_SHIFT 4

static void mirror_dest(int16_t *dest, int32_t saved)
{
    int16_t at = (int16_t)(saved >> 16);
    *dest = (int16_t)(at - (*dest - at));
}

static void mark_glass(Sprite *ball, int16_t side);

/* The ball came off the glass: a pass on its way (passingToPlayer, its receiver in
 * passToPlayerPtr) was going somewhere else. SWOS picks the receiver once, from the
 * pass's direction, and keeps him until the ball arrives -- outdoors the ball never turns
 * back. Indoors (a tester, 2026-11-24: "the players are not activated well after the ball
 * comes off the boards") both teams' pass is ended here: the old receiver stops running
 * for the old spot, the passer may be picked again, and UpdatePlayerBeingPassedTo picks
 * the nearest man to the ball from the next frame on, as for a loose ball. */
static void glass_reselect(void)
{
    extern TeamGeneralInfo _topTeamData, _bottomTeamData;
    TeamGeneralInfo *teams[2] = { &_topTeamData, &_bottomTeamData };
    if (_gameStatePl != ST_GAME_IN_PROGRESS)
        return;
    for (int16_t t = 0; t < 2; t++) {
        TeamGeneralInfo *team = teams[t];
        Sprite *to = team->passToPlayerPtr;
        if (!team->passingToPlayer)
            continue;
        if (to && to->playerState == PL_NORMAL) {
            to->destX = to->x.s.i;
            to->destY = to->y.s.i;
        }
        team->passingToPlayer = 0;
        team->passToPlayerPtr = (Sprite *)0;
        team->passingKickingPlayer = (Sprite *)0;
        team->playerSwitchTimer = 0;
    }
}

/* A ball at a player's feet (his team's playerHasBall, update_players.c) on the floor: dribbled
 * against the glass it slides along it, the way into the glass taken off, the rest kept, no
 * bounce. Bounced as a kick, it came back to him, he ran into it and pushed it at the glass
 * again -- the ball shook, stopped, and ended up behind him (the owner, 2026-12-28). */
/* The ball's speed along the glass once it slides: the part of its way (to its dest, as it
 * came: `along` the share along the wall, `across` into it) that goes along -- the player at
 * its feet keeps only that part of his run there too, so the two go on side by side. Its full
 * speed along the glass ran it out of his feet, he caught it, touched it on, it ran out again
 * (the owner, 2026-12-28). */
static int16_t slide_speed(int16_t speed, int32_t along, int32_t across)
{
    int32_t len2 = along * along + across * across, r = 0, bit = 1 << 30;
    if (along < 0)
        along = -along;
    if (len2 <= 0)
        return speed;
    while (bit > len2)                  /* (an integer square root, for the way's length) */
        bit >>= 2;
    while (bit) {
        if (len2 >= r + bit) {
            len2 -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r > 0 ? (int16_t)((int32_t)speed * along / r) : speed;
}

static int16_t dribbled(const Sprite *ball)
{
    extern TeamGeneralInfo _topTeamData, _bottomTeamData;
    return (int16_t)(_gameStatePl == ST_GAME_IN_PROGRESS && ball->z.s.i <= 3 &&
                     (_topTeamData.playerHasBall || _bottomTeamData.playerHasBall));
}

int16_t Indoor_BallInNet(const Sprite *ball)
{
    const int16_t x = (int16_t)(ball->x.s.i - 1), y = ball->y.s.i;
    return (int16_t)(x >= 296 && x <= 372 && (y < INDOOR_TOP || y > INDOOR_BOTTOM));
}

int16_t Indoor_OutsideNet(int32_t savedX)
{
    const int16_t x = (int16_t)((savedX >> 16) - 1);
    return (int16_t)(x < 296 || x > 372);
}

int16_t Indoor_BallAtWall(Sprite *ball, int32_t savedX, int32_t savedY)
{
    int16_t bx = ball->x.s.i;
    int16_t by = ball->y.s.i;
    int16_t hit = 0, side = 0;

    if (by < INDOOR_TOP || by > INDOOR_BOTTOM) {
        /* Into the goal: in the mouth (UpdateBall's posts test x - 1 against 302..366,
         * as CheckIfBallOutOfPlay does) and under the bar. The goal code decides. */
        if (bx - 1 >= 302 && bx - 1 <= 366 && ball->z.s.i <= 15 &&
            bx >= INDOOR_LEFT && bx <= INDOOR_RIGHT)
            return 1;
        /* Already in the goal: the net holds it (UpdateBall's goal box, x - 1 296..372:
         * side nets, back net, roof), never the glass. A ball that went in near a post
         * and rolled on into the net's corner (x - 1 past 302..366), or bounced up in it,
         * was taken for glass here and sent back out over the line (the owner,
         * 2026-11-20: "it only happens in the goal corners"). */
        {
            int16_t sx = (int16_t)(savedX >> 16), sy = (int16_t)(savedY >> 16);
            if ((sy < INDOOR_TOP || sy > INDOOR_BOTTOM) && sx - 1 >= 296 && sx - 1 <= 372)
                return 1;
        }
        if (dribbled(ball)) {           /* (along an end's glass: its y held, its x goes on) */
            ball->speed = slide_speed(ball->speed, ball->destX - (int16_t)(savedX >> 16),
                                      ball->destY - (int16_t)(savedY >> 16));
            ball->y.raw = savedY;
            ball->destY = (int16_t)(savedY >> 16);
        } else {
            mirror_dest(&ball->destY, savedY);
            hit = 1;
        }
    }
    if (bx < INDOOR_LEFT || bx > INDOOR_RIGHT) {
        if (dribbled(ball)) {           /* (along a side's glass: its x held, its y goes on) */
            ball->speed = slide_speed(ball->speed, ball->destY - (int16_t)(savedY >> 16),
                                      ball->destX - (int16_t)(savedX >> 16));
            ball->x.raw = savedX;
            ball->destX = (int16_t)(savedX >> 16);
        } else {
            mirror_dest(&ball->destX, savedX);
            hit = 1;
            side = 1;
        }
    }
    if (hit) {
        mark_glass(ball, side);         /* (before its speed is cut) */
        glass_reselect();
        ball->x.raw = savedX;
        ball->y.raw = savedY;
        ball->speed = (int16_t)(ball->speed - (ball->speed >> INDOOR_WALL_KEEP_SHIFT));
        ResetBothTeamSpinTimers();
    }
    return 0;
}

/* The tactics grid's target coordinates (a tactic's position byte indexes them) and the
 * ball's sector limits (which of the 5x7 sectors the ball is in), mapped onto the court
 * for the match: then every tactic, outdoor or indoor, means the same on it. [4] of the
 * X limits is the Y sectors' leading bound (129), read as such by UpdateBall. */
extern uint16_t _playerXQuadrantsCoordinates[15];

void Indoor_KickOffPlace(int16_t gs, int16_t kicking, int16_t ordinal, int16_t *dx, int16_t *dy)
{
    if (!_gIndoor || gs != ST_PLAYERS_TO_INITIAL_POSITIONS || *dx <= -1000 || *dx >= 1000)
        return;
    if (kicking && ordinal == 5) {      /* (outdoor role 10, at (220, 320) beside the kicker) */
        *dx = 210;
        *dy = 290;                      /* 30 behind the halfway line (320), 40 to the side */
    } else if (!kicking && (ordinal == 5 || ordinal == 6)) {
        *dy -= 20;                      /* (roles 10, 11 at y 277: 43 from the line, now 63) */
    }
}

#define KEEPER_OPTIONS_AFTER 25     /* frames the keeper has held it first (half a second) */
/* A player the match is walking somewhere a hook must not move him from: the one being booked
 * (to the referee) and the one being substituted (to the bench, and the one coming on from
 * it). Moved, he never got there: the referee waited for ever (testers, 2026-12-18), and the
 * camera stayed on the bench, nothing happening -- a forward substituted at a free kick, a
 * defender while the keeper held the ball (the owner, 2026-12-23). */
static int16_t walking_off(const Sprite *player)
{
    extern Sprite *_bookedPlayer, *_substitutedPlSprite;
    extern int16_t _substituteInProgress;
    return (int16_t)(player == _bookedPlayer || (_substituteInProgress && player == _substitutedPlSprite));
}

void Indoor_KeeperOptions(Sprite *player, const TeamGeneralInfo *team)
{
    extern int16_t _stoppageTimerActive, _gameState;
    extern TeamGeneralInfo _topTeamData, *_lastTeamPlayedBeforeBreak;
    int16_t up;
    if (!_gIndoor || _gameState != ST_KEEPER_HOLDS_BALL || team != _lastTeamPlayedBeforeBreak ||
        walking_off(player))
        return;
    if ((player->playerOrdinal != 2 && player->playerOrdinal != 3) || player->sentAway ||
        player->playerState != PL_NORMAL || _stoppageTimerActive < KEEPER_OPTIONS_AFTER)
        return;
    up = team == &_topTeamData;         /* (its own goal at the top) */
    /* ordinal 2 on the team's right (a top team's right is the low x), 3 on its left */
    player->destX = (int16_t)(336 + (((player->playerOrdinal == 2) == up) ? -1 : 1) * (INDOOR_BOX_HALF_WIDTH + 14));
    player->destY = (int16_t)(up ? INDOOR_TOP + INDOOR_BOX_DEPTH * 2 / 3 : INDOOR_BOTTOM - INDOOR_BOX_DEPTH * 2 / 3);
}

int16_t Indoor_KeeperAsPlayer(const Sprite *keeper, const TeamGeneralInfo *team)
{
    const int16_t x = keeper->x.s.i, y = keeper->y.s.i;
    extern TeamGeneralInfo _topTeamData;
    if (!_gIndoor || keeper->playerOrdinal != 1 || _gameStatePl != ST_GAME_IN_PROGRESS ||
        keeper->playerState != PL_NORMAL)
        return 0;
    if (x < 336 - INDOOR_BOX_HALF_WIDTH || x > 336 + INDOOR_BOX_HALF_WIDTH)
        return 1;
    return (int16_t)(team == &_topTeamData ? y > INDOOR_TOP + INDOOR_BOX_DEPTH : y < INDOOR_BOTTOM - INDOOR_BOX_DEPTH);
}

int16_t Indoor_KeeperInBox(const Sprite *keeper)
{
    const int16_t x = keeper->x.s.i, y = keeper->y.s.i;
    if (x < 336 - INDOOR_BOX_HALF_WIDTH || x > 336 + INDOOR_BOX_HALF_WIDTH)
        return 0;
    return (int16_t)(y <= INDOOR_TOP + INDOOR_BOX_DEPTH || y >= INDOOR_BOTTOM - INDOOR_BOX_DEPTH);
}

int16_t Indoor_BookingSide(void)
{
    extern int16_t _foulXCoordinate;
    return _gIndoor && _foulXCoordinate + 28 > INDOOR_RIGHT ? -1 : 1;
}
extern uint16_t _playerYQuadrantCoordinates[16];
extern uint16_t _ballXQuadrantLimits[5];
extern uint16_t _ballYQuadrantLimits[6];
extern Sprite   _goal1TopSprite, _goal2BottomSprite;

static int16_t  s_courtInstalled;
static uint16_t s_playerX[15], s_playerY[16], s_ballX[5], s_ballY[6];
static int32_t  s_goal1Y, s_goal2Y;

static void install_court(void)
{
    int16_t i;
    if (s_courtInstalled)
        return;
    for (i = 0; i < 15; i++) {
        s_playerX[i] = _playerXQuadrantsCoordinates[i];
        _playerXQuadrantsCoordinates[i] = (uint16_t)Indoor_MapX((int16_t)s_playerX[i]);
    }
    for (i = 0; i < 16; i++) {
        s_playerY[i] = _playerYQuadrantCoordinates[i];
        _playerYQuadrantCoordinates[i] = (uint16_t)Indoor_MapY((int16_t)s_playerY[i]);
    }
    for (i = 0; i < 4; i++) {
        s_ballX[i] = _ballXQuadrantLimits[i];
        _ballXQuadrantLimits[i] = (uint16_t)Indoor_MapX((int16_t)s_ballX[i]);
    }
    s_ballX[4] = _ballXQuadrantLimits[4];
    _ballXQuadrantLimits[4] = (uint16_t)Indoor_MapY((int16_t)s_ballX[4]);
    for (i = 0; i < 6; i++) {
        s_ballY[i] = _ballYQuadrantLimits[i];
        _ballYQuadrantLimits[i] = (uint16_t)Indoor_MapY((int16_t)s_ballY[i]);
    }
    /* The goals: shifted, as the goal frame in UpdateBall is (INDOOR_GY). */
    s_goal1Y = _goal1TopSprite.y.raw;
    s_goal2Y = _goal2BottomSprite.y.raw;
    _goal1TopSprite.y.s.i = Indoor_GoalY(_goal1TopSprite.y.s.i);
    _goal2BottomSprite.y.s.i = Indoor_GoalY(_goal2BottomSprite.y.s.i);
    s_courtInstalled = 1;
}

static void release_court(void)
{
    int16_t i;
    if (!s_courtInstalled)
        return;
    for (i = 0; i < 15; i++) _playerXQuadrantsCoordinates[i] = s_playerX[i];
    for (i = 0; i < 16; i++) _playerYQuadrantCoordinates[i] = s_playerY[i];
    for (i = 0; i < 5; i++)  _ballXQuadrantLimits[i] = s_ballX[i];
    for (i = 0; i < 6; i++)  _ballYQuadrantLimits[i] = s_ballY[i];
    _goal1TopSprite.y.raw = s_goal1Y;
    _goal2BottomSprite.y.raw = s_goal2Y;
    s_courtInstalled = 0;
}

/* A slide, a tackle, a dive or a fall: what goes on of itself after the whistle. */
static int16_t still_moving_on(const Sprite *s)
{
    return (int16_t)(s->playerState == PL_TACKLING || s->playerState == PL_TACKLED || s->playerState == PL_DOWN ||
                     s->playerState == PL_GOALIE_DIVING_HIGH || s->playerState == PL_GOALIE_DIVING_LOW ||
                     s->playerState == PL_JUMP_HEADING || s->playerState == PL_ROLLING_INJURED);
}

/* The players' door in the right side stand (make_indoor_hall.py DOOR_ROWS: map rows 25-26), where
 * the teams' exit points are (sprites.c Sprite_WalkedOff): walking off, a player goes through the
 * glass only there. */
#define INDOOR_DOOR_Y0  (25 * 16 + 2)
#define INDOOR_DOOR_Y1  (27 * 16 - 3)

static void keep_inside_door(Sprite *s)
{
    if (s->sentAway)
        return;
    if (s->x.s.i > INDOOR_RIGHT) {              /* through the door: within it */
        if (s->y.s.i < INDOOR_DOOR_Y0) { s->y.s.i = INDOOR_DOOR_Y0; s->y.s.frac = 0; }
        if (s->y.s.i > INDOOR_DOOR_Y1) { s->y.s.i = INDOOR_DOOR_Y1; s->y.s.frac = 0; }
    } else if (s->y.s.i >= INDOOR_DOOR_Y0 && s->y.s.i <= INDOOR_DOOR_Y1) {
        if (s->x.s.i < INDOOR_LEFT) { s->x.s.i = INDOOR_LEFT; s->x.s.frac = 0; }
        if (s->y.s.i < INDOOR_TOP)  { s->y.s.i = INDOOR_TOP;  s->y.s.frac = 0; }
        return;                                 /* (at the door: on through it) */
    }
    if (s->x.s.i < INDOOR_LEFT)   { s->x.s.i = INDOOR_LEFT;   s->x.s.frac = 0; }
    if (s->x.s.i > INDOOR_RIGHT && (s->y.s.i < INDOOR_DOOR_Y0 || s->y.s.i > INDOOR_DOOR_Y1)) {
        s->x.s.i = INDOOR_RIGHT; s->x.s.frac = 0;
    }
    if (s->y.s.i < INDOOR_TOP)    { s->y.s.i = INDOOR_TOP;    s->y.s.frac = 0; }
    if (s->y.s.i > INDOOR_BOTTOM && s->x.s.i <= INDOOR_RIGHT) { s->y.s.i = INDOOR_BOTTOM; s->y.s.frac = 0; }
}

static void keep_inside(Sprite *s)
{
    if (s->sentAway)
        return;                     /* on his way to the bench, or sitting out his time */
    if (s->x.s.i < INDOOR_LEFT)   { s->x.s.i = INDOOR_LEFT;   s->x.s.frac = 0; }
    if (s->x.s.i > INDOOR_RIGHT)  { s->x.s.i = INDOOR_RIGHT;  s->x.s.frac = 0; }
    if (s->y.s.i < INDOOR_TOP)    { s->y.s.i = INDOOR_TOP;    s->y.s.frac = 0; }
    if (s->y.s.i > INDOOR_BOTTOM) { s->y.s.i = INDOOR_BOTTOM; s->y.s.frac = 0; }
}

extern int16_t _gameState;
extern int16_t _substituteInProgress;

void Indoor_KeepPlayersInside(void)
{
    if (!_gIndoor)
        return;
    ball_colours(1);                    /* the yellow ball, once its images are loaded */
    /* In play and at every stoppage -- a slide or a dive the whistle stops goes on, and used to
     * go on through the glass (phase 5.3) -- and while the teams walk on and off: they come on at
     * the court's edge (InitPlayersBeforeEnteringPitch), and walking off to their exit in the
     * players' door they went straight through the glass (the owner's tests, 2026-12-30): now
     * along it to the door, and out there (keep_inside_door). Not a substitute walking to or from the bench (beyond the glass),
     * unless a slide or a fall is still going on. */
    const int16_t walking = _gameStatePl != ST_GAME_IN_PROGRESS && _substituteInProgress;
    /* walking off: out through the players' door, never the glass (keep_inside_door) */
    const int16_t leaving = _gameState == ST_GOING_TO_HALFTIME || _gameState == ST_PLAYERS_GOING_TO_SHOWER ||
                            _gameState == ST_RESULT_ON_HALFTIME || _gameState == ST_RESULT_AFTER_THE_GAME;
    for (int16_t i = 0; i < INDOOR_PLAYERS; i++) {
        Sprite *const p[2] = { _team1SpritesTable[i], _team2SpritesTable[i] };
        for (int16_t k = 0; k < 2; k++)
            if (leaving && !still_moving_on(p[k]))
                keep_inside_door(p[k]);
            else if (!walking || still_moving_on(p[k]))
                keep_inside(p[k]);
    }
}

/* ---- The keeper's throw (phase 5.1) ------------------------------------------------ */

extern Sprite  *_lastPlayerPlayed;
extern int16_t  _breakCameraMode;
extern uint8_t  _playerTurnFlags;
extern int16_t  _foulXCoordinate, _foulYCoordinate;
extern int16_t  _cameraDirection;
extern int16_t  _cameraXVelocity, _cameraYVelocity;
extern int16_t  _gameNotInProgressCounterWriteOnly;
extern int16_t  _stoppageTimerTotal, _stoppageTimerActive;
extern TeamGeneralInfo *_lastTeamPlayedBeforeBreak;
extern TeamGeneralInfo  _topTeamData;
extern Sprite          *_bookedPlayer;
extern void StopAllPlayers(void);
extern void PlayFoulWhistleSample(void);


/* At a free kick in the opponents' half, a tactic's two forwards stand out on the sides: in
 * the table itself that played "too offensive" (the owner, 2026-11-20), so only here. Each
 * keeps its side (kSides: ordinal 5 the team's right, 6 its left; a top team's right is the
 * low x, a bottom team's the high). */
void Indoor_FreeKickSpread(Sprite *player, const TeamGeneralInfo *team)
{
    int16_t right, x;

    if (!_gIndoor || _gameStatePl == ST_GAME_IN_PROGRESS || team != _lastTeamPlayedBeforeBreak ||
        walking_off(player))            /* (the booking's walk, a substitution's) */
        return;
    if (_gameState != ST_FOUL && (_gameState < ST_FREE_KICK_LEFT1 || _gameState > ST_FREE_KICK_RIGHT3))
        return;
    if (g_indoorSim.tenMetre)           /* (a 10 m kick: Indoor_TenMetreSpread's) */
        return;
    if (team->tactics != 1 && team->tactics != 2)       /* 2-1-2, 1-2-2: forwards 5 and 6 */
        return;
    if (player->playerOrdinal != 5 && player->playerOrdinal != 6)
        return;
    if (team == &_topTeamData ? _foulYCoordinate <= 449 : _foulYCoordinate >= 449)
        return;                                         /* (its own half) */
    {
        int32_t dx = player->destX - _foulXCoordinate, dy = player->destY - _foulYCoordinate;
        if (dx * dx + dy * dy < 24 * 24)
            return;                                     /* the one taking it */
    }
    right = (player->playerOrdinal == 5) == (team == &_topTeamData);
    x = (int16_t)(right ? _playerXQuadrantsCoordinates[1] : _playerXQuadrantsCoordinates[13]);
    if (right ? player->destX > x : player->destX < x)
        player->destX = x;
}

void Indoor_FreeKickDefence(Sprite *player, const TeamGeneralInfo *team)
{
    enum { kBand = 48 };                    /* the band the pushed-back players stand in */
    const int16_t top = team == &_topTeamData;  /* defends the top goal: its own half is y < 449 */
    int32_t limit, y, room;

    if (!_gIndoor || _gameStatePl == ST_GAME_IN_PROGRESS || _gameState != ST_FOUL ||
        team == _lastTeamPlayedBeforeBreak || player->playerOrdinal < 2 || player->cards < 0 ||
        g_indoorSim.tenMetre)               /* (a 10 m kick: Indoor_TenMetreSpread's) */
        return;
    if (walking_off(player))           /* (the booking's walk, a substitution's) */
        return;
    y = player->destY;
    if (top) {
        limit = _foulYCoordinate - (INDOOR_FREE_KICK_DISTANCE + 4);
        if (limit > 449 - 8)
            limit = 449 - 8;
        if (y <= limit)
            return;
        room = INDOOR_BOTTOM - limit;       /* how far forward the tactic could have put him */
        if (room < 1)
            room = 1;
        player->destY = (int16_t)(limit - kBand + (int32_t)(y - limit) * kBand / room);
    } else {
        limit = _foulYCoordinate + (INDOOR_FREE_KICK_DISTANCE + 4);
        if (limit < 449 + 8)
            limit = 449 + 8;
        if (y >= limit)
            return;
        room = limit - INDOOR_TOP;
        if (room < 1)
            room = 1;
        player->destY = (int16_t)(limit + kBand - (int32_t)(limit - y) * kBand / room);
    }
    /* On the court: a foul at the team's own goal line pushed them behind the glass -- they walked
     * into it for ever, the kick never taken (found with Bernix's match, 2026-12-29) */
    if (player->destY < INDOOR_TOP + 8)
        player->destY = INDOOR_TOP + 8;
    if (player->destY > INDOOR_BOTTOM - 8)
        player->destY = INDOOR_BOTTOM - 8;
}

#ifdef SWOS_SDL_BUILD
/* ---- The team fouls on screen (SDL): "FOULS: 3 - 5" beside the scoreboard, a count red from the
 * 5th (from the next, a 10 m kick). Drawn as the scoreboard (mod_scoreboard.c: a HudBox over the
 * finished picture), from mod_hooks.c. ---- */
#include "mod_api.h"
#include "mod_draw8.h"
#include "mod_hudbox.h"
static HudBox s_foulsBox;
static char s_foulsText[24];
enum { kFoulsH = 9, kFoulsRed = 10 };

static void fouls_contents(void *ctx)
{
    /* "FOULS: 3 - 5" in the small font, a count red from the 5th (from the next, a 10 m kick) */
    char buf[8];
    int32_t x = 2;
    (void)ctx;
    ModApi_DrawText(x, 2, 2, "FOULS:", 1);
    x += ModApi_TextWidth("FOULS: ", 1);
    for (int16_t t = 0; t < 2; t++) {
        const int16_t n = g_indoorSim.teamFouls[t];
        snprintf(buf, sizeof buf, "%d", (int)n);
        ModApi_DrawText(x, 2, n >= 5 ? kFoulsRed : 2, buf, 1);
        x += ModApi_TextWidth(buf, 1);
        if (!t) {
            ModApi_DrawText(x, 2, 2, " - ", 1);
            x += ModApi_TextWidth(" - ", 1);
        }
    }
}

void Indoor_FoulsDrawn(void)
{
    extern uint16_t _playingPenalties;
    extern int32_t Scoreboard2020_Box(int32_t *x, int32_t *y, int32_t *w, int32_t *h);
    int32_t left, right, sw, sh, bx, by, bw, bh, w, x, corner;
    if (!_gIndoor || !ModApi_InMatch() || ModApi_InReplay() || _playingPenalties) {
        HudBox_Off(&s_foulsBox);
        return;
    }
    ModApi_ScreenSize(&sw, &sh);
    snprintf(s_foulsText, sizeof s_foulsText, "FOULS: %d - %d", (int)g_indoorSim.teamFouls[0],
             (int)g_indoorSim.teamFouls[1]);
    w = ModApi_TextWidth(s_foulsText, 1) + 4;
    /* Beside the scoreboard, on its inner side (right of it in a left corner, left of it in a
     * right one), at its height; without one, the top left as the scoreboard's place. */
    corner = Scoreboard2020_Box(&bx, &by, &bw, &bh);
    if (corner) {
        x = (corner == 2 || corner == 3) ? bx - 3 - w : bx + bw + 3;   /* (BOTTOM_RIGHT, TOP_RIGHT) */
        by += (bh - kFoulsH) / 2;
    } else {
        ModApi_HudBox(&left, &right);
        if (right <= left || right > sw)
            left = 0;
        x = left + 8;
        by = 6;
    }
    HudBox_Draw(&s_foulsBox, x, by, w, kFoulsH, HUDBOX_SHADE, 16, 16, 24, fouls_contents, NULL);
}

void Indoor_FoulsKept(void) { HudBox_Kept(&s_foulsBox); }

void Indoor_FoulsPresent(void)
{
    if (_gIndoor && ModApi_InMatch() && !ModApi_InReplay())
        HudBox_Present(&s_foulsBox);
}
#endif

/* ---- Team fouls (indoor.h) ---- */

int16_t Indoor_TeamFoul(const TeamGeneralInfo *offender)
{
    const int16_t n = (int16_t)(offender->teamNumber == 2 ? 1 : 0);
    if (!_gIndoor)
        return 0;
    if (g_indoorSim.teamFouls[n] < 99)
        g_indoorSim.teamFouls[n]++;
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[indoor] team foul: team %d's %d%s this half\n", (int)offender->teamNumber,
            (int)g_indoorSim.teamFouls[n], g_indoorSim.teamFouls[n] >= 6 ? " -- a 10 m kick" : "");
#endif
    return (int16_t)(g_indoorSim.teamFouls[n] >= 6);
}

void Indoor_FoulsHalfTime(void)
{
    if (_gIndoor)
        g_indoorSim.teamFouls[0] = g_indoorSim.teamFouls[1] = 0;
}

/* The 10 m kick's kicker, one man for the whole break (the owner, 2027-01-01: the game's own --
 * whoever is nearest the ball -- changed as the men were moved off it, and they took turns at the
 * spot): from the 10 m mark the centre forward, beside the box the winger of that side. Out of the
 * line-up's positions and the kick's spot alone, so every frame and both players online agree.
 * NULL when there is no 10 m kick (the game's own choice then). */
Sprite *Indoor_TenMetreTaker(const TeamGeneralInfo *team)
{
    extern PlayerInfo *LongBench_Player(TeamGame *tg, uint16_t place);
    extern int16_t _gameState;
    static const uint8_t kCentre[8] = { 0, 1, 1, 1, 3, 3, 4, 5 };  /* by position 0..7: the forward */
    static const uint8_t kRight[8]  = { 0, 1, 1, 1, 5, 2, 3, 4 };  /* the right winger (4) first */
    static const uint8_t kLeft[8]   = { 0, 1, 1, 1, 2, 5, 3, 4 };  /* the left winger (5) first */
    const uint8_t *rank;
    Sprite *best = 0;
    int16_t bestRank = 0, attacksTop, right;
    TeamGame *tg;
    if (!_gIndoor || !g_indoorSim.tenMetre || (_gameState != ST_PENALTY && _gameState != ST_FOUL) ||
        team != _lastTeamPlayedBeforeBreak || !team->spritesTable || !(tg = team->inGameTeamPtr))
        return 0;
    attacksTop = (int16_t)(_foulYCoordinate <= 449);
    right = (int16_t)(attacksTop ? _foulXCoordinate > 336 : _foulXCoordinate < 336);   /* (as he attacks) */
    rank = (_foulXCoordinate > 336 - 40 && _foulXCoordinate < 336 + 40) ? kCentre : right ? kRight : kLeft;
    for (int16_t i = 1; i < INDOOR_PLAYERS; i++) {
        Sprite *p = team->spritesTable[i];
        const uint8_t pos = LongBench_Player(tg, (uint16_t)i)->position;
        if (!p || p->sentAway || pos > 7)
            continue;
        if (rank[pos] > bestRank) {             /* (equal: the lower place, as the game's scans) */
            bestRank = rank[pos];
            best = p;
        }
    }
    return best;
}

/* The k-th place (0..) for a man at a 10 m kick: in rows from the line level with the ball --
 * or from the box's line, when the ball is beside the box: nobody between it and the goal, in the
 * kick's way (the owner, 2027-01-01) -- and then further back, 5 m from the ball at least and
 * about 2 m apart, the nearest the ball first, alternately left and right of it, across the
 * court's width; never in the box. 0 when there is none. */
static int16_t ten_metre_slot(int16_t k, int16_t *x, int16_t *y)
{
    const int16_t top = _foulYCoordinate <= 449;
    const int16_t bx = _foulXCoordinate, by = _foulYCoordinate;
    const int16_t back = (int16_t)(top ? 1 : -1);           /* (behind: away from the goal) */
    const int16_t boxY = (int16_t)(top ? INDOOR_TOP + 75 : INDOOR_BOTTOM - 75);
    const int16_t first = (int16_t)(top ? (by > boxY + 6 ? by : boxY + 6) : (by < boxY - 6 ? by : boxY - 6));
    for (int16_t row = 0; row < 6; row++) {
        const int16_t sy = (int16_t)(first + back * row * 22);
        if (sy < INDOOR_TOP + 6 || sy > INDOOR_BOTTOM - 6)
            continue;
        for (int16_t step = 0; step < 16; step++) {
            for (int16_t side = -1; side <= 1; side += 2) {
                const int16_t sx = (int16_t)(bx + side * step * 24);
                const int32_t ddx = sx - bx, ddy = sy - by;
                if (step == 0 && side > 0)
                    continue;           /* (straight behind the ball: once) */
                if (sx < INDOOR_LEFT + 8 || sx > INDOOR_RIGHT - 8)
                    continue;
                if (ddx * ddx + ddy * ddy < (int32_t)(INDOOR_FREE_KICK_DISTANCE + 4) * (INDOOR_FREE_KICK_DISTANCE + 4))
                    continue;           /* (5 m from the ball) */
                if ((top ? sy < boxY + 4 : sy > boxY - 4) && sx >= 336 - 80 && sx <= 336 + 80)
                    continue;           /* (out of the box) */
                if (k-- == 0) {
                    *x = sx;
                    *y = sy;
                    return 1;
                }
            }
        }
    }
    return 0;
}

void Indoor_TenMetreSpread(Sprite *player, const TeamGeneralInfo *team)
{
    /* Futsal's 10 m kick: everyone but the kicker and the keepers behind the line level with the
     * ball, at least 5 m from it, and out of the box -- beside the ball too, around the box near a
     * corner (the owner, 2027-01-01: not 5 m BEHIND it). Each man has a place of his own
     * (ten_metre_slot; they stood on each other on the nearest allowed spot, the owner 2027-01-01):
     * the defending team's nearest the ball, then the kicking team's, in line-up order -- a fixed
     * order, so the same place every frame and on both machines online. The kicker
     * (Indoor_TenMetreTaker) walks to the ball: the game sends its own nearest man, not him. */
    extern int16_t _gameState;
    const TeamGeneralInfo *kick = _lastTeamPlayedBeforeBreak, *def;
    const int16_t top = _foulYCoordinate <= 449;
    int16_t k = 0, x, y;
    if (!_gIndoor || !g_indoorSim.tenMetre || (_gameState != ST_PENALTY && _gameState != ST_FOUL) ||
        _gameStatePl == ST_GAME_IN_PROGRESS || player->playerOrdinal == 1 || walking_off(player) || !kick)
        return;
    if (player == Indoor_TenMetreTaker(team)) {     /* the one taking it: to the ball (he gets it there) */
        /* until he has it (the team's controlled man from then): then he is the game's -- a
         * direction pressed turns him there (held to the spot he shook), and let go of short of
         * it the game sent him back to his place, and he ran to and fro (the owner, 2027-01-01) */
        if (team->controlledPlayer != player) {
            player->destX = _foulXCoordinate;
            player->destY = _foulYCoordinate;
        }
        return;
    }
    def = kick->opponentsTeam;
    for (int16_t t = 0; t < 2; t++) {
        const TeamGeneralInfo *tm = t ? kick : def;
        const Sprite *taker = Indoor_TenMetreTaker(kick);
        if (!tm || !tm->spritesTable)
            continue;
        for (int16_t i = 1; i < INDOOR_PLAYERS; i++) {
            const Sprite *p = tm->spritesTable[i];
            if (!p || p->sentAway || p == taker)
                continue;
            if (p == player) {
                if (ten_metre_slot(k, &x, &y)) {
                    player->destX = x;
                    player->destY = y;
                }
                return;
            }
            k++;
        }
    }
}

static void keeper_rule_disarm(void)
{
    g_indoorSim.keeperReleaser = 0;
}

void Indoor_KeeperReleased(Sprite *player, TeamGeneralInfo *team)
{
    if (!_gIndoor || _gIndoorNoHalf || _gameState != ST_KEEPER_HOLDS_BALL || player->playerOrdinal != 1)
        return;
    g_indoorSim.keeperReleaser = player;
    g_indoorSim.keeperTeam = team;
    g_indoorSim.keeperBallY = player->y.s.i;      /* the ball is in his hands */
}

/* A free kick to the side that did not break the rule, at (x, y): a foul's stoppage
 * without a foul -- the tail of TestFoulForPenaltyAndFreeKick (tackle_foul.c), ST_FOUL
 * (no wall), the camera turned as for a foul by `offender`. */
static void award_free_kick(TeamGeneralInfo *offender, int16_t x, int16_t y)
{
    PlayFoulWhistleSample();
    _cameraDirection = (offender == &_topTeamData) ? 0 : 4;
    _gameState = ST_FOUL;
    _breakCameraMode = -1;
    _playerTurnFlags = 0xFF;
    _foulXCoordinate = x;
    _foulYCoordinate = y;
    _gameStatePl = ST_STOPPED;
    _gameNotInProgressCounterWriteOnly = 0;
    _lastTeamPlayedBeforeBreak = offender->opponentsTeam;
    _stoppageTimerTotal = 0;
    _stoppageTimerActive = 0;
    StopAllPlayers();
    _cameraXVelocity = 0;
    _cameraYVelocity = 0;
}

void Indoor_KeeperRuleCheck(const Sprite *ball)
{
    int16_t y;

    if (!_gIndoor || !g_indoorSim.keeperReleaser || _gameStatePl != ST_GAME_IN_PROGRESS)
        return;
    if (_lastPlayerPlayed != g_indoorSim.keeperReleaser) {    /* someone else has played it */
        keeper_rule_disarm();
        return;
    }
    y = ball->y.s.i;
    if ((g_indoorSim.keeperBallY <= 449) != (y <= 449)) {
        TeamGeneralInfo *offender = g_indoorSim.keeperTeam;
        keeper_rule_disarm();
#ifdef SWOS_SDL_BUILD
        fprintf(stderr, "[indoor] the keeper's throw crossed the halfway line untouched: "
                        "free kick at x %d\n", ball->x.s.i);
#endif
        award_free_kick(offender, ball->x.s.i, 449);
        return;
    }
    g_indoorSim.keeperBallY = y;
}

/* ---- The time penalty (phase 5.1) ------------------------------------------------ */

extern uint32_t _gameTime;
extern PlayerInfo *GetPlayerPointerFromShirtNumber(Sprite *player, TeamGeneralInfo *team);

/* The minute the clock shows: _gameTime is BCD in the m68k byte order on both targets
 * (byte 1 hundreds, 2 tens, 3 ones -- game_state.c's GAMETIME_* ). */
static int16_t clock_minute(void)
{
    const uint8_t *t = (const uint8_t *)&_gameTime;
    return (int16_t)(t[1] * 100 + t[2] * 10 + t[3]);
}

/* Two a side can sit out at once: a third red before the first is back is still a
 * send-off, only for the rest of the match. */

/* The same match again (the friendly's REPLAY, game_loop.c): the teams restored, the match
 * played afresh -- not through Indoor_BeginMatch, so what the last one left in the indoor state
 * is cleared here as it would be there (the owner, 2027-01-01: the team fouls went on from the
 * last match). The hall, its tactics and court stay installed. */
void Indoor_MatchAgain(void)
{
    if (!_gIndoor)
        return;
    Indoor_ClearMarker();
    time_penalties_clear();
    g_indoorSim.keeperReleaser = 0;
    g_indoorSim.teamFouls[0] = g_indoorSim.teamFouls[1] = 0;
    g_indoorSim.tenMetre = 0;
#ifdef SWOS_SDL_BUILD
    if (getenv("SWOS_INDOOR_TEST_FOULS"))   /* (a test: both teams start on this many fouls) */
        g_indoorSim.teamFouls[0] = g_indoorSim.teamFouls[1] = (int16_t)atoi(getenv("SWOS_INDOOR_TEST_FOULS"));
    fprintf(stderr, "[indoor] the same match again: team fouls %d - %d\n", (int)g_indoorSim.teamFouls[0],
            (int)g_indoorSim.teamFouls[1]);
#endif
}

static void time_penalties_clear(void)
{
    for (int16_t i = 0; i < INDOOR_PENALTY_SLOTS; i++)
        g_indoorSim.penalties[i].player = 0;
}

extern TeamGame _topTeamInGame;
extern void DrawSpriteHotspotInCameraView(uint16_t spriteIndex, int16_t x, int16_t y);
#define SPR_RED_CARD_SMALL 139          /* bench_subs.c's */

/* The y of a team's dugout: 389 or 485, by the rule the bench uses (bench_subs.c's
 * activation block and draw_bench_occupants_only). */
static int16_t team_bench_y(const TeamGeneralInfo *team)
{
    int16_t topY = 389, botY = 485;
    if ((uint8_t)_topTeamInGame.teamName[0] & 2) {
        int16_t t = topY; topY = botY; botY = t;
    }
    return team == &_topTeamData ? topY : botY;
}

void Indoor_TimePenalty(Sprite *player, TeamGeneralInfo *team)
{
    if (!_gIndoor)
        return;
    /* (off the court as outdoors -- SendPlayerAway's walk, out of view: until 2026-12-29 he
     *  sat in his team's dugout under a small red card, which the owner had taken out) */
    for (int16_t i = 0; i < INDOOR_PENALTY_SLOTS; i++) {
        if (!g_indoorSim.penalties[i].player) {
            g_indoorSim.penalties[i].player = player;
            g_indoorSim.penalties[i].team = team;
            g_indoorSim.penalties[i].backAt = (int16_t)(clock_minute() + INDOOR_PENALTY_MINUTES);
            g_indoorSim.penalties[i].freed = 0;
#ifdef SWOS_SDL_BUILD
            fprintf(stderr, "[indoor] sent off: player %d at minute %d, his place free at %d or a goal against\n",
                    player->playerOrdinal, clock_minute(), g_indoorSim.penalties[i].backAt);
#endif
            return;
        }
    }
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[indoor] sent off: player %d, no slot left (INDOOR_PENALTY_SLOTS)\n", player->playerOrdinal);
#endif
}

void Indoor_SpritesSwapped(const Sprite *a, const Sprite *b)
{
    if (!_gIndoor)
        return;
    for (int16_t i = 0; i < INDOOR_PENALTY_SLOTS; i++) {
        if (g_indoorSim.penalties[i].player == a)
            g_indoorSim.penalties[i].player = (Sprite *)b;
        else if (g_indoorSim.penalties[i].player == b)
            g_indoorSim.penalties[i].player = (Sprite *)a;
    }
}

extern TeamGeneralInfo _bottomTeamData;

void Indoor_PlayersEntered(void)
{
    if (!_gIndoor || _gameState == ST_STARTING_GAME)
        return;
    for (int16_t i = 0; i < INDOOR_PENALTY_SLOTS; i++) {
        Sprite *p = g_indoorSim.penalties[i].player;
        TeamGeneralInfo *teams[2] = { &_topTeamData, &_bottomTeamData };
        if (!p || !p->sentAway)
            continue;
        for (int16_t t = 0; t < 2; t++)
            for (int16_t k = 0; k < 11; k++)
                if (teams[t]->spritesTable && teams[t]->spritesTable[k] == p)
                    g_indoorSim.penalties[i].team = teams[t];
        p->x.s.i = p->destX = -20;      /* (off the court, out of view: SendPlayerAway's spot) */
        p->y.s.i = p->destY = 449;
        p->x.s.frac = p->y.s.frac = 0;
#ifdef SWOS_SDL_BUILD
        fprintf(stderr, "[indoor] sent off over half time: player %d, his place free at minute %d\n",
                p->playerOrdinal, g_indoorSim.penalties[i].backAt);
#endif
    }
}

/* A position's group: 0 the keeper, 1 a defender (the backs too), 2 a midfielder (the wings too),
 * 3 an attacker. */
static int16_t pos_group(int16_t pos)
{
    return (int16_t)(pos == 0 ? 0 : pos <= 3 ? 1 : pos <= 6 ? 2 : 3);
}

static int16_t team_bench_y(const TeamGeneralInfo *team);

/* A sent-off player's place may be filled (backAt, or a goal against): the bench's next player of
 * his position's group comes on for him -- "D, M or A, no matter if right back or central
 * defender" (the owner, 2026-12-30) --, else the next who can play at all; he walks on by his
 * team's bench. The sent-off player is on the bench from then, never to be brought on (his
 * PlayerInfo's position; his red stays on him for a ban). 0 when nobody can come on. */
static int16_t red_fill(IndoorPenalty *pen)
{
    extern uint16_t LongBench_Places(void);
    extern PlayerInfo *LongBench_Player(TeamGame *tg, uint16_t place);
    extern void ApplyTeamTactics(TeamGame *teamGame);
    extern void SetPlayerAnimationTable(AnimTable *animTable, Sprite *s);
    extern AnimTable _playerNormalStandingAnimTable;
    TeamGeneralInfo *team = pen->team;
    TeamGame *tg = team ? team->inGameTeamPtr : 0;
    Sprite *p = pen->player;
    int16_t place = -1, best = -1, group;
    if (!tg || !team->spritesTable)
        return 0;
    for (int16_t i = 0; i < INDOOR_PLAYERS; i++)
        if (team->spritesTable[i] == p)
            place = i;
    if (place < 0)
        return 0;
    group = pos_group((int16_t)(uint8_t)LongBench_Player(tg, (uint16_t)place)->position);
    for (int16_t pass = 0; pass < 2 && best < 0; pass++)
        for (int16_t j = INDOOR_PLAYERS; j < (int16_t)LongBench_Places() && best < 0; j++) {
            const PlayerInfo *c = LongBench_Player(tg, (uint16_t)j);
            if (c->skip || (int8_t)c->position < 0 || c->isInjured || (uint8_t)c->numYellowCards >= 2)
                continue;
            if (pass == 0 ? pos_group((int16_t)(uint8_t)c->position) == group
                          : (pos_group((int16_t)(uint8_t)c->position) == 0) == (group == 0))
                best = j;
        }
    if (best < 0)
        return 0;
    Bench_IndoorSwapPlaces(team, place, best);
    LongBench_Player(tg, (uint16_t)best)->position = (uint8_t)0xFF;   /* (the sent-off man: never on again) */
    ApplyTeamTactics(tg);
    p->sentAway = 0;
    p->cards = 0;
    p->injuryLevel = 0;
    p->playerState = PL_NORMAL;
    p->speed = 0;
    p->x.s.i = p->destX = INDOOR_LEFT;                 /* (on by his bench, at the left glass) */
    p->y.s.i = p->destY = team_bench_y(team);
    p->x.s.frac = p->y.s.frac = 0;
    SetPlayerAnimationTable(&_playerNormalStandingAnimTable, p);
    pen->player = 0;
#ifdef SWOS_SDL_BUILD
    fprintf(stderr, "[indoor] sent off: place %d filled by the bench's place %d (position group %d) at minute %d\n",
            (int)place, (int)best, (int)group, (int)clock_minute());
#endif
    return 1;
}

static void time_penalties_end(void)
{
    /* (a red is for good: after INDOOR_PENALTY_MINUTES or a goal against his place is filled --
     *  red_fill --, he never comes back himself; indoor.h) */
    extern uint16_t _inSubstitutesMenu;
    int16_t now = clock_minute();
    const int16_t between = _gameStatePl != ST_GAME_IN_PROGRESS &&
                            _gameState >= ST_STARTING_GAME && _gameState <= ST_GAME_ENDED;
    for (int16_t i = 0; i < INDOOR_PENALTY_SLOTS; i++) {
        IndoorPenalty *pen = &g_indoorSim.penalties[i];
        if (!pen->player)
            continue;
        if (!pen->freed && now >= pen->backAt) {
            pen->freed = 1;
#ifdef SWOS_SDL_BUILD
            fprintf(stderr, "[indoor] sent off: player %d's place may be filled from minute %d\n",
                    pen->player->playerOrdinal, now);
#endif
        }
        if (pen->freed && !_inSubstitutesMenu && !_substituteInProgress && !between)
            red_fill(pen);
    }
}

void Indoor_GoalScored(int16_t scoringTeamNumber)
{
    if (!_gIndoor)
        return;
    for (int16_t i = 0; i < INDOOR_PENALTY_SLOTS; i++) {
        IndoorPenalty *pen = &g_indoorSim.penalties[i];
        if (!pen->player || pen->freed || !pen->team || pen->team->teamNumber == scoringTeamNumber)
            continue;
        pen->freed = 1;             /* (a goal against: futsal's rule, the team made whole again) */
#ifdef SWOS_SDL_BUILD
        fprintf(stderr, "[indoor] sent off: a goal against, player %d's place may be filled\n",
                pen->player->playerOrdinal);
#endif
    }
}

int16_t Indoor_RedReplaceable(const Sprite *player)
{
    if (!_gIndoor)
        return 0;
    for (int16_t i = 0; i < INDOOR_PENALTY_SLOTS; i++)
        if (g_indoorSim.penalties[i].player == player && g_indoorSim.penalties[i].freed)
            return 1;
    return 0;
}

void Indoor_RedReplaced(const Sprite *player)
{
    for (int16_t i = 0; i < INDOOR_PENALTY_SLOTS; i++)
        if (g_indoorSim.penalties[i].player == player)
            g_indoorSim.penalties[i].player = 0;
}

void Indoor_DrawPenaltyCards(void)
{
    /* (nothing since 2026-12-29: the sent-off player leaves the court, and his red card is
     *  beside his name in the substitutes menu -- drawSubstitutesMenuEntry's) */
}

int16_t Indoor_BallAlongGoalLine(const Sprite *ball)
{
    int32_t dx = ball->deltaX.raw, dy = ball->deltaY.raw;
    if (dx < 0)
        dx = -dx;
    if (dy < 0)
        dy = -dy;
    return (int16_t)(dx != 0 && dy <= dx / 4);
}

void Indoor_TestBall(Sprite *ball)
{
#ifdef SWOS_SDL_BUILD
    extern uint16_t _gameStatePl, _currentGameTick;
    static int16_t s_parsed, s_on, s_left = -1;
    static int32_t s_played;
    static int32_t v[8];
    if (!s_parsed) {
        const char *e = getenv("SWOS_INDOOR_TEST_BALL");
        s_parsed = 1;
        s_on = e && sscanf(e, "%d,%d,%d,%d,%d,%d,%d,%d", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]) == 8;
    }
    if (!s_on || !_gIndoor || _gameStatePl != ST_GAME_IN_PROGRESS)
        return;
    if (s_left < 0 && ++s_played >= v[0]) {
        ball->x.raw = v[1] << 16;
        ball->y.raw = v[2] << 16;
        ball->z.raw = v[3] << 16;
        ball->destX = (int16_t)v[4];
        ball->destY = (int16_t)v[5];
        ball->speed = (int16_t)v[6];
        ball->deltaZ.raw = v[7];
        s_left = 80;
        fprintf(stderr, "[balltest] tick %u: ball at %d,%d,%d to %d,%d speed %d\n", (unsigned)_currentGameTick,
                (int)v[1], (int)v[2], (int)v[3], (int)v[4], (int)v[5], (int)v[6]);
    } else if (s_left > 0) {
        s_left--;
        fprintf(stderr, "[balltest] %d,%d,%d speed %d dest %d,%d\n", (int)ball->x.s.i, (int)ball->y.s.i,
                (int)ball->z.s.i, (int)ball->speed, (int)ball->destX, (int)ball->destY);
    }
#else
    (void)ball;
#endif
}

int16_t Indoor_TestRed(void)
{
#ifdef SWOS_SDL_BUILD
    static int16_t s_testRed = -1;
    if (s_testRed < 0) {
        const char *v = getenv("SWOS_INDOOR_TEST_RED");
        s_testRed = (v && v[0] == '1' && v[1] == '\0') ? 1 : 0;
    }
    return (int16_t)(_gIndoor && s_testRed);
#else
    return 0;
#endif
}

/* ---- The glass at the ends, drawn over each frame (phase 5.3) ------------------------ */

#ifdef SWOS_SDL_BUILD
#include "display.h"
extern void Platform_PaletteRGB(uint8_t rgb[768]);
extern volatile uintptr_t _frontbufferBasePtr;

static uint8_t  s_glassLut[256];     /* a colour -> that colour seen through the glass */
static uint8_t  s_glassRim;          /* the glass's top edge */

static int32_t nearest_colour(const uint8_t *rgb, int32_t r, int32_t g, int32_t b)
{
    int32_t best = 0, bestD = 0x7FFFFFFF;
    for (int32_t i = 0; i < 256; i++) {
        int32_t dr = rgb[i * 3] - r, dg = rgb[i * 3 + 1] - g, db = rgb[i * 3 + 2] - b;
        int32_t dd = dr * dr + dg * dg + db * db;
        if (dd < bestD) { bestD = dd; best = i; }
    }
    return best;
}

/* The table from the palette on screen, rebuilt when it changes (the pitch condition's
 * colours): GLASS_PCT % of the glass's grey over each colour. Never during a
 * fade (fade.c g_fadeLevel below FADE_MAX): a fade scales every colour alike, so the table
 * of the bright palette stays right, while one built from a dark palette sends every colour
 * to the wrong one -- after a goal's replay the bottom wall came out white for a frame.
 * (The PC keeps this clear glass; the Amiga has a checkerboard -- the owner, 5.4.) */
static void glass_table(void)
{
    extern int g_fadeLevel;
    uint8_t rgb[768];
    uint32_t h = 2166136261u;
    if (g_fadeLevel < 0x80 && s_glassPalHash != 0)
        return;
    Platform_PaletteRGB(rgb);
    if (g_fadeLevel < 0x80) {   /* the match's first fade-in, no table yet: one of the colours it fades to, */
        if (g_fadeLevel <= 0)   /* as far as they can be read -- the true one is made at full brightness */
            return;
        for (int32_t i = 0; i < 768; i++) {
            const int32_t v = rgb[i] * 0x80 / g_fadeLevel;
            rgb[i] = (uint8_t)(v > 255 ? 255 : v);
        }
    }
    for (int32_t i = 0; i < 768; i++)
        h = (h ^ rgb[i]) * 16777619u;
    h |= 1;
    if (h == s_glassPalHash)
        return;
    s_glassPalHash = g_fadeLevel < 0x80 ? 0 : h;
    for (int32_t i = 0; i < 256; i++)
        s_glassLut[i] = (uint8_t)nearest_colour(rgb, (rgb[i * 3] * (100 - glass_pct()) + 98 * glass_pct()) / 100,
                                                (rgb[i * 3 + 1] * (100 - glass_pct()) + 98 * glass_pct()) / 100,
                                                (rgb[i * 3 + 2] * (100 - glass_pct()) + 98 * glass_pct()) / 100);
    s_glassRim = (uint8_t)nearest_colour(rgb, 187, 187, 187);
    if (_gIndoor) {             /* the court and its areas each to their own (Indoor_CourtPalette) */
        s_glassLut[kCourtEntry[0]] = kCourtEntry[2];
        s_glassLut[kCourtEntry[1]] = kCourtEntry[3];
    }
}

static int16_t marker_opaque(int16_t x, int16_t y);

/* World rectangle x0..x1, y0..y1 through the glass, row `rimY` its light rim -- but for
 * the goal's hole, rows h0..h1 of x INDOOR_GLASS_HOLE_X0..X1, seen through clear, and the
 * marker's own pixels (it is drawn before the bottom wall and stays bright). */
static void glass_band(int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t h0, int16_t h1,
                       int16_t rimY)
{
    int16_t camX = Render_CameraX(), camY = Render_CameraY();
    uint8_t *fb = (uint8_t *)_frontbufferBasePtr;
    int16_t mx0 = 1, my0 = 1, mx1 = 0, my1 = 0;
    (void)Indoor_MarkerBox(&mx0, &my0, &mx1, &my1);
    for (int16_t y = y0; y <= y1; y++) {
        int16_t sy = (int16_t)(y - camY);
        int16_t inHole = (int16_t)(y >= h0 && y <= h1);
        uint8_t *row;
        if (sy < 0 || sy >= _screen_height)
            continue;
        row = fb + (size_t)sy * FRONTBUFFER_ROW_STRIDE_BYTES;
        for (int16_t x = x0; x <= x1; x++) {
            int16_t sx = (int16_t)(x - camX);
            if (sx < 0 || sx >= _screen_width)
                continue;
            if (inHole && x >= INDOOR_GLASS_HOLE_X0 && x <= INDOOR_GLASS_HOLE_X1)
                continue;
            if (x >= mx0 && x <= mx1 && y >= my0 && y <= my1 &&
                marker_opaque((int16_t)(x - mx0), (int16_t)(y - my0)))
                continue;
            row[sx] = y == rimY ? s_glassRim : s_glassLut[row[sx]];
        }
    }
}

#elif defined(AGA)
/* The Amiga: no colour table a frame could afford -- the glass is a CHECKERBOARD of grey
 * over what is behind it, the classic see-through: every other pixel, fixed to the world
 * (it does not crawl when the camera scrolls), laid by the blitter one bitplane at a time:
 * D = A ? B : C, A the checkerboard (BLTADAT, the edges by its first/last-word masks), B
 * the grey's bit in that plane (BLTBDAT), C/D the frame (minterm 0xCA). Into both copies
 * of a row in the 2x-tall frontbuffer: a bob is undrawn from the other copy, so the glass
 * is in what it restores, and laying the same grey on the same pixels again changes
 * nothing -- nothing builds up. The addressing is the crowd animation's
 * (animated_patterns.c drawPatternFromIndex). */
#include "display.h"
extern volatile uintptr_t _frontbufferBasePtr;
extern uint16_t _cameraXMod320, _cameraYMod320;
extern FixedPoint _cameraX, _cameraY;   /* Render_CameraX/Y read them on the Amiga */

#define GLASS_GREY 52                   /* 0x555 */

#define GLASS_BLT_W(reg, val)                                               \
    do {                                                                    \
        uint16_t _v = (uint16_t)(val);                                      \
        volatile uint16_t *_p = &(reg);                                     \
        __asm__ volatile ("move.w %0,(%1)" : : "d"(_v), "a"(_p) : "memory");\
    } while (0)
#define GLASS_BLT_L(reg, val)                                               \
    do {                                                                    \
        uint32_t _v = (uint32_t)(val);                                      \
        volatile uint32_t *_p = &(reg);                                     \
        __asm__ volatile ("move.l %0,(%1)" : : "d"(_v), "a"(_p) : "memory");\
    } while (0)

static void glass_table(void)
{
}

static void glass_wait_blit(void)
{
    _custom->dmacon = (uint16_t)DMACON_BLT_ON;
    (void)(_custom->dmaconr & (1u << 14));
    while (BLIT_BUSY())
        ;
    _custom->dmacon = (uint16_t)DMACON_BLT_OFF;
}

/* ONE blit for a box, all eight planes at once: the frontbuffer's planes are interleaved
 * (a row is eight 48-byte plane lines), so the box is `rows * 8` lines of PLANE_STRIDE. A
 * reads the checkerboard per line from s_glassMask (a row's eight lines share its parity's
 * pattern), B the grey's bit per line from s_glassColour (line p of a row: plane p), C/D the
 * frame: D = A ? B : C (minterm 0xCA). Only the copy of the rows the display shows: a bob is
 * undrawn from the other one, which holds the floor -- with its glass, from the map. Both
 * sources are in chip RAM (the blitter reads nothing else). Each line of them is
 * GLASS_MAX_WORDS wide; the blit takes `words` of it. */
#ifndef INDOOR_GLASS_SPRITES
#define INDOOR_GLASS_SPRITES 1              /* 0: the per-frame glass off (a test) */
#endif
#define GLASS_MAX_WORDS 4                   /* a box up to 49 px wide */
#define GLASS_MAX_ROWS  40
static uint16_t s_glassMask[(GLASS_MAX_ROWS + 1) * 8 * GLASS_MAX_WORDS] SWOS_CHIP_BSS;
static uint16_t s_glassColour[GLASS_MAX_ROWS * 8 * GLASS_MAX_WORDS] SWOS_CHIP_BSS;
static int16_t  s_glassSources;

static void glass_sources(void)
{
    if (s_glassSources)
        return;
    for (int16_t line = 0; line < (GLASS_MAX_ROWS + 1) * 8; line++)
        for (int16_t w = 0; w < GLASS_MAX_WORDS; w++) {
            int16_t row = (int16_t)(line >> 3), pl = (int16_t)(line & 7);
            s_glassMask[line * GLASS_MAX_WORDS + w] = (uint16_t)((row & 1) ? 0x5555 : 0xAAAA);
            if (row < GLASS_MAX_ROWS)
                s_glassColour[line * GLASS_MAX_WORDS + w] =
                    (uint16_t)(((GLASS_GREY >> pl) & 1) ? 0xFFFF : 0);
        }
    s_glassSources = 1;
}

/* World x0..x1 of rows y0..y1 (no hole), clipped to the screen: one blit. */
static void glass_rect(int16_t x0, int16_t y0, int16_t x1, int16_t y1)
{
    int16_t camX = Render_CameraX(), camY = Render_CameraY();
    int16_t sx0 = (int16_t)(x0 - camX), sx1 = (int16_t)(x1 - camX);
    int16_t sy0 = (int16_t)(y0 - camY), sy1 = (int16_t)(y1 - camY);
    int16_t bx0, bx1, w0, words, rows;
    uint16_t fwm, lwm;
    uint32_t dst, a, b;
    if (sx0 < 0) sx0 = 0;
    if (sx1 > SCREEN_WIDTH - 1) sx1 = SCREEN_WIDTH - 1;
    if (sy0 < 0) sy0 = 0;
    if (sy1 > SCREEN_HEIGHT - 1) sy1 = SCREEN_HEIGHT - 1;
    if (sx0 > sx1 || sy0 > sy1)
        return;
    rows = (int16_t)(sy1 - sy0 + 1);
    if (rows > GLASS_MAX_ROWS)
        rows = GLASS_MAX_ROWS;
    bx0 = (int16_t)(sx0 + (int16_t)_cameraXMod320);
    bx1 = (int16_t)(sx1 + (int16_t)_cameraXMod320);
    w0 = (int16_t)(bx0 >> 4);
    words = (int16_t)((bx1 >> 4) - w0 + 1);
    if (words > GLASS_MAX_WORDS)
        words = GLASS_MAX_WORDS;
    fwm = (uint16_t)(0xFFFFu >> (bx0 & 15));
    lwm = (uint16_t)(0xFFFFu << (15 - (bx1 & 15)));
    glass_sources();
    dst = (uint32_t)(_frontbufferBasePtr + (uint32_t)(sy0 + (int16_t)_cameraYMod320) * ROW_STRIDE_BYTES +
                     SCROLL_LEFT_MARGIN_BYTES + w0 * 2);
    /* the world row's parity picks where in the mask the first line starts */
    a = (uint32_t)(uintptr_t)&s_glassMask[(((sy0 + camY) & 1) * 8) * GLASS_MAX_WORDS];
    b = (uint32_t)(uintptr_t)&s_glassColour[0];
    glass_wait_blit();
    GLASS_BLT_W(_custom->bltcon0, 0x0FCA);      /* use A, B, C, D; D = A ? B : C */
    GLASS_BLT_W(_custom->bltcon1, 0);
    GLASS_BLT_W(_custom->bltafwm, fwm);
    GLASS_BLT_W(_custom->bltalwm, lwm);
    GLASS_BLT_W(_custom->bltamod, (GLASS_MAX_WORDS - words) * 2);
    GLASS_BLT_W(_custom->bltbmod, (GLASS_MAX_WORDS - words) * 2);
    GLASS_BLT_W(_custom->bltcmod, PLANE_STRIDE - words * 2);
    GLASS_BLT_W(_custom->bltdmod, PLANE_STRIDE - words * 2);
    GLASS_BLT_L(_custom->bltapt, a);
    GLASS_BLT_L(_custom->bltbpt, b);
    GLASS_BLT_L(_custom->bltcpt, dst);
    GLASS_BLT_L(_custom->bltdpt, dst);
    GLASS_BLT_W(_custom->bltsize, (uint16_t)(((rows * 8) << 6) | words));
}

/* World x0..x1 of rows y0..y1 through the glass, but for the goal's hole (rows h0..h1 of
 * x INDOOR_GLASS_HOLE_X0..X1): the box split around it, each part clipped. */
static void glass_box(int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t h0, int16_t h1)
{
    int16_t a = h0 > y0 ? h0 : y0, b = h1 < y1 ? h1 : y1;
    if (x0 > x1 || y0 > y1)
        return;
    if (a > b) {                        /* clear of the hole's rows */
        glass_rect(x0, y0, x1, y1);
        return;
    }
    if (y0 < a)
        glass_rect(x0, y0, x1, (int16_t)(a - 1));
    if (b < y1)
        glass_rect(x0, (int16_t)(b + 1), x1, y1);
    if (x0 < INDOOR_GLASS_HOLE_X0)
        glass_rect(x0, a, (int16_t)(x1 < INDOOR_GLASS_HOLE_X0 - 1 ? x1 : INDOOR_GLASS_HOLE_X0 - 1), b);
    if (x1 > INDOOR_GLASS_HOLE_X1)
        glass_rect((int16_t)(x0 > INDOOR_GLASS_HOLE_X1 + 1 ? x0 : INDOOR_GLASS_HOLE_X1 + 1), a, x1, b);
}

extern Sprite _ballSprite;
extern Sprite _refereeSprite;

/* A sprite's box -- left/right of its x, up/down of its foot -- through the bottom wall,
 * where it is inside it. */
static void glass_sprite(int16_t x, int16_t y, int16_t left, int16_t right, int16_t up, int16_t down)
{
    int16_t x0 = (int16_t)(x - left), x1 = (int16_t)(x + right);
    int16_t y0 = (int16_t)(y - up), y1 = (int16_t)(y + down);
    if (y0 < INDOOR_BOTTOM - INDOOR_GLASS_HEIGHT) y0 = INDOOR_BOTTOM - INDOOR_GLASS_HEIGHT;
    if (y1 > INDOOR_BOTTOM) y1 = INDOOR_BOTTOM;
    if (x0 < INDOOR_GLASS_X0) x0 = INDOOR_GLASS_X0;
    if (x1 > INDOOR_GLASS_X1) x1 = INDOOR_GLASS_X1;
    glass_box(x0, y0, x1, y1, (int16_t)(INDOOR_BOTTOM - INDOOR_GLASS_HOLE_H_BOTTOM), INDOOR_BOTTOM);
}

/* The Amiga's glass is in its map (LINO_A.MAP: the floor and court behind it a checkerboard,
 * make_indoor_hall.py --amiga) and in the greyed fans below (Indoor_GlassCrowdTiles): nothing
 * to lay a frame -- the whole wall by the blitter was more than a frame's chip bus. What a
 * map cannot hold are the bobs behind the bottom wall: those boxes, a few small blits. */
void Indoor_DrawGlassBehind(void)
{
}

void Indoor_DrawGlassFront(void)
{
    if (!_gIndoor || !INDOOR_GLASS_SPRITES)
        return;
    for (int16_t t = 0; t < 2; t++) {
        Sprite **tbl = t ? _team2SpritesTable : _team1SpritesTable;
        for (int16_t i = 0; i < INDOOR_PLAYERS; i++)
            glass_sprite(tbl[i]->x.s.i, tbl[i]->y.s.i, 10, 12, 26, 5);
    }
    glass_sprite(_refereeSprite.x.s.i, _refereeSprite.y.s.i, 10, 12, 26, 5);   /* as the PC greys him */
    glass_sprite(_ballSprite.x.s.i, (int16_t)(_ballSprite.y.s.i - _ballSprite.z.s.i), 5, 7, 8, 7);
}

void Indoor_GlassReplaySprite(uint16_t sprIdx, int16_t worldX, int16_t worldY)
{
    const SpriteGraphics *g;
    if (!_gIndoor || !INDOOR_GLASS_SPRITES)
        return;
    g = ((SpriteGraphics **)_spriteGraphicsPtr)[sprIdx];
    if (!g || worldY + g->nlines <= INDOOR_BOTTOM - INDOOR_GLASS_HEIGHT || worldY > INDOOR_BOTTOM)
        return;
    glass_sprite(worldX, worldY, 0, (int16_t)(g->pixWidth - 1), 0, (int16_t)(g->nlines - 1));
}

/* The fans behind the top wall, greyed: tiles 27-52 of LINO_A.MAP are 1-26 (the crowd, kit
 * coloured by now) under the checkerboard -- (x + y) even, as in the map: in a tile's row r
 * the pixels of the parity of r. 8-plane tiles, a row of eight plane words. Once, after
 * FixupAndColorPitchFile has coloured the crowd. */
void Indoor_GlassCrowdTiles(uint8_t *tiles)
{
    if (!_gIndoor)
        return;
    for (int16_t t = 1; t <= INDOOR_CROWD_TILES; t++) {
        const uint8_t *src = tiles + (uint32_t)t * 256;
        uint8_t *dst = tiles + (uint32_t)(t + INDOOR_CROWD_TILES) * 256;
        for (int16_t r = 0; r < 16; r++) {
            uint16_t mask = (uint16_t)((r & 1) ? 0x5555 : 0xAAAA);
            for (int16_t pl = 0; pl < 8; pl++) {
                uint16_t w = BE_READ_U16(src + r * 16 + pl * 2);
                w = (uint16_t)((w & (uint16_t)~mask) | (((GLASS_GREY >> pl) & 1) ? mask : 0));
                BE_WRITE_U16(dst + r * 16 + pl * 2, w);
            }
        }
    }
}
#endif

#ifdef SWOS_SDL_BUILD
#include <math.h>               /* sinf, cosf, expf, sqrtf, lrintf, powf: the moving net (PC) */
/* The top wall, before the sprites: it stands behind the players (they are in front of
 * it, on the court), so it greys only what is behind it -- the floor and the three
 * nearest rows of fans, from them down to the goal line; its rim along its top. */
void Indoor_DrawGlassBehind(void)
{
    if (!_gIndoor)
        return;
    glass_table();
    glass_band(INDOOR_GLASS_X0, INDOOR_GLASS_TOP_Y0, INDOOR_GLASS_X1, INDOOR_TOP - 1,
               (int16_t)(INDOOR_TOP - INDOOR_GLASS_HOLE_H_TOP), INDOOR_TOP - 1, INDOOR_GLASS_TOP_Y0);
}

/* The bottom wall, after the sprites: the players on the court's last rows are behind it.
 * As high as the top one, up from the goal line; its rim along its foot, the goal line. */
void Indoor_GlassReplaySprite(uint16_t sprIdx, int16_t worldX, int16_t worldY)
{
    (void)sprIdx; (void)worldX; (void)worldY;
}

/* The net bulges where the ball hits it (the owner, 2026-12-29; PC only). Once the ball is in a
 * goal, the net is stretched out of the court around where it went in: held at the goal line and
 * at the posts, so it gives more the further back (the back netting most), round across (a raised
 * cosine NET_BULGE_REACH px each side), up to NET_BULGE px for a hard shot (the ball's speed as it
 * went in; a roll in barely moves it); in time pushed out over the first ticks, then it springs
 * back and settles in a few damped swings (NET_BULGE_TICKS). The crossbar stays where it is: its
 * rows (the red of its stripes, found in the picture) are left out, the net moves behind it (the
 * owner, 2026-12-31: "the waterdrop ... without touching the bar", after a pixel mesh, a spike and a
 * bubble were tried). Drawn after the players, on the finished picture: the match never sees it.
 * Live, its time is the match's tick from the moment the ball went in (a re-simulated frame draws
 * what the first did); in a replay, the replay's frames, the ball found among the recorded sprites
 * (Indoor_ReplaySprite). */
#define NET_BULGE        9      /* (6 until the owner's "50% stronger", 2026-12-31) */
#define NET_BULGE_TICKS  80
#define NET_BULGE_REACH  20     /* px each side of the ball */
#define NET_BULGE_PUSH   5      /* ticks the ball takes to stretch it */
#define NET_MESH_COLOUR  1
static int16_t  s_netGoal = -1, s_netX, s_netIn;      /* (the goal: 0 top, 1 bottom) */
static uint16_t s_netTick;
static float    s_netStrength;                        /* 0..1: the shot's speed */
static float    s_netSide;                            /* 0..1: how near a post the ball came in the net */
static int16_t  s_netSideDir;                         /* that post: -1 the left, 1 the right */
static int16_t  s_rBallX = -1000, s_rBallY, s_rPrevX, s_rPrevY;   /* a replay's ball (Indoor_ReplaySprite) */
static uint16_t s_rTick;

static int16_t s_rBallL, s_rBallT, s_rShadowT, s_rHaveBall, s_rHaveShadow;
static uint16_t s_rBallImg;

/* A replay's sprite as drawn (top left, world): the ball's and its shadow's -- the frame's ball
 * is worked out of both in net_bulge (replay_ball): drawn, the ball stands its height above the
 * floor, the shadow a quarter of it below (ball_physics.c's shadow). */
void Indoor_ReplaySprite(uint16_t image, int16_t left, int16_t top)
{
    if (image >= 1065 && image <= 1068) {       /* (_ballMovingFrameIndices) */
        s_rBallL = left;
        s_rBallT = top;
        s_rBallImg = image;
        s_rHaveBall = 1;
    } else if (image == 1069) {                 /* (SPR_BALL_SHADOW) */
        s_rShadowT = top;
        s_rHaveShadow = 1;
    }
}

/* The replay's ball on the floor this frame, from what was drawn (the until-then ball's top
 * left + 2 never reached the bottom goal's line: its height). */
static void replay_ball(void)
{
    const SpriteGraphics *gb, *gs;
    if (!s_rHaveBall)
        return;
    gb = ((SpriteGraphics **)_spriteGraphicsPtr)[s_rBallImg];
    gs = ((SpriteGraphics **)_spriteGraphicsPtr)[1069];
    if (gb) {
        const int16_t by = (int16_t)(s_rBallT + gb->centerY);              /* ball.y - z */
        s_rBallX = (int16_t)(s_rBallL + gb->centerX);
        s_rBallY = by;
        if (s_rHaveShadow && gs) {
            const int16_t sy = (int16_t)(s_rShadowT + gs->centerY - 1);    /* ball.y + z / 4 */
            const int16_t z = (int16_t)((sy - by) * 4 / 5);
            if (z > 0)
                s_rBallY = (int16_t)(by + z);
        }
    }
    s_rHaveBall = s_rHaveShadow = 0;
}

/* The net's give at `age` ticks: 0..1 out of the court, below 0 springing back past rest. */
static float net_swing(int16_t age)
{
    if (age < NET_BULGE_PUSH)
        return sinf(1.5707963f * (float)age / NET_BULGE_PUSH);
    {
        const float t = (float)(age - NET_BULGE_PUSH);
        return expf(-t / 18.0f) * cosf(6.2831853f * t / 24.0f);
    }
}

/* Whether the palette entry is the crossbar's red (its stripes). */
static int16_t bar_red(uint8_t c)
{
    static uint8_t known[256];                  /* (1 not, 2 red; 0 not asked yet this palette) */
    static uint16_t asked;
    uint8_t r, g, b;
    if (++asked == 0)
        memset(known, 0, sizeof known);         /* (now and then: a fade changes the palette) */
    if (!known[c]) {
        ModApi_PaletteColour(c, &r, &g, &b);
        known[c] = (uint8_t)(r >= 150 && g < 100 && b < 100 ? 2 : 1);
    }
    return (int16_t)(known[c] == 2);
}

static int16_t bar_red(uint8_t c);
static int16_t net_colour(uint8_t c);

/* A goal's net as it is drawn: where the goal's picture sits against its goal line depends on the
 * camera (the bottom goal's bar and mesh can be on the court's side of the line, the owner's
 * screenshots 2026-12-31), so it is found in the picture -- `bar` the crossbar's row (the most of
 * its red within the goal), `back` the outermost row from it, out of the court, still the net's
 * (two in five of the row the net's colours). 0 when it is not on the screen. */
static int16_t net_rows(int16_t goal, int16_t camX, int16_t camY, int16_t *bar, int16_t *back)
{
    const uint8_t *fb = (const uint8_t *)_frontbufferBasePtr;
    const int16_t out = (int16_t)(goal ? 1 : -1);
    const int16_t sx0 = (int16_t)(302 - camX), sx1 = (int16_t)(366 - camX), w = (int16_t)(sx1 - sx0 + 1);
    const int16_t line = (int16_t)((goal ? INDOOR_BOTTOM : INDOOR_TOP) - camY);
    int16_t best = 0, gap = 0;
    *bar = *back = -1;
    if (sx0 < 0 || sx1 >= _screen_width)
        return 0;
    /* the bar: its stripes, red and not red in 6 px bands (goal_stripes), nearly the whole width
     * -- not the most red: the crowd in red below the bottom goal has more of it */
    for (int16_t k = -80; k <= 80; k++) {
        const int16_t sy = (int16_t)(line + k);
        const uint8_t *row;
        int16_t red = 0;
        if (sy < 0 || sy >= _screen_height)
            continue;
        row = fb + (size_t)sy * FRONTBUFFER_ROW_STRIDE_BYTES;
        for (int16_t sx = sx0; sx <= sx1; sx++)
            red = (int16_t)(red + bar_red(row[sx]));
        if (red < 12)
            continue;
        for (int16_t phase = 0; phase < 12; phase++) {
            int16_t match = 0;
            for (int16_t sx = sx0; sx <= sx1; sx++)
                match = (int16_t)(match + (bar_red(row[sx]) == ((((sx - sx0 + phase) / 6) & 1) == 0)));
            if (match > best) {
                best = match;
                *bar = sy;
            }
        }
    }
    if (best * 10 < w * 9)
        return 0;
    for (int16_t j = 1; j <= 60; j++) {
        const int16_t sy = (int16_t)(*bar + out * j);
        int16_t n = 0, red = 0;
        if (sy < 0 || sy >= _screen_height)
            break;
        for (int16_t sx = sx0; sx <= sx1; sx++) {
            const uint8_t c = fb[(size_t)sy * FRONTBUFFER_ROW_STRIDE_BYTES + sx];
            n = (int16_t)(n + net_colour(c));
            red = (int16_t)(red + bar_red(c));
        }
        if (red >= 6 || j <= 2) {               /* (the bar's rows and rim) */
            *back = sy;
            continue;
        }
        if (n * 5 >= w * 2) {
            *back = sy;
            gap = 0;
        } else if (++gap >= 2)
            break;
    }
    return (int16_t)(*back >= 0 && *back != *bar);
}

/* Whether the palette entry is the net's: its strings' colour 1 or a neutral grey (the floor
 * behind it is beige and brown, never grey). */
static int16_t net_colour(uint8_t c)
{
    static uint8_t known[256];                  /* (1 not, 2 the net's; 0 not asked yet) */
    static uint16_t asked;
    uint8_t r, g, b;
    if (++asked == 0)
        memset(known, 0, sizeof known);
    if (!known[c]) {
        ModApi_PaletteColour(c, &r, &g, &b);
        known[c] = (uint8_t)(c == NET_MESH_COLOUR || (c && r == g && g == b && r >= 20) ? 2 : 1);
    }
    return (int16_t)(known[c] == 2);
}

static void net_bulge(void)
{
    extern uint16_t _currentGameTick;
    extern Sprite _ballSprite;
    enum { kMaxRows = 96, kOrigW = 67 };
    uint8_t own[96];
    static uint8_t orig[96 * 67];
    const int16_t replay = (int16_t)ModApi_InReplay();
    const uint16_t tick = replay ? ++s_rTick : _currentGameTick;
    int16_t bx, by, inNet, deep;
    static int16_t beyond;                      /* ticks the ball has been in a goal */
    if (replay)
        replay_ball();
    bx = replay ? s_rBallX : _ballSprite.x.s.i;
    by = replay ? s_rBallY : _ballSprite.y.s.i;
    inNet = (int16_t)(bx - 1 >= 302 && bx - 1 <= 366 && (by < INDOOR_TOP || by > INDOOR_BOTTOM));
    beyond = (int16_t)(inNet ? beyond + 1 : 0);
    /* the top goal's back netting stands further behind its line in the picture: the net goes
     * when the ball is there, 12 px in -- or 6 ticks in the goal, a ball that stops short (the
     * owner, 2026-12-31: "the effect comes too early" there) */
    deep = (int16_t)(inNet && (by > INDOOR_BOTTOM || by < INDOOR_TOP - 12 || beyond >= 6));
    int16_t age, camX, camY, line, back, out, y0, y1, n;
    float amp;
    uint8_t *fb = (uint8_t *)_frontbufferBasePtr;
    uint8_t bar[kMaxRows], col[kMaxRows];
    int16_t keep[kMaxRows];
    if (deep && !s_netIn && (s_netGoal < 0 || (uint16_t)(tick - s_netTick) >= NET_BULGE_TICKS)) {
        float v;
        if (replay) {       /* (no speed recorded: the ball's step since the last frame, ~4.5 px a hard shot's) */
            const int32_t ddx = bx - s_rPrevX, ddy = by - s_rPrevY;
            v = sqrtf((float)(ddx * ddx + ddy * ddy)) * 530.0f;
        } else {
            v = (float)(_ballSprite.speed < 0 ? -_ballSprite.speed : _ballSprite.speed);
        }
        v /= 1800.0f;
        s_netGoal = (int16_t)(by > 449);
        s_netX = bx;
        s_netTick = tick;
        s_netSide = 0.0f;
        s_netStrength = v < 0.25f ? 0.25f : v > 1.0f ? 1.0f : v;
    }
    s_netIn = deep;
    s_rPrevX = bx;
    s_rPrevY = by;
    if (s_netGoal < 0)
        return;
    age = (int16_t)(uint16_t)(tick - s_netTick);
    if (age < 0 || age >= NET_BULGE_TICKS) {
        s_netGoal = -1;
        return;
    }
    amp = (float)NET_BULGE * s_netStrength * net_swing(age);
    if (!s_netGoal)
        amp *= 3.0f;        /* (the top goal's net is a thin roof in the picture: three times as
                             *  strong to be seen as much, the owner 2026-12-31) */
    if (inNet) {    /* (the ball near a post while in the net -- before the back netting or after it:
                     *  the side net there goes too, the owner 2026-12-31) */
        const float cl = 1.0f - (float)(bx - 302) / 26.0f, cr = 1.0f - (float)(366 - bx) / 26.0f;
        const float c = cl > cr ? cl : cr;
        if (c > s_netSide) {
            s_netSide = c > 1.0f ? 1.0f : c;
            s_netSideDir = (int16_t)(cl > cr ? -1 : 1);
        }
    }
    out = (int16_t)(s_netGoal ? 1 : -1);               /* (out of the court: down, or up at the top) */
    camX = Render_CameraX();
    camY = Render_CameraY();
    if (!net_rows(s_netGoal, camX, camY, &line, &back))
        return;                                         /* (no net in the picture) */
    /* (from here `line` is the crossbar's row: the net is held there, and gives the most at its back) */
    /* the rows from the goal line to NET_BULGE past the back, on screen */
    y0 = (int16_t)(s_netGoal ? line + 1 : back - 3 * NET_BULGE - 1);   /* (room for the top's 3x) */
    y1 = (int16_t)(s_netGoal ? back + NET_BULGE + 1 : line - 1);
    if (y0 < 0)
        y0 = 0;
    if (y1 >= _screen_height)
        y1 = (int16_t)(_screen_height - 1);
    n = (int16_t)(y1 - y0 + 1);
    if (n < 2 || n > kMaxRows)
        return;
    {   /* the crossbar's rows: those with its red, and the one each side of them (its rim) */
        const int16_t sx0 = (int16_t)(302 - camX), sx1 = (int16_t)(366 - camX);
        for (int16_t i = 0; i < n; i++) {
            const uint8_t *row = fb + (size_t)(y0 + i) * FRONTBUFFER_ROW_STRIDE_BYTES;
            int16_t red = 0;
            for (int16_t sx = sx0; sx <= sx1; sx++)
                red = (int16_t)(red + bar_red(row[sx]));
            bar[i] = (uint8_t)(red >= 6);
        }
        for (int16_t i = 0; i < n; i++)
            col[i] = bar[i];
        for (int16_t i = 0; i < n; i++)
            if (col[i]) {
                if (i > 0) bar[i - 1] = 1;
                if (i + 1 < n) bar[i + 1] = 1;
            }
    }
    {   /* the rows that move: all but the bar's, in order */
        int16_t m = 0;
        for (int16_t i = 0; i < n; i++)
            if (!bar[i])
                keep[m++] = i;
        n = m;
    }
    for (int16_t i = 0; i < n && i < kMaxRows; i++)    /* (the rows as they are: x 301..367) */
        for (int16_t c = 0; c < kOrigW; c++) {
            const int16_t sx = (int16_t)(301 + c - camX);
            orig[(size_t)i * kOrigW + c] = sx >= 0 && sx < _screen_width
                ? fb[(size_t)(y0 + keep[i]) * FRONTBUFFER_ROW_STRIDE_BYTES + sx] : 0;
        }
    {   /* the net's own rows: between the bar and its back -- beyond them the floor, or the greyed
         * fans above the top goal, which are never moved (the owner, 2026-12-31) */
        const int16_t lo = line < back ? line : back, hi = line < back ? back : line;
        for (int16_t i = 0; i < n; i++)
            own[i] = (uint8_t)(y0 + keep[i] >= lo && y0 + keep[i] <= hi);
    }
    for (int16_t x = 302; x <= 366; x++) {
        const int16_t dx = (int16_t)(x > s_netX ? x - s_netX : s_netX - x);
        const int16_t sx = (int16_t)(x - camX);
        const float depthAll = (float)(back > line ? back - line : line - back);
        float across;
        if (dx >= NET_BULGE_REACH || sx < 0 || sx >= _screen_width || depthAll < 1.0f)
            continue;
        /* round across, and nothing at the posts (the net is tied to them) */
        across = 0.5f + 0.5f * cosf(3.1415927f * (float)dx / NET_BULGE_REACH);
        {   /* tied to the posts, but not so hard a ball near one leaves it still */
            const float tie = 2.0f * sinf(3.1415927f * (float)(x - 301) / 66.0f);
            across *= tie > 1.0f ? 1.0f : tie;
        }
        if (across * (amp < 0 ? -amp : amp) < 0.5f)
            continue;
        for (int16_t i = 0; i < n; i++)
            col[i] = fb[(size_t)(y0 + keep[i]) * FRONTBUFFER_ROW_STRIDE_BYTES + sx];
        /* the net's pixels off first: the floor where they were -- the pixel beside it in the
         * picture as it was (left / right, read before this column was touched), else it stays
         * (net beside net: the mesh moves over itself). Only the net moves, never the floor (the
         * owner, 2026-12-31: the ground below the bottom net shook with it) */
        for (int16_t i = 0; i < n; i++) {
            const int16_t sy = (int16_t)(y0 + keep[i]);
            const uint8_t *row = orig + (size_t)keep[i] * kOrigW;
            const int16_t c = (int16_t)(x - 302 + 1);        /* (this column in orig[]) */
            float f = (float)(sy > line ? sy - line : line - sy) / depthAll;
            if (!own[i] || !net_colour(col[i]) || !lrintf(amp * across * (f > 1.0f ? 1.0f : f)))
                continue;
            if (!net_colour(row[c + 1]))
                fb[(size_t)sy * FRONTBUFFER_ROW_STRIDE_BYTES + sx] = row[c + 1];
            else if (!net_colour(row[c - 1]))
                fb[(size_t)sy * FRONTBUFFER_ROW_STRIDE_BYTES + sx] = row[c - 1];
        }
        for (int16_t i = 0; i < n; i++) {
            /* this row's give: none at the goal line, all of it from the back netting out; the
             * rows taken from are the moving ones only, so the bar is never pulled along */
            const int16_t sy = (int16_t)(y0 + keep[i]);
            float f = (float)(sy > line ? sy - line : line - sy) / depthAll;
            int16_t d, from;
            if (f > 1.0f)
                f = 1.0f;
            d = (int16_t)lrintf(amp * across * f);
            if (!d)
                continue;
            from = (int16_t)(s_netGoal ? i - d : i + d);
            if (from < 0 || from >= n || !own[from] || !net_colour(col[from]))
                continue;                   /* (only the net's pixels are moved, from its own rows) */
            fb[(size_t)sy * FRONTBUFFER_ROW_STRIDE_BYTES + sx] = col[from];
        }
    }
    {   /* into a corner: the side net beside that post pops out too, the nearer the post the more
         * (the owner, 2026-12-31) -- a few px of mesh outside the post, the most at the back */
        const float c = s_netSide;
        const int16_t side = s_netSideDir;                           /* (left post, or the right) */
        const int16_t px = (int16_t)((side < 0 ? 299 : 373) - camX);  /* (just outside the post as drawn: 300-301, 371-372) */
        const uint8_t grey = (uint8_t)NET_MESH_COLOUR;               /* (the strings' light colour: seen) */
        const float depthAll = (float)(back > line ? back - line : line - back);
        if (c > 0.0f && amp > 0.0f && depthAll >= 1.0f)
            for (int16_t sy = (int16_t)(back < line ? back : line); sy <= (back < line ? line : back); sy++) {
                const float f = (float)(sy > line ? sy - line : line - sy) / depthAll;
                const int16_t w = (int16_t)lrintf(amp * c * 1.0f * f);
                if (sy < 0 || sy >= _screen_height)
                    continue;
                for (int16_t k = 0; k < w; k++) {
                    const int16_t sx = (int16_t)(px + side * k);
                    if (sx < 0 || sx >= _screen_width || (k + 1 < w && ((sx + sy) & 1)))
                        continue;           /* (its edge whole, the mesh's checker inside) */
                    fb[(size_t)sy * FRONTBUFFER_ROW_STRIDE_BYTES + sx] = grey;
                }
            }
    }
}

void Indoor_DrawGlassFront(void)
{
    if (!_gIndoor)
        return;
    net_bulge();
    glass_table();
    glass_band(INDOOR_GLASS_X0, (int16_t)(INDOOR_BOTTOM - INDOOR_GLASS_HEIGHT), INDOOR_GLASS_X1, INDOOR_BOTTOM,
               (int16_t)(INDOOR_BOTTOM - INDOOR_GLASS_HOLE_H_BOTTOM), INDOOR_BOTTOM, INDOOR_BOTTOM);
}
#elif !defined(AGA)
void Indoor_DrawGlassBehind(void)
{
}

void Indoor_GlassReplaySprite(uint16_t sprIdx, int16_t worldX, int16_t worldY)
{
    (void)sprIdx; (void)worldX; (void)worldY;
}

void Indoor_DrawGlassFront(void)
{
}
#endif


/* ---- The marker on the glass and the woodwork (phase 5.5) ----------------------------- *
 * The owner's SWIS marks where the ball hits the glass and blinks a post or the bar red;
 * here as there (its WallImpact, at a third of its size: its ball is 16 px, ours 5): every
 * touch draws a red ring that grows from 2 to 10 px and fades, over a white cross with a
 * red centre that stays for two thirds of the second and then fades -- at an end where the
 * ball is SEEN, its height above the floor too (the ends' glass stands 80 px high in the
 * picture), at a side on the white side line -- and a hard hit (INDOOR_MARK_SPEED) thuds
 * with the ball's bounce sample; a post or the bar blinks red three times. (Until 2026-11-04 the struck piece of glass lit up as a checkerboard: "looks odd".) One marker, the latest hit: a world sprite of its own pictures (sprite table
 * slots INDOOR_MARK_SPRITE_FIRST..), shown by the corner flag's sprite, which a hall has
 * no use for (indoors it is the marker or hidden). So it is drawn, undrawn on the Amiga
 * and recorded in a replay like any sprite; it is not match state but the corner flag's
 * place and picture are (sim_state.c), indoors only. */
#include "sfx_crowd.h"

extern Sprite _cornerFlagSprite;
#ifdef SWOS_SDL_BUILD
extern Sprite _cornerFlagSprite2;
#endif
extern void PlaySfxSample16(void);

enum { MARK_GLASS = 0, MARK_SPRITES = 6 };
#define MARK_GLASS_STEPS    6           /* the ring's six sizes, a picture each */
#define MARK_GLASS_FRAMES   48          /* six steps of 8: about a second, as SWIS's */
#define MARK_RING_MAX       10          /* the ring's last radius */
#define MARK_MAX_Z          (INDOOR_GLASS_HEIGHT - MARK_RING_MAX)   /* on the ends' glass */

static const struct { uint8_t w, h, cx, cy; } kMarkSize[MARK_SPRITES] = {
    { 21, 21, 10, 10 }, { 21, 21, 10, 10 }, { 21, 21, 10, 10 },  /* the ring and the cross */
    { 21, 21, 10, 10 }, { 21, 21, 10, 10 }, { 21, 21, 10, 10 },
};
static const uint8_t kRingRadius[MARK_GLASS_STEPS] = { 2, 3, 5, 6, 8, 10 };
#define MARK_MAX_LINES  21
#define MARK_MAX_WQ     2

static SpriteGraphics s_markHdr[MARK_SPRITES];
#ifdef SWOS_SDL_BUILD
static uint8_t s_markPix[MARK_SPRITES][MARK_MAX_LINES * MARK_MAX_WQ * 16];
#else
/* 4 colour planes and a mask of as many rows again (a linked sprite's), in chip RAM. */
SWOS_CHIP_BSS static uint16_t s_markPix[MARK_SPRITES][MARK_MAX_LINES * MARK_MAX_WQ * 4 * 2];
#endif
static int16_t s_markBuilt;

/* A marker picture's colour at (x, y): 0 clear, 2 white, 1 grey, 10 red. SWIS fades with
 * alpha; here a fading line keeps every other pixel, then every third. */
static uint8_t mark_colour(int16_t k, int16_t x, int16_t y)
{
    int16_t dx, dy, d2, r, n;
    dx = (int16_t)(x - kMarkSize[k].cx);
    dy = (int16_t)(y - kMarkSize[k].cy);
    n = (int16_t)(dx < 0 ? -dx : dx) + (int16_t)(dy < 0 ? -dy : dy);   /* (for the fading) */
    if (dx == 0 && dy == 0)
        return 10;                                      /* the red centre */
    if ((dx == 0 || dy == 0) && n <= 3) {               /* the cross, 3 px each way */
        if (k <= MARK_GLASS + 3)
            return 2;                                   /* white, two thirds of the time */
        if (k == MARK_GLASS + 4)
            return 1;                                   /* then grey */
        return (n & 1) ? 1 : 0;                         /* and half of it */
    }
    r = kRingRadius[k - MARK_GLASS];
    d2 = (int16_t)(dx * dx + dy * dy);
    if (d2 < r * r - r || d2 > r * r + r)               /* the ring, one pixel wide */
        return 0;
    if (k <= MARK_GLASS + 1)
        return 10;                                      /* red */
    if (k <= MARK_GLASS + 3)
        return ((x + y) & 1) ? 0 : 10;                  /* fading */
    return ((x + y) % 3) ? 0 : 10;                      /* nearly gone */
}

/* The marker's pictures into their slots: once, and again if the table lost them. */
void Indoor_BuildMarkSprites(void)
{
    SpriteGraphics **table = (SpriteGraphics **)_spriteGraphicsPtr;
    if (!table)
        return;
    if (s_markBuilt && table[INDOOR_MARK_SPRITE_FIRST] == &s_markHdr[0])
        return;
    for (int16_t k = 0; k < MARK_SPRITES; k++) {
        SpriteGraphics *h = &s_markHdr[k];
        const int16_t w = kMarkSize[k].w, ht = kMarkSize[k].h, wq = (int16_t)((w + 15) / 16);
#ifdef SWOS_SDL_BUILD
        uint8_t *px = s_markPix[k];
        for (int16_t y = 0; y < ht; y++)
            for (int16_t x = 0; x < wq * 16; x++)
                px[y * wq * 16 + x] = x < w ? mark_colour(k, x, y) : 0;
        h->sprData = px;
        h->maskPtr = 0;
        h->type = 0;
#else
        /* As the game's own: per line its 4 planes' words, then the mask, a linked
         * sprite's (the corner flag's type), its row for each plane. */
        const SpriteGraphics *like = table[1070];          /* SPR_CORNER_FLAG_FRAME_0 */
        const uint16_t sp = 4, reps = (like && like->type) ? sp : 1;
        uint16_t *data = s_markPix[k], *mask = data + (uint32_t)ht * sp * wq;
        for (int16_t y = 0; y < ht; y++) {
            for (int16_t q = 0; q < wq; q++) {
                uint16_t pl[4] = { 0, 0, 0, 0 }, m = 0;
                for (int16_t b = 0; b < 16; b++) {
                    const int16_t x = (int16_t)(q * 16 + b);
                    const uint8_t c = x < w ? mark_colour(k, x, y) : 0;
                    if (!c)
                        continue;
                    m |= (uint16_t)(0x8000u >> b);
                    for (int16_t p = 0; p < 4; p++)
                        if (c & (1 << p))
                            pl[p] |= (uint16_t)(0x8000u >> b);
                }
                for (int16_t p = 0; p < 4; p++)
                    data[(uint32_t)y * sp * wq + p * wq + q] = pl[p];
                for (uint16_t r = 0; r < reps; r++)
                    mask[(uint32_t)y * reps * wq + r * wq + q] = m;
            }
        }
        if (like)
            *h = *like;
        h->sprData = (uint8_t *)data;
        h->maskPtr = (uint8_t *)mask;
#endif
        h->pixWidth = w;
        h->nlines = ht;
        h->wquads = wq;
        h->centerX = kMarkSize[k].cx;
        h->centerY = kMarkSize[k].cy;
        h->bltsize = (uint16_t)((ht << 6) + wq + wq);
        h->ordinal = (int16_t)(INDOOR_MARK_SPRITE_FIRST + k);
        table[INDOOR_MARK_SPRITE_FIRST + k] = h;
    }
    s_markBuilt = 1;
}

static void mark(int16_t kind, int16_t x, int16_t y, int16_t z, int16_t frames)
{
    Indoor_BuildMarkSprites();
    g_indoorSim.markKind = kind;
    g_indoorSim.markX = x;
    g_indoorSim.markY = y;
    g_indoorSim.markZ = z;
    g_indoorSim.markTimer = frames;
}

/* The ball off the glass (Indoor_BallAtWall), every touch: at a side (x past the court) or
 * an end. At an end the mark is where the ball is seen: on the line, as high as the ball
 * (a sprite's z lifts it, as the ball's lifts the ball) up the glass that stands there, no
 * higher than its top. At a side, whose glass lies in the floor, it is on the floor, on the
 * white side line where the glass begins (the owner). Only a hard hit (INDOOR_MARK_SPEED)
 * thuds. */
static void mark_glass(Sprite *ball, int16_t side)
{
    int16_t z = ball->z.s.i;
    if (z < 0) z = 0;
    if (z > MARK_MAX_Z) z = MARK_MAX_Z;
    if (side) {
        int16_t y = ball->y.s.i;
        if (y < INDOOR_TOP) y = INDOOR_TOP;
        if (y > INDOOR_BOTTOM) y = INDOOR_BOTTOM;
        mark(MARK_GLASS, ball->x.s.i < 336 ? (int16_t)INDOOR_LEFT : (int16_t)INDOOR_RIGHT, y, 0,
             MARK_GLASS_FRAMES);
    } else {
        int16_t x = ball->x.s.i;
        if (x < INDOOR_GLASS_X0 + MARK_RING_MAX) x = INDOOR_GLASS_X0 + MARK_RING_MAX;
        if (x > INDOOR_GLASS_X1 - MARK_RING_MAX) x = INDOOR_GLASS_X1 - MARK_RING_MAX;
        mark(MARK_GLASS, x, ball->y.s.i <= 449 ? INDOOR_TOP : INDOOR_BOTTOM, z, MARK_GLASS_FRAMES);
    }
    if (ball->speed >= INDOOR_MARK_SPEED)
        PlaySfxSample16();              /* the thud: the ball's bounce */
}

/* At kick-off and the final whistle: no marker, and the corner flag back on the floor (its
 * z is 0 outdoors, which never sets it). */
void Indoor_ClearMarker(void)
{
    g_indoorSim.markTimer = 0;
    g_indoorSim.markKind = -1;
    _cornerFlagSprite.z.raw = 0;
}

/* Each frame, for the corner flag (UpdateCornerFlagSprite): the marker, or nothing. */
void Indoor_UpdateMarker(void)
{
    Sprite *spr = &_cornerFlagSprite;
    int16_t image = -1;
#ifdef SWOS_SDL_BUILD
    _cornerFlagSprite2.imageIndex = -1;
#endif
    if (g_indoorSim.markTimer > 0) {
        const int16_t t = --g_indoorSim.markTimer;
        image = (int16_t)(INDOOR_MARK_SPRITE_FIRST + g_indoorSim.markKind + (MARK_GLASS_FRAMES - 1 - t) / 8);
        spr->x.s.i = g_indoorSim.markX;
        spr->y.s.i = g_indoorSim.markY;
        spr->z.raw = (int32_t)g_indoorSim.markZ << 16;
    }
    spr->imageIndex = image;
}

#ifdef SWOS_SDL_BUILD
/* Whether the marker's picture shown has a colour at (x, y) of its box (Indoor_MarkerBox). */
static int16_t marker_opaque(int16_t x, int16_t y)
{
    const int16_t k = (int16_t)(_cornerFlagSprite.imageIndex - INDOOR_MARK_SPRITE_FIRST);
    if (k < 0 || k >= MARK_SPRITES)
        return 0;
    return s_markPix[k][y * ((kMarkSize[k].w + 15) / 16) * 16 + x] != 0;    /* (chunky, as built) */
}
#endif

/* The marker's box in the world while it shows (the PC's bottom wall leaves its pixels bright). */
int16_t Indoor_MarkerBox(int16_t *x0, int16_t *y0, int16_t *x1, int16_t *y1)
{
    const Sprite *spr = &_cornerFlagSprite;
    int16_t k;
    if (!_gIndoor || g_indoorSim.markTimer <= 0 || spr->imageIndex < INDOOR_MARK_SPRITE_FIRST)
        return 0;
    k = (int16_t)(spr->imageIndex - INDOOR_MARK_SPRITE_FIRST);
    *x0 = (int16_t)(spr->x.s.i - kMarkSize[k].cx);
    *y0 = (int16_t)(spr->y.s.i - spr->z.s.i - kMarkSize[k].cy);
    *x1 = (int16_t)(*x0 + kMarkSize[k].w - 1);
    *y1 = (int16_t)(*y0 + kMarkSize[k].h - 1);
    return 1;
}
