// Online races (rc_online.h).
#include "rc_online.h"

#include "rc_cars.h"
#include "rc_decomp.h"
#include "rc_disc.h"
#include "rc_players.h"
#include "runtime/ps2_test_clock.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <thread>
#include <vector>

namespace ps2_host_input { void requestLiveQuit(); } // the runtime's

namespace rc {
net::Drive RcReadDrive(int pad); // ai.cpp: what a pad here asks of its car
net::Drive RcTestPerson(int player, uint32_t seed); // ai.cpp (a test aid)
void RcTestArm(uint32_t tick);                         // (every weapon in turn for everyone)
bool RcPadHasMenu(int pad);      // main2.cpp: its player has the pause menu
bool RcFlyingBy();               // camera.cpp: the first picture still flies over the start
void RcStartCountdown();         // camera.cpp
void RcComputerDrives(int player); // ai.cpp
void RcCarStateHash(uint32_t &place, uint32_t &all); // gametask.cpp
void RcCarBlocks(std::vector<uint32_t> &out);        // gametask.cpp (a test aid)
uint32_t &randState();
} // namespace rc

namespace rc::online {

namespace {
using Clock = ps2x::testclock::Clock;
constexpr uint64_t kTickUs = 16683; // 59.94 Hz, the logic tick (rc_frame_tick.cpp)
constexpr int kMostTicks = 8;       // in one pass

bool g_on = false;
net::View g_race; // as it was agreed
int g_here[net::kPerPc] = {}, g_locals = 1;

bool g_racing = false;
uint32_t g_ticks = 0;
net::Drive g_drives[net::kPeople];

// the clock of an online race
bool g_clock = false, g_simulates = true;
Clock::time_point g_next{}, g_last{}, g_waitFrom{}, g_menuAt{};
bool g_waiting = false;
Clock::time_point g_passAt{};
float g_passMs = 0.0f; // how long a pass takes here
int g_extra = 0;
uint32_t g_given = 0; // ticks at which this PC's inputs were read
bool g_skip = false, g_started = false;
unsigned g_gone = 0;
double g_waitedMs = 0.0, g_longestMs = 0.0;
uint32_t g_waits = 0;
std::array<std::pair<uint32_t, int>, net::kPeople> g_lines{}; // the results' lines: the menu item, its player

int envInt(const char *name, int fallback)
{
    const char *v = std::getenv(name);
    return v && *v ? std::atoi(v) : fallback;
}
// Test aids for a race that came out differently on two PCs. RC_TEST_RECORD=<path>: what everyone asked at every tick goes to
// <path>.drives when the race ends or differs, and the cars of the last ticks to <path>.cars when it differs.
// RC_TEST_REPLAY=<a .drives file>: the race gets those inputs (with the same track, cars and seed: the log has them).
struct Record
{
    const char *path = std::getenv("RC_TEST_RECORD");
    std::vector<net::Drive> drives, replay;
    std::array<std::vector<uint32_t>, 256> cars; // of the last ticks, each after the tick and the two random numbers
    bool written = false;
    Record()
    {
        if (const char *v = std::getenv("RC_TEST_REPLAY"); v && *v)
        {
            std::ifstream file(v, std::ios::binary);
            net::Drive d;
            while (file.read(reinterpret_cast<char *>(&d), sizeof d))
                replay.push_back(d);
            std::fprintf(stderr, "[online] replaying %zu ticks\n", replay.size() / net::kPeople);
        }
    }
    void save()
    {
        if (path && *path)
            std::ofstream(std::string(path) + ".drives", std::ios::binary).write(reinterpret_cast<const char *>(drives.data()), static_cast<std::streamsize>(drives.size() * sizeof(net::Drive)));
    }
    void saveCars()
    {
        std::ofstream file(std::string(path) + ".cars", std::ios::binary);
        for (const auto &c : cars)
        {
            const uint32_t words = static_cast<uint32_t>(c.size());
            file.write(reinterpret_cast<const char *>(&words), 4).write(reinterpret_cast<const char *>(c.data()), words * 4);
        }
    }
};
Record &record() { static Record r; return r; }

bool raceOver() { return static_cast<uint32_t>(G(mainVarG).status) == 0x20u; } // everyone is home: nothing anyone presses matters

} // namespace

// The program file's own checksum: only the same build runs the same race.
uint64_t build()
{
    static const uint64_t value = []
    {
        char path[MAX_PATH] = {};
        GetModuleFileNameA(nullptr, path, MAX_PATH);
        std::ifstream file(path, std::ios::binary);
        std::vector<char> data(1 << 20);
        uint64_t h = 14695981039346656037ull;
        while (file.read(data.data(), static_cast<std::streamsize>(data.size())), file.gcount() > 0)
            for (std::streamsize i = 0; i < file.gcount(); ++i)
                h = (h ^ static_cast<uint8_t>(data[static_cast<size_t>(i)])) * 1099511628211ull;
        return h;
    }();
    return value;
}

bool on() { return g_on; }
int locals() { return g_locals; }
int playerAt(int view) { return g_here[std::clamp(view, 0, g_locals - 1)]; }
int viewOf(int player)
{
    for (int v = 0; v < g_locals; ++v)
        if (g_here[v] == player)
            return v;
    return -1;
}
std::string nameOf(int player)
{
    if (player < 0 || player >= g_race.people)
        return {};
    const char *name = g_race.person[player].name;
    return *name ? name : "P" + std::to_string(player + 1);
}
uint32_t seed() { return g_race.seed; }

// RandomGetND: the game calls it "non-deterministic" and carries it on from whatever came before, but it decides things: when the
// computer fires a bouncy bomb, how many rockets a pickup holds, the swapped steering, when the pickups start.
void seedRace()
{
    if (!g_on)
        return;
    std::fprintf(stderr, "[online] the second random sequence stood at %08x\n", static_cast<uint32_t>(G(randomVarG).seedND));
    if (const int test = envInt("RC_NET_SEED2", 1); test != 0) // test aids: 0 leaves it as it was, others start it elsewhere
        G(randomVarG).seedND = (g_race.seed ^ 0x5bd1e995u) + static_cast<uint32_t>(test - 1);
}

void setUpRace()
{
    g_race = net::view();
    g_on = g_race.phase == net::Phase::Race;
    g_locals = 0;
    for (int i = 0; i < g_race.people && g_locals < net::kPerPc; ++i)
        if (g_race.person[i].pc == g_race.pc)
            g_here[g_locals++] = i;
    if (g_locals == 0)
        g_on = false, g_locals = 1;
    g_cleanStack = g_on && envInt("RC_NET_CLEAN", 1) != 0;
    // (Test aids: 0 leaves it as it was; 2 fills it with something else, so that against a PC with 1 whatever reads it shows.)
    g_stackFill = envInt("RC_NET_CLEAN", 1) == 2 ? 0x42c842c8u : 0u; // 100.13 as a float, 17096 as a short
    if (!g_on)
        return;
    mainClass &m = G(mainVarG);
    const net::Config &c = g_race.config;
    m.level = c.level;
    m.noHuman = static_cast<uint8>(g_race.people);
    m.noAI = static_cast<uint8>(c.cars - g_race.people);
    m.iNumberOfLaps = c.laps;
    m.pickupsOnOff = c.pickups;
    m.reverseModeOnOff = c.reverse;
    m.mirrorModeOnOff = c.mirror;
    m.splitScreen = g_locals > 1 ? 1 : 0;
    m.raceType = g_locals > 1 ? 0x10000200u : 0x100001fcu;
    m.cupRaceNo = 0;
    G(frontEndVarG).cup = 0;
    m.toDo = static_cast<eMainToDo>(3);
    m.status = static_cast<eMain>(1);
}

void setUpCars()
{
    if (!g_on)
        return;
    bool used[20] = {};
    uint32_t dice = g_race.seed | 1u;
    for (int i = 0; i < g_race.config.cars; ++i)
    {
        int type;
        if (i < g_race.people)
            type = g_race.person[i].car;
        else
            do
            {
                dice = dice * 1664525u + 1013904223u;
                type = static_cast<int>((dice >> 16) % 19u) + 1;
            } while (used[type]);
        used[type] = true;
        G(carListVarG).car[i].type = static_cast<eObjectType>(type);
    }
}

bool testWanted()
{
    static const bool wanted = std::getenv("RC_NET") != nullptr;
    return wanted;
}

void testLobby()
{
    const std::string how = std::getenv("RC_NET");
    const auto pause = [] { std::this_thread::sleep_for(std::chrono::milliseconds(10)); };
    g_on = false;
    if (net::view().phase == net::Phase::Off)
    {
        net::Seat seats[net::kPerPc];
        const int count = std::clamp(envInt("RC_NET_SEATS", 1), 1, net::kPerPc), car = envInt("RC_NET_CAR", how == "host" ? 1 : 5);
        for (int i = 0; i < count; ++i)
            seats[i] = {(how == "host" ? "Host " : "Guest ") + std::to_string(i + 1), static_cast<uint8_t>(car + i), true};
        const uint16_t port = net::port();
        if (how == "host")
            net::host(port, build(), disc::europe() ? 1 : 0, seats, count);
        else // (the host may be started after this one)
            while (net::join(how.substr(how.find(':') + 1), build(), disc::europe() ? 1 : 0, seats, count))
            {
                while (net::view().phase == net::Phase::Joining)
                    pause();
                if (net::view().why != net::Why::NoAnswer)
                    break;
            }
    }
    net::Config c;
    c.level = static_cast<uint8_t>(std::max(envInt("RC_BOOT_LEVEL", 1), 1));
    c.laps = static_cast<uint8_t>(envInt("RC_BOOT_LAPS", 3));
    c.cars = static_cast<uint8_t>(envInt("RC_NET_CARS", 8));
    c.reverse = envInt("RC_NET_REVERSE", 0) != 0;
    c.mirror = envInt("RC_NET_MIRROR", 0) != 0;
    net::backToLobby();
    for (;;)
    {
        const net::View v = net::view();
        if (v.phase == net::Phase::Race && v.race != g_race.race)
            break;
        if (v.phase == net::Phase::Failed || v.phase == net::Phase::Off)
        {
            std::fprintf(stderr, "[online] no game: %d\n", static_cast<int>(v.why));
            net::leave();
            ps2_host_input::requestLiveQuit(); // (the test is over)
            std::this_thread::sleep_for(std::chrono::seconds(1));
            return;
        }
        if (v.host && v.phase == net::Phase::Lobby && v.people >= envInt("RC_NET_PEOPLE", 2))
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(500)); // (the round trip is known by then)
            net::setConfig(c);
            net::start();
        }
        pause();
    }
    setUpRace();
}

