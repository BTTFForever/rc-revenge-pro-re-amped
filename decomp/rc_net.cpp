// The connection of an online game (rc_net.h).
#include "rc_net.h"
#include "ps2_host_platform.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <random>
#include <thread>
#include <utility>
#include <vector>

namespace rc::net {

namespace {

using Clock = std::chrono::steady_clock;

constexpr uint32_t kMagic = 0x4e4f4352u; // "RCON"
constexpr uint8_t kProtocol = 1;
constexpr size_t kPacket = 1200;    // fits any usual connection whole
constexpr uint32_t kRing = 1024;    // ticks of inputs kept
constexpr uint32_t kAheadMax = 512; // inputs further ahead than this are refused
constexpr int64_t kSilence = 8000;  // ms without a word: the other is gone
constexpr int64_t kStuckLoading = 120000, kStuck = 20000; // ms everyone waits for one player's inputs before the computer takes over
enum Type : uint8_t { TJoin = 1, TRefuse, TLobby, TStatus, TRace, TLeave, TFind, TFound };

int64_t nowMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count(); }

struct Writer
{
    uint8_t data[kPacket + 64];
    size_t size = 0;
    template <typename T>
    void put(T v)
    {
        if (size + sizeof v <= sizeof data)
            std::memcpy(data + size, &v, sizeof v), size += sizeof v;
    }
    void bytes(const void *p, size_t n)
    {
        if (size + n <= sizeof data)
            std::memcpy(data + size, p, n), size += n;
    }
};
struct Reader
{
    const uint8_t *data;
    size_t size, at = 0;
    bool ok = true;
    template <typename T>
    T get()
    {
        T v{};
        if (at + sizeof v > size)
            ok = false;
        else
            std::memcpy(&v, data + at, sizeof v), at += sizeof v;
        return v;
    }
    void bytes(void *p, size_t n)
    {
        if (at + n > size)
            ok = false, std::memset(p, 0, n);
        else
            std::memcpy(p, data + at, n), at += n;
    }
};

void cleanName(char (&name)[kNameBytes + 1])
{
    name[kNameBytes] = 0;
    size_t n = 0;
    for (const char c : std::string(name))
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == ' ' || c == '-' || c == '.')
            name[n++] = c;
    std::memset(name + n, 0, sizeof name - n);
}

struct Peer // the other PCs: a guest has one (the host)
{
    sockaddr_in address{};
    uint64_t nonce = 0;
    int pc = 0;
    int64_t heard = 0;
    uint32_t has = 0;     // it has everyone's inputs before this tick
    uint32_t tick = 0;    // where its race is, as it said
    int64_t tickAt = 0;   // when it said so
    uint32_t stamp = 0;   // its clock then, for it to measure the round trip
    int64_t stampAt = 0;
    int rtt = -1, uneven = 0; // and how much it varies
    uint32_t checkTick = 0, check = 0;
};

struct State
{
    SOCKET socket = INVALID_SOCKET;
    std::thread thread;
    std::atomic<bool> stop{false};
    uint32_t session = 0;
    uint64_t build = 0, nonce = 0;
    uint8_t disc = 0;
    View v;
    std::vector<Seat> seats; // this PC's
    std::vector<Peer> peers;
    sockaddr_in hostAddress{};
    int64_t joinSince = 0, sentAt = 0;
    bool raceDone = false; // this PC's race is over (a guest waits for the lobby)
    // the race
    std::array<std::array<Drive, kRing>, kPeople> drives{};
    std::array<uint32_t, kPeople> have{};   // ticks of inputs known, without a gap
    std::array<uint32_t, kPeople> goneAt{}; // 0: here
    uint32_t tick = 0;                      // the tick the race runs next
    int64_t waitSince = 0;
    bool dirty = false; // something new to send at once
    std::deque<std::pair<uint32_t, uint32_t>> checks; // this PC's
    uint32_t lastCheckTick = 0, lastCheck = 0, differs = 0;
    Stats stats;
    // test aids: RC_NET_LAG=<ms> (one way, on what is sent), RC_NET_JITTER=<ms>, RC_NET_LOSS=<percent>
    int lag = 0, jitter = 0, loss = 0;
    std::minstd_rand dice{1};
    struct Late { int64_t at; sockaddr_in to; std::vector<uint8_t> data; };
    std::vector<Late> late;
};

std::mutex g_mutex;
State *g = nullptr; // null: off. Guarded by g_mutex; the thread has its own pointer
View g_last;        // what view() says while off (why it ended)

int envInt(const char *name, int fallback)
{
    const char *v = std::getenv(name);
    return v && *v ? std::atoi(v) : fallback;
}
bool logOn()
{
    static const bool on = envInt("RC_NET_LOG", 0) != 0;
    return on;
}

