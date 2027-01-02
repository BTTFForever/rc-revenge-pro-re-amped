// The connection of an online game (MULTIPLAYER_DESIGN.md, section 4): plain UDP, one PC the host, every other PC talks to the
// host alone. Knows nothing of the game: a lobby (who is here, the race's settings), and in a race each player's inputs by tick.
//
// Everything that arrives is treated as hostile: fixed sizes, checked ranges, no files, names cut to length and plain letters.
// Everything is sent again until it is known to have arrived, so a lost packet costs a little time and nothing else.
// A thread of its own receives and sends, so the others hear from a PC that is loading a level. All calls are safe from any thread.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace rc::net {

inline constexpr int kPeople = 8, kPerPc = 4, kNameBytes = 12;
inline constexpr uint16_t kPort = 5510;

// What one player does in one tick.
struct Drive
{
    uint32_t bits = 0;      // ePlayerInput's bits (the lowest 24), and the flags below
    int8_t sticks[4] = {};  // left x, y, right x, y
};
inline constexpr uint32_t kGone = 1u << 31;     // the player left: the computer drives from this tick on (the host says so)
inline constexpr uint32_t kThrottle = 1u << 30; // the right stick's y is an analog throttle
inline constexpr uint32_t kReady = 1u << 29;    // the camera's flight over the start is over, or was skipped

struct Person
{
    uint8_t pc = 0, seat = 0; // whose PC (0 the host's), and which of its players
    uint8_t car = 1;
    uint8_t ready = 0;
    char name[kNameBytes + 1] = {};
};
struct Config // the host's choices
{
    uint8_t level = 1, laps = 3, cars = 8, pickups = 1, reverse = 0, mirror = 0;
};
enum class Phase : uint8_t { Off, Joining, Lobby, Race, Failed };
enum class Why : uint8_t { None, NoAnswer, Full, OtherBuild, OtherDisc, InRace, HostLeft, Lost, Left, NoSocket, BadAddress, HostStuck };

struct View // a copy of where things stand
{
    Phase phase = Phase::Off;
    Why why = Why::None;
    bool host = false;
    int pc = 0;
    int people = 0;
    Person person[kPeople];
    Config config;
    uint32_t seed = 0;
    uint16_t race = 0; // counts the races of this session
    int delay = 0;     // ticks between a press and its use
};

// This PC's players, for host() and join(), and for changes in the lobby.
struct Seat
{
    std::string name;
    uint8_t car = 1;
    bool ready = false;
};

uint16_t port(); // kPort, or RC_NET_PORT (a test aid)
bool host(uint16_t port, uint64_t build, uint8_t disc, const Seat *seats, int count);
bool join(const std::string &address, uint64_t build, uint8_t disc, const Seat *seats, int count); // "192.168.1.20" or "name:5510"
void leave();                                // tells the others
View view();
void setSeats(const Seat *seats, int count); // in the lobby
void setConfig(const Config &config);        // the host
bool start();                                // the host: everyone in the lobby to the race. False if not in the lobby
void backToLobby();                          // the host, after the race; a guest's own race is over (it waits for the host's lobby)

// In a race. give(): this PC's players' inputs for `tick`, in order from 0. take(): everyone's for `tick`; false while some are missing.
void give(uint32_t tick, const Drive *drives, int count);
bool take(uint32_t tick, Drive (&drives)[kPeople]);
int waitingFor(uint32_t tick);       // the first player whose inputs for it are missing, -1 none
bool gone(int player, uint32_t tick); // the computer drives them by then
// How many ticks this PC is ahead of the host (negative: behind), as well as it is known; 0 on the host.
float ahead();
// The state's checksum every kCheckEvery ticks; the host compares. differs(): the first tick at which two PCs disagreed, 0 never.
inline constexpr uint32_t kCheckEvery = 64;
void check(uint32_t tick, uint32_t hash);
uint32_t differs();

struct Stats { uint32_t sent = 0, received = 0, bad = 0; int rtt = 0; }; // rtt: ms, to the host or to the slowest guest
Stats stats();

// Games on the home network. find(true) every frame while a page shows them, find(false) when it closes.
struct Found
{
    uint32_t session = 0;
    std::string address, name; // the host's first player
    int people = 0;
    bool racing = false;
};
void find(bool on);
std::vector<Found> found();
std::vector<std::string> addresses(); // this PC's
int pingOf(int pc);

} // namespace rc::net
