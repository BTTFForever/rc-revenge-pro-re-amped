// Controller effects, the game's side (rc_padfx.h, CONTROLLER_FX_DESIGN.md). Batch 1: the light bar.
//
// Once a logic frame the game's state is read for each human player and turned into the colour its controller shows
// (ps2_padfx::setLight), and changes seen since the last frame into one-off flashes. Everything is polled, not hooked
// into the game's code, so the game runs exactly as before: a pickup is the spin of a collected pickup ending
// (_sObject.pickupSpinning back to 0, as VfxHandler_SpinPickup does when it hands the weapon over), a hit is
// weaponAffect going from 0 to a weapon (WeaponHitCar and the weapons' own updates set it to the weapon's number) or
// skidOil being set (an oil slick), a lap is carAI.iLapsCompleted growing (AINodeUpdateFinishDistance), the start
// lights are hudVarG.iReadySteadyGo (HudTask: 5 before the count, 4..1 a light each second, 0 racing), boost is the
// physics' powerUpCounter. The one hook is menuSelect (amenu::sfxSelect), which only reads the menu's pad mask (as
// the frame began) and lastHitPadG.
//
// Player n is pad port n-1 (as the game's own vibration); the runtime sends a port's colour to the gamepad that plays
// that port's rumble.
#include "rc_padfx.h"
#include "rc_decomp.h"
#include "rc_settings.h"

#include "runtime/ps2_padfx.h"

#include <cstdio>
#include <cstdlib>

namespace rc::padfx {

namespace {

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

uint32_t carColour(int type, bool alt)
{
    if (type > OBJECT_TYPE_ROCKETCAR)
        type -= OBJECT_TYPE_ROCKETCAR; // a boat: its car's
    if (type < OBJECT_TYPE_BADDRC || type > OBJECT_TYPE_ROCKETCAR)
        return kMenuColour;
    return (alt ? kAltColour : kCarColour)[type - 1];
}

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

void event(int port, const char *what, int value)
{
    if (logOn())
        std::fprintf(stderr, "[padfx] port %d event: %s %d\n", port + 1, what, value);
}

void racePort(int port, const _sObject &car, bool alt)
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
    uint32_t base = carColour(car.pDef ? static_cast<int>(car.pDef->type) : 0, alt);
    const char *reason = alt ? "car, alternative paint" : "car";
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
        const ptr32<_sObject> p = objects.list[port];
        if (p && ((port < m.noHuman && p->playerType == port) || (demo && port == 0)))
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
        // Player 2 in the same car as player 1 drives it in the alternative paint.
        const bool alt = port == 1 && cars[0] && cars[0]->pDef && cars[1]->pDef
                         && cars[0]->pDef->type == cars[1]->pDef->type;
        racePort(port, *cars[port], alt);
    }
}

void front()
{
    for (Seen &s : g_seen)
        s = Seen{};
    const mainClass &m = G(mainVarG);
    int carPort = -1, carType = 0;
    if (const ptr32<sMenuSystem> ms = G(pMenuSystemG); ms)
        if (const ptr32<sAMenuHeader> menu = ms->pActiveMenu; menu && (menu->moreFlags & 0x20u) != 0)
        {
            // A car select page (ParseSelectionTags): its selection is player 1's (car1CarMenuPos) or player 2's
            // (car2CarMenuPos; 1 and 2 before it is set up), and p1Car / p2Car follow the carousel.
            const uint32_t which = menu->pSelection.address;
            carPort = which == 2 || which == guest_addr(&m.car2CarMenuPos) ? 1 : 0;
            carType = carPort ? m.p2Car : m.p1Car;
        }
    for (int port = 0; port < ps2_padfx::kPorts; ++port)
    {
        if (port == carPort && carType >= OBJECT_TYPE_BADDRC && carType <= OBJECT_TYPE_ROCKETCAR)
            ps2_padfx::setLight(port, carColour(carType, false), 0, kCarSelect[carType - 1]);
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

} // namespace

void frame(Where where)
{
    g_menuPads = activeMenuPads();
    ps2_padfx::setLightEnabled(settings::get().lightBar);
    if (where == Where::Race)
        race();
    else
        front();
}

void menuSelect()
{
    // A page only one pad drives (player 1's or player 2's car select) is that pad's; otherwise the pad that pressed
    // last (lastHitPadG, which the menu code sets only for some of its presses).
    const uint32_t pads = g_menuPads;
    const int port = pads == 0x08u ? 1 : pads == 0x80u ? 0 : G(lastHitPadG) == 1 ? 1 : 0;
    ps2_padfx::flash(port, kWhite, 120, "confirm");
}

} // namespace rc::padfx