bool tickClock()
{
    static const bool test = [] { const char *v = std::getenv("RC_TICK_CLOCK"); return v && *v && *v != '0'; }();
    return test || g_on;
}

void raceBegin()
{
    g_racing = tickClock();
    g_ticks = g_given = 0;
    g_clock = g_waiting = g_skip = g_started = false;
    g_simulates = true;
    g_extra = 0;
    g_gone = 0;
    g_waits = 0;
    g_lines = {};
    g_waitedMs = g_longestMs = 0.0;
    g_passAt = {};
    g_passMs = 0.0f;
    for (net::Drive &d : g_drives)
        d = net::Drive{};
    Record &r = record();
    r.drives.clear();
    for (auto &c : r.cars)
        c.clear();
    r.written = false;
    if (g_on && r.path)
    {
        std::fprintf(stderr, "[online] recording: level %d laps %d cars %d pickups %d reverse %d mirror %d seed %u, people's cars", g_race.config.level, g_race.config.laps,
                     g_race.config.cars, g_race.config.pickups, g_race.config.reverse, g_race.config.mirror, g_race.seed);
        for (int i = 0; i < g_race.people; ++i)
            std::fprintf(stderr, " %d", g_race.person[i].car);
        std::fprintf(stderr, "\n");
    }
}