void raw(State &s, const sockaddr_in &to, const uint8_t *data, size_t size)
{
    ::sendto(s.socket, reinterpret_cast<const char *>(data), static_cast<int>(size), 0, reinterpret_cast<const sockaddr *>(&to), sizeof to);
}
void send(State &s, const sockaddr_in &to, const Writer &w)
{
    ++s.stats.sent;
    if (s.loss > 0 && static_cast<int>(s.dice() % 100u) < s.loss)
        return;
    if (s.lag > 0 || s.jitter > 0)
    {
        const int64_t at = nowMs() + s.lag + (s.jitter > 0 ? static_cast<int64_t>(s.dice() % static_cast<unsigned>(s.jitter + 1)) : 0);
        s.late.push_back({at, to, std::vector<uint8_t>(w.data, w.data + w.size)});
        return;
    }
    raw(s, to, w.data, w.size);
}
Writer begin(const State &s, Type type)
{
    Writer w;
    w.put(kMagic);
    w.put(kProtocol);
    w.put(static_cast<uint8_t>(type));
    w.put(s.session);
    w.put(static_cast<uint8_t>(s.v.pc));
    return w;
}

void fail(State &s, Why why)
{
    s.v.phase = Phase::Failed;
    s.v.why = why;
    if (logOn())
        std::fprintf(stderr, "[net] over: %d\n", static_cast<int>(why));
}

void putSeats(Writer &w, const State &s)
{
    w.put(static_cast<uint8_t>(s.seats.size()));
    for (const Seat &seat : s.seats)
    {
        char name[kNameBytes + 1] = {};
        std::snprintf(name, sizeof name, "%s", seat.name.c_str());
        w.bytes(name, kNameBytes);
        w.put(seat.car);
        w.put(static_cast<uint8_t>(seat.ready));
    }
}
bool getSeats(Reader &r, std::array<Person, kPerPc> &people, int &count)
{
    count = r.get<uint8_t>();
    if (!r.ok || count < 1 || count > kPerPc)
        return false;
    for (int i = 0; i < count; ++i)
    {
        Person &p = people[static_cast<size_t>(i)];
        r.bytes(p.name, kNameBytes);
        cleanName(p.name);
        p.car = r.get<uint8_t>();
        p.car = static_cast<uint8_t>(std::clamp<int>(p.car, 1, 19));
        p.ready = r.get<uint8_t>() != 0 ? 1 : 0;
        p.seat = static_cast<uint8_t>(i);
    }
    return r.ok;
}

// A PC's players in the list: in place while their number is the same (so nobody else's number changes), else at its end.
void place(State &s, int pc, const std::array<Person, kPerPc> &people, int count)
{
    View &v = s.v;
    int found = 0, first = -1;
    for (int i = 0; i < v.people; ++i)
        if (v.person[i].pc == pc)
            first = first < 0 ? i : first, ++found;
    if (found != count)
    {
        int n = 0;
        for (int i = 0; i < v.people; ++i)
            if (v.person[i].pc != pc)
                v.person[n++] = v.person[i];
        first = n;
        v.people = n + count;
    }
    for (int i = 0; i < count; ++i)
    {
        v.person[first + i] = people[static_cast<size_t>(i)];
        v.person[first + i].pc = static_cast<uint8_t>(pc);
    }
}
void own(State &s)
{
    if (!s.v.host || s.v.phase != Phase::Lobby)
        return;
    std::array<Person, kPerPc> people{};
    for (size_t i = 0; i < s.seats.size(); ++i)
    {
        std::snprintf(people[i].name, sizeof people[i].name, "%s", s.seats[i].name.c_str());
        cleanName(people[i].name);
        people[i].car = static_cast<uint8_t>(std::clamp<int>(s.seats[i].car, 1, 19));
        people[i].ready = s.seats[i].ready ? 1 : 0;
        people[i].seat = static_cast<uint8_t>(i);
    }
    place(s, 0, people, static_cast<int>(s.seats.size()));
}

void sendLobby(State &s, const Peer &peer)
{
    Writer w = begin(s, TLobby);
    w.put(static_cast<uint8_t>(peer.pc));
    w.put(static_cast<uint8_t>(s.v.phase));
    w.put(s.v.race);
    w.put(s.v.seed);
    w.put(static_cast<uint8_t>(s.v.delay));
    w.put(s.v.config);
    w.put(static_cast<uint8_t>(s.v.people));
    for (int i = 0; i < s.v.people; ++i)
        w.put(s.v.person[i]);
    w.put(static_cast<uint32_t>(nowMs())); // comes back with its status
    send(s, peer.address, w);
}
void sendRefuse(State &s, const sockaddr_in &to, uint64_t nonce, Why why)
{
    Writer w = begin(s, TRefuse);
    w.put(nonce);
    w.put(static_cast<uint8_t>(why));
    send(s, to, w);
}

uint32_t known(const State &s, int player) { return s.goneAt[static_cast<size_t>(player)] != 0 ? UINT32_MAX : s.have[static_cast<size_t>(player)]; }

