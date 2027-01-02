// Controller effects, the game's side (rc_padfx.h, CONTROLLER_FX_DESIGN.md). Batch 1: the light bar. Batch 2: menu
// haptics and the surface grouping. Batch 3: the trigger effects (a DualSense's adaptive triggers, an Xbox pad's
// impulse triggers), by the ground under the car. The races' rumble stays the game's own (the user's choice,
// 2026-12-06): nothing here adds to it; a trigger effect is in the trigger, not in the rumble motors.
//
// Once a logic frame the game's state is read for each human player and turned into the colour its controller shows
// (ps2_padfx::setLight), and changes seen since the last frame into one-off flashes. Everything is polled, not hooked
// into the game's code, so the game runs exactly as before: a pickup is the spin of a collected pickup ending
// (_sObject.pickupSpinning back to 0, as VfxHandler_SpinPickup does when it hands the weapon over), a hit is
// weaponAffect going from 0 to a weapon (WeaponHitCar and the weapons' own updates set it to the weapon's number) or
// skidOil being set (an oil slick), a lap is carAI.iLapsCompleted growing (AINodeUpdateFinishDistance), the start
// lights are hudVarG.iReadySteadyGo (HudTask: 5 before the count, 4..1 a light each second, 0 racing), boost is the
// physics' powerUpCounter. The hooks are the menus' sounds (amenu::sfxSelect / sfxMove / sfxBack, AMenuChangeMVAR's
// sliders) and AMenuNewProcessInput's pad, which only say that something happened; they read nothing back.
//
// Player n is pad port n-1 (as the game's own vibration); the runtime sends a port's colour and its menu ticks to the
// gamepad that plays that port's rumble, the ticks merged with the game's own vibration (ps2_host_gamepad.cpp).
#include "rc_paints.h"
#include "rc_padfx.h"
#include "rc_decomp.h"
#include "rc_online.h"
#include "rc_players.h"
#include "rc_settings.h"
#include "rc_speaker.h"
#include "rc_sound_pace.h"

#include "runtime/ps2_input_bindings.h"
#include "runtime/ps2_padfx.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace rc { bool RcPadHasMenu(int pad); } // main2.cpp