static void report()
{
    const net::Stats s = net::stats();
    std::fprintf(stderr, "[online] tick %u: waited %u times, %.0f ms in all, %.0f at most; %u packets sent, %u received, round trip %d ms, ahead %.1f, %.1f ms a pass\n",
                 g_ticks, g_waits, g_waitedMs, g_longestMs, s.sent, s.received, s.rtt, static_cast<double>(net::ahead()), static_cast<double>(g_passMs));
}

void raceEnd()
{
    if (g_on && g_racing && envInt("RC_NET_LOG", 0) != 0)
        report();
    if (g_on && g_racing)
        record().save();
    g_racing = false;
    if (g_on)
        net::backToLobby();
    g_on = g_cleanStack = false;
}

static void readPads()
{
    net::Drive drives[net::kPerPc];
    for (int v = 0; v < g_locals; ++v)
    {
        if (!RcPadHasMenu(v))
            drives[v] = RcReadDrive(v);
        // RC_TEST_PERSON=<n> (a test aid): a driver who presses every button, by the same way as a pad's presses.
        if (static const int person = envInt("RC_TEST_PERSON", 0); person != 0)
            drives[v] = RcTestPerson(g_here[v], static_cast<uint32_t>(person));
        if (g_skip || !RcFlyingBy())
            drives[v].bits |= net::kReady;
    }
    net::give(g_given++, drives, g_locals);
}