// A race packet: what this PC has, where it is, a checksum, and every input the other has not said it has.
void sendRace(State &s, Peer &peer)
{
    Writer w = begin(s, TRace);
    const int64_t now = nowMs();
    w.put(s.v.race);
    w.put(static_cast<uint32_t>(now)); // comes back with the next packet
    w.put(peer.stamp);
    w.put(static_cast<uint16_t>(peer.stampAt != 0 ? std::min<int64_t>(now - peer.stampAt, 60000) : 60000));
    uint32_t has = UINT32_MAX; // what the other need not send again: the inputs it is the source of
    for (int i = 0; i < s.v.people; ++i)
        if (s.v.host ? s.v.person[i].pc == peer.pc : s.v.person[i].pc != s.v.pc)
            has = std::min(has, known(s, i));
    w.put(has);
    w.put(s.tick);
    w.put(s.lastCheckTick);
    w.put(s.lastCheck);
    int senders = 0;
    std::array<bool, kPeople> mine{};
    for (int i = 0; i < s.v.people; ++i)
    {
        mine[static_cast<size_t>(i)] = s.v.host ? s.v.person[i].pc != peer.pc || s.goneAt[static_cast<size_t>(i)] != 0 : s.v.person[i].pc == s.v.pc;
        senders += mine[static_cast<size_t>(i)] ? 1 : 0;
    }
    const uint32_t room = senders > 0 ? static_cast<uint32_t>((kPacket - w.size - 1) / static_cast<size_t>(senders) - 6) / 8u : 0u;
    w.put(static_cast<uint8_t>(senders));
    for (int i = 0; i < s.v.people; ++i)
    {
        const size_t p = static_cast<size_t>(i);
        if (!mine[p])
            continue;
        const uint32_t end = s.have[p]; // (a gone player's last entry is the one that says so)
        const uint32_t first = std::min(std::max(peer.has, end > kRing / 2 ? end - kRing / 2 : 0u), end);
        const uint32_t n = std::min(end - first, room);
        w.put(static_cast<uint8_t>(i));
        w.put(first);
        w.put(static_cast<uint8_t>(n));
        for (uint32_t t = first; t < first + n; ++t)
            w.put(s.drives[p][t % kRing]);
    }
    send(s, peer.address, w);
}

void markGone(State &s, int player)
{
    const size_t p = static_cast<size_t>(player);
    if (s.goneAt[p] != 0)
        return;
    const uint32_t at = std::max<uint32_t>(s.have[p], 1u); // (tick 0 of the race is nobody's)
    if (s.have[p] == 0)
        s.drives[p][0] = Drive{};
    s.drives[p][at % kRing] = Drive{kGone, {}};
    s.have[p] = at + 1;
    s.goneAt[p] = at;
    s.dirty = true;
    if (logOn())
        std::fprintf(stderr, "[net] player %d is gone from tick %u\n", player + 1, at);
}

void dropPeer(State &s, size_t index, Why tell)
{
    const Peer peer = s.peers[index];
    if (tell != Why::None)
        sendRefuse(s, peer.address, peer.nonce, tell);
    s.peers.erase(s.peers.begin() + static_cast<std::ptrdiff_t>(index));
    if (s.v.phase == Phase::Race)
    {
        for (int i = 0; i < s.v.people; ++i)
            if (s.v.person[i].pc == peer.pc)
                markGone(s, i);
    }
    else
    {
        int n = 0;
        for (int i = 0; i < s.v.people; ++i)
            if (s.v.person[i].pc != peer.pc)
                s.v.person[n++] = s.v.person[i];
        s.v.people = n;
    }
}

void startRace(State &s)
{
    for (auto &d : s.drives)
        d.fill(Drive{});
    s.have.fill(0);
    s.goneAt.fill(0);
    s.tick = 0;
    s.waitSince = 0;
    s.raceDone = false;
    s.checks.clear();
    s.lastCheckTick = s.lastCheck = s.differs = 0;
    for (Peer &p : s.peers)
        p.has = p.tick = p.checkTick = p.check = p.stamp = 0, p.tickAt = p.stampAt = 0;
    // Before anyone's first input can be used nobody presses anything.
    for (int i = 0; i < s.v.people; ++i)
        s.have[static_cast<size_t>(i)] = static_cast<uint32_t>(s.v.delay);
    s.dirty = true;
}

void compare(State &s, const Peer &peer)
{
    if (peer.checkTick == 0 || s.differs != 0)
        return;
    for (const auto &[tick, hash] : s.checks)
        if (tick == peer.checkTick && hash != peer.check)
        {
            s.differs = tick;
            std::fprintf(stderr, "[net] the race differs on PC %d at tick %u: %08x here, %08x there\n", peer.pc, tick, hash, peer.check);
        }
}

bool same(const sockaddr_in &a, const sockaddr_in &b) { return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port; }

void onJoin(State &s, const sockaddr_in &from, Reader &r)
{
    const uint64_t nonce = r.get<uint64_t>(), build = r.get<uint64_t>();
    const uint8_t disc = r.get<uint8_t>();
    std::array<Person, kPerPc> people{};
    int count = 0;
    if (!s.v.host || !getSeats(r, people, count))
        return;
    for (Peer &p : s.peers)
        if (same(p.address, from) && p.nonce == nonce) // (it has not had the answer yet)
        {
            p.heard = nowMs();
            sendLobby(s, p);
            return;
        }
    if (build != s.build)
        return sendRefuse(s, from, nonce, Why::OtherBuild);
    if (disc != s.disc)
        return sendRefuse(s, from, nonce, Why::OtherDisc);
    if (s.v.phase != Phase::Lobby)
        return sendRefuse(s, from, nonce, Why::InRace);
    if (s.v.people + count > kPeople)
        return sendRefuse(s, from, nonce, Why::Full);
    Peer peer;
    peer.address = from;
    peer.nonce = nonce;
    peer.heard = nowMs();
    for (peer.pc = 1; std::any_of(s.peers.begin(), s.peers.end(), [&](const Peer &p) { return p.pc == peer.pc; });)
        ++peer.pc;
    s.peers.push_back(peer);
    place(s, peer.pc, people, count);
    s.dirty = true;
    if (logOn())
        std::fprintf(stderr, "[net] PC %d joined with %d\n", peer.pc, count);
}