namespace rc::padfx {

namespace {

// Pacing B5: the 59.94 Hz ticks of game time this race frame() stands for (rc_sound_pace.h; 1 at 60 fps and above).
uint32_t g_raceTicks = 1;

// The car colours (index car type - 1, OBJECT_TYPE_BADDRC 1 .. OBJECT_TYPE_ROCKETCAR 19; a boat, type + 19, has its
// car's): each car's dominant body colour, measured on in-process screenshots of the car select carousel (NOTES
// "Controller enhancements, batch 1"), then made bright enough for a light bar (an LED shows a dark colour as off). A
// black or mostly black car takes its accent (Badd RC its red, Dark Avenger a dim violet), and Concept 3000, white
// with red stripes, its stripes' red: a white base would hide the white flashes.
constexpr uint32_t kCarColour[19] = {
    0xc00000, // Badd RC: black, red lower body
    0xffd8a0, // Skull Duggery: the beige rock
    0xd8d8e8, // Sarge: the police car's white
    0x28ff14, // RC Action: lime green
    0xff0808, // Phat Trucker: red
    0xff1008, // Nitrox XLi: red
    0x40a028, // Jungle Ranger: army green
    0x901c18, // Griffin: maroon
    0x2838ff, // F1: blue
    0x400050, // Dark Avenger: black, a dim violet
    0xff2810, // Concept 3000: white, its red stripes
    0xff8c0c, // Canary XL: orange
    0x6020ff, // Big Momma: purple
    0xffc020, // Yella: golden yellow
    0x90c0d0, // UFO: steel blue silver
    0x908040, // The Corporal: camouflage khaki
    0xf0f040, // Big Rock: lemon yellow
    0xe0e0e0, // Lunar Loader: white
    0xc8a030, // Zany Zoomer: olive gold
};
// The alternative paint a car gets when both players race the same one (CarListConstructDaemon's altRendObj: player
// 2's), measured the same way on player 2's half of two-player races with both players in that car.
constexpr uint32_t kAltColour[19] = {
    0x801010, // Badd RC: black, a darker red
    0xe0d0c0, // Skull Duggery: a paler, greyer bone
    0xd8e0d0, // Sarge: the same black and white, another badge
    0x2060ff, // RC Action: blue, a purple wing
    0x606060, // Phat Trucker: black and grey (a dim white)
    0x208080, // Nitrox XLi: dark teal
    0xc0a040, // Jungle Ranger: desert khaki
    0x208010, // Griffin: racing green
    0xe02020, // F1: white and red
    0x900060, // Dark Avenger: black, plum
    0x20d020, // Concept 3000: white, green stripes
    0x4040e0, // Canary XL: blue
    0xe03018, // Big Momma: red
    0xff6010, // Yella: orange
    0xc0fff0, // UFO: white, cyan lights
    0x8090a0, // The Corporal: grey camouflage
    0x60c020, // Big Rock: green
    0xc0a0d0, // Lunar Loader: white, lilac
    0xe04020, // Zany Zoomer: red
};
// For RC_PADFX_LOG's reasons.
constexpr const char *kCarSelect[19] = {
    "car select: Badd RC", "car select: Skull Duggery", "car select: Sarge", "car select: RC Action",
    "car select: Phat Trucker", "car select: Nitrox XLi", "car select: Jungle Ranger", "car select: Griffin",
    "car select: F1", "car select: Dark Avenger", "car select: Concept 3000", "car select: Canary XL",
    "car select: Big Momma", "car select: Yella", "car select: UFO", "car select: The Corporal", "car select: Big Rock",
    "car select: Lunar Loader", "car select: Zany Zoomer",
};

// The front end's colour: its menus' highlighted item (lime, c7fd63 on screen), saturated for the light bar.
constexpr uint32_t kMenuColour = 0xb0ff40;
constexpr uint32_t kWhite = 0xffffff, kRed = 0xff0000, kAmber = 0xff8000, kGreen = 0x00ff00, kCyan = 0x00ffff;
constexpr uint32_t kGold = 0xffb000, kSilver = 0xa0a8c0, kBronze = 0xc05010;

uint32_t carColour(int type, int paint)
{
    if (type > OBJECT_TYPE_ROCKETCAR)
        type -= OBJECT_TYPE_ROCKETCAR; // a boat: its car's
    if (type < OBJECT_TYPE_BADDRC || type > OBJECT_TYPE_ROCKETCAR)
        return kMenuColour;
    return paint >= 2 ? paints::lightOf(type, paint) : (paint != 0 ? kAltColour : kCarColour)[type - 1];
}
// The paint of one more car of a kind, after so many before it (CarListConstructDaemon).
int paintAfter(int before) { return before < paints::kPaints ? before : 1 + (before - 1) % (paints::kPaints - 1); }

// The weapons whose hit is a strobe rather than a flash: rocket, shockwave, mega blast, dump tug (weapon.cpp's
// numbers).
bool heavy(int weapon) { return weapon == 1 || weapon == 4 || weapon == 9 || weapon == 15; }

// What was seen last frame, per port, to turn changes into events.
struct Seen
{
    uint32_t object = 0; // the car (another one, or a new race: no events from the first look)
    int laps = 0;
    int weaponAffect = 0;
    int skidOil = 0;
    int pickupSpinning = 0;
    uint64_t finishedAt = 0; // when it crossed the line for the last time (0: not yet)
    int finishPos = 0;
};
Seen g_seen[ps2_padfx::kPorts];

bool logOn()
{
    static const bool on = [] { const char *v = std::getenv("RC_PADFX_LOG"); return v && *v && *v != '0'; }();
    return on;
}

// Below, with the menus' and the surfaces' code.
void carouselTurn(uint32_t menu, int port, int type);
Surface surfaceOf(const _sFPhysLibCar &car);
void survey(const _sObject &car, Surface s, bool racing);
Surface g_surface[ps2_padfx::kPorts] = {}; // the ground under each port's car (surface())
void triggers(int port, const _sObject *car, bool demo);
void kick(int port, int strength, int ms, const char *reason);

// Tells the runtime whether the player drives (their own bindings) or not (the menus' standard mapping); logged on
// a change.
void setDriving(int port, bool driving)
{
    static int last[ps2_padfx::kPorts] = {-1, -1, -1, -1};
    ps2_input_bindings::setDriving(port, driving);
    if (logOn() && last[port] != (driving ? 1 : 0))
        std::fprintf(stderr, "[padfx] port %d controls: %s\n", port + 1,
                     driving ? "the player's race controls" : "the standard menu controls");
    last[port] = driving ? 1 : 0;
}

void event(int port, const char *what, int value)
{
    if (logOn())
        std::fprintf(stderr, "[padfx] port %d event: %s %d\n", port + 1, what, value);
}

void racePort(int port, const _sObject &car, int paint)
{
    const mainClass &m = G(mainVarG);
    Seen &seen = g_seen[port];
    const uint32_t address = guest_addr(&car);
    const int laps = car.carAI.iLapsCompleted;
    const bool fresh = seen.object != address;
    if (fresh)
        seen = Seen{address, laps, car.weaponAffect, car.skidOil != 0, car.pickupSpinning};
    const bool paused = m.pauseMenu != 0;
    const uint64_t now = ps2_padfx::nowMs();
    uint32_t base = carColour(car.pDef ? static_cast<int>(car.pDef->type) : 0, paint);
    const char *reason = paint != 0 ? "car, alternative paint" : "car";
    unsigned mode = 0;

    if (!fresh && !paused)
    {
        // Laps: iLapsCompleted is -1 before the start line, 0 after it; the race's last lap begins at laps - 1 and
        // the car has finished at laps.
        if (laps > seen.laps && laps >= 1)
        {
            if (laps >= m.iNumberOfLaps)
            {
                seen.finishedAt = now;
                seen.finishPos = car.iRacePos;
                event(port, "finished, position", car.iRacePos + 1);
            }
            else
            {
                const bool last = laps == m.iNumberOfLaps - 1;
                ps2_padfx::flash(port, kWhite, 600, last ? "last lap" : "lap", last ? 2 : 1);
                event(port, last ? "last lap" : "lap", laps);
            }
        }
        if (seen.weaponAffect == 0 && car.weaponAffect != 0)
        {
            if (heavy(car.weaponAffect))
                ps2_padfx::strobe(port, kRed, 1000, "heavy hit");
            else
                ps2_padfx::flash(port, kRed, 450, "hit");
            kick(port, heavy(car.weaponAffect) ? 200 : 140, heavy(car.weaponAffect) ? 350 : 200,
                 heavy(car.weaponAffect) ? "kick: heavy weapon hit" : "kick: weapon hit");
            event(port, "hit by weapon", car.weaponAffect);
        }
        if (!seen.skidOil && car.skidOil != 0)
        {
            ps2_padfx::flash(port, kRed, 450, "oil");
            event(port, "oil", 0);
        }
        if (seen.pickupSpinning != 0 && car.pickupSpinning == 0 && static_cast<uint32_t>(m.status) != 0x20u)
        {
            ps2_padfx::flash(port, kCyan, 300, "pickup");
            event(port, "pickup, weapon", car.weaponType);
        }
    }
    seen.laps = laps;
    seen.weaponAffect = car.weaponAffect;
    seen.skidOil = car.skidOil != 0;
    seen.pickupSpinning = car.pickupSpinning;

    // The base: the start lights, the finish, else the car; dimmed while paused, pulsing while boosting.
    const int32_t lights = G(hudVarG).iReadySteadyGo;
    if (lights >= 1 && lights <= 4)
    {
        static constexpr uint32_t kLights[4] = {kGreen, kAmber, kRed, kRed}; // 1 green .. 4 the first red
        static constexpr const char *kNames[4] = {"start lights: green", "start lights: amber", "start lights: red 2",
                                                  "start lights: red 1"};
        base = kLights[lights - 1];
        reason = kNames[lights - 1];
    }
    else if (seen.finishedAt && now - seen.finishedAt < 3000 && seen.finishPos <= 2)
    {
        static constexpr uint32_t kPodium[3] = {kGold, kSilver, kBronze};
        static constexpr const char *kNames[3] = {"finished 1st", "finished 2nd", "finished 3rd"};
        base = kPodium[seen.finishPos];
        reason = kNames[seen.finishPos];
    }
    if (paused)
    {
        mode |= ps2_padfx::kDim;
        reason = "paused";
    }
    else if (car.pPhysics && car.pPhysics->powerUpCounter > 0)
        mode |= ps2_padfx::kPulse;
    ps2_padfx::setLight(port, base, mode, reason);
}

void race()
{
    const mainClass &m = G(mainVarG);
    const sObjectClass &objects = G(objectVarG);
    // The human players' cars: the first noHuman of objectVarG's list, player n's playerType n-1 (2 is the computer's).
    // The demo's cars are all the computer's: player 1's controller follows the first, the one its camera shows.
    const _sObject *cars[ps2_padfx::kPorts] = {};
    const bool demo = static_cast<uint32_t>(m.status) == 0x10u && m.noHuman == 0;
    for (int port = 0; port < ps2_padfx::kPorts; ++port)
    {
        const int player = players::playerOf(port);
        const ptr32<_sObject> p = objects.list[player];
        if (p && ((port < players::pads() && p->playerType == players::typeOf(player)) || (demo && port == 0)))
            cars[port] = &*p;
    }
    for (int port = 0; port < ps2_padfx::kPorts; ++port)
    {
        if (!cars[port])
        {
            g_seen[port] = Seen{};
            ps2_padfx::clearLight(port);
            continue;
        }
        // Player 2 in the same car as player 1 drives it in the alternative paint (and so a later player in an earlier one's).
        int before = 0;
        for (int k = 0; k < port; ++k)
            before += cars[k] && cars[k]->pDef && cars[port]->pDef && cars[k]->pDef->type == cars[port]->pDef->type ? 1 : 0;
        racePort(port, *cars[port], paintAfter(before));
    }
    // The ground under each player's car while it races (not paused, not in the countdown, not after its finish):
    // kept for the trigger effects. Player 1's (and the demo's first car's, logged only) for the grouping.
    const bool running = m.pauseMenu == 0 && G(hudVarG).iReadySteadyGo == 0;
    for (int port = 0; port < ps2_padfx::kPorts; ++port)
    {
        const bool racing = cars[port] && cars[port]->pPhysics && running && g_seen[port].finishedAt == 0;
        const Surface s = racing ? surfaceOf(*cars[port]->pPhysics) : Surface::Road;
        g_surface[port] = demo ? Surface::Road : s;
        if (port == 0 && cars[0])
            survey(*cars[0], s, racing);
        triggers(port, cars[port], demo);
        // Race controls and menu controls are separate (runtime/ps2_input_bindings.h): the player's own bindings and
        // the analog throttle apply only while their car is theirs to drive, the countdown included (the start
        // boost); paused, finished, in the demo and everywhere outside a race every device has the standard mapping.
        const bool driving = cars[port] && !demo && static_cast<uint32_t>(m.status) == 1u &&
                             (online::on() ? !RcPadHasMenu(port) : m.pauseMenu == 0) &&
                             cars[port]->carAI.iTimeFinishedRace == 0;
        setDriving(port, driving);
    }
    ps2_input_bindings::setOnePlayer(players::pads() == 1);
}

void front()
{
    for (Seen &s : g_seen)
        s = Seen{};
    const mainClass &m = G(mainVarG);
    int carPort = -1, carType = 0;
    const players::Seats &seats = players::seats();
    if (const ptr32<sMenuSystem> ms = G(pMenuSystemG); ms)
        if (const ptr32<sAMenuHeader> menu = ms->pActiveMenu; menu && (menu->moreFlags & 0x20u) != 0)
        {
            // A car select page (ParseSelectionTags): its selection is player 1's (car1CarMenuPos) or player 2's
            // (car2CarMenuPos; 1 and 2 before it is set up), and p1Car / p2Car follow the carousel.
            const uint32_t which = menu->pSelection.address;
            carPort = which == 2 || which == guest_addr(&m.car2CarMenuPos) ? 1 : 0;
            carType = carPort ? m.p2Car : m.p1Car;
            if (seats.on && seats.choosing >= 0)
                carPort = seats.choosing;
        }
    carouselTurn(carPort >= 0 ? G(pMenuSystemG)->pActiveMenu.address : 0u, carPort, carType);
    for (int port = 0; port < ps2_padfx::kPorts; ++port)
    {
        setDriving(port, false); // menus: the standard mapping
        g_surface[port] = Surface::Road;
        ps2_padfx::clearTriggers(port, "off: menus");
        // Several players: each controller keeps the colour of the car its player chose, in the paint they will have.
        const int chose = seats.on && port < players::kMaxViews ? seats.car[port] : 0;
        if (chose >= OBJECT_TYPE_BADDRC && chose <= OBJECT_TYPE_ROCKETCAR)
        {
            int before = 0;
            for (int k = 0; k < port; ++k)
                before += seats.car[k] == chose ? 1 : 0;
            ps2_padfx::setLight(port, carColour(chose, paintAfter(before)), 0, kCarSelect[chose - 1]);
        }
        else if (port == carPort && carType >= OBJECT_TYPE_BADDRC && carType <= OBJECT_TYPE_ROCKETCAR)
            ps2_padfx::setLight(port, carColour(carType, 0), 0, kCarSelect[carType - 1]);
        else
            ps2_padfx::setLight(port, kMenuColour, 0, "menu");
    }
}

// The pads the active menu reads (evenMoreFlags 0x80 pad 1, 0x08 pad 2; both or neither: either pad).
uint32_t activeMenuPads()
{
    if (const ptr32<sMenuSystem> ms = G(pMenuSystemG); ms)
        if (const ptr32<sAMenuHeader> menu = ms->pActiveMenu; menu)
            return menu->evenMoreFlags & 0x88u;
    return 0;
}

// The active menu's pads as this frame began (frame() runs before the menus take their input): a confirm can switch
// to the next page before its sound plays, as player 1's car choice does to player 2's page.
uint32_t g_menuPads = 0;
bool g_front = false; // the last frame was the front end's
// The pad whose input the menu code took last (menuInput), -1 before any.
int g_menuPad = -1;

// The pad a menu event belongs to: a page only one pad drives (player 1's or player 2's car select) is that pad's;
// otherwise the pad the menu code took the press from (AMenuNewProcessInput), else lastHitPadG.
int menuPortNow()
{
    if (const players::Seats &seats = players::seats(); seats.on && g_front)
        return std::max(seats.choosing, 0);
    const uint32_t pads = g_menuPads;
    if (pads == 0x08u || pads == 0x80u)
        return pads == 0x08u ? 1 : 0;
    if (g_menuPad == 0 || g_menuPad == 1)
        return g_menuPad;
    return G(lastHitPadG) == 1 ? 1 : 0;
}

// ---- Menu haptics ----
// Motor Mash's menu values (tools/mmcda/rumble.h's menu sounds): a move or a changed value a light tick, a confirm a
// tap, a page opening a softer one; back a tap lighter than confirm; the carousel's turn a tick on the light motor.
// The setting (0-100) is the strength; the game's Vibration item of the player whose pad it is turns them off too.
uint64_t g_lastHaptic = 0; // nowMs of the last tick: a page opened by a press is not tapped twice

void haptic(int port, float lo, float hi, uint32_t ms, const char *reason)
{
    const int strength = settings::get().menuHaptics;
    if (strength <= 0 || port < 0 || port >= ps2_padfx::kPorts)
        return;
    if (G(frontEndVarG).gameStateData.playerConfig[port < 2 ? port : 0].vibrationOnOff != 0)
        return; // the player's Vibration is Off
    ps2_padfx::setRumbleStrength(strength);
    ps2_padfx::rumble(port, lo, hi, ms, reason);
    g_lastHaptic = ps2_padfx::nowMs();
}

// A page opening by itself (results, a dialog) gets a soft tap; one opened by a confirm or back already had its tap.
uint32_t g_lastMenu = 0;

void pageOpen(bool menusLive)
{
    uint32_t menu = 0;
    if (const ptr32<sMenuSystem> ms = G(pMenuSystemG); ms)
        menu = ms->pActiveMenu.address;
    if (menusLive && menu != g_lastMenu && menu != 0 && g_lastMenu != 0 && ps2_padfx::nowMs() - g_lastHaptic > 200)
        haptic(menuPortNow(), 0.25f, 0.25f, 60, "menu: page open");
    g_lastMenu = menu;
}

// The car select carousel's turn (p1Car / p2Car follow it), on the page's own pad.
struct Carousel
{
    uint32_t menu = 0;
    int type = 0;
};
Carousel g_carousel;

void carouselTurn(uint32_t menu, int port, int type)
{
    if (menu != 0 && menu == g_carousel.menu && type != g_carousel.type && g_carousel.type != 0)
        haptic(port, 0.0f, 0.45f, 110, "menu: carousel turn"); // a little longer and stronger than the move tick
    g_carousel = Carousel{menu, type};
}

// ---- Surfaces ----
// The materials under the wheels (wheel.drivingOnMtl, mtlG's 71 entries) grouped by what they feel like. The game has
// no names for them; the grouping is from the evidence in NOTES "Controller enhancements, batch 2": where each was
// logged under player 1's wheels on every level's demo (RC_PADFX_LOG) and seen in a screenshot, its dust and skid
// colours, tyre marks and grip (MtlInit), and the rolling sound the car plays on it (ObjectEngineSFXParms). Seen:
// 00 concrete, 01 carpet, 07 a space station's deck, 37 cave rock (road); 02 cobbles and flagstones, 10 wooden boards
// (bumpy); 08 a farm's dirt track, 04 the graveyard's path (loose); 0b a western street's sand, 0d desert sand (deep);
// 12 water. Not seen, grouped by their data only: 03, 05, 06, 0a, 0e, 11, 13, 14, 23, 45 and 1e.
Surface classify(int material)
{
    switch (material)
    {
    case 0x1e: return Surface::RumbleStrip;                                   // the game vibrates on it itself
    case 0x0a: case 0x12: case 0x13: case 0x45: return Surface::ShallowWater; // wheel mark 2 (ai.cpp: on water)
    case 0x05: case 0x0e: case 0x23: return Surface::Slippery;               // grip 750, 2000 (white skid), 500
    case 0x06: case 0x0b: case 0x0d: case 0x14: return Surface::Deep;        // soft: they keep tyre marks (8)
    case 0x03: case 0x04: case 0x08: return Surface::Loose;                  // grass (green dust), path, dirt
    case 0x02: case 0x10: case 0x11: return Surface::Bumpy;                  // the cobbles' rolling sound (0x22)
    default: return Surface::Road;
    }
}

// Which group wins when the wheels disagree: most wheels, then this order.
int rank(Surface s)
{
    switch (s)
    {
    case Surface::Deep: return 7;
    case Surface::ShallowWater: return 6;
    case Surface::Slippery: return 5;
    case Surface::Loose: return 4;
    case Surface::Bumpy: return 3;
    case Surface::RumbleStrip: return 2;
    default: return 1;
    }
}

Surface surfaceOf(const _sFPhysLibCar &car)
{
    if (car.mode == 2)
    {
        // A boat: the fourth collision sphere's water depth, -1 out of the water (as the boat's sounds test it).
        const ptr32<_sFPhysLibColSphere> spheres = car.pSphere;
        return spheres && static_cast<float>(spheres.get()[3].liquidDepth) < 0.0f ? Surface::Air : Surface::BoatWater;
    }
    // Airborne as the engine sound decides it: neither the front left nor the rear right wheel touching.
    if ((car.wheel[0].flags & 1u) == 0 && (car.wheel[3].flags & 1u) == 0)
        return Surface::Air;
    int count[9] = {};
    Surface best = Surface::Road;
    for (const sFPhysLibWheel &w : car.wheel)
    {
        if ((w.flags & 1u) == 0 || w.drivingOnMtl == 0x46)
            continue;
        const Surface s = classify(w.drivingOnMtl);
        const int n = ++count[static_cast<int>(s)], b = count[static_cast<int>(best)];
        if (n > b || (n == b && rank(s) > rank(best)))
            best = s;
    }
    return best;
}


// RC_PADFX_LOG: the ground under player 1's car (the demo's first car), for the grouping. Each change of group or of
// the front left wheel's material (at most four lines a second), and every 10 s a survey: the share of wheel-frames on each material, of frames in each group,
// and the top speed.
struct Survey
{
    uint32_t object = 0;
    int level = -1;
    uint32_t frames = 0, materials[0x48] = {}, groups[9] = {};
    float topSpeed = 0;
    Surface logged = Surface::Road;
    int loggedMaterial = -1; // the front left wheel's
    uint64_t loggedAt = 0;
};
Survey g_survey;

void surveyDump(Survey &v)
{
    if (v.frames == 0)
        return;
    uint32_t wheels = 0;
    for (uint32_t m : v.materials)
        wheels += m;
    std::fprintf(stderr, "[padfx] surface survey level %d, %u frames, top speed %.0f: materials", v.level, v.frames,
                 v.topSpeed);
    for (int i = 0; i < 0x48; ++i)
        if (v.materials[i] && wheels)
            std::fprintf(stderr, " %02x %.1f%%", i, 100.0 * v.materials[i] / wheels);
    std::fprintf(stderr, "; groups");
    for (int i = 0; i < 9; ++i)
        if (v.groups[i])
            std::fprintf(stderr, " %s %.1f%%", surfaceName(static_cast<Surface>(i)), 100.0 * v.groups[i] / v.frames);
    std::fprintf(stderr, "\n");
    std::fill(std::begin(v.materials), std::end(v.materials), 0u);
    std::fill(std::begin(v.groups), std::end(v.groups), 0u);
    v.frames = 0;
    v.topSpeed = 0;
}

void survey(const _sObject &car, Surface s, bool racing)
{
    if (!logOn() || !car.pPhysics)
        return;
    Survey &v = g_survey;
    const int level = G(mainVarG).level;
    const uint32_t address = guest_addr(&car);
    if (address != v.object || level != v.level)
    {
        surveyDump(v);
        v.object = address;
        v.level = level;
    }
    if (!racing)
        return;
    const _sFPhysLibCar &p = *car.pPhysics;
    const uint32_t ticks = g_raceTicks; // pacing B5: a call standing for several ticks counts as that many frames
    v.frames += ticks;
    v.groups[static_cast<int>(s)] += ticks;
    v.topSpeed = std::max(v.topSpeed, static_cast<float>(p.speed));
    for (const sFPhysLibWheel &w : p.wheel)
        if ((w.flags & 1u) != 0 && w.drivingOnMtl >= 0 && w.drivingOnMtl < 0x48)
            v.materials[w.drivingOnMtl] += ticks;
    const uint64_t now = ps2_padfx::nowMs();
    if ((s != v.logged || p.wheel[0].drivingOnMtl != v.loggedMaterial) && now - v.loggedAt >= 250)
    {
        std::fprintf(stderr, "[padfx] port 1 surface %s (wheels %02x %02x %02x %02x, touching %x, mode %d) level %d "
                     "speed %.0f\n", surfaceName(s), p.wheel[0].drivingOnMtl & 0xff, p.wheel[1].drivingOnMtl & 0xff,
                     p.wheel[2].drivingOnMtl & 0xff, p.wheel[3].drivingOnMtl & 0xff,
                     (p.wheel[0].flags & 1u) | (p.wheel[1].flags & 1u) << 1 | (p.wheel[2].flags & 1u) << 2 |
                         (p.wheel[3].flags & 1u) << 3, p.mode, level, static_cast<float>(p.speed));
        v.logged = s;
        v.loggedMaterial = p.wheel[0].drivingOnMtl;
        v.loggedAt = now;
    }
    if (v.frames >= 600)
        surveyDump(v);
}

// ---- Trigger effects ----
// The triggers' feel (the user's design, 2026-12-06): both triggers, throttle and brake, alike. Nothing at a
// standstill; a resistance that grows with the car's speed to its heaviest at the car's top speed; the suspension's
// movement on top once the car is moving (a bump, a landing, cobbles: the trigger gives and firms as the springs
// work); the ground a little; vibration only for boost and the knocks (crashes, weapon hits). Boats feel as cars do.
// Values (resistance 0-255):
//   speed         110 x (speed / top speed): 0 standing, 55 at half speed, 110 at the top
//   suspension    + up to 35, the springs' travel away from where they have been settling, faded in over the first
//                 third of the speed (so a car standing still has a free trigger)
//   ground        deep sand x 1.25, loose dirt and grass x 1.12, shallow water x 1.08, slippery ground x 0.35
//                 (nothing to push against); in the air nothing (the wheels drive nothing)
//   boost         a light buzz on both triggers, 30 Hz at 35
//   knock         a 25 Hz vibration on both triggers: a weapon 140 for 0.2 s, a heavy weapon 200 for 0.35 s, a crash
//                 100-200 by how hard, 0.15 s
struct TriggerPair
{
    ps2_padfx::TriggerEffect accelerate, brake;
    const char *reason;
};

TriggerPair triggersFor(Surface s, bool boosting, float speed, float spring)
{
    using ps2_padfx::kTriggerResist;
    using ps2_padfx::kTriggerVibrate;
    using ps2_padfx::TriggerEffect;
    const TriggerEffect off;
    if (s == Surface::Air)
        return {off, off, "air"};
    if (boosting)
    {
        const TriggerEffect buzz{kTriggerVibrate, 30, 35, 0};
        return {buzz, buzz, "boost"};
    }
    speed = std::clamp(speed, 0.0f, 1.0f);
    spring = std::clamp(spring, 0.0f, 1.0f);
    float factor = 1.0f;
    const char *reason = "road";
    switch (s)
    {
    case Surface::Deep: factor = 1.25f; reason = "deep"; break;
    case Surface::Loose: factor = 1.12f; reason = "loose"; break;
    case Surface::ShallowWater: factor = 1.08f; reason = "shallow water"; break;
    case Surface::Slippery: factor = 0.35f; reason = "slippery"; break;
    case Surface::BoatWater: reason = "boat on water"; break;
    default: break; // road, bumpy, the rumble strip: the springs say the rest
    }
    const float force = (110.0f * speed + 35.0f * spring * std::min(1.0f, speed * 3.0f)) * factor;
    // In steps of 4, so the pad is sent a new effect only when the feel has moved by something it can show; below
    // the first step the trigger is free.
    const int level = std::min(static_cast<int>(force + 2.0f) / 4 * 4, 160);
    if (level <= 0)
        return {off, off, reason};
    const TriggerEffect feel{kTriggerResist, 0, static_cast<uint8_t>(level), 0};
    return {feel, feel, reason};
}
// A gamepad source that is a trigger: 1 the right one, 2 the left one, 0 anything else. An axis source is
// axis << 1 | negative; SDL's axes 4 and 5 are the left and the right trigger.
int triggerOfSource(int source)
{
    if ((source & 0xF0000) != ps2_input_bindings::kPadAxis)
        return 0;
    const int axis = (source & 0xFFFF) >> 1;
    return axis == 5 ? 1 : axis == 4 ? 2 : 0;
}

// Which trigger of the player's gamepad a game action is on: 1 the right one, 2 the left one, 0 neither. key is
// the action's entry in the player's keys (PlayerInit: the pad bit of the layout's button, plus 16 for player 2,
// 0xff when the layout puts the action on a stick); the bindings say which gamepad control plays that button
// (Game Options > Controls). The analog throttle's triggers come first (triggers()): this is for a player who put
// the layout's Accelerate or Reverse button on a trigger instead.
int triggerOf(const ps2_input_bindings::Player &bindings, uint8_t key)
{
    namespace B = ps2_input_bindings;
    if (key == 0xff)
        return 0;
    // The pad's bits (select 0, L3 1, R3 2, start 3, up 4, right 5, down 6, left 7, L2 8, R2 9, L1 10, R1 11,
    // triangle 12, circle 13, cross 14, square 15) as the bindings' controls.
    static constexpr int kControlOfBit[16] = {B::Select, B::L3, B::R3, B::Start, B::Up, B::Right, B::Down, B::Left,
                                              B::L2, B::R2, B::L1, B::R1, B::Triangle, B::Circle, B::Cross, B::Square};
    return triggerOfSource(bindings.pad[kControlOfBit[key & 15]]);
}

// The ground the triggers follow: the car's ground once it has been the same for three frames, so one frame off the
// ground on a bump or one wheel-frame on a kerb does not switch the effect off and on (a click in the trigger).
// Also the speed, the suspension and the knocks.
struct TriggerSeen
{
    Surface shown = Surface::Road, last = Surface::Road;
    int frames = 0;
    bool racing = false;
    const char *logged = nullptr; // RC_PADFX_LOG: the reason last logged, and which triggers
    int loggedSides = -1;
    float prevSpeed = 0.0f;
    bool haveSpeed = false;
    uint8_t heldForce = 0;   // the Accelerate resistance last sent, and when (at most 20 changes a second)
    uint64_t heldAt = 0;
    float settle = 0.0f;     // the springs' travel, slowly following (where they settle)
    bool haveSettle = false;
    uint64_t kickUntil = 0;  // a knock until (ms), and how strong
    int kickStrength = 0;
    const char *kickReason = nullptr;
    // GitHub issue 1: whether the player drives with the analog throttle's triggers (see triggersInUse()). Kept for
    // the session; true at first, so a player who drives with the triggers (the default bindings) feels the very
    // first pull exactly as before.
    bool inUse = true;
    uint32_t otherTicks = 0; // 59.94 Hz ticks driven by other controls with the triggers at rest, since the last pull
};
TriggerSeen g_triggerSeen[ps2_padfx::kPorts];

// GitHub issue 1 ("adaptive triggers still vibrate and are stiff when playing only with x/square"): the analog
// throttle's triggers get the effects only while the player drives with them. A pull past kTriggerLatch (of the
// analog throttle, which already has its own dead zone) marks them in use at once; driving by other controls
// (drivenOtherwise()) with both triggers at rest for kTriggerRelease in all frees them (any pull starts the count
// again). Counted while the player's own controls apply (the countdown included), not paused, not in the demo; the
// state is kept for the session. While free, the analog throttle's triggers get no resistance and no knock; a
// button bound to a trigger keeps its trigger's effects (triggerOf()), and the body rumble is not affected.
constexpr float kTriggerLatch = 0.10f;
constexpr uint32_t kTriggerRelease = 180; // 59.94 Hz ticks: 3 s

// The player accelerating or reversing by other controls than the analog throttle, as PlayerGetInput reads them:
// the layout's Accelerate or Reverse button held (the keyboard plays the pad's buttons), or, in a layout that
// accelerates with the right stick (Accelerate on no button), that stick pushed past the start boost's 0x28. The
// player's input only: a car the computer drives (RC_TEST_AUTOPILOT) never frees the triggers.
bool drivenOtherwise(int port)
{
    const inputClass &in = G(inputVarG);
    const uint8_t *keys = players::player(port).keys;
    for (int k : {2, 3})
        if (keys[k] != 0xff && ((port < 2 ? in.inactiveBuffer[keys[k] & 31] : players::extra(port).held[keys[k] & 15]) & 1) != 0)
            return true;
    if (keys[2] != 0xff)
        return false;
    const int y = (port == 0 ? &in.analog1A : port == 1 ? &in.analog2A : players::extra(port).sticks)[3];
    return y <= -0x28 || y >= 0x28;
}

bool triggersInUse(int port, const _sObject *car, bool demo)
{
    TriggerSeen &seen = g_triggerSeen[port];
    if (!car || !car->pPhysics || demo || !ps2_input_bindings::driving(port))
        return seen.inUse;
    float accelerate = 0.0f, brake = 0.0f;
    ps2_input_bindings::throttle(port, &accelerate, &brake);
    const char *change = nullptr;
    if (accelerate >= kTriggerLatch || brake >= kTriggerLatch)
    {
        seen.otherTicks = 0;
        if (!seen.inUse)
            seen.inUse = true, change = "in use (pulled)";
    }
    else if (seen.inUse && accelerate <= 0.0f && brake <= 0.0f && drivenOtherwise(port) &&
             (seen.otherTicks += g_raceTicks) >= kTriggerRelease)
    {
        seen.inUse = false;
        change = "free (driven by other controls for 3 s)";
    }
    if (change && logOn())
        std::fprintf(stderr, "[padfx] port %d analog triggers %s\n", port + 1, change);
    return seen.inUse;
}

// Each car type's top speed as seen in races (not boosting), at least the starter cars' (about 17,600 on the first
// level): kept for the session, so the stiffening suits a fast car once it has been driven flat out.
float g_topSpeed[64] = {};
constexpr float kTopSpeedFloor = 16000.0f;
// The springs' travel that gives the full suspension feel, and the crash range (the speed lost in one logic frame)
// from the lightest knock to the strongest. Measured with RC_TRIGGER_LOG=1 on level 1, a whole race with the
// starter car (NOTES): the wheels rest near 3360 and swing by 220 (median), 1400 (one frame in ten), 2600 (one in a
// hundred); the speed (top about 17,600, 25,000 boosting) drops by more than 530 in one frame in a hundred, by 2,700
// in a thousand (wall hits), and to 0 when the car is put back on the track (not a crash).
constexpr float kSpringScale = 1.0f / 2500.0f;
constexpr float kCrashMin = 1800.0f, kCrashMax = 5000.0f;

bool feelLogOn()
{
    static const bool on = [] { const char *v = std::getenv("RC_TRIGGER_LOG"); return v && *v && *v != '0'; }();
    return on;
}

void kick(int port, int strength, int ms, const char *reason)
{
    if (port < 0 || port >= ps2_padfx::kPorts)
        return;
    TriggerSeen &seen = g_triggerSeen[port];
    const uint64_t now = ps2_padfx::nowMs();
    if (now < seen.kickUntil && seen.kickStrength > strength)
        return; // a stronger knock is still going
    seen.kickUntil = now + static_cast<uint64_t>(ms);
    seen.kickStrength = std::clamp(strength, 0, 255);
    seen.kickReason = reason;
    if (logOn())
        std::fprintf(stderr, "[padfx] port %d trigger %s, %d for %d ms\n", port + 1, reason, strength, ms);
}

// The car's speed as a share of its top speed (0..1, past 1 while boosting).
float speedShare(const _sObject &car, bool boosting)
{
    const float speed = std::abs(static_cast<float>(car.pPhysics->speed));
    const int type = car.pDef ? static_cast<int>(car.pDef->type) & 63 : 0;
    if (!boosting)
        g_topSpeed[type] = std::max(g_topSpeed[type], speed);
    return speed / std::max(kTopSpeedFloor, g_topSpeed[type]);
}

// The suspension: the wheels' travel away from where it has been settling, 0..1. A crash: the car losing more than
// kCrashMin of its speed in one frame (braking takes many); a drop to a standstill is the car being put back on
// the track, not a crash. (The car's velocity vector and the collision spheres' counts were tried first: the wheels'
// spheres touch the ground in nearly every frame, so they cannot tell a wall from the road.)
float springAndCrash(int port, const _sObject &car)
{
    TriggerSeen &seen = g_triggerSeen[port];
    const _sFPhysLibCar &p = *car.pPhysics;
    float travel = 0.0f;
    int touching = 0;
    for (const _sFPhysLibWheel &w : p.wheel)
        if (w.flags & 1u)
        {
            travel += static_cast<float>(w.vertPos);
            ++touching;
        }
    float spring = 0.0f;
    if (touching)
    {
        travel /= static_cast<float>(touching);
        if (!seen.haveSettle)
            seen.settle = travel, seen.haveSettle = true;
        // Pacing B5: 0.08 of the way per 59.94 Hz tick of game time, 1 - 0.92^n for a call standing for n ticks.
        seen.settle += (travel - seen.settle) * (g_raceTicks == 1 ? 0.08f : 1.0f - std::pow(0.92f, static_cast<float>(g_raceTicks)));
        spring = std::abs(travel - seen.settle) * kSpringScale;
    }

    const float speed = std::abs(static_cast<float>(p.speed));
    // Pacing B5: the drop per 59.94 Hz tick of game time (kCrashMin per tick: 108,000 a second), so a call standing
    // for n ticks (below 60 fps) needs n times the drop.
    const float drop = seen.haveSpeed ? (seen.prevSpeed - speed) / static_cast<float>(g_raceTicks) : 0.0f;
    seen.prevSpeed = speed;
    seen.haveSpeed = true;
    if (feelLogOn())
        std::fprintf(stderr, "[trigfeel] port %d speed %.0f travel %.1f settle %.1f spring %.3f drop %.0f\n", port + 1,
                     static_cast<double>(speed), static_cast<double>(travel), static_cast<double>(seen.settle),
                     static_cast<double>(spring), static_cast<double>(drop));
    if (drop > kCrashMin && speed > 200.0f)
    {
        const float share = std::min(1.0f, (drop - kCrashMin) / (kCrashMax - kCrashMin));
        kick(port, 100 + static_cast<int>(100.0f * share), 150, "kick: crash");
    }
    return spring;
}

// A human player's triggers while the car races; off (free triggers) with no player, in the demo, while paused,
// during the countdown and once the car has finished. Reads the game's state only.
void triggers(int port, const _sObject *car, bool demo)
{
    TriggerSeen &seen = g_triggerSeen[port];
    const bool inUse = triggersInUse(port, car, demo);
    const char *off = nullptr;
    if (!car || !car->pPhysics || demo)
        off = "off: no player";
    else if (G(mainVarG).pauseMenu != 0)
        off = "off: paused";
    else if (G(hudVarG).iReadySteadyGo != 0)
        off = "off: countdown";
    else if (g_seen[port].finishedAt != 0 || car->carAI.iTimeFinishedRace != 0)
        off = "off: finished";
    if (off || !settings::get().triggerEffects)
    {
        ps2_padfx::clearTriggers(port, off ? off : "off: the Trigger effects setting");
        seen.racing = false;
        seen.haveSpeed = seen.haveSettle = false;
        seen.heldAt = 0;
        seen.kickUntil = 0;
        return;
    }
    const Surface now = g_surface[port];
    if (!seen.racing)
    {
        seen.shown = seen.last = now;
        seen.frames = 0;
        seen.racing = true;
    }
    else if (now != seen.last)
    {
        seen.last = now;
        seen.frames = static_cast<int>(g_raceTicks); // pacing B5: in 59.94 Hz ticks of game time (3: 50 ms)
        if (seen.frames >= 3)
            seen.shown = now;
    }
    else if ((seen.frames += static_cast<int>(g_raceTicks)) >= 3)
        seen.shown = now;
    const bool boosting = car->pPhysics->powerUpCounter > 0;
    const float spring = springAndCrash(port, *car);
    TriggerPair pair = triggersFor(seen.shown, boosting, speedShare(*car, boosting), spring);
    const uint64_t nowMs = ps2_padfx::nowMs();
    // The resistance follows the speed and the springs, but the pad is sent a new value at most 20 times a second
    // (a big change at once): each change is a 47-byte report.
    if (pair.accelerate.mode == ps2_padfx::kTriggerResist && seen.heldAt != 0)
    {
        const int diff = std::abs(static_cast<int>(pair.accelerate.b) - static_cast<int>(seen.heldForce));
        if (nowMs - seen.heldAt < 50 && diff < 24)
            pair.accelerate.b = seen.heldForce;
    }
    if (pair.accelerate.mode == ps2_padfx::kTriggerResist && (seen.heldAt == 0 || pair.accelerate.b != seen.heldForce))
    {
        seen.heldForce = pair.accelerate.b;
        seen.heldAt = nowMs;
    }
    if (pair.brake.mode == ps2_padfx::kTriggerResist)
        pair.brake = pair.accelerate; // the same feel, held to the same rate
    const bool knocking = nowMs < seen.kickUntil;
    if (knocking)
    {
        const ps2_padfx::TriggerEffect knock{ps2_padfx::kTriggerVibrate, 25, static_cast<uint8_t>(seen.kickStrength), 0};
        pair = {knock, knock, seen.kickReason};
    }
    const uint8_t *keys = players::player(port).keys;
    const ps2_input_bindings::Player bindings = ps2_input_bindings::player(port);
    // Accelerate, then the brake: the analog throttle's triggers first (the default: right accelerates, left
    // brakes) while the player drives with them (triggersInUse()); else the trigger the layout's Accelerate button
    // is bound to, and Reverse's (which brakes a car going forwards), or the Handbrake's when Reverse is not on a
    // trigger (a button on a trigger is always the trigger the player drives with).
    const int analogAccelerate = inUse ? triggerOfSource(bindings.pad[ps2_input_bindings::AnalogAccelerate]) : 0;
    const int analogBrake = inUse ? triggerOfSource(bindings.pad[ps2_input_bindings::AnalogBrake]) : 0;
    const int accelerate = analogAccelerate ? analogAccelerate : triggerOf(bindings, keys[2]);
    const int reverse = analogBrake ? analogBrake : triggerOf(bindings, keys[3]);
    const int brake = reverse ? reverse : triggerOf(bindings, keys[4]);
    ps2_padfx::TriggerEffect right, left;
    if (brake == 1)
        right = pair.brake;
    else if (brake == 2)
        left = pair.brake;
    if (accelerate == 1)
        right = pair.accelerate;
    else if (accelerate == 2)
        left = pair.accelerate;
    ps2_padfx::setTriggers(port, right, left, pair.reason);
    const int sides = accelerate | brake << 2;
    if (logOn() && (pair.reason != seen.logged || sides != seen.loggedSides))
    {
        static constexpr const char *kSide[3] = {"no trigger", "the right trigger", "the left trigger"};
        std::fprintf(stderr, "[padfx] port %d triggers: %s; Accelerate on %s, Brake on %s\n", port + 1, pair.reason,
                     kSide[accelerate], kSide[brake]);
        seen.logged = pair.reason;
        seen.loggedSides = sides;
    }
}

} // namespace

void frame(Where where)
{
    // Pacing B5 (rc_sound_pace.h): the 59.94 Hz ticks of the race's game time this call stands for (1 at 60 fps and
    // above, and with RC_REALTIME=0), for the per-frame counts that follow the car.
    g_raceTicks = where == Where::Race ? soundpace::takeGame(soundpace::GameItem::Padfx) : 1u;
    g_front = where == Where::Front;
    g_menuPads = activeMenuPads();
    ps2_padfx::setLightEnabled(settings::get().lightBar);
    ps2_padfx::setRumbleStrength(settings::get().menuHaptics);
    ps2_padfx::setTriggersEnabled(settings::get().triggerEffects);
    if (where == Where::Race)
        race();
    else
        front();
    // Page taps: the front end's menus, and the pause menu while paused.
    pageOpen(where == Where::Front || G(mainVarG).pauseMenu != 0);
    speaker::frame(where == Where::Race);
}

int menuPort() { return menuPortNow(); }

void menuSelect()
{
    const int port = menuPortNow();
    ps2_padfx::flash(port, kWhite, 120, "confirm");
    haptic(port, 0.35f, 0.35f, 70, "menu: confirm");
}

void menuMove() { haptic(menuPortNow(), 0.12f, 0.30f, 70, "menu: move"); }

void menuSlider()
{
    // A held slider changes every frame: one tick every 90 ms of it, a ratchet rather than a buzz.
    static uint64_t last = 0;
    const uint64_t now = ps2_padfx::nowMs();
    if (now - last < 90)
        return;
    last = now;
    haptic(menuPortNow(), 0.12f, 0.30f, 70, "menu: slider");
}

void menuBack() { haptic(menuPortNow(), 0.22f, 0.22f, 60, "menu: back"); }

void menuInput(int pad)
{
    if (pad == 0 || pad == 1)
        g_menuPad = pad;
}

void menuHapticsChanged() { haptic(menuPortNow(), 0.12f, 0.30f, 70, "menu haptics: the new strength"); }

Surface surface(int port) { return port >= 0 && port < ps2_padfx::kPorts ? g_surface[port] : Surface::Road; }

const char *surfaceName(Surface s)
{
    switch (s)
    {
    case Surface::Road: return "road";
    case Surface::Loose: return "loose";
    case Surface::Deep: return "deep";
    case Surface::Slippery: return "slippery";
    case Surface::Bumpy: return "bumpy";
    case Surface::ShallowWater: return "shallow water";
    case Surface::RumbleStrip: return "rumble strip";
    case Surface::BoatWater: return "boat on water";
    case Surface::Air: return "air";
    }
    return "?";
}

uint32_t colourOf(const _sObject &car)
{
    const uint32_t list = sym::carListVarG + car.playerNo * 12u + 8u; // car[].altRendObj
    return carColour(car.pDef ? static_cast<int>(car.pDef->type) : 0, *static_cast<const int32_t *>(guest_host(list)));
}

} // namespace rc::padfx