bool due()
{
    const Clock::time_point now = Clock::now();
    if (!g_clock)
    {
        g_clock = true;
        g_next = g_last = now;
    }
    if (g_passAt != Clock::time_point{})
        g_passMs += (std::min(std::chrono::duration<float, std::milli>(now - g_passAt).count(), 250.0f) - g_passMs) * 0.1f;
    g_passAt = now;
    bool read = false;
    const auto snapshot = [&read] { if (!read) guest_call(sym::InputSnapshot); read = true; };
    int count = 0;
    const bool alone = raceOver() || over(); // what the others press no longer matters
    const float off = alone ? 0.0f : std::clamp(net::ahead(), -4.0f, 4.0f);
    static const float speed = static_cast<float>(std::clamp(envInt("RC_NET_SPEED", 1), 1, 8)); // a test aid: the race sooner over
    const auto period = std::chrono::microseconds(static_cast<int64_t>(static_cast<float>(kTickUs) / speed * (1.0f + off * 0.0125f)));
    while (now >= g_next && count < kMostTicks)
    {
        const uint32_t tick = g_ticks + static_cast<uint32_t>(count);
        if (!alone)
        {
            snapshot();
            if (g_given <= tick)
                readPads();
            if (net::waitingFor(tick) >= 0)
            {
                if (!g_waiting)
                    g_waiting = true, g_waitFrom = g_menuAt = now, ++g_waits;
                break;
            }
        }
        if (g_waiting)
        {
            const double ms = std::chrono::duration<double, std::milli>(now - g_waitFrom).count();
            g_waitedMs += ms;
            g_longestMs = std::max(g_longestMs, ms);
            g_waiting = false;
        }
        ++count;
        g_last = g_next;
        g_next += period;
    }
    if (now - g_next > std::chrono::milliseconds(250)) // too far behind to make up: the others slow down for this PC
        g_next = now - std::chrono::milliseconds(50);
    if (g_waiting && now - g_next > std::chrono::milliseconds(20))
        g_next = now - std::chrono::milliseconds(20);
    // A PC that draws fewer pictures than there are ticks reads its pads once for several: it gives the ones until its next pass
    // now, or everybody would wait for them.
    if (!alone && read)
        for (int k = std::min(static_cast<int>(g_passMs * 1000.0f / static_cast<float>(kTickUs) - 0.2f), 6); k > 0 && g_given < g_ticks + static_cast<uint32_t>(count + k); )
            readPads();
    g_extra = std::max(count - 1, 0);
    g_simulates = count > 0;
    if (count > 0)
    {
        snapshot();
        return true;
    }
    // A long wait: the menus still answer, so that a player can leave.
    if (g_waiting && now - g_waitFrom > std::chrono::milliseconds(500) && now - g_menuAt > std::chrono::microseconds(kTickUs))
    {
        g_menuAt = now;
        snapshot();
        return true;
    }
    return false;
}