void onLobby(State &s, const sockaddr_in &from, uint32_t session, Reader &r)
{
    if (s.v.host || s.v.phase == Phase::Failed || !same(from, s.hostAddress)) // (what is over stays over, though a packet comes late)
        return;
    const uint8_t pc = r.get<uint8_t>(), phase = r.get<uint8_t>();
    const uint16_t race = r.get<uint16_t>();
    const uint32_t seed = r.get<uint32_t>();
    const uint8_t delay = r.get<uint8_t>();
    Config c = r.get<Config>();
    const uint8_t people = r.get<uint8_t>();
    if (!r.ok || people < 1 || people > kPeople || pc == 0 || pc > kPeople || (phase != static_cast<uint8_t>(Phase::Lobby) && phase != static_cast<uint8_t>(Phase::Race)))
        return;
    std::array<Person, kPeople> list{};
    for (int i = 0; i < people; ++i)
    {
        Person &p = list[static_cast<size_t>(i)] = r.get<Person>();
        cleanName(p.name);
        p.car = static_cast<uint8_t>(std::clamp<int>(p.car, 1, 19));
        if (p.seat >= kPerPc || p.pc > kPeople)
            return;
    }
    c.level = static_cast<uint8_t>(std::clamp<int>(c.level, 1, 24));
    c.laps = static_cast<uint8_t>(std::clamp<int>(c.laps, 1, 9));
    c.cars = static_cast<uint8_t>(std::clamp<int>(c.cars, people, kPeople));
    c.pickups = c.pickups != 0, c.reverse = c.reverse != 0, c.mirror = c.mirror != 0;
    const uint32_t stamp = r.get<uint32_t>();
    if (!r.ok)
        return;
    s.peers[0].heard = nowMs();
    if (stamp != s.peers[0].stamp)
        s.peers[0].stamp = stamp, s.peers[0].stampAt = nowMs();
    View &v = s.v;
    const bool racing = phase == static_cast<uint8_t>(Phase::Race);
    if (v.phase == Phase::Race && ((racing && race == v.race) || race < v.race))
        return; // nothing changes in a race
    if (v.phase == Phase::Race && !s.raceDone)
        return; // this PC's race is still on; the lobby waits
    if (racing && race == v.race)
        return; // the one that is over here
    s.session = session;
    v.pc = pc;
    v.people = people;
    std::copy(list.begin(), list.end(), v.person);
    v.config = c;
    v.seed = seed;
    v.delay = std::clamp<int>(delay, 1, 30);
    v.race = race;
    v.phase = racing ? Phase::Race : Phase::Lobby;
    if (racing)
        startRace(s);
}

void roundTrip(Peer &peer, int sample)
{
    if (sample < 0 || sample >= 5000)
        return;
    if (peer.rtt < 0)
        peer.rtt = sample;
    peer.uneven = (peer.uneven * 7 + 2 * std::abs(sample - peer.rtt) + 4) / 8;
    peer.rtt = (peer.rtt * 7 + sample + 4) / 8;
}

void onStatus(State &s, Peer &peer, Reader &r)
{
    std::array<Person, kPerPc> people{};
    int count = 0;
    if (!getSeats(r, people, count))
        return;
    const uint32_t echo = r.get<uint32_t>();
    const uint16_t held = r.get<uint16_t>();
    if (!r.ok || s.v.phase != Phase::Lobby)
        return;
    if (echo != 0 && held < 60000)
        roundTrip(peer, static_cast<int>(static_cast<uint32_t>(nowMs()) - echo) - held);
    int others = 0;
    for (int i = 0; i < s.v.people; ++i)
        others += s.v.person[i].pc != peer.pc ? 1 : 0;
    if (others + count <= kPeople)
        place(s, peer.pc, people, count);
}

void onRace(State &s, Peer &peer, Reader &r)
{
    const uint16_t race = r.get<uint16_t>();
    const uint32_t stamp = r.get<uint32_t>(), echo = r.get<uint32_t>();
    const uint16_t held = r.get<uint16_t>();
    const uint32_t has = r.get<uint32_t>(), tick = r.get<uint32_t>(), checkTick = r.get<uint32_t>(), check = r.get<uint32_t>();
    const uint8_t senders = r.get<uint8_t>();
    if (!r.ok || s.v.phase != Phase::Race || race != s.v.race || senders > kPeople)
        return;
    const int64_t now = nowMs();
    if (static_cast<int32_t>(stamp - peer.stamp) >= 0 || peer.stampAt == 0)
    {
        peer.stamp = stamp;
        peer.stampAt = now;
        peer.tick = tick;
        peer.tickAt = now;
    }
    if (echo != 0 && held < 60000)
    {
        roundTrip(peer, static_cast<int>(static_cast<uint32_t>(now) - echo) - held);
    }
    if (has > peer.has && has <= *std::max_element(s.have.begin(), s.have.end())) // (not more than there is)
        peer.has = has;
    if (checkTick > peer.checkTick)
    {
        peer.checkTick = checkTick;
        peer.check = check;
        compare(s, peer);
    }
    for (int k = 0; k < senders; ++k)
    {
        const uint8_t who = r.get<uint8_t>();
        const uint32_t first = r.get<uint32_t>();
        const uint8_t n = r.get<uint8_t>();
        const bool theirs = who < s.v.people && (s.v.host ? s.v.person[who].pc == peer.pc : true);
        for (uint32_t t = first; t - first < n; ++t)
        {
            Drive d = r.get<Drive>();
            if (!r.ok || !theirs)
                return;
            uint32_t &have = s.have[who];
            if (t != have || s.goneAt[who] != 0 || t >= s.tick + kAheadMax)
                continue;
            if (s.v.host)
                d.bits &= ~kGone; // only the host says who is gone
            s.drives[who][t % kRing] = d;
            ++have;
            if ((d.bits & kGone) != 0)
                s.goneAt[who] = t;
            if (s.v.host)
                s.dirty = true; // on to the others at once
        }
    }
}