bool simulates() { return g_simulates; }
int extraTicks() { return g_extra; }
float blend()
{
    return std::clamp(std::chrono::duration<float, std::micro>(Clock::now() - g_last).count() / static_cast<float>(kTickUs), 0.0f, 1.0f);
}

void tick()
{
    if (g_on)
    {
        if (raceOver() || over() || !net::take(g_ticks, g_drives))
            for (net::Drive &d : g_drives)
                d.bits &= net::kGone, d.sticks[0] = d.sticks[1] = d.sticks[2] = d.sticks[3] = 0;
        Record &r = record();
        if (const size_t at = static_cast<size_t>(g_ticks) * net::kPeople; at + net::kPeople <= r.replay.size())
            std::copy_n(r.replay.begin() + static_cast<std::ptrdiff_t>(at), net::kPeople, g_drives);
        if (r.path)
            r.drives.insert(r.drives.end(), g_drives, g_drives + net::kPeople);
        if (static const int person = envInt("RC_TEST_PERSON", 0); person != 0 && g_ticks % 120 == 119)
            RcTestArm(g_ticks);
        for (int i = 0; i < g_race.people; ++i)
        {
            if ((g_drives[i].bits & net::kGone) != 0 && (g_gone & (1u << i)) == 0)
            {
                g_gone |= 1u << i;
                RcComputerDrives(i);
            }
            if ((g_drives[i].bits & net::kReady) != 0 && !g_started)
            {
                g_started = true;
                RcStartCountdown();
            }
        }
    }
    ++g_ticks;
    if (g_on && g_ticks % 600 == 0 && envInt("RC_NET_LOG", 0) != 0)
        report();
}

bool racing() { return g_racing; }
bool recording() { return g_on && record().path; }
uint32_t ticks() { return g_ticks; }
int32_t raceTime() { return static_cast<int32_t>(g_ticks * kTickUs / 1000u); }

void check()
{
    if (Record &r = record(); g_on && r.path && !r.written)
    {
        std::vector<uint32_t> &c = r.cars[g_ticks % r.cars.size()];
        c.assign({g_ticks, randState(), static_cast<uint32_t>(G(randomVarG).seed), static_cast<uint32_t>(G(randomVarG).seedND)});
        RcCarBlocks(c);
        static const bool every = envInt("RC_TEST_RECORD_ALL", 0) != 0; // every tick (about 9 KB each) to <path>.all
        if (every)
        {
            static std::ofstream all(std::string(r.path) + ".all", std::ios::binary);
            const uint32_t words = static_cast<uint32_t>(c.size());
            all.write(reinterpret_cast<const char *>(&words), 4).write(reinterpret_cast<const char *>(c.data()), words * 4);
        }
        if (g_ticks % 300 == 0)
            r.save();
        if (net::differs() != 0)
            r.written = true, r.saveCars(), r.save();
    }
    if (!g_on || raceOver() || g_ticks % net::kCheckEvery != 0)
        return;
    uint32_t place = 0, all = 0;
    RcCarStateHash(place, all);
    net::check(g_ticks, ((place ^ randState()) * 16777619u ^ G(randomVarG).seed) * 16777619u ^ G(randomVarG).seedND);
}

const net::Drive &drive(int player) { return g_drives[player & 7]; }
bool gone(int player) { return player >= 0 && player < net::kPeople && (g_gone & (1u << player)) != 0; }
void skipFlyBy() { g_skip = true; }
void quit() { net::leave(); }
bool over()
{
    const net::Phase p = net::view().phase;
    return p == net::Phase::Failed || p == net::Phase::Off;
}

void markLine(uint32_t item, int player) { g_lines[static_cast<size_t>(player) % g_lines.size()] = {item, player}; }
int lineOf(uint32_t item)
{
    if (g_on)
        for (const auto &[at, player] : g_lines)
            if (at == item)
                return player;
    return -1;
}

std::string message()
{
    if (!g_on)
        return {};
    if (g_waiting && Clock::now() - g_waitFrom > std::chrono::milliseconds(600))
        if (const int who = net::waitingFor(g_ticks); who >= 0)
            return "Waiting for " + nameOf(who);
    if (net::differs() != 0)
        return "The PCs disagree about this race";
    return {};
}

} // namespace rc::online