void receive(State &s, const sockaddr_in &from, const uint8_t *data, size_t size)
{
    Reader r{data, size};
    const uint32_t magic = r.get<uint32_t>();
    const uint8_t protocol = r.get<uint8_t>(), type = r.get<uint8_t>();
    const uint32_t session = r.get<uint32_t>();
    r.get<uint8_t>();
    if (!r.ok || magic != kMagic)
    {
        ++s.stats.bad;
        return;
    }
    ++s.stats.received;
    if (protocol != kProtocol)
    {
        if (type == TJoin && s.v.host)
            sendRefuse(s, from, r.get<uint64_t>(), Why::OtherBuild);
        else if (!s.v.host && s.v.phase == Phase::Joining && same(from, s.hostAddress))
            fail(s, Why::OtherBuild);
        return;
    }
    if (type == TJoin)
        return onJoin(s, from, r);
    if (type == TLobby)
        return onLobby(s, from, session, r);
    if (type == TFind) // somebody looks for games on the home network
    {
        if (!s.v.host || s.v.people < 1)
            return;
        Writer w = begin(s, TFound);
        w.put(s.v.person[0]);
        w.put(static_cast<uint8_t>(s.v.people));
        w.put(static_cast<uint8_t>(s.v.phase));
        return send(s, from, w);
    }
    if (type == TRefuse)
    {
        const uint64_t nonce = r.get<uint64_t>();
        const uint8_t why = r.get<uint8_t>();
        if (r.ok && !s.v.host && nonce == s.nonce && same(from, s.hostAddress) && why > 0 && why <= static_cast<uint8_t>(Why::BadAddress))
            fail(s, static_cast<Why>(why));
        return;
    }
    if (session != s.session)
        return;
    for (size_t i = 0; i < s.peers.size(); ++i)
        if (same(s.peers[i].address, from))
        {
            s.peers[i].heard = nowMs();
            if (type == TStatus && s.v.host)
                onStatus(s, s.peers[i], r);
            else if (type == TRace)
                onRace(s, s.peers[i], r);
            else if (type == TLeave)
            {
                if (s.v.host)
                    dropPeer(s, i, Why::None);
                else
                    fail(s, Why::HostLeft);
            }
            return;
        }
}

void service(State &s)
{
    const int64_t now = nowMs();
    for (size_t i = 0; i < s.late.size();)
        if (s.late[i].at <= now)
        {
            raw(s, s.late[i].to, s.late[i].data.data(), s.late[i].data.size());
            s.late.erase(s.late.begin() + static_cast<std::ptrdiff_t>(i));
        }
        else
            ++i;
    if (s.v.phase == Phase::Failed)
        return;
    if (s.v.phase == Phase::Joining)
    {
        if (now - s.joinSince > kSilence)
            return fail(s, Why::NoAnswer);
        if (now - s.sentAt < 300)
            return;
        s.sentAt = now;
        Writer w = begin(s, TJoin);
        w.put(s.nonce);
        w.put(s.build);
        w.put(s.disc);
        putSeats(w, s);
        return send(s, s.hostAddress, w);
    }
    for (size_t i = s.peers.size(); i-- > 0;)
        if (now - s.peers[i].heard > kSilence)
        {
            if (!s.v.host)
                return fail(s, Why::Lost);
            dropPeer(s, i, Why::Lost);
        }
    if (s.v.phase == Phase::Race)
    {
        // The host: a player whose inputs everyone has waited for too long is driven by the computer from here on.
        // A guest whose host does not do that: the host's game itself has stopped (its network goes on by itself), and the race is over.
        if (!s.raceDone)
        {
            int missing = -1;
            for (int i = 0; i < s.v.people && missing < 0; ++i)
                if (known(s, i) <= s.tick)
                    missing = i;
            if (missing < 0)
                s.waitSince = 0;
            else if (s.waitSince == 0)
                s.waitSince = now;
            else if (const int64_t most = s.tick <= static_cast<uint32_t>(s.v.delay) ? kStuckLoading : kStuck; !s.v.host && now - s.waitSince > most + 5000)
                return fail(s, Why::HostStuck);
            else if (s.v.host && now - s.waitSince > most)
            {
                for (size_t i = s.peers.size(); i-- > 0;)
                    if (s.peers[i].pc == s.v.person[missing].pc)
                        dropPeer(s, i, Why::Lost);
                s.waitSince = 0;
            }
        }
        if (!s.dirty && now - s.sentAt < 15)
            return;
        s.dirty = false;
        s.sentAt = now;
        for (Peer &p : s.peers)
        {
            sendRace(s, p);
            // (a guest that has not heard of the race yet says nothing about it)
            if (s.v.host && p.tickAt == 0 && (now / 15) % 8 == 0)
                sendLobby(s, p);
        }
        return;
    }
    if (!s.dirty && now - s.sentAt < 200)
        return;
    s.dirty = false;
    s.sentAt = now;
    if (s.v.host)
        for (const Peer &p : s.peers)
            sendLobby(s, p);
    else
    {
        Writer w = begin(s, TStatus);
        putSeats(w, s);
        const Peer &host = s.peers[0];
        w.put(host.stamp);
        w.put(static_cast<uint16_t>(host.stampAt != 0 ? std::min<int64_t>(now - host.stampAt, 60000) : 60000));
        send(s, s.hostAddress, w);
    }
}

void run(State *s)
{
    while (!s->stop.load())
    {
        fd_set set;
        FD_ZERO(&set);
        FD_SET(s->socket, &set);
        timeval wait{0, 2000};
        const int ready = ::select(0, &set, nullptr, nullptr, &wait);
        std::lock_guard<std::mutex> lock(g_mutex);
        for (int k = 0; ready > 0 && k < 64; ++k)
        {
            uint8_t data[2048];
            sockaddr_in from{};
            int length = sizeof from;
            const int n = ::recvfrom(s->socket, reinterpret_cast<char *>(data), sizeof data, 0, reinterpret_cast<sockaddr *>(&from), &length);
            if (n < 0 && WSAGetLastError() == WSAECONNRESET)
                continue; // (nobody at an address something was sent to: says nothing about the others)
            if (n <= 0)
                break;
            receive(*s, from, data, static_cast<size_t>(n));
        }
        service(*s);
    }
}

bool open(State &s, uint16_t port)
{
    static const bool started = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d) == 0; }();
    if (!started)
        return false;
    s.socket = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s.socket == INVALID_SOCKET)
        return false;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons(port);
    u_long nonBlocking = 1;
    if (::bind(s.socket, reinterpret_cast<const sockaddr *>(&a), sizeof a) != 0 || ::ioctlsocket(s.socket, FIONBIO, &nonBlocking) != 0)
    {
        ::closesocket(s.socket);
        return false;
    }
    return true;
}

// (g_mutex not held)
bool begin(State *s, uint16_t port)
{
    leave();
    if (!open(*s, port))
    {
        delete s;
        std::lock_guard<std::mutex> lock(g_mutex);
        g_last = View{};
        g_last.phase = Phase::Failed;
        g_last.why = Why::NoSocket;
        return false;
    }
    s->lag = envInt("RC_NET_LAG", 0);
    s->jitter = envInt("RC_NET_JITTER", 0);
    s->loss = envInt("RC_NET_LOSS", 0);
    ps2_host_platform::g_atEnd = leave; // (closing the game says goodbye, or the others wait for the silence)
    std::lock_guard<std::mutex> lock(g_mutex);
    g = s;
    s->thread = std::thread(run, s);
    return true;
}

} // namespace

uint16_t port() { return static_cast<uint16_t>(envInt("RC_NET_PORT", kPort)); }

bool host(uint16_t port, uint64_t build, uint8_t disc, const Seat *seats, int count)
{
    std::random_device random;
    State *s = new State;
    s->build = build;
    s->disc = disc;
    s->session = random() | 1u;
    s->v.host = true;
    s->v.phase = Phase::Lobby;
    s->seats.assign(seats, seats + std::clamp(count, 1, kPerPc));
    own(*s);
    return begin(s, port);
}

bool join(const std::string &address, uint64_t build, uint8_t disc, const Seat *seats, int count)
{
    std::random_device random;
    State *s = new State;
    s->build = build;
    s->disc = disc;
    s->nonce = static_cast<uint64_t>(random()) << 32 | random();
    s->v.phase = Phase::Joining;
    s->seats.assign(seats, seats + std::clamp(count, 1, kPerPc));
    s->joinSince = nowMs();
    if (!begin(s, 0))
        return false;
    std::string name = address, port = std::to_string(net::port());
    if (const size_t colon = name.find(':'); colon != std::string::npos)
        port = name.substr(colon + 1), name.resize(colon);
    addrinfo hints{}, *found = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    const bool ok = !name.empty() && ::getaddrinfo(name.c_str(), port.c_str(), &hints, &found) == 0 && found;
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g != s)
        ;
    else if (!ok)
        fail(*s, Why::BadAddress);
    else
    {
        std::memcpy(&s->hostAddress, found->ai_addr, sizeof s->hostAddress);
        Peer peer;
        peer.address = s->hostAddress;
        peer.heard = nowMs();
        s->peers.push_back(peer);
    }
    if (found)
        ::freeaddrinfo(found);
    return ok;
}

void leave()
{
    State *s = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        s = g;
        g = nullptr;
        g_last = View{};
        if (!s)
            return;
        for (int k = 0; k < 3; ++k) // (once may be lost; silence says it too, later)
            for (const Peer &p : s->peers)
            {
                const Writer w = begin(*s, TLeave);
                raw(*s, p.address, w.data, w.size);
            }
        s->stop = true;
    }
    s->thread.join();
    ::closesocket(s->socket);
    delete s;
}

View view()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    View v = g ? g->v : g_last;
    if (g && !v.host && g->raceDone && v.phase == Phase::Race) // back before the host: the lobby, or the old race would start again
        v.phase = Phase::Lobby;
    return v;
}

void setSeats(const Seat *seats, int count)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g)
        return;
    g->seats.assign(seats, seats + std::clamp(count, 1, kPerPc));
    own(*g);
    g->dirty = true;
}

void setConfig(const Config &config)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g && g->v.host && g->v.phase == Phase::Lobby)
        g->v.config = config, g->dirty = true;
}

bool start()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g || !g->v.host || g->v.phase != Phase::Lobby)
        return false;
    std::random_device random;
    View &v = g->v;
    v.seed = random();
    if (const int seed = envInt("RC_NET_SEED", 0); seed != 0) // a test aid
        v.seed = static_cast<uint32_t>(seed);
    v.config.cars = static_cast<uint8_t>(std::clamp<int>(v.config.cars, v.people, kPeople));
    ++v.race;
    // A press is used when it has had time to reach everyone: half a round trip to the host and half one on, for the two slowest, one
    // tick for the thread and the picture each, and a little for unevenness.
    int slow[2] = {0, 0};
    for (const Peer &p : g->peers)
        if (const int rtt = std::max(p.rtt, 0) + 2 * p.uneven; rtt > slow[0])
            slow[1] = slow[0], slow[0] = rtt;
        else
            slow[1] = std::max(slow[1], rtt);
    v.delay = std::clamp(envInt("RC_NET_DELAY", 2 + static_cast<int>(static_cast<float>(slow[0] + slow[1]) * 0.5f / 16.683f + 0.99f)), 1, 20);
    v.phase = Phase::Race;
    startRace(*g);
    if (logOn())
        std::fprintf(stderr, "[net] race %u: %d people, %d cars, delay %d ticks\n", v.race, v.people, v.config.cars, v.delay);
    return true;
}

void backToLobby()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g || g->v.phase != Phase::Race)
        return;
    g->raceDone = true;
    if (!g->v.host)
        return;
    int n = 0;
    for (int i = 0; i < g->v.people; ++i) // those who left are not in the lobby
        if (const int pc = g->v.person[i].pc; pc == 0 || std::any_of(g->peers.begin(), g->peers.end(), [&](const Peer &p) { return p.pc == pc; }))
            g->v.person[n] = g->v.person[i], g->v.person[n++].ready = 0;
    g->v.people = n;
    g->v.phase = Phase::Lobby;
    own(*g);
    g->dirty = true;
}

void give(uint32_t tick, const Drive *drives, int count)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g || g->v.phase != Phase::Race)
        return;
    int k = 0;
    for (int i = 0; i < g->v.people && k < count; ++i)
        if (g->v.person[i].pc == g->v.pc)
        {
            const size_t p = static_cast<size_t>(i);
            const uint32_t at = tick + static_cast<uint32_t>(g->v.delay);
            if (g->have[p] == at && g->goneAt[p] == 0)
                g->drives[p][at % kRing] = drives[k], ++g->have[p];
            ++k;
        }
    g->dirty = true;
}

bool take(uint32_t tick, Drive (&drives)[kPeople])
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g || g->v.phase != Phase::Race)
        return false;
    for (int i = 0; i < g->v.people; ++i)
        if (known(*g, i) <= tick)
            return false;
    for (int i = 0; i < kPeople; ++i)
    {
        const size_t p = static_cast<size_t>(i);
        drives[i] = i >= g->v.people ? Drive{} : g->goneAt[p] != 0 && tick >= g->goneAt[p] ? Drive{kGone, {}} : g->drives[p][tick % kRing];
    }
    g->tick = tick + 1;
    return true;
}

int waitingFor(uint32_t tick)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g)
        for (int i = 0; i < g->v.people; ++i)
            if (known(*g, i) <= tick)
                return i;
    return -1;
}

bool gone(int player, uint32_t tick)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g && player >= 0 && player < kPeople && g->goneAt[static_cast<size_t>(player)] != 0 && tick >= g->goneAt[static_cast<size_t>(player)];
}

float ahead()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g || g->v.host || g->peers.empty() || g->peers[0].tickAt == 0 || g->peers[0].tick == 0)
        return 0.0f;
    const Peer &p = g->peers[0];
    const float theirs = static_cast<float>(p.tick) + (static_cast<float>(nowMs() - p.tickAt) + static_cast<float>(std::max(p.rtt, 0)) * 0.5f) / 16.683f;
    return static_cast<float>(g->tick) - theirs;
}

void check(uint32_t tick, uint32_t hash)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g)
        return;
    g->lastCheckTick = tick;
    g->lastCheck = hash;
    g->checks.emplace_back(tick, hash);
    if (g->checks.size() > 32)
        g->checks.pop_front();
    for (const Peer &p : g->peers)
        compare(*g, p);
}

uint32_t differs()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g ? g->differs : 0;
}

Stats stats()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g)
        return {};
    Stats s = g->stats;
    for (const Peer &p : g->peers)
        s.rtt = std::max(s.rtt, p.rtt);
    return s;
}

// ---- Games on the home network: a question to every network this PC is on, which a host answers.
namespace {
struct Finder
{
    SOCKET socket = INVALID_SOCKET;
    int64_t askedAt = 0;
    std::vector<std::pair<Found, int64_t>> list;
} g_finder;

// This PC's networks (the home network, a virtual one such as Hamachi's): address and mask.
std::vector<std::pair<in_addr, in_addr>> networks(SOCKET any)
{
    std::array<INTERFACE_INFO, 32> info{};
    DWORD bytes = 0;
    std::vector<std::pair<in_addr, in_addr>> out;
    if (::WSAIoctl(any, SIO_GET_INTERFACE_LIST, nullptr, 0, info.data(), static_cast<DWORD>(sizeof info), &bytes, nullptr, nullptr) != 0)
        return out;
    for (size_t i = 0; i < bytes / sizeof(INTERFACE_INFO) && i < info.size(); ++i)
        if ((info[i].iiFlags & IFF_UP) != 0 && (info[i].iiFlags & IFF_LOOPBACK) == 0)
            out.emplace_back(info[i].iiAddress.AddressIn.sin_addr, info[i].iiNetmask.AddressIn.sin_addr);
    return out;
}
} // namespace

void find(bool on)
{
    Finder &f = g_finder;
    if (!on)
    {
        if (f.socket != INVALID_SOCKET)
            ::closesocket(f.socket);
        f = Finder{};
        return;
    }
    if (f.socket == INVALID_SOCKET)
    {
        State s;
        if (!open(s, 0))
            return;
        f.socket = s.socket;
        const BOOL yes = TRUE;
        ::setsockopt(f.socket, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char *>(&yes), sizeof yes);
    }
    const int64_t now = nowMs();
    if (f.askedAt == 0 || now - f.askedAt > 1000)
    {
        f.askedAt = now;
        State s;
        const Writer w = begin(s, TFind);
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_port = htons(port());
        const auto ask = [&](uint32_t address)
        {
            to.sin_addr.s_addr = address;
            ::sendto(f.socket, reinterpret_cast<const char *>(w.data), static_cast<int>(w.size), 0, reinterpret_cast<const sockaddr *>(&to), sizeof to);
        };
        ask(htonl(INADDR_LOOPBACK)); // (another copy on this PC)
        for (const auto &[address, mask] : networks(f.socket))
            ask(address.s_addr | ~mask.s_addr);
    }
    for (int k = 0; k < 32; ++k)
    {
        uint8_t data[2048];
        sockaddr_in from{};
        int length = sizeof from;
        const int n = ::recvfrom(f.socket, reinterpret_cast<char *>(data), sizeof data, 0, reinterpret_cast<sockaddr *>(&from), &length);
        if (n < 0 && WSAGetLastError() == WSAECONNRESET)
            continue;
        if (n <= 0)
            break;
        uint32_t session = 0;
        Reader r{data, static_cast<size_t>(n)};
        const uint32_t magic = r.get<uint32_t>();
        const uint8_t protocol = r.get<uint8_t>(), type = r.get<uint8_t>();
        session = r.get<uint32_t>();
        r.get<uint8_t>();
        if (!r.ok || magic != kMagic || protocol != kProtocol || type != TFound)
            continue;
        Person host = r.get<Person>();
        const uint8_t people = r.get<uint8_t>(), phase = r.get<uint8_t>();
        if (!r.ok || people > kPeople)
            continue;
        cleanName(host.name);
        char text[INET_ADDRSTRLEN] = {};
        ::inet_ntop(AF_INET, &from.sin_addr, text, sizeof text);
        Found game{session, std::string(text) + ":" + std::to_string(ntohs(from.sin_port)), host.name, people, phase == static_cast<uint8_t>(Phase::Race)};
        const auto at = std::find_if(f.list.begin(), f.list.end(), [&](const auto &e) { return e.first.session == session; });
        if (at == f.list.end())
            f.list.emplace_back(game, now);
        else // (one game answers on every network both are on: the first address stays)
            game.address = at->first.address, *at = {game, now};
    }
    std::erase_if(f.list, [&](const auto &e) { return now - e.second > 3500; });
}

std::vector<Found> found()
{
    std::vector<Found> out;
    for (const auto &[game, at] : g_finder.list)
        out.push_back(game);
    return out;
}

// This PC's addresses, for a host to tell the others.
std::vector<std::string> addresses()
{
    std::vector<std::string> out;
    State s;
    if (!open(s, 0))
        return out;
    for (const auto &[address, mask] : networks(s.socket))
    {
        char text[INET_ADDRSTRLEN] = {};
        if (::inet_ntop(AF_INET, &address, text, sizeof text))
            out.emplace_back(text);
    }
    ::closesocket(s.socket);
    return out;
}

// A player's round trip to the host as the host measured it (-1 not known; only the host knows the others').
int pingOf(int pc)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g)
        for (const Peer &p : g->peers)
            if (p.pc == pc)
                return p.rtt;
    return -1;
}

} // namespace rc::net
