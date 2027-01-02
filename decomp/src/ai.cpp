// Decompiled from the computer drivers: AINODE.c (the track's route nodes), AI.c and PLAYER.c, and the small VISFX.c
// and INPUT.c accessors they use.
//
// A track's route is a list of nodes, each a gate across the track with a centre point and a second "overtaking"
// centre. Each node links forward to one or two next nodes (a fork), and records for each link the direction and
// distance to it. Nodes on water have link.onwater set to something other than -1, and only boats use them.
// Positions here are the physics position divided by 256, in 16-bit vectors.

#include "ai_fuzz.h"
#include "runtime/ps2_test_clock.h"
#include "runtime/ps2_check_log.h"
#include "../rc_speaker.h"
#include "ee_math.h"

#include "rc_decomp.h"
#include "runtime/ps2_input_bindings.h"
#include "../rc_cars.h"
#include "../rc_online.h"
#include "../rc_players.h"
#include "../rc_realtime.h"
#include "../rc_exact_pos.h" // enhanced recomp: what the whole-unit positions cut off

namespace rc {

angle ArcTan(int32 x, int32 y);
void ResTypeSetConstructDaemon(ptr32<char> pType, uint32 constructDaemon, int16 options);
void ResTypeUnSetConstructDaemon(ptr32<char> pType);
uint32 VecLength(ptr32<_sVec16> pVec);
bool_ AColDownCast(ptr32<_sColCellVecPSX> pPos, ptr32<_sColCellVecPSX> pPoi, ptr32<_sColNormalPSX> pNormal, ptr32<uint8> pMatId);

namespace {

const uint32_t kAIControl = sym::AIControl;             // AIControl: a car whose task runs it is driven by the computer.
const uint32_t kAINodeConstructDaemon = sym::AINodeConstructDaemon; // Called by the loader for each "AIN" resource.
const uint32_t kPrintf = sym::printf;
const ptr32<char> kAINodeType(sym::sec_sdata); // "AIN"

bool computerDriven(const _sObject &obj)
{
    return obj.pTask->pFnCallback.address == kAIControl;
}

// libgcc's __fixunssfsi.
uint32_t ee_ftoui(ee_float x)
{
    const ee_float half = ee_float(2147483648.0f);
    if (x.v >= half.v)
        return static_cast<uint32_t>(ee_ftoi(x - half)) ^ 0x80000000u;
    return static_cast<uint32_t>(ee_ftoi(x));
}

} // namespace

// The newlib rand in the game's SDK: its state is a word in the reentrancy struct.
uint32_t &randState()
{
    const uint32_t impure = *static_cast<uint32_t *>(guest_host(sym::_impure_ptr));
    return *static_cast<uint32_t *>(guest_host(impure + 0x58u));
}

void srand(uint32 seed)
{
    randState() = seed;
}

int32 rand()
{
    if (randaudit::enabled()) // enhancement: RC_RAND_AUDIT (rc_realtime.h)
        randaudit::note(randaudit::Stream::Rand, __builtin_return_address(0));
    uint32_t &state = randState();
    state = state * 0x41C64E6Du + 0x3039u;
    return static_cast<int32>(state & 0x7FFFFFFFu);
}

// 3DMATH.c. Scales pOut to length 4096 by the length of pVec (the game always passes the same vector twice) and
// returns that length. A zero vector is left alone.
uint32_t vecNormalise(SVECTOR &out, const SVECTOR &v)
{
    const ee_float x = ee_itof(v.vx), y = ee_itof(v.vy), z = ee_itof(v.vz);
    const ee_float squared = x * x + y * y + z * z;
    if (squared.v == 0.0f)
        return 0;
    const ee_float length = ee_sqrt(squared);
    const ee_float scale = ee_float(4096.0f) / length;
    const ee_float outZ = ee_itof(out.vz), outX = ee_itof(out.vx), outY = ee_itof(out.vy);
    out.vz = static_cast<int16>(ee_ftoi(outZ * scale));
    out.vx = static_cast<int16>(ee_ftoi(outX * scale));
    out.vy = static_cast<int16>(ee_ftoi(outY * scale));
    return ee_ftoui(length);
}

uint32 VecNormalise(ptr32<SVECTOR> pOut, ptr32<SVECTOR> pVec)
{
    const SVECTOR v = *pVec;
    return vecNormalise(*pOut, v);
}

// VISFX.c and INPUT.c accessors.

// True for the cars and false for the boats: every car type comes before the first boat type in the enum.
// The comparison is unsigned (sltiu).
int32 VfxAreWeInCar(ptr32<_sObject> pObj)
{
    return static_cast<uint32_t>(pObj->pDef->type) < static_cast<uint32_t>(OBJECT_TYPE_BADDRC_BOAT) ? 1 : 0;
}

ptr32<SVECTOR> VfxCarPositionPoi(ptr32<_sObject> pObj)
{
    const sVec32 &pos = pObj->pPhysics->pInteger->renderPos;
    SVECTOR &out = G(svVelTemp);
    out.vz = static_cast<int16>(static_cast<uint32_t>(pos.z) >> 8);
    out.vx = static_cast<int16>(static_cast<uint32_t>(pos.x) >> 8);
    out.vy = static_cast<int16>(static_cast<uint32_t>(pos.y) >> 8);
    exactpos::noteLast({exactpos::part(pos.x), exactpos::part(pos.y), exactpos::part(pos.z)});
    return ptr32<SVECTOR>(guest_addr(&out));
}

ptr32<MATRIX> VfxCarMatrixPoi(ptr32<_sObject> pObj)
{
    return ptr32<MATRIX>(pObj->pPhysics->pInteger.address + offsetof(_sOPhysLibIntegerCarState, mat));
}

ptr32<SVECTOR> VfxCarVelocityPoi(ptr32<_sObject> pObj)
{
    return ptr32<SVECTOR>(pObj->pPhysics->pInteger.address + offsetof(_sOPhysLibIntegerCarState, vel));
}

void InputSetVibrationFlags(eInputPad ePad, uint8 padFlags)
{
    G(inputVarG).vibrationFlags[ePad == INPUT_MULTITAP_1 ? 0 : 1] = padFlags;
}

bool_ InputHeld(uint8 key)
{
    if (players::isExtraKey(key)) // players 3 and up (rc_players.h)
        return static_cast<bool_>(players::extra(key >> 4).held[key & 15] & 1);
    return static_cast<bool_>(G(inputVarG).inactiveBuffer[key] & 1);
}

uint8 InputPressureHit(uint8 key)
{
    if (players::isExtraKey(key))
        return 0;
    return G(inputVarG).pressureBuffer[key];
}

namespace {

const uint32_t kFarAway = 0x10000000; // Starting best distance squared for the nearest-node searches.

// Enhancement: the race order lives in rc_cars.h's block, not aiVarG.raceOrder[8].
template <typename I>
_sRaceOrder &raceOrderAt(I i) { return *static_cast<_sRaceOrder *>(guest_host(cars::kRaceOrderEntry(static_cast<int>(i)))); }

// The car's position in 16-bit units, left in svGlob as the original does.
SVECTOR &carPosition(const _sObject &obj)
{
    const sVec32 &pos = obj.pPhysics->pInteger->pos;
    SVECTOR &out = G(svGlob);
    out.vz = static_cast<int16>(static_cast<uint32_t>(pos.z) >> 8);
    out.vx = static_cast<int16>(static_cast<uint32_t>(pos.x) >> 8);
    out.vy = static_cast<int16>(static_cast<uint32_t>(pos.y) >> 8);
    return out;
}

// Cars drive on the land nodes, boats on the water nodes.
bool usableNode(const _sAINode &node, bool inCar)
{
    return inCar ? node.link.onwater != -1 : node.link.onwater == -1;
}

// Inside the node's box on X and Z, and within 400 units of its centre in height.
bool insideNode(const _sAINode &node, const SVECTOR &pos)
{
    if (pos.vx < node.boundsMin[0] || node.boundsMax[0] < pos.vx)
        return false;
    if (pos.vz < node.boundsMin[1] || node.boundsMax[1] < pos.vz)
        return false;
    const int32_t y = node.centre.vy;
    return y < pos.vy + 400 && pos.vy - 400 < y;
}

uint32_t distanceSquared(const SVECTOR &a, const SVECTOR &b)
{
    sVec16 d;
    d.x = static_cast<int16>(a.vx - b.vx);
    d.y = static_cast<int16>(a.vy - b.vy);
    d.z = static_cast<int16>(a.vz - b.vz);
    return vec16LengthSquared(d);
}

// div's remainder as the recompiled code computes it, including the cases x86 traps on.
int32_t ee_rem(int32_t a, int32_t b)
{
    if (b == 0)
        return a;
    if (a == INT32_MIN && b == -1)
        return 0;
    return a % b;
}

// Which of a node's two links the player follows at a fork: a bit per player in link.dir.
int32_t forkBranch(const _sAINode &node, uint8 playerNo)
{
    return (static_cast<int32_t>(node.link.dir) & (1 << (playerNo & 31))) != 0 ? 1 : 0;
}

} // namespace

// AINODE.c

ptr32<SVECTOR> AIN_CarPositionPoi(ptr32<_sObject> pObj)
{
    return ptr32<SVECTOR>(guest_addr(&carPosition(*pObj)));
}

// Returned in a register: the four shorts of svGlob.
uint64 AIN_CarPositionVal(ptr32<_sObject> pObj)
{
    const SVECTOR &pos = carPosition(*pObj);
    uint64_t packed;
    std::memcpy(&packed, &pos, 8);
    return packed;
}

ptr32<MATRIX> AIN_CarMatrixPoi(ptr32<_sObject> pObj)
{
    std::memcpy(&G(matGlob), &pObj->pRendObj->matrix, sizeof(MATRIX));
    return ptr32<MATRIX>(guest_addr(&G(matGlob)));
}

// Returns the matrix through the caller's buffer, as the EE does for structs.
ptr32<MATRIX> AIN_CarMatrixVal(ptr32<MATRIX> pResult, ptr32<_sObject> pObj)
{
    std::memcpy(&G(matGlob), &pObj->pRendObj->matrix, sizeof(MATRIX));
    std::memcpy(pResult.get(), &G(matGlob), sizeof(MATRIX));
    return pResult;
}

// The node the car is inside whose centre is nearest it, or null.
ptr32<_sAINode> AINodeNearest(ptr32<_sObject> pObj)
{
    const SVECTOR &pos = carPosition(*pObj);
    const bool inCar = VfxAreWeInCar(pObj) != 0;
    ptr32<_sAINode> nearest = nullptr;
    const sAINodeClass &ai = G(aiNodeVarG);
    if (!ai.pNode)
        return nearest;
    uint32_t best = kFarAway;
    for (int32_t i = 0; i < ai.noNodesSingle; ++i)
    {
        const ptr32<_sAINode> node = ai.pNode + i;
        if (!usableNode(*node, inCar) || !insideNode(*node, pos))
            continue;
        const uint32_t d = distanceSquared(node->centre, pos);
        if (static_cast<int32_t>(d) < static_cast<int32_t>(best))
        {
            best = d;
            nearest = node;
        }
    }
    return nearest;
}

// As AINodeNearest, but only nodes within 11000 units along the route of the car's last valid node. The answer goes
// in pRecurseSCR->pNearestNode, which is left alone if no node qualifies; the return value is always null.
ptr32<_sAINode> AINodeNearestInRange(ptr32<_sObject> pObj)
{
    sAINodeClass &ai = G(aiNodeVarG);
    const ptr32<_sRecurseSCR> scratch = ai.pRecurseSCR;
    const SVECTOR &pos = carPosition(*pObj);
    const bool inCar = VfxAreWeInCar(pObj) != 0;
    const int32_t along = pObj->carAI.pPrevValidNode->iFinishDist;
    uint32_t best = kFarAway;
    for (int32_t i = 0; i < ai.noNodesSingle; ++i)
    {
        const ptr32<_sAINode> node = ai.pNode + i;
        if (!usableNode(*node, inCar))
            continue;
        int32_t gap = along - node->iFinishDist;
        if (gap < 1)
            gap = node->iFinishDist - along;
        if (gap >= 11000 || !insideNode(*node, pos))
            continue;
        const uint32_t d = distanceSquared(node->centre, pos);
        if (static_cast<int32_t>(d) < static_cast<int32_t>(best))
        {
            best = d;
            scratch->pNearestNode = node;
        }
    }
    return nullptr;
}

// Whether the car is inside any node. Spread over frames: each call tests ten nodes, carrying on from where the last
// call stopped, and the next search starts at the node that matched.
int32 AINodeInAnyNode(ptr32<_sObject> pObj)
{
    const SVECTOR &pos = carPosition(*pObj);
    const bool inCar = VfxAreWeInCar(pObj) != 0;
    sAINodeClass &ai = G(aiNodeVarG);
    if (!ai.pNode)
        return 0;
    int32_t index = ai.iNodeSearcher;
    for (int32_t tried = 0; tried < 10; ++tried)
    {
        const _sAINode &node = ai.pNode[index];
        if (usableNode(node, inCar) && insideNode(node, pos))
        {
            ai.iNodeSearcher = ee_rem(ai.iNodeSearcher + tried, ai.noNodesSingle);
            return 1;
        }
        if (++index == ai.noNodesSingle)
            index = 0;
    }
    ai.iNodeSearcher = ee_rem(ai.iNodeSearcher + 10, ai.noNodesSingle);
    return 0;
}

// How far the car is past its current node's centre, along the route (the average of both directions at a fork).
int32 AINodeDistanceAlong(ptr32<_sObject> pObj)
{
    const _sAINode &node = *pObj->carAI.pCurNode;
    const SVECTOR &pos = carPosition(*pObj);
    sMat &gte = G(gteMat);
    gte.Xx = static_cast<int16>(pos.vx - node.centre.vx);
    gte.Xy = static_cast<int16>(pos.vy - node.centre.vy);
    gte.Xz = static_cast<int16>(pos.vz - node.centre.vz);
    const SVECTOR *forward = node.link.svForwardDir;
    if (!node.next[1])
    {
        gteMulVec16(asVec16(forward[0]));
    }
    else
    {
        sVec16 average;
        average.x = static_cast<int16>((forward[0].vx + forward[1].vx) >> 1);
        average.y = static_cast<int16>((forward[0].vy + forward[1].vy) >> 1);
        average.z = static_cast<int16>((forward[0].vz + forward[1].vz) >> 1);
        gteMulVec16(average);
    }
    return G(gteOut).x;
}

// Where to put a car back on the track: two nodes past the one it got stuck on, else its last valid node, else the
// nearest node it can drive on, else the first node.
ptr32<_sAINode> AINodeGetReSpawnNode(ptr32<_sObject> pObj)
{
    const sAINodeClass &ai = G(aiNodeVarG);
    if (!ai.pNode)
        return nullptr;
    const bool inCar = VfxAreWeInCar(pObj) != 0;
    _sCar_AI &carAI = pObj->carAI;
    if (carAI.pStuckOnNode)
    {
        const ptr32<_sAINode> stuck = carAI.pStuckOnNode;
        carAI.pStuckOnNode = nullptr;
        return stuck->next[0]->next[0];
    }
    ptr32<_sAINode> node = carAI.pPrevValidNode;
    if (!node)
    {
        uint32_t best = kFarAway;
        const SVECTOR &pos = carPosition(*pObj);
        for (int32_t i = 0; i < ai.noNodesSingle; ++i)
        {
            const ptr32<_sAINode> candidate = ai.pNode + i;
            if (!usableNode(*candidate, inCar))
                continue;
            const uint32_t d = distanceSquared(candidate->centre, pos);
            if (static_cast<int32_t>(d) < static_cast<int32_t>(best))
            {
                best = d;
                node = candidate;
            }
        }
    }
    return node ? node : ai.pNode;
}

// The heading of the route at a point: the direction of the nearest node's first link, or 0 outside every node.
int32 AINodeGetNearestHeading(ptr32<SVECTOR> svPos)
{
    const sAINodeClass &ai = G(aiNodeVarG);
    ptr32<_sAINode> nearest = nullptr;
    if (ai.pNode)
    {
        const SVECTOR &pos = *svPos;
        uint32_t best = kFarAway;
        for (int32_t i = 0; i < ai.noNodesSingle; ++i)
        {
            const ptr32<_sAINode> node = ai.pNode + i;
            if (!insideNode(*node, pos))
                continue;
            const uint32_t d = distanceSquared(node->centre, pos);
            if (static_cast<int32_t>(d) < static_cast<int32_t>(best))
            {
                best = d;
                nearest = node;
            }
        }
    }
    if (!nearest)
        return 0;
    const SVECTOR &forward = nearest->link.svForwardDir[0];
    return ArcTan(forward.vz, forward.vx);
}

// The point on the racing line iDist units ahead of the car, following this player's branch at forks. Returns null
// if the car has no node or the point would be behind it. Also moves the car's looking node to the node it lands on.
ptr32<SVECTOR> AINodeUpdateRacingLineAhead(ptr32<_sObject> pObj, int32 iDist)
{
    _sCar_AI &carAI = pObj->carAI;
    ptr32<_sAINode> node = carAI.pCurNode;
    int32_t remaining = iDist + carAI.iAlongNodeDist;
    if (!node || remaining < 1)
        return nullptr;
    const ptr32<_sAINode> lookingBefore = carAI.pLookingNode;
    const uint8 overtaking = carAI.bOvertaking;
    int32_t branch;
    for (;;)
    {
        // A null node here reads guest address 0, as the original does.
        branch = !node || node->next[1] ? forkBranch(*node, pObj->playerNo) : 0;
        remaining -= node->link.dist[branch];
        if (remaining < 0)
            break;
        node = node->next[branch];
    }
    const int16_t along = static_cast<int16_t>(remaining + node->link.dist[branch]);
    carAI.pPrevLookingNode = lookingBefore;
    carAI.pLookingNode = node;
    sVec16 point;
    const SVECTOR *centre;
    if (overtaking == 0)
    {
        vec16MulScaler(point, asVec16(node->link.svForwardDir[branch]), along);
        centre = &node->centre;
    }
    else
    {
        vec16MulScaler(point, asVec16(node->link.svForwardOverDir[branch]), along);
        centre = &node->overCentre;
    }
    SVECTOR &out = G(svGlob);
    out.vx = static_cast<int16>(point.x + centre->vx);
    out.vy = static_cast<int16>(point.y + centre->vy);
    out.vz = static_cast<int16>(point.z + centre->vz);
    // The original copies its whole local vector, whose fourth short it never wrote (sp+6 in a 0x40-byte frame).
    out.pad = stale_stack<int16>(0x40, 6);
    return ptr32<SVECTOR>(guest_addr(&out));
}

// Fills possibleAIRoutes[count..31] with points 200 units apart along the route ahead of the car, always taking the
// branch nearer the finish. The first points are blended from the car's own position towards the route.
void AINodeRouteFinder(ptr32<_sObject> pObj, int32 iDistance, int32 count)
{
    while (count != 0x20)
    {
        const SVECTOR player = carPosition(*pObj);
        ptr32<_sAINode> node = pObj->carAI.pCurNode;
        int32_t remaining = iDistance + pObj->carAI.iAlongNodeDist;
        if (remaining < 0)
            remaining = 0;
        if (!node)
            return;
        int32_t branch;
        int32_t dist;
        for (;;)
        {
            branch = node->next[1] ? (node->next[0]->iFinishDist < node->next[1]->iFinishDist ? 1 : 0) : 0;
            dist = node->link.dist[branch];
            remaining -= dist;
            if (remaining < 0)
                break;
            node = node->next[branch];
        }
        sVec16 point;
        vec16MulScaler(point, asVec16(node->link.svForwardDir[branch]), static_cast<int16_t>(remaining + dist));
        point.x = static_cast<int16>(point.x + node->centre.vx);
        point.y = static_cast<int16>(point.y + node->centre.vy);
        point.z = static_cast<int16>(point.z + node->centre.vz);

        sVec16 result;
        const int32_t blend = iDistance - 200;
        if (blend < 0x1000)
        {
            const int32_t weight = blend < 0 ? 0 : blend;
            sVec16 scaledPoint, scaledPlayer;
            vec16MulScaler(scaledPoint, point, static_cast<int16_t>(weight));
            vec16MulScaler(scaledPlayer, asVec16(player), static_cast<int16_t>(0x1000 - weight));
            result.x = static_cast<int16>(scaledPlayer.x + scaledPoint.x);
            result.y = static_cast<int16>(scaledPlayer.y + scaledPoint.y);
            result.z = static_cast<int16>(scaledPlayer.z + scaledPoint.z);
        }
        else
        {
            result = point;
        }
        SVECTOR &route = G(aiNodeVarG).possibleAIRoutes[count];
        route.vx = result.x;
        route.vy = result.y;
        route.vz = result.z;
        // The original recurses for the next point; a loop does the same.
        iDistance += 200;
        ++count;
    }
}

void AINodeTerm()
{
    ResTypeUnSetConstructDaemon(kAINodeType);
}

void AINodeInit()
{
    ResTypeSetConstructDaemon(kAINodeType, kAINodeConstructDaemon, 1);
    G(aiNodeVarG).pRecurseSCR = ptr32<_sRecurseSCR>(guest_addr(&G(scratchPadG)));
}

// Called by the loader when a level's node file arrives. The file holds a count and the nodes, whose links are
// indices (-1 for none); they become pointers. Each node is then marked as land or water: by level type for the
// water levels, otherwise by what surface lies under its centre.
void AINodeConstructDaemon(ptr32<memHandle> pHandle)
{
    if (!pHandle)
        return;
    const uint32_t file = pHandle->address;
    const int16_t count = *static_cast<int16_t *>(guest_host(file));
    const ptr32<_sAINode> nodes(file + 4u);
    const auto link = [&](ptr32<_sAINode> &ref)
    {
        const int32_t index = static_cast<int32_t>(ref.address);
        ref = index == -1 ? ptr32<_sAINode>(nullptr) : nodes + index;
    };
    for (int16_t i = 0; i < count; i = static_cast<int16_t>(i + 1))
    {
        _sAINode &node = nodes[i];
        link(node.prev[0]);
        link(node.next[0]);
        link(node.prev[1]);
        link(node.next[1]);
        const uint8 level = G(mainVarG).level;
        if (level == 'a')
            continue;
        const uint32_t kind = level % 12u;
        if (kind == 5 || kind == 0 || kind == 8)
        {
            node.link.onwater = -1;
            continue;
        }
        // AColDownCast takes guest pointers: the original's locals, at their places in its 0x100-byte frame.
        const ptr32<_sColCellVecPSX> pos = frame_local<_sColCellVecPSX>(0x100, 0x40);
        const ptr32<_sColCellVecPSX> poi = frame_local<_sColCellVecPSX>(0x100, 0x30);
        const ptr32<_sColNormalPSX> normal = frame_local<_sColNormalPSX>(0x100, 0x20);
        const ptr32<uint8> material = frame_local<uint8>(0x100, 0x60);
        _sColCellVecPSX start;
        start.x = ee_itof(node.centre.vx);
        start.y = ee_itof(static_cast<int16_t>(node.centre.vy + 0x32));
        start.z = ee_itof(node.centre.vz);
        start.pad = ee_float(0.0f);
        *pos = start;
        if (AColDownCast(pos, poi, normal, material))
            node.link.onwater = G(mtlG).mtl[*material].iWheelMark == 2 ? -1 : 0;
        else
            guest_call(kPrintf, (sym::sec_rodata + 0x28u), static_cast<int32_t>(i)); // "Warning - AINode Downcast failed (node %d)!"
    }
}

// For each node and each of its links: the direction and distance to the next node, for the racing line and the
// overtaking line, and the node's box on X and Z, which covers both ends of the link. Also the box around the whole
// route. link.dir gets a random bit per player, choosing each player's branch at forks; a branch to a node of
// priority 5 is always taken.
void AINodeCreateLinkInfo()
{
    sAINodeClass &ai = G(aiNodeVarG);
    // PS2X_TEST_CLOCK: a fixed seed, so that a load that takes another number of fields leaves the race the same.
    srand(online::on() ? online::seed() : ps2x::testclock::on() ? 1u : static_cast<uint32_t>(G(sysTimerVarG).tickTime));
    if (std::getenv("RC_HASH_PARTS") != nullptr) // pacing B1's checks: the seed of the AI's route choices
        std::fprintf(stderr, "[rand-seed] AINodeCreateLinkInfo srand(%u)\n", G(sysTimerVarG).tickTime);
    ai.iMinZ = 0x7fff;
    ai.iMaxZ = -0x7fff;
    ai.iMinX = 0x7fff;
    ai.iMaxX = -0x7fff;
    for (int32_t i = 0; i < ai.noNodesSingle; ++i)
    {
        _sAINode &node = ai.pNode[i];
        node.link.dir = static_cast<int8>(rand() + i);
        for (int32_t branch = 0; branch < 2; ++branch)
        {
            const ptr32<_sAINode> nextPtr = node.next[branch];
            if (!nextPtr)
            {
                node.link.dist[branch] = 0;
                continue;
            }
            const _sAINode &next = *nextPtr;
            if (next.priority == 5)
                node.link.dir = branch == 1 ? 0 : -1;

            int16_t minX = 0x7fff, maxX = -0x7fff, minZ = 0x7fff, maxZ = -0x7fff;
            node.boundsMin[0] = node.boundsMin[1] = minX;
            node.boundsMax[0] = node.boundsMax[1] = maxX;
            for (int side = 0; side < 2; ++side)
            {
                for (const SVECTOR *corner : std::initializer_list<const SVECTOR *>{&node.node[side], &next.node[side]})
                {
                    if (corner->vx < minX)
                        node.boundsMin[0] = minX = corner->vx;
                    if (corner->vx > maxX)
                        node.boundsMax[0] = maxX = corner->vx;
                    if (corner->vz < minZ)
                        node.boundsMin[1] = minZ = corner->vz;
                    if (corner->vz > maxZ)
                        node.boundsMax[1] = maxZ = corner->vz;
                }
            }
            if (minX < ai.iMinX)
                ai.iMinX = minX;
            if (minZ < ai.iMinZ)
                ai.iMinZ = minZ;
            if (ai.iMaxX < maxX)
                ai.iMaxX = maxX;
            if (ai.iMaxZ < maxZ)
                ai.iMaxZ = maxZ;

            // The distance kept is the overtaking line's: the racing line's is overwritten.
            SVECTOR &forward = node.link.svForwardDir[branch];
            forward.vx = static_cast<int16>(next.centre.vx - node.centre.vx);
            forward.vy = static_cast<int16>(next.centre.vy - node.centre.vy);
            forward.vz = static_cast<int16>(next.centre.vz - node.centre.vz);
            node.link.dist[branch] = static_cast<int32>(VecLength(ptr32<_sVec16>(guest_addr(&forward))));
            vecNormalise(forward, forward);
            SVECTOR &over = node.link.svForwardOverDir[branch];
            over.vx = static_cast<int16>(next.overCentre.vx - node.overCentre.vx);
            over.vy = static_cast<int16>(next.overCentre.vy - node.overCentre.vy);
            over.vz = static_cast<int16>(next.overCentre.vz - node.overCentre.vz);
            node.link.dist[branch] = static_cast<int32>(VecLength(ptr32<_sVec16>(guest_addr(&over))));
            vecNormalise(over, over);
        }
    }
}

// Picks the level's node list, records the start node and the lap length, and builds the links.
void AINodeSetupClass()
{
    const ptr32<uint32> file = G(pLvlG)->pAINode;
    if (!file)
        return;
    sAINodeClass &ai = G(aiNodeVarG);
    ai.noNodesSingle = static_cast<int16>(*file);
    ai.pNode = ptr32<_sAINode>(file.address + 4u);
    // After the last node comes one more record: its first four bytes are the start node, then the lap length.
    const _sAINode &trailer = ai.pNode[ai.noNodesSingle];
    std::memcpy(&ai.startNode, &trailer, 4);
    ai.nodeTotalDist = trailer.iFinishDist;
    AINodeCreateLinkInfo();
    ai.iNodeSearcher = 0;
}

int32 AINodeChooseNodeRoute(ptr32<_sObject> pObj, ptr32<_sAINode> pNode);

// The node search shared by AINodeUpdateRecursive and the functions that walk the route to call it.
//
// A node is a candidate if the car is strictly inside its box and within 400 units of its height; the nearest
// candidate's centre (the overtaking centre when overtaking) wins.
ptr32<_sAINode> AINodeUpdateRecursive(ptr32<_sAINode> pNode, int32 count, int32 iDir)
{
    _sRecurseSCR &scr = *G(aiNodeVarG).pRecurseSCR;
    _sAINode &node = *pNode;
    if (usableNode(node, scr.iType != 0))
    {
        const SVECTOR &pos = *scr.pPos;
        if (node.boundsMin[0] < pos.vx && pos.vx < node.boundsMax[0] && node.boundsMin[1] < pos.vz && pos.vz < node.boundsMax[1] &&
            node.centre.vy < pos.vy + 400 && pos.vy - 400 < node.centre.vy)
        {
            const SVECTOR &target = scr.pObj->carAI.bOvertaking == 0 ? node.centre : node.overCentre;
            scr.svLen.vx = static_cast<int16>(target.vx - pos.vx);
            scr.svLen.vy = static_cast<int16>(target.vy - pos.vy);
            scr.svLen.vz = static_cast<int16>(target.vz - pos.vz);
            const uint32_t d = vec16LengthSquared(asVec16(scr.svLen));
            scr.n = static_cast<int32>(d);
            if (static_cast<int32_t>(d) < scr.iDistance)
            {
                scr.iDistance = static_cast<int32>(d);
                scr.pNearestNode = pNode;
            }
        }
    }

    const int32_t remaining = count - 1;
    if (remaining == 0)
    {
        // At the far end of a forward search, the computer drivers choose their branch at the next fork.
        if (computerDriven(*scr.pObj) && iDir == 1 && node.next[1])
        {
            const int32_t bit = scr.iObjBit;
            if (AINodeChooseNodeRoute(scr.pObj, pNode) == 0)
                node.link.dir = static_cast<int8>(node.link.dir & ~bit);
            else
                node.link.dir = static_cast<int8>(node.link.dir | bit);
        }
        return pNode;
    }
    if (iDir == 1)
    {
        // Forwards. A computer driver only searches the branch it has chosen; anyone else searches both.
        ptr32<_sAINode> onward;
        if (!node.next[1])
        {
            onward = node.next[0];
            if (!onward)
                return pNode;
        }
        else
        {
            if ((static_cast<int32_t>(node.link.dir) & scr.iObjBit) == 0 || !computerDriven(*scr.pObj))
                AINodeUpdateRecursive(node.next[0], remaining, 1);
            if ((static_cast<int32_t>(node.link.dir) & scr.iObjBit) == 0 && computerDriven(*scr.pObj))
                return pNode;
            onward = node.next[1];
        }
        AINodeUpdateRecursive(onward, remaining, 1);
    }
    else
    {
        if (node.prev[0])
            AINodeUpdateRecursive(node.prev[0], remaining, 2);
        if (node.prev[1])
            AINodeUpdateRecursive(node.prev[1], remaining, 2);
    }
    return pNode;
}

// Walks back count-1 nodes along every route into pNode, then searches forwards from each node it reaches.
void AINodeBackTrackRecursive(ptr32<_sAINode> pNode, int32 count)
{
    do
    {
        if (--count == 0)
        {
            AINodeUpdateRecursive(pNode, G(aiNodeVarG).pRecurseSCR->iRange, 1);
            return;
        }
        if (!pNode->prev[0])
            AINodeUpdateRecursive(pNode, G(aiNodeVarG).pRecurseSCR->iRange, 1);
        else
            AINodeBackTrackRecursive(pNode->prev[0], count);
        pNode = pNode->prev[1];
    } while (pNode);
}

// Walks forward count-1 nodes along every route from pNode, then searches backwards from each node it reaches.
void AINodeForwardTrackRecursive(ptr32<_sAINode> pNode, int32 count)
{
    do
    {
        if (--count == 0)
        {
            AINodeUpdateRecursive(pNode, G(aiNodeVarG).pRecurseSCR->iRange, 2);
            return;
        }
        if (pNode->next[0])
            AINodeForwardTrackRecursive(pNode->next[0], count);
        pNode = pNode->next[1];
    } while (pNode);
}

// Which branch to take at a fork, from the priorities of the two nodes it leads to: 1 to 5 mark a shortcut kept for
// cars carrying weapons (1), for the back half of the field (3), for the front half and some cups (4), or always (5).
// Otherwise a coin toss. 0 if the node has no fork.
int32 AINodeChooseNodeRoute(ptr32<_sObject> pObj, ptr32<_sAINode> pNode)
{
    if (pNode && !pNode->next[1])
        return 0;
    const _sObject &obj = *pObj;
    const auto below = [](int64_t a, int64_t b) { return static_cast<uint64_t>(a) < static_cast<uint64_t>(b); };
    const int64_t racePos = obj.iRacePos;
    const int32_t half = static_cast<int32_t>(G(objectVarG).noObjects >> 1);
    const int32_t cup = G(frontEndVarG).cup;
    int32_t choice = rand() & 1;
    for (int32_t k = 0; k < 2; ++k)
    {
        const int8 priority = pNode->next[k]->priority;
        if (priority == 3)
            choice = below(racePos, half - 1) ? 1 - k : k;
        else if (priority == 1)
        {
            if (obj.weaponsHeld != 0)
                choice = 1 - k;
        }
        else if (priority == 4)
        {
            int32_t frontHalf = k;
            if (below(racePos, half))
                frontHalf = choice = 1 - k;
            if (static_cast<uint32_t>(cup) - 5u < 2u)
                choice = frontHalf;
            if (6 < cup)
                choice = k;
        }
        else if (priority == 5)
            choice = 1 - k;
    }
    return choice;
}

// Finds the node the car is in now, searching the route around its current node. A computer driver searches 8 nodes
// back, then 8 forward; anyone else searches both ways, then the nodes near its route position, then all nodes.
// Returns null if none contains the car.
ptr32<_sAINode> AINodeUpdateCurrent(ptr32<_sObject> pObj)
{
    _sCar_AI &carAI = pObj->carAI;
    if (!carAI.pCurNode)
        return nullptr;
    _sRecurseSCR &scr = *G(aiNodeVarG).pRecurseSCR;
    scr.pPos = ptr32<SVECTOR>(guest_addr(&G(svGlob)));
    scr.pNearestNode = nullptr;
    carPosition(*pObj);
    scr.iDistance = 0x10000000;
    scr.pObj = pObj;
    scr.iObjBit = 1 << (pObj->playerNo & 31);
    scr.iType = VfxAreWeInCar(pObj);
    if (computerDriven(*pObj))
    {
        scr.iRange = 0x10;
        AINodeBackTrackRecursive(carAI.pCurNode, 8);
        if (scr.pNearestNode)
            return scr.pNearestNode;
        scr.iRange = 8;
        AINodeForwardTrackRecursive(carAI.pCurNode, 8);
        return scr.pNearestNode;
    }
    scr.iRange = 0x10;
    AINodeBackTrackRecursive(carAI.pCurNode, 8);
    scr.iRange = 0x10;
    AINodeForwardTrackRecursive(carAI.pCurNode, 0x10);
    if (scr.pNearestNode)
    {
        carAI.iGettingLost = 0;
        return scr.pNearestNode;
    }
    AINodeNearestInRange(pObj);
    if (scr.pNearestNode)
    {
        carAI.iGettingLost = 0;
        return scr.pNearestNode;
    }
    carAI.iGoingWrongWay = 0;
    if (AINodeInAnyNode(pObj) != 0)
        carAI.iGettingLost = carAI.iGettingLost + 1;
    return scr.pNearestNode;
}

// The cosine of the angle between where the car points and the direction to its looking point, both flattened.
void AINodeUpdateAngleToRacingLine(ptr32<_sObject> pObj)
{
    const SVECTOR &pos = carPosition(*pObj);
    const SVECTOR &looking = pObj->carAI.svLookingPoint;
    SVECTOR toLooking{};
    toLooking.vx = static_cast<int16>(looking.vx - pos.vx);
    toLooking.vy = 0;
    toLooking.vz = static_cast<int16>(looking.vz - pos.vz);
    vecNormalise(toLooking, toLooking);
    sMat &gte = G(gteMat);
    gte.Xx = static_cast<int16>(-toLooking.vz);
    gte.Xy = 0;
    gte.Xz = toLooking.vx;
    std::memcpy(&G(matGlob), &pObj->pRendObj->matrix, sizeof(MATRIX));
    SVECTOR heading{};
    heading.vx = G(matGlob).m[0][2];
    heading.vy = 0;
    heading.vz = G(matGlob).m[2][2];
    vecNormalise(heading, heading);
    gteMulVec16(asVec16(heading));
    pObj->carAI.cosAngleToRacingLine = static_cast<int16>(G(gteOut).x);
}

namespace {

const uint32_t kTEditGetBestLapTime = sym::TEditGetBestLapTimeFromPermSaveBuffer, kTEditSetBestLapTime = sym::TEditSetBestLapTimeToPermSaveBuffer, kRCMusicSwitchLastLap = sym::RCMusicSwitchLastLap;
const uint32_t kSfxPlay = sym::SfxPlay, kSprintf = sym::sprintf, kFptodp = sym::fptodp, kAIControlAddress = sym::AIControl;
const uint32_t kTimeTrialRace = 0x100001fe, kTrackEditorWorld = 0x1000006b;

} // namespace

ptr32<_sVfx_Object> VfxAddNew(ptr32<_sObject> pPlayerObj, int32 iY, int32 iZ, int32 iType); // visfx12.cpp
ptr32<MATRIX> VfxCarMatrixPoi(ptr32<_sObject> pObj);
ptr32<SVECTOR> VfxCarVelocityPoi(ptr32<_sObject> pObj);
void PS2C_SetGteMatrixForDotProduct(ptr32<_sVec16> pVec);
void PS2C_GteMatrixMulVec16(ptr32<_sVec16> pVec);
int32 PS2C_GetDotProductResult();
void InputSetVibrationFlags(eInputPad ePad, uint8 padFlags);
void LineRender3D(ptr32<_sLine3D> pLine);
ptr32<char> FontPrint(int16 x, int16 y, ptr32<char> pString);

// Updates the car's distance to the finish line from its current node, and counts laps: the distance jumping up by
// most of a lap (and a half lap done since) is crossing the line, jumping down the other way is crossing it backwards
// (iLineClockOver -1 until it crosses again). A lap records its time, the best lap, the last-lap music and, after the
// last lap, hands the car to the computer driver. A human player in a time trial also checks the record. Then the
// wrong-way counter, from whether the car moves forwards while its distance grows, and the total distance raced.
// Returns 0 if the car has no node.
int32 AINodeUpdateFinishDistance(ptr32<_sObject> pObj)
{
    GuestFrame frame(0x60); // The facing vector is a local, at 0.
    if (!pObj || !pObj->carAI.pCurNode)
        return 0;
    _sObject &obj = *pObj;
    _sCar_AI &carAI = obj.carAI;
    mainClass &main = G(mainVarG);
    const sAINodeClass &ai = G(aiNodeVarG);
    if (main.raceType == kTimeTrialRace && obj.playerType == 0)
    {
        if (static_cast<uint32_t>(G(frontEndVarG).world) == kTrackEditorWorld)
        {
            if (obj.iBestLapTime < guest_call<int32_t>(kTEditGetBestLapTime))
            {
                guest_call(kTEditSetBestLapTime, obj.iBestLapTime);
                main.timeTrialBeaten = 1;
                VfxAddNew(pObj, 0, 1, 0x2c);
            }
        }
        else
        {
            const uint32_t times = guest_addr(&G(frontEndVarG)) + 0x19c; // gameStateData.gameConfig.timeTrials.times
            int32 &record = *ptr32<int32>(times + 4 * ee_rem(static_cast<int32_t>(main.level) - 1, 0x30));
            if (obj.iBestLapTime < record)
            {
                record = obj.iBestLapTime;
                main.timeTrialBeaten = 1;
                VfxAddNew(pObj, 0, 1, 0x2c);
            }
        }
    }
    const int32 along = AINodeDistanceAlong(pObj);
    carAI.iAlongNodeDist = along;
    int32_t distance = carAI.pCurNode->iFinishDist - along;
    const int32_t total = ai.nodeTotalDist;
    if (distance < 0)
        distance += total;
    int32_t previous = carAI.iFinishDist;
    const int32_t jump = previous - distance;
    if (jump < 6000 - total)
    {
        carAI.iLineClockOver = 0;
        if (carAI.iHalfLapDone != 0)
        {
            // Crossed the line forwards.
            const uint8 playerType = obj.playerType;
            const int16 laps = static_cast<int16>(carAI.iLapsCompleted + 1);
            carAI.iHalfLapDone = 0;
            carAI.iLapsCompleted = laps;
            if (players::isHuman(playerType))
            {
                if (playerType == 0)
                    G(pickupVarG).ultimatesGiven = laps;
                if (carAI.iLapsCompleted == main.iNumberOfLaps - 1 && players::isHere(playerType))
                {
                    guest_call(kRCMusicSwitchLastLap, carAI.iLapsCompleted); // $a0 still holds the lap count
                    speaker::placed(guest_addr(&obj)); // enhancement, read-only: whose last lap (the speaker)
                    guest_call(kSfxPlay, 0x37, 0xff, 0xf, 0xf, 0x128, 0, 0);
                    speaker::placed(0);
                }
            }
            const int32_t lap = carAI.iLapsCompleted;
            if (lap < 10)
            {
                const ptr32<_sTask> task = obj.pTask;
                const tTime now = main.time;
                obj.iLapTimes[lap] = now;
                if (task->pFnCallback.address != kAIControlAddress && lap != 0)
                {
                    const int32_t lapTime = now - obj.iLapTimes[lap - 1];
                    if (lapTime < obj.iBestLapTime)
                        obj.iBestLapTime = lapTime;
                }
                if (lap == main.iNumberOfLaps)
                {
                    // The race is over for this car: the computer drives it home.
                    obj.pPhysics->inputBrake = 0;
                    task->pFnCallback.address = kAIControlAddress;
                    carAI.sStuckOnNodeCount = 0x6e;
                    carAI.iTimeFinishedRace = obj.iLapTimes[lap] - obj.iLapTimes[0];
                    obj.tBoxMask = obj.tBoxMask | 0x8000000u;
                    carAI.sAIStateCount = 0;
                    carAI.bAIState = 0;
                    carAI.iSlowSpeedAccum = 0;
                    carAI.pStuckOnNode = nullptr;
                    const uint8 player = obj.playerType;
                    if (players::isHuman(player))
                    {
                        if (main.raceType != kTimeTrialRace)
                            VfxAddNew(pObj, obj.iRacePos, 0, 0x2b);
                        if (const int pad = players::viewOf(players::indexOf(player)); pad >= 2)
                            players::extra(pad).vibrationFlag = 0;
                        else if (pad >= 0)
                            InputSetVibrationFlags(pad == 0 ? INPUT_MULTITAP_1 : INPUT_MULTITAP_2, 0);
                    }
                }
            }
        }
    }
    else if (total - 0x1194 < jump)
        carAI.iLineClockOver = -1; // Crossed the line backwards.
    previous = carAI.iFinishDist;
    if (players::isHuman(obj.playerType) && previous != 0)
    {
        const MATRIX &m = *VfxCarMatrixPoi(pObj);
        SVECTOR &facing = *frame.local<SVECTOR>(0);
        facing.vx = m.m[0][2];
        facing.vy = m.m[1][2];
        facing.vz = m.m[2][2];
        PS2C_SetGteMatrixForDotProduct(VfxCarVelocityPoi(pObj).cast<_sVec16>());
        PS2C_GteMatrixMulVec16(frame.local<_sVec16>(0));
        const int32 forwards = PS2C_GetDotProductResult();
        previous = carAI.iFinishDist;
        if (0 < forwards)
        {
            const int32_t gained = distance - previous;
            if (static_cast<uint32_t>(gained - 1) < 499u)
            {
                carAI.iGoingWrongWay = carAI.iGoingWrongWay + gained;
                if (0x5dc < carAI.iGoingWrongWay)
                    carAI.iGoingWrongWay = 0x5dc;
            }
            else
            {
                carAI.iGoingWrongWay = carAI.iGoingWrongWay - 0x14;
                if (carAI.iGoingWrongWay < 0)
                    carAI.iGoingWrongWay = 0;
            }
        }
    }
    const int32_t half = ai.nodeTotalDist >> 1;
    if (!(previous < half && previous < half - (ai.nodeTotalDist >> 2)))
    {
        if (previous < half && distance < half - (ai.nodeTotalDist >> 2))
            carAI.iHalfLapDone = 1;
    }
    const int32_t finished = carAI.iTimeFinishedRace;
    carAI.iFinishDist = distance;
    if (finished == 0)
    {
        const int32_t lapLength = ai.nodeTotalDist;
        const uint32_t length = static_cast<uint32_t>(lapLength);
        carAI.iTotalRacedDist = static_cast<int32>((length - static_cast<uint32_t>(distance)) + static_cast<uint32_t>(carAI.iLapsCompleted) * length +
                                                   static_cast<uint32_t>(carAI.iLineClockOver) * length);
    }
    return 1;
}

namespace {

// sprintf into the debug text buffer, then printed at (20, y). The value goes in $a2 whole (64 bits, as the original
// passes the double fptodp returns).
void debugPrint(int16 y, uint32_t format, uint64_t value)
{
    const uint32_t buffer = sym::buff; // buff
    EeScheduler &scheduler = g_runtime->eeScheduler();
    R5900Context &ctx = scheduler.runningContext();
    SET_GPR_S32((&ctx), 4, static_cast<int32_t>(buffer));
    SET_GPR_S32((&ctx), 5, static_cast<int32_t>(format));
    SET_GPR_U64((&ctx), 6, value);
    scheduler.callGuestFromNative(ctx, kSprintf);
    FontPrint(0x14, y, ptr32<char>(buffer));
}

uint64_t signExtend(int32_t value) { return static_cast<uint64_t>(static_cast<int64_t>(value)); }

} // namespace

// Debug display of the route (nothing calls it): each node's edges, racing line and overtaking line to its next nodes;
// each car's current node and, for the computer cars, the line to the point it steers at and its stuck node. Then the
// first car's distance to the finish, a counter, its node's priority and its speed as text.
void AINodeRender()
{
    GuestFrame frame(0x1f0);
    const auto line = [&](uint32_t offset) -> _sLine3D & { return *frame.local<_sLine3D>(offset); };
    _sLine3D &left = line(0x60), &right = line(0x80), &racing = line(0xa0), &centre = line(0xc0), &overtake = line(0xe0);
    const auto setColour = [](_sLine3D &l, uint8 r, uint8 g, uint8 b)
    {
        l.red = r;
        l.green = g;
        l.blue = b;
    };
    overtake.blue = 0xa8;
    centre.flags = 2;
    left.flags = 2;
    setColour(left, 0xa8, 0, 0);
    line(0x100).flags = 2; // Two lines it sets up and never draws.
    setColour(line(0x100), 0xa8, 0, 0);
    right.flags = 2;
    setColour(right, 0, 0xa8, 0);
    line(0x120).flags = 2;
    setColour(line(0x120), 0, 0xa8, 0);
    racing.flags = 2;
    setColour(racing, 0xa8, 0xa8, 0xa8);
    overtake.flags = 2;
    overtake.red = 0xa8;
    overtake.green = 0;

    const sAINodeClass &ai = G(aiNodeVarG);
    const auto copyPoint = [](SVECTOR &to, const SVECTOR &from) { to.vx = from.vx, to.vy = from.vy, to.vz = from.vz; };
    ptr32<_sAINode> node = ai.pNode;
    for (int32_t i = 0; i < static_cast<int16>(ai.noNodesSingle); ++i, node = node + 1)
    {
        const _sAINode &n = *node;
        const _sAINode &next = *n.next[0];
        copyPoint(left.start, n.node[0]);
        copyPoint(left.end, next.node[0]);
        copyPoint(right.start, n.node[1]);
        copyPoint(right.end, next.node[1]);
        racing.start = n.centre;
        racing.end = next.centre;
        overtake.start = n.overCentre;
        overtake.end = next.overCentre;
        LineRender3D(frame.local<_sLine3D>(0x60));
        LineRender3D(frame.local<_sLine3D>(0x80));
        LineRender3D(frame.local<_sLine3D>(0xa0));
        LineRender3D(frame.local<_sLine3D>(0xe0));
        if (n.next[1])
        {
            racing.start = n.centre;
            racing.end = n.next[1]->centre;
            overtake.start = n.overCentre;
            overtake.end = n.next[1]->overCentre;
            LineRender3D(frame.local<_sLine3D>(0xa0));
            LineRender3D(frame.local<_sLine3D>(0xe0));
        }
    }

    const sObjectClass &objects = G(objectVarG);
    for (uint32_t i = 0; i < objects.noObjects; ++i)
    {
        const ptr32<_sObject> pObj = objects.list[i];
        if (!pObj)
            continue;
        if (pObj->carAI.pCurNode)
        {
            centre.start = pObj->carAI.pCurNode->centre;
            centre.end = pObj->carAI.pCurNode->centre;
            setColour(centre, 0, 0, 0xff);
            centre.end.vy = static_cast<int16>(centre.end.vy + 0x96);
            LineRender3D(frame.local<_sLine3D>(0xc0));
        }
        if (pObj->pTask->pFnCallback.address != kAIControlAddress)
            continue;
        const _sObject &obj = *objects.list[i];
        const sVec32 &pos = obj.pPhysics->pInteger->pos;
        SVECTOR &glob = G(svGlob);
        glob.vx = static_cast<int16>(pos.x >> 8);
        glob.vy = static_cast<int16>(pos.y >> 8);
        glob.vz = static_cast<int16>(pos.z >> 8);
        centre.start = glob;
        *frame.local<SVECTOR>(0x140) = glob;
        centre.end = obj.carAI.svLookingPoint;
        setColour(centre, 0xff, 0xff, 0);
        LineRender3D(frame.local<_sLine3D>(0xc0));
        const ptr32<_sAINode> stuck = objects.list[i]->carAI.pStuckOnNode;
        if (stuck)
        {
            centre.start = stuck->centre;
            centre.end = stuck->centre;
            setColour(centre, 0xff, 0xff, 0);
            centre.end.vy = static_cast<int16>(centre.end.vy + 0xfa);
            LineRender3D(frame.local<_sLine3D>(0xc0));
        }
    }

    const _sObject &first = *objects.list[0];
    const uint32_t intFormat = (sym::sec_sdata + 0x8u), speedFormat = (sym::sec_rodata + 0x58u); // "%d", "speed %d"
    debugPrint(0x28, intFormat, signExtend(first.carAI.pCurNode->iFinishDist));
    debugPrint(0x32, intFormat, signExtend(G(ppp)));
    debugPrint(0x3c, intFormat, signExtend(first.carAI.pCurNode->priority));
    const uint64_t speed = [&]
    {
        EeScheduler &scheduler = g_runtime->eeScheduler();
        R5900Context &ctx = scheduler.runningContext();
        ctx.f[12] = objects.list[0]->pPhysics->speed;
        scheduler.callGuestFromNative(ctx, kFptodp);
        return static_cast<uint64_t>(GPR_U64((&ctx), 2));
    }();
    debugPrint(0x44, speedFormat, speed);
}

// AI.c

void AIInit(int32 noAI)
{
    G(aiVarG).noAIPlayers = noAI;
}

// Steering correction away from the car just ahead, if it is within 1000 units: +32 or -32 depending on which side
// of this car it is.
int32 AIAdjustForTooCloseToCarAhead(ptr32<_sObject> pObj, int32 i)
{
    _sCar_AI &carAI = pObj->carAI;
    const ptr32<_sObject> ahead = carAI.pNearestObjInFront;
    if (carAI.iTimeFinishedRace != 0 || !ahead || carAI.distNearestCarInFront >= 1000)
        return 0;
    SVECTOR here, there;
    const uint64_t herePacked = AIN_CarPositionVal(pObj);
    std::memcpy(&here, &herePacked, 8);
    const uint64_t therePacked = AIN_CarPositionVal(ahead);
    std::memcpy(&there, &therePacked, 8);
    const MATRIX &m = *AIN_CarMatrixPoi(pObj);
    sMat &gte = G(gteMat);
    gte.Xx = static_cast<int16>(there.vx - here.vx);
    gte.Xy = static_cast<int16>(there.vy - here.vy);
    gte.Xz = static_cast<int16>(there.vz - here.vz);
    sVec16 side;
    side.x = m.m[0][0];
    side.y = m.m[1][0];
    side.z = m.m[2][0];
    gteMulVec16(side);
    return G(gteOut).x > 0 ? -0x20 : 0x20;
}

// Rubber-banding: a computer car ahead of the human players eases off. i is its throttle.
int32 AIPlayCatchup(ptr32<_sObject> pObj, int32 i)
{
    if (VfxAreWeInCar(pObj) == 0)
        return i;
    const sObjectClass &objects = G(objectVarG);
    if (computerDriven(*objects.list[0]))
        return i;
    // The human to measure against: player one, or in a two-player race whichever is further ahead.
    ptr32<_sObject> human = objects.list[0];
    if (!computerDriven(*objects.list[1]) && objects.list[0]->iRacePos < objects.list[1]->iRacePos)
        human = objects.list[1];
    int32_t lead = pObj->carAI.iTotalRacedDist - human->carAI.iTotalRacedDist;
    if (lead < 0)
        return i;
    lead = (lead - 8000) >> 8;
    if (lead < 4)
        lead = 4;
    const int32_t cup = G(frontEndVarG).cup;
    if (4 < cup)
        lead >>= 1;
    if (6 < cup)
        lead >>= 1;
    if (0x23 < lead)
        lead = 0x23;
    i -= lead;
    if (0x7f < i)
        i = 0x7f;
    if (i < 0x10)
        i = 0x10;
    return i;
}

// Moves the car's current node along the route and keeps its last valid node, which only ever moves forward. A car
// whose search fails falls back to its last valid node. Then updates its distance to the finish.
void AIUpdateObjectNode(ptr32<_sObject> pObj)
{
    GuestFrame frame(0x20); // So the guest code it calls sees the stack as under the original.
    _sCar_AI &carAI = pObj->carAI;
    ptr32<_sAINode> current = carAI.pCurNode;
    if (!current)
    {
        carAI.pCurNode = AINodeNearest(pObj);
        current = carAI.pCurNode;
    }
    else
    {
        if (G(hudVarG).iReadySteadyGo == 0)
        {
            carAI.sStuckOnNodeCount = static_cast<int16>(carAI.sStuckOnNodeCount - 1);
            if (carAI.sStuckOnNodeCount < 0)
                carAI.sStuckOnNodeCount = 0;
        }
        const ptr32<_sAINode> previous = carAI.pPrevValidNode;
        // Moving back to an earlier node adds to the count of frames the car has been stuck.
        if (previous && previous != current && current->iFinishDist < previous->iFinishDist)
        {
            if (0x6e < carAI.sStuckOnNodeCount)
                carAI.sStuckOnNodeCount = 0x6e;
            carAI.sStuckOnNodeCount = static_cast<int16>(carAI.sStuckOnNodeCount + 0x14);
        }
        carAI.pPrevValidNode = current;
        carAI.pCurNode = AINodeUpdateCurrent(pObj);
        current = carAI.pCurNode;
        if (!current && !computerDriven(*pObj))
        {
            carAI.pCurNode = carAI.pPrevValidNode;
            current = carAI.pCurNode;
        }
    }
    if (!current)
    {
        carAI.pCurNode = carAI.pPrevValidNode;
        return;
    }
    if (current->priority == 10)
        carAI.iHalfLapDone = 1;
    AINodeUpdateFinishDistance(pObj);
}

// Resets every car's race state before the start.
void AISetupCars()
{
    sObjectClass &objects = G(objectVarG);
    sAIClass &ai = G(aiVarG);
    for (uint32_t index = 0; index < objects.noObjects; ++index)
    {
        const ptr32<_sObject> pObj = objects.list[index];
        _sObject &obj = *pObj;
        _sCar_AI &carAI = obj.carAI;
        _sFPhysLibCar &physics = *obj.pPhysics;
        carAI.iLapsCompleted = -1;
        carAI.iHalfLapDone = 1;
        carAI.pCurNode = nullptr;
        carAI.pPrevValidNode = nullptr;
        carAI.iGettingLost = 0;
        carAI.iGoingWrongWay = 0;
        carAI.iFinishDist = 0;
        carAI.iTotalRacedDist = 0;
        carAI.iLineClockOver = 0;
        carAI.bOvertaking = 0;
        for (int lap = 8; lap >= 0; --lap)
            obj.iLapTimes[lap] = 0;
        physics.inputEngineThrottle = 0;
        physics.inputSteerAngle = 0;
        carAI.bAIState = 0;
        carAI.pNearestObjInFront = nullptr;
        carAI.pNearestObjBehind = nullptr;
        obj.iBestLapTime = 0x10000000;
        carAI.sStuckOnNodeCount = 0x6e;
        raceOrderAt(index).pObject = pObj;
        carAI.iTimeFinishedRace = 0;
        carAI.sAIStateCount = 0;
        carAI.iSlowSpeedAccum = 0;
        carAI.pStuckOnNode = nullptr;
        raceOrderAt(index).modelType = 0;
        AIUpdateObjectNode(pObj);
    }
    ai.player2CameIn = 0;
    ai.player1CameIn = 0;
    players::clearPlaces();
}

// Steering correction from the track's edges: positive towards the right edge when the car is near the left one,
// and the other way. Only on nodes without a fork. The edge directions are recomputed when the car reaches a new node.
int32 AIAdjustForTrackEdges(ptr32<_sObject> pObj)
{
    _sCar_AI &carAI = pObj->carAI;
    const ptr32<_sAINode> nodePtr = carAI.pCurNode;
    const _sAINode &node = *nodePtr;
    if (node.next[1])
        return 0;
    if (nodePtr != carAI.pPrevValidNode)
    {
        const _sAINode &next = *node.next[0];
        carAI.svRightEdge.vy = 0;
        carAI.svRightEdge.vx = static_cast<int16>(next.node[0].vx - node.node[0].vx);
        carAI.svRightEdge.vz = static_cast<int16>(next.node[0].vz - node.node[0].vz);
        carAI.svLeftEdge.vy = 0;
        carAI.svLeftEdge.vx = static_cast<int16>(next.node[1].vx - node.node[1].vx);
        carAI.svLeftEdge.vz = static_cast<int16>(next.node[1].vz - node.node[1].vz);
        vecNormalise(carAI.svRightEdge, carAI.svRightEdge);
        vecNormalise(carAI.svLeftEdge, carAI.svLeftEdge);
    }
    const SVECTOR &pos = *AIN_CarPositionPoi(pObj);
    const int16_t along = static_cast<int16_t>(carAI.iAlongNodeDist);
    // How close the car is to each edge, at its distance along the node: 240 at the edge, 0 from 240*16 units away.
    const auto nearness = [&](const SVECTOR &edgeDir, const SVECTOR &edgeStart)
    {
        sVec16 toEdge;
        vec16MulScaler(toEdge, asVec16(edgeDir), along);
        toEdge.x = static_cast<int16>(toEdge.x + (edgeStart.vx - pos.vx));
        toEdge.y = static_cast<int16>(toEdge.y + (edgeStart.vy - pos.vy));
        toEdge.z = static_cast<int16>(toEdge.z + (edgeStart.vz - pos.vz));
        const uint32_t d = vec16LengthSquared(toEdge) >> 8;
        return d < 0xf0 ? static_cast<int32_t>(0xf0 - d) : 0;
    };
    const int32_t left = nearness(carAI.svLeftEdge, node.node[1]);
    const int32_t right = nearness(carAI.svRightEdge, node.node[0]);
    return (left - right) >> 2;
}

// PLAYER.c

// Brake lights: on while braking, reversing against the car's motion or throttling hard against it, and when
// slowing from speed with little throttle.
void PlayerDetectBraking(ptr32<_sObject> pObject)
{
    _sObject &obj = *pObject;
    const _sFPhysLibCar &car = *obj.pPhysics;
    bool on = false;
    if (car.mode == 1)
    {
        const int16_t throttle = car.inputEngineThrottle;
        const ee_float forward = (car.mat.Xz * car.vel.x + car.mat.Yz * car.vel.y + car.mat.Zz * car.vel.z) * ee_float(0.00024414062f);
        const ee_float speed = float_from_bits(float_bits(forward) & 0x7FFFFFFFu);
        const ee_float threshold = G(speedyThreshold);
        if (car.inputBrake != 0)
            on = true;
        else if (throttle < -1 && 1.0f < forward.v)
            on = true;
        else if (1 < throttle && forward.v < -1.0f)
            on = true;
        else if (threshold.v < speed.v && throttle < 0x50)
            on = true;
        else if (speed.v < (-threshold).v)
            on = -0x50 < throttle;
    }
    obj.lightsOn = static_cast<int8>(on ? obj.lightsOn | 1 : obj.lightsOn & 0xfe);
}

namespace {

// Raises a pad's motors to these levels if they are lower, and marks the pad to be sent the new values. The player
// number is not checked, so the entries are addressed as the original does: past the two pads, the writes land in
// the neighbouring fields, and the compiler must not assume they don't overlap.
void raiseVibration(uint32_t player, uint8 left, uint8 right)
{
    if (online::on()) // the pad of a player here
    {
        const int pad = players::viewOf(static_cast<int>(player));
        if (pad < 0)
            return;
        player = static_cast<uint32_t>(pad);
    }
    if (players::isExtraNo(static_cast<int32_t>(player)))
    {
        sMotors &shock = players::extra(static_cast<int>(player)).shock;
        shock.motor0 = std::max(shock.motor0, right);
        if (shock.motor1 < left)
            shock.motor1 = std::min<uint8>(left, 0x20);
        return;
    }
    const uint32_t input = guest_addr(&G(inputVarG));
    uint8 *motors = static_cast<uint8 *>(guest_host(input + offsetof(inputClass, userShockVals) + player * sizeof(sMotors)));
    const uint32_t signal = input + offsetof(inputClass, signalSent) + player * 4u;
    const auto clearSignal = [&] { std::memset(guest_host(signal), 0, 4); };
    if (motors[0] < right)
    {
        motors[0] = right;
        clearSignal();
    }
    if (motors[1] < left)
    {
        motors[1] = left;
        clearSignal();
        if (0x20 < motors[1]) // Read back: clearing the signal may have overwritten it.
            motors[1] = 0x20;
    }
}

} // namespace

// Rumble from the forces on the car: big impulses shake both motors, smaller ones the left; wheels in the air
// (flags 0xe0) add a little. Levels fade each frame, and the rumble stops after 150 frames of continuous shaking
// until the car has been still for 25.
void PlayerPhysicsVibrations(ptr32<_sObject> pObject)
{
    const uint32_t player = pObject->playerNo;
    const _sFPhysLibCar &car = *pObject->pPhysics;
    // Per-player counters, addressed as the original does (see raiseVibration).
    const auto counter = [player](int32_t (&array)[2]) -> int32_t & { return *static_cast<int32_t *>(guest_host(guest_addr(&array) + player * 4u)); };
    players::Extra *const extra = players::isExtraNo(static_cast<int32_t>(player)) ? &players::extra(static_cast<int>(player)) : nullptr;
    int32_t &left = extra ? extra->vibLeft : counter(G(vibLeft));
    int32_t &right = extra ? extra->vibRight : counter(G(vibRight));
    int32_t &shaking = extra ? extra->vibCount : counter(G(vibCount));
    int32_t &still = extra ? extra->noVibCount : counter(G(noVibCount));
    left = left < 3 ? 0 : left - 3;
    right = right < 1 ? 0 : right - 1;
    const ee_float x = car.impulse.x, y = car.impulse.y, z = car.impulse.z;
    const int32_t force = ee_ftoi(ee_sqrt(x * x + y * y + z * z));
    if (force < 0xfa1)
    {
        if (400 < force)
            left += force / 100;
    }
    else
    {
        const int32_t oldRight = right;
        left += 0x28;
        right = oldRight + 5;
    }
    if ((car.flags & 0xe0) != 0)
        left += 3;
    int32_t level = left;
    if (0x28 < level)
    {
        level = 0x28;
        left = 0x28;
    }
    if (0xe < right)
        right = 0xe;
    if (level == 0 && right == 0)
    {
        if (0x19 < ++still)
            shaking = 0;
    }
    else
    {
        ++shaking;
        still = 0;
    }
    if (shaking < 0x96)
        raiseVibration(player, static_cast<uint8>(left), static_cast<uint8>(right));
}

void PlayerSetVibrate(uint8 vibLeft, uint8 vibRight, uint8 playerNum)
{
    raiseVibration(playerNum, vibLeft, vibRight);
}

// Turns a stick or button into a steering value from -127 to 127. A stick pushed past 60 switches the control to
// analogue (*data = 1), which reads the stick through a response curve until a button is pressed; buttons move the
// value 15 a frame towards their side (10 once past it) and let it return to the centre by 15 a frame.
int32_t ProcessControlInput(ptr32<int16> inputInOut, int32_t analogueIn, int32_t digitalIn, ptr32<int8> data)
{
    int32_t analogue = *data;
    int32_t value = 0;
    if (analogue != 0)
    {
        if (digitalIn == 0)
        {
            // Indexed as the original does, with no bounds: the address wraps like any guest address.
            const uint32_t magnitude = analogueIn < 0 ? 0u - static_cast<uint32_t>(analogueIn) : static_cast<uint32_t>(analogueIn);
            const int32_t curved = *static_cast<int8_t *>(guest_host(guest_addr(&G(curvedata)) + magnitude));
            value = analogueIn < 0 ? -curved : curved;
        }
        else
        {
            *data = 0;
            analogue = 0;
        }
    }
    if (analogue == 0)
    {
        const int32_t current = *inputInOut;
        if (digitalIn < 0)
            value = current < -0xe ? current - 10 : current - 0xf;
        else if (digitalIn == 0)
            value = current >= 0x10 ? current - 0xf : current > -0x10 ? 0 : current + 0xf;
        else
            value = current < 0xf ? current + 0xf : current + 10;
        if (0x3c < (analogueIn < 0 ? static_cast<int32_t>(0u - static_cast<uint32_t>(analogueIn)) : analogueIn))
        {
            analogue = 1;
            *data = 1;
        }
    }
    if (0x7f < value)
        value = 0x7f;
    if (value < -0x7f)
        value = -0x7f;
    *inputInOut = static_cast<int16>(value);
    return analogue;
}

// In a two-player race the player in front loses up to 4/64 of their throttle, by how far they lead.
int32 PlayerCatchup(ptr32<_sObject> pObj, int32 i)
{
    const sObjectClass &objects = G(objectVarG);
    const ptr32<_sObject> other = objects.list[0] == pObj ? objects.list[1] : objects.list[0];
    int32_t lead = (pObj->carAI.iTotalRacedDist - other->carAI.iTotalRacedDist) >> 10;
    if (4 < lead)
        lead = 4;
    if (0 < lead && 100 < i)
        i = (i * (0x40 - lead)) >> 6;
    return i;
}

void PlayerTerm()
{
    InputSetVibrationFlags(INPUT_MULTITAP_1, 0);
    InputSetVibrationFlags(INPUT_MULTITAP_2, 0);
    for (int p = 2; p < players::kMaxPlayers; ++p)
        players::extra(p) = players::Extra{};
}

// The pad buttons for each control, by the controller layout chosen in the front end (0xff: not used).
void PlayerInit(int32 noPlayers)
{
    static const uint8 kPlayer1[4][12] = {
        {7, 5, 14, 15, 11, 13, 12, 10, 0, 4, 6, 8},
        {0xff, 0xff, 0xff, 0xff, 11, 9, 10, 8, 0, 4, 6, 12},
        {7, 5, 14, 15, 11, 9, 12, 10, 0, 4, 6, 8},
        {0xff, 0xff, 0xff, 0xff, 12, 14, 15, 10, 0, 4, 6, 11},
    };
    static const uint8 kPlayer2[4][12] = {
        {0x17, 0x15, 0x1e, 0x1f, 0x1b, 0x1d, 0x1c, 0x1a, 0x10, 0x14, 0x16, 0x18},
        {0xff, 0xff, 0xff, 0xff, 0x1b, 0x19, 0x1a, 0x18, 0x10, 0x14, 0x16, 0x1c},
        {0x17, 0x15, 0x1e, 0x1f, 0x1b, 0x19, 0x1c, 0x1a, 0x10, 0x14, 0x16, 0x18},
        {0xff, 0xff, 0xff, 0xff, 0x1c, 0x1e, 0x1f, 0x1a, 0x10, 0x14, 0x16, 0x1b},
    };
    sPlayerClass &pair = G(playerVarG);
    const sFrontEndClass &frontEnd = G(frontEndVarG);
    for (int p = 0; p < 2; ++p)
    {
        // Layout 4 is the same as layout 0; any other value leaves the keys alone.
        const uint32_t layout = static_cast<uint32_t>(frontEnd.gameStateData.playerConfig[p].controllerConfig);
        if (layout < 5)
            std::memcpy(pair.player[p].keys, (p == 0 ? kPlayer1 : kPlayer2)[layout == 4 ? 0 : layout], 12);
    }
    if (online::on()) // (the last race's steering and throttle ramps stay in the original; each PC's last race was another)
        for (int p = 0; p < 2; ++p)
            pair.player[p].input = pair.player[p].prevInput = sPlayerInput{};
    pair.noPlayers = noPlayers;
    InputSetVibrationFlags(INPUT_MULTITAP_1, frontEnd.gameStateData.playerConfig[0].vibrationOnOff == 0 ? 1 : 0);
    if (noPlayers == 2)
        InputSetVibrationFlags(INPUT_MULTITAP_2, frontEnd.gameStateData.playerConfig[1].vibrationOnOff == 0 ? 1 : 0);
    // Players 3 and up: player 1's controller layout and vibration, on their own pads.
    for (int p = 2; p < players::kMaxPlayers; ++p)
    {
        players::extra(p) = players::Extra{};
        players::extra(p).vibrationFlag = p < noPlayers ? G(inputVarG).vibrationFlags[0] : 0;
        for (int k = 0; k < 12; ++k)
        {
            const uint8 key = pair.player[0].keys[k];
            players::player(p).keys[k] = key == 0xff ? key : static_cast<uint8>(key + 16 * p);
        }
    }
    if (noPlayers > 2)
        InputSetVibrationFlags(INPUT_MULTITAP_2, frontEnd.gameStateData.playerConfig[1].vibrationOnOff == 0 ? 1 : 0);
    players::setMenuPad(0, -1);
    players::setMenuPad(1, -1);
    ps2_input_bindings::setPlayers(online::on() ? online::locals() : noPlayers);
    ps2_input_bindings::setMenuOwner(-1);
}

// The AI driving loop and the systems it calls that are not native yet, through guest_call.
namespace {

const uint32_t kPhysicsRightCar = sym::PhysicsRightCar, kPhysicsResetCar = sym::PhysicsResetCar, kVfxAddNew = sym::VfxAddNew;
const uint32_t kObjectWeaponAffect = sym::ObjectWeaponAffect, kTaskCachedInsert = sym::TaskCachedInsert, kWeaponRelativeAngle = sym::WeaponRelativeAngle;
const uint32_t kWeaponRocketTestLockon = sym::WeaponRocketTestLockon, kObjectGiveNextWeapon = sym::ObjectGiveNextWeapon, kWeaponSpawn = sym::WeaponSpawn;
const uint32_t kRCMusicChain = sym::RCMusicChain, kObjectAllRemoveWeapons = sym::ObjectAllRemoveWeapons, kRevSfxPlay3D = sym::RevSfxPlay3D;
const uint32_t kCameraPlaceAtAINode = sym::CameraPlaceAtAINode;

ee_float rodataFloat(uint32_t address)
{
    return *static_cast<ee_float *>(guest_host(address));
}

int16_t weaponRelativeAngle(ptr32<_sObject> from, ptr32<_sObject> to)
{
    return static_cast<int16_t>(guest_call<int32_t>(kWeaponRelativeAngle, from, to));
}

} // namespace

uint16 RandomGetRange(uint16 lower, uint16 upper);
uint16 RandomGetNDRange(uint16 lower, uint16 upper);

// Whether a computer car fires its weapon now: 0 no, 1 fire, 2 fire the weapon's other way (backwards). Only on the
// ground, and the rules depend on the weapon.
int32 AIWeaponDecideToFire(ptr32<_sObject> pObject, tTime time)
{
    _sObject &obj = *pObject;
    // The original's 0x80-byte frame: hit point, normal, material.
    GuestFrame frame(0x80);
    if (obj.respawn != 0 || obj.weaponAffect == 5)
        return 0;
    const ptr32<_sColCellVecPSX> pos(guest_addr(&obj.pos16));
    if (!AColDownCast(pos, frame.local<_sColCellVecPSX>(0), frame.local<_sColNormalPSX>(0x10), frame.local<uint8>(0x20)))
        return 0;
    _sCar_AI &carAI = obj.carAI;
    const ptr32<_sObject> front = carAI.pNearestObjInFront, behind = carAI.pNearestObjBehind;
    switch (obj.weaponType)
    {
    case 8: // Fires once at a car ahead within about 22 degrees, on a 1 in 25 chance.
    {
        if (obj.aiFire != 0 || !front)
            return 0;
        const int16_t first = weaponRelativeAngle(pObject, front);
        const int16_t angle = weaponRelativeAngle(pObject, carAI.pNearestObjInFront);
        if (first < 1 ? 0x3ff < -angle : 0x3ff < angle)
            return 0;
        if (RandomGetRange(0, 0x19) != 0)
            return 0;
        obj.aiFire = 1;
        return 1;
    }
    case 1: // Rockets: fire at a locked target, now and then otherwise, sometimes backwards.
        if (!front)
        {
            RandomGetRange(0, 100);
            return 2;
        }
        guest_call(kWeaponRocketTestLockon, pObject);
        if (obj.weaponLock != 0)
            return RandomGetRange(0, 0xf) == 0 ? 1 : 0;
        if (RandomGetRange(0, 100) < 2)
            return 1;
        if (RandomGetRange(0, 100) < 2)
            return 2;
        return 0;
    case 4: // Within 2000 of a car in front, or failing that of one behind.
    {
        ptr32<_sObject> other = front;
        if (other)
        {
            if (other->carAI.iTotalRacedDist - carAI.iTotalRacedDist < 2000)
                return 1;
        }
        other = behind;
        if (!other)
            return 0;
        return carAI.iTotalRacedDist - other->carAI.iTotalRacedDist < 2000 ? 1 : 0;
    }
    case 5: // When the car ahead is 400 to 1000 or 2000 units ahead, allowing for speed, and within 22 degrees.
    {
        if (!front)
            return 0;
        int32_t gap = front->carAI.iTotalRacedDist - carAI.iTotalRacedDist;
        gap -= ee_ftoi(obj.pPhysics->speed * ee_itof(gap) * rodataFloat(sym::lit4_327588));
        if (399 < gap && 0x3e6u < static_cast<uint32_t>(gap) - 0x3e9u)
            return 0;
        const int16_t first = weaponRelativeAngle(pObject, front);
        const int16_t angle = weaponRelativeAngle(pObject, carAI.pNearestObjInFront);
        if (0 < first)
            return 0x3ff < angle ? 0 : 1;
        return -angle < 0x400 ? 1 : 0;
    }
    case 11: // Rarely; forwards or backwards towards whichever car is nearer.
    {
        const int32_t ahead = front ? front->carAI.iTotalRacedDist - carAI.iTotalRacedDist : 500000;
        const int32_t back = behind ? carAI.iTotalRacedDist - behind->carAI.iTotalRacedDist : 500000;
        if (2 < RandomGetNDRange(0, 100))
            return 0;
        if (RandomGetNDRange(0, 100) < 0xf)
            return 1;
        if (RandomGetNDRange(0, 100) < 0xf)
            return 2;
        return back < ahead ? 1 : 2;
    }
    default:
        return RandomGetRange(0, 99) == 0 ? 1 : 0;
    }
}

// Picks up the next weapon if one is due, and fires it if the computer decides to.
void AITestWeapon(ptr32<_sObject> pObject, tTime time)
{
    // The original's 0x60-byte frame: the weapon definition at 0, the position at 0x20, copied to 0x10. Fields of the
    // definition the original doesn't set keep whatever the stack held.
    GuestFrame frame(0x60);
    guest_call(kObjectGiveNextWeapon, pObject);
    _sObject &obj = *pObject;
    if (obj.weaponType == 0 || obj.weaponFiring != 0)
        return;
    const int32_t fire = AIWeaponDecideToFire(pObject, time);
    if (fire == 0)
        return;
    _sWeaponDef &def = *frame.local<_sWeaponDef>(0);
    def.owner = obj.playerNo;
    const ptr32<_sObject> target = obj.carAI.pNearestObjInFront ? obj.carAI.pNearestObjInFront : obj.carAI.pNearestObjBehind;
    def.target = target ? static_cast<int16>(target->playerNo) : 0x7f;
    def.specialFire = static_cast<int16>(fire - 1);
    def.no = obj.weaponType;
    int16_t *built = reinterpret_cast<int16_t *>(frame.local<int16_t>(0x20).get());
    built[0] = static_cast<int16_t>(ee_ftoi(obj.pos16.x));
    built[1] = static_cast<int16_t>(ee_ftoi(obj.pos16.y));
    built[2] = static_cast<int16_t>(ee_ftoi(obj.pos16.z));
    std::memcpy(frame.local<int16_t>(0x10).get(), built, 6);
    guest_call(kWeaponSpawn, frame.local<void>(0x10), frame.local<void>(0), time);
    obj.weaponType = 0;
    obj.oCol.updated = 1;
}

// PLAYER.c: the human players' cars.

namespace {

const uint32_t kObjectTestWaterEscape = sym::ObjectTestWaterEscape, kCameraNextMode = sym::CameraNextMode, kInputPressureModePadPresent = sym::InputPressureModePadPresent;

} // namespace

// Fires the car's weapon, if it has one ready, it is not already firing or respawning, and there is ground below it.
// The target is the nearest car in front, else the nearest behind. Holding down fires the rocket backwards, holding up
// the weapon 11 the other way.
void PlayerSpawnWeapon(ptr32<_sObject> pObject, tTime time, int32 owner)
{
    // The original's 0xb0-byte frame: the weapon definition at 0 (fields it does not set keep what the stack held),
    // the down cast's results at 0x20 to 0x40 and the position at 0x60, copied to 0x50.
    GuestFrame frame(0xb0);
    _sObject &obj = *pObject;
    if (obj.weaponType == 0 || obj.weaponFiring != 0 || obj.respawn != 0)
        return;
    if (!AColDownCast(ptr32<_sColCellVecPSX>(guest_addr(&obj.pos16)), frame.local<_sColCellVecPSX>(0x30), frame.local<_sColNormalPSX>(0x20),
                      frame.local<uint8>(0x40)))
        return;
    if (obj.weaponAffect == 5)
        return;
    _sWeaponDef &def = *frame.local<_sWeaponDef>(0);
    def.owner = static_cast<int16>(owner);
    const ptr32<_sObject> target = obj.carAI.pNearestObjInFront ? obj.carAI.pNearestObjInFront : obj.carAI.pNearestObjBehind;
    def.target = target ? static_cast<int16>(target->playerNo) : 0x7f;
    def.specialFire = 0;
    const uint8 weapon = obj.weaponType;
    const ePlayerInput response = players::playerOf(obj).input.response;
    if (weapon == 1 && (response & PLAYER_INPUT_DOWN) != 0)
        def.specialFire = 1;
    if (weapon == 0xb && (players::playerOf(obj).input.response & PLAYER_INPUT_UP) != 0)
        def.specialFire = 1;
    def.no = obj.weaponType;
    int16_t *built = frame.local<int16_t>(0x60).get();
    built[0] = static_cast<int16_t>(ee_ftoi(obj.pos16.x));
    built[1] = static_cast<int16_t>(ee_ftoi(obj.pos16.y));
    built[2] = static_cast<int16_t>(ee_ftoi(obj.pos16.z));
    std::memcpy(frame.local<int16_t>(0x50).get(), built, 6);
    guest_call(kWeaponSpawn, frame.local<void>(0x50), frame.local<void>(0), time);
    obj.weaponType = 0;
    obj.oCol.updated = 1;
}

// Picks up the next weapon if one is due, keeps the rocket's lock-on, and fires when the fire button goes down.
void PlayerTestWeapon(ptr32<_sObject> pObject, tTime time)
{
    GuestFrame frame(0x60); // PlayerSpawnWeapon's frame (and its stale definition fields) sits below it.
    _sObject &obj = *pObject;
    const sPlayer &player = players::playerOf(obj);
    guest_call(kObjectGiveNextWeapon, pObject);
    if (obj.weaponType == 1)
        guest_call(kWeaponRocketTestLockon, pObject);
    const uint8 playerType = obj.playerType;
    if (!players::isHuman(playerType))
        return;
    if ((player.input.response & PLAYER_INPUT_FIRE) == 0 || (player.input.lastResponse & PLAYER_INPUT_FIRE) != 0)
        return;
    PlayerSpawnWeapon(pObject, time, players::indexOf(playerType));
    guest_call(kObjectTestWaterEscape, pObject);
}

namespace {

// Test aid (RC_THROTTLE_LOG=1): a human car's throttle as PlayerControl leaves it, when it changes. Reads only.
void throttleLog(const _sObject &obj, const sPlayerInput &input, int32_t throttle, int32_t hard)
{
    static const bool on = [] { const char *v = std::getenv("RC_THROTTLE_LOG"); return v && *v && *v != '0'; }();
    static int32_t last[players::kMaxPlayers] = {0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x7fff, 0x7fff};
    const int player = players::indexOf(obj.playerType) & 7;
    const int32_t key = throttle | hard << 8 | (obj.pPhysics->powerUpCounter > 0 ? 0x10000 : 0);
    if (!on || key == last[player])
        return;
    last[player] = key;
    const ee_float forward = obj.pPhysics->mat.Xz * obj.pPhysics->vel.x + obj.pPhysics->mat.Yz * obj.pPhysics->vel.y +
                             obj.pPhysics->mat.Zz * obj.pPhysics->vel.z;
    std::fprintf(stderr, "[throttle] player %d stick y %d analogue %d response %05x -> throttle %d hard %d boost %d "
                         "forward speed %.0f lights %d\n",
                 player + 1, input.y1, input.dataY[0], static_cast<unsigned>(input.response), throttle, hard,
                 obj.pPhysics->powerUpCounter, static_cast<double>(forward.v) * 0.00024414062, obj.lightsOn & 1);
}

} // namespace

// What a player asks of their car, from the pad of that number: the buttons of their controller layout (keys) as responses, the
// sticks, and the pressure of the accelerate and handbrake buttons on a pad that reports it (hard presses). Left and right are the
// pad's own; the track's mirror and the weapons come after (PlayerGetInput), so that in an online race (rc_online.h) this is
// what travels.
net::Drive RcReadDrive(int pad)
{
    sPlayerClass &pair = G(playerVarG);
    const bool isExtra = pad >= 2 && pad < players::kMaxPlayers;
    const uint8 *keys = (isExtra ? players::player(pad) : pair.player[pad]).keys;
    const int32 layout = G(frontEndVarG).gameStateData.playerConfig[isExtra ? 0 : pad].controllerConfig;
    net::Drive drive;
    const auto add = [&](uint32_t bits) { drive.bits |= bits; };
    if (keys[0] != 0xff && InputHeld(keys[0]))
        add(PLAYER_INPUT_LEFT);
    else if (keys[1] != 0xff && InputHeld(keys[1]))
        add(PLAYER_INPUT_RIGHT);
    const eInputPad port = pad == 0 || isExtra ? INPUT_MULTITAP_1 : INPUT_MULTITAP_2;
    if (keys[2] != 0xff && InputHeld(keys[2]))
    {
        add(PLAYER_INPUT_ACCELERATE);
        // No pressure pad: never a hard press.
        const int32_t pressure = guest_call<int32_t>(kInputPressureModePadPresent, port) != 0 ? InputPressureHit(keys[2]) : 0;
        if (!(pressure < 0x5b))
            add(PLAYER_INPUT_ACCELERATE_HARD);
    }
    if (keys[3] != 0xff && InputHeld(keys[3]))
        add(PLAYER_INPUT_REVERSE);
    if (InputHeld(keys[4]))
    {
        add(PLAYER_INPUT_HANDBRAKE);
        // No pressure pad: always a hard press.
        const int32_t pressure = guest_call<int32_t>(kInputPressureModePadPresent, port) != 0 ? InputPressureHit(keys[4]) : 0xff;
        if (!(pressure < 0x3d))
            add(PLAYER_INPUT_HANDBRAKE_HARD);
    }
    static constexpr uint32_t kButtons[7] = {PLAYER_INPUT_FIRE, PLAYER_INPUT_RIGHT_CAR, PLAYER_INPUT_RESET_CAR, PLAYER_INPUT_CAMERA_MODE,
                                             PLAYER_INPUT_UP, PLAYER_INPUT_DOWN, PLAYER_INPUT_LOOK_BACKWARDS};
    for (int k = 0; k < 7; ++k)
        if (InputHeld(keys[5 + k]))
            add(kButtons[k]);

    // The sticks: four signed bytes per pad.
    const inputClass &in = G(inputVarG);
    if (pad == 0)
        std::memcpy(drive.sticks, &in.analog1A, 4);
    else if (pad == 1)
        std::memcpy(drive.sticks, &in.analog2A, 4);
    else if (isExtra)
        std::memcpy(drive.sticks, players::extra(pad).sticks, 4);
    if ((layout & ~2) == 0) // Layouts 0 and 2 do not use the right stick.
        drive.sticks[2] = drive.sticks[3] = 0;
    // Enhancement (PC controls): the analog throttle, by default a gamepad's triggers (right accelerates, left
    // brakes and reverses). It goes in as the game's own analogue throttle, the right stick's forward and back
    // axis, so PlayerControl's response curve, start boost (armed with the throttle released, fired by a pull past
    // 0x27) and brake lights work as they do for a stick, in every layout. The Accelerate and Reverse responses are
    // not set: they would switch ProcessControlInput to its digital ramp, full throttle at any pull. dataY (kThrottle) marks
    // the control analogue at once (a stick has to pass 60 of 127 first, which would leave a light pull dead). A
    // held Accelerate or Reverse button still wins, as it does over the stick. With the triggers at rest nothing
    // here runs and the input is the PS2's.
    float accelerate = 0.0f, brake = 0.0f;
    if (ps2_input_bindings::throttle(pad, &accelerate, &brake))
    {
        const float net = (accelerate - brake) * 127.0f;
        const int32_t pull = static_cast<int32_t>(net + (net < 0.0f ? -0.5f : 0.5f));
        drive.sticks[3] = static_cast<int8>(-pull);
        add(net::kThrottle);
        // A hard press, as the PS2 took from the Accelerate button's pressure: here past 70% of the trigger.
        if (accelerate >= 0.7f)
            add(PLAYER_INPUT_ACCELERATE_HARD);
    }
    return drive;
}

// RC_TEST_PERSON (rc_online.cpp): steers along the track's nodes and now and then does one of everything a person can. Only reads the race.
net::Drive RcTestPerson(int player, uint32_t seed)
{
    static uint32_t dice[players::kMaxPlayers] = {}, doing[players::kMaxPlayers] = {};
    static int left[players::kMaxPlayers] = {};
    const int p = player & 7;
    if (dice[p] == 0)
        dice[p] = seed * 7919u + static_cast<uint32_t>(p) * 104729u + 1u;
    const auto roll = [&](uint32_t n) { dice[p] = dice[p] * 1664525u + 1013904223u; return (dice[p] >> 16) % n; };
    net::Drive drive;
    const ptr32<_sObject> pObj = players::player(p).pObject;
    if (seed >= 2000 || !pObj || !pObj->pPhysics) // 2000 and more: stands still
        return drive;
    const _sFPhysLibCar &car = *pObj->pPhysics;
    ptr32<_sAINode> node = pObj->carAI.pCurNode;
    for (int k = 0; k < 3 && node && node->next[0]; ++k)
        node = node->next[0];
    // Half of the time (from seed 1000 on always) the nearest other person is the aim instead, to run into them.
    ptr32<_sObject> victim;
    float nearest = 1500.0f;
    for (int other = 0; other < players::humans(); ++other)
        if (const ptr32<_sObject> o = players::player(other).pObject; other != p && o && (seed >= 1000 || (online::ticks() / 300 + static_cast<uint32_t>(p)) % 2 == 0))
            if (const float d = std::hypot(o->pos16.x.v - pObj->pos16.x.v, o->pos16.z.v - pObj->pos16.z.v); d < nearest)
                nearest = d, victim = o;
    if (node || victim)
    {
        const float x = (victim ? victim->pos16.x.v : static_cast<float>(node->centre.vx)) - pObj->pos16.x.v;
        const float z = (victim ? victim->pos16.z.v : static_cast<float>(node->centre.vz)) - pObj->pos16.z.v;
        const float side = (car.mat.Xx.v * x + car.mat.Zx.v * z) / (4096.0f * std::max(std::sqrt(x * x + z * z), 1.0f));
        drive.sticks[0] = static_cast<int8_t>(std::clamp(side * 200.0f, -127.0f, 127.0f));
    }
    const bool keyboard = seed % 2 != 0 && seed < 2000; // odd seeds: steers by the arrow keys
    const uint32_t arrows = !keyboard ? 0u : drive.sticks[0] < -25 ? PLAYER_INPUT_LEFT : drive.sticks[0] > 25 ? PLAYER_INPUT_RIGHT : 0u;
    if (keyboard)
        drive.sticks[0] = 0;
    if (--left[p] < 0)
    {
        static constexpr uint32_t kMoves[] = {PLAYER_INPUT_FIRE, PLAYER_INPUT_FIRE, PLAYER_INPUT_FIRE, PLAYER_INPUT_FIRE | PLAYER_INPUT_UP, PLAYER_INPUT_FIRE | PLAYER_INPUT_DOWN,
                                              PLAYER_INPUT_HANDBRAKE, PLAYER_INPUT_HANDBRAKE | PLAYER_INPUT_HANDBRAKE_HARD, PLAYER_INPUT_RIGHT_CAR, PLAYER_INPUT_RESET_CAR,
                                              PLAYER_INPUT_CAMERA_MODE, PLAYER_INPUT_LOOK_BACKWARDS, PLAYER_INPUT_REVERSE, PLAYER_INPUT_LEFT, PLAYER_INPUT_RIGHT};
        doing[p] = doing[p] != 0 ? 0u : kMoves[roll(static_cast<uint32_t>(std::size(kMoves)))];
        left[p] = static_cast<int>(roll(25)) + 2;
    }
    drive.bits = doing[p] | arrows;
    if ((drive.bits & (PLAYER_INPUT_REVERSE | PLAYER_INPUT_RESET_CAR)) == 0)
    {
        if (!keyboard)
            drive.sticks[3] = -120, drive.bits |= net::kThrottle; // a trigger
        else
            drive.bits |= PLAYER_INPUT_ACCELERATE;
    }
    return drive;
}

// The same on every PC of the test.
void RcTestArm(uint32_t tick)
{
    for (int p = 0; p < players::humans(); ++p)
        if (const ptr32<_sObject> pObj = players::player(p).pObject; pObj && pObj->weaponsHeldNext == 0 && pObj->weaponType == 0)
        {
            pObj->weaponsHeldNext = static_cast<decltype(pObj->weaponsHeldNext)>(1);
            pObj->weaponsHeldTypeNext = static_cast<decltype(pObj->weaponsHeldTypeNext)>((tick / 120 * 7 + static_cast<uint32_t>(p) * 5) % 19 + 1);
        }
}

// A player's input: what they ask (their pad, or what arrived from it in an online race). The previous input is kept. With the track
// mirrored, left and right swap; the weapon that reverses the steering (13) swaps them back, and flips the stick.
ptr32<sPlayerInput> PlayerGetInput(uint32 player, tTime)
{
    sPlayerClass &pair = G(playerVarG);
    const bool isExtra = player >= 2 && player < static_cast<uint32_t>(players::kMaxPlayers);
    sPlayer &p = isExtra ? players::player(static_cast<int>(player)) : pair.player[player];
    const bool_ mirrored = G(mirrorVarG).bMirrored;
    sPlayerInput &input = p.input;
    p.prevInput = input;
    input.lastResponse = input.response;
    const net::Drive drive = online::on() ? online::drive(static_cast<int>(player)) : RcReadDrive(static_cast<int>(player));
    uint32_t response = drive.bits & 0xffffffu;
    const auto swapSides = [&response]
    {
        constexpr uint32_t kSides = PLAYER_INPUT_LEFT | PLAYER_INPUT_RIGHT;
        if ((response & kSides) != 0 && (response & kSides) != kSides)
            response ^= kSides;
    };
    if (mirrored != 0)
        swapSides();
    if (p.pObject->weaponAffect == 0xd)
        swapSides();
    std::memcpy(&input.x0, drive.sticks, 4);
    if ((drive.bits & net::kThrottle) != 0)
        input.dataY[0] = 1;
    if (mirrored != 0)
    {
        input.x0 = static_cast<int8>(~input.x0);
        input.x1 = static_cast<int8>(~input.x1);
    }
    if (input.y0 < -0x78)
        response |= PLAYER_INPUT_UP;
    if (!(input.y0 < 0x79))
        response |= PLAYER_INPUT_DOWN;
    if (p.pObject->weaponAffect == 0xd)
        input.x0 = static_cast<int8>(~input.x0);
    input.response = static_cast<ePlayerInput>(response);
    return ptr32<sPlayerInput>(guest_addr(&input));
}

// One frame of a human player's car, run by its task every 20 time units: steering and throttle from the pad (the
// right stick pulled back also accelerates), the start boost (releasing the throttle on the countdown arms it, pressing
// it at the start fires it), the handbrake, catch-up in a two-player race, turning the car upright, resetting it,
// changing the camera, weapons, brake lights and looking backwards. A car whose race is over is left to its task.
void PlayerControl(ptr32<void> pData, tTime time)
{
    GuestFrame frame(0x90);
    const ptr32<_sObject> pObj = pData.cast<_sObject>();
    _sObject &obj = *pObj;
    const ptr32<int16> inputs = ptr32<int16>(obj.pPhysics.address); // inputSteerAngle, throttle, brake, hard throttle
    AIUpdateObjectNode(pObj);
    if (obj.carAI.iTimeFinishedRace == 0)
    {
        const ptr32<sPlayerInput> pInput = PlayerGetInput(static_cast<uint32>(players::indexOf(obj.playerType)), time);
        const sPlayerInput &input = *pInput;
        uint8_t &boost = players::startBoost(obj.playerType);
        int32_t digital = (input.response & PLAYER_INPUT_LEFT) != 0 ? -1 : (input.response & PLAYER_INPUT_RIGHT) != 0 ? 1 : 0;
        ProcessControlInput(inputs, input.x0, digital, ptr32<int8>(pInput.address + offsetof(sPlayerInput, dataX)));
        digital = (input.response & PLAYER_INPUT_REVERSE) != 0 ? -1 : (input.response & PLAYER_INPUT_ACCELERATE) != 0 ? 1 : 0;
        if (((input.response & PLAYER_INPUT_ACCELERATE) != 0 || input.y1 < -0x27) && boost == 2)
        {
            obj.pPhysics->powerUpCounter = 0x3c;
            inputs[1] = 0x7f;
            VfxAddNew(pObj, 1, 0, 0x2d);
            boost = 0;
        }
        if ((input.response & PLAYER_INPUT_ACCELERATE) == 0)
        {
            const int32_t pull = input.y1 < 0 ? -input.y1 : input.y1;
            if (pull < 0x28 && boost == 1)
                boost = 2;
        }
        ProcessControlInput(ptr32<int16>(inputs.address + 2), -static_cast<int32_t>(input.y1), digital,
                            ptr32<int8>(pInput.address + offsetof(sPlayerInput, dataY)));
        ePlayerInput response = input.response;
        inputs[3] = 0;
        inputs[2] = 0;
        if ((response & PLAYER_INPUT_HANDBRAKE) != 0)
            inputs[2] = 1;
        if ((response & PLAYER_INPUT_HANDBRAKE_HARD) != 0)
            inputs[2] = 0xff;
        if ((response & PLAYER_INPUT_ACCELERATE_HARD) != 0)
            inputs[3] = 0xff;
        if (G(mainVarG).noHuman == 2)
        {
            inputs[1] = static_cast<int16>(PlayerCatchup(pObj, inputs[1]));
            response = input.response;
        }
        throttleLog(obj, input, inputs[1], inputs[3]);
        if ((response & PLAYER_INPUT_RIGHT_CAR) != 0 && obj.rightCar == 0)
        {
            const _sFPhysLibCar &physics = *obj.pPhysics;
            if (physics.mat.Yy.v < 2048.0f && ((physics.flags & 0x20) != 0 || physics.mode == 2))
            {
                VfxAddNew(pObj, 0, 0, 0x2a);
                guest_call<int32_t>(kPhysicsRightCar, pObj);
                response = input.response;
            }
        }
        if ((response & PLAYER_INPUT_RESET_CAR) != 0 && G(hudVarG).iReadySteadyGo == 0)
        {
            guest_call<int32_t>(kPhysicsResetCar, pObj);
            response = input.response;
        }
        if ((response & PLAYER_INPUT_CAMERA_MODE) != 0 && (input.lastResponse & PLAYER_INPUT_CAMERA_MODE) == 0)
        {
            sCameraClass &cameras = G(cameraVarG);
            if (const int view = players::viewOf(players::indexOf(obj.playerType)); view >= 0)
            {
                cameras.pCamera = ptr32<_sCamera>(players::cameraAddr(view));
                guest_call(kCameraNextMode, cameras.pCamera);
            }
        }
        guest_call(kObjectWeaponAffect, pObj, time);
        PlayerTestWeapon(pObj, time);
        PlayerDetectBraking(pObj);
        if (const int view = players::viewOf(players::indexOf(obj.playerType)); view >= 0)
            ptr32<_sCamera>(players::cameraAddr(view))->lookBackwards = static_cast<bool_>(input.response & PLAYER_INPUT_LOOK_BACKWARDS);
    }
    const ptr32<_sTask> task = obj.pTask;
    task->time = time + 0x14;
    guest_call(kTaskCachedInsert, task);
}

// Online: the computer drives the car of a player who left, from where it is (as it drives a car home after its race).
void RcComputerDrives(int player)
{
    const ptr32<_sObject> pObj = players::player(player).pObject;
    if (!pObj || pObj->pTask->pFnCallback.address == kAIControlAddress)
        return;
    _sCar_AI &carAI = pObj->carAI;
    pObj->pPhysics->inputBrake = 0;
    pObj->pTask->pFnCallback.address = kAIControlAddress;
    carAI.sStuckOnNodeCount = 0x6e;
    carAI.sAIStateCount = 0;
    carAI.bAIState = 0;
    carAI.iSlowSpeedAccum = 0;
    carAI.pStuckOnNode = nullptr;
}

// One frame of a computer-driven car, run by its task every 100 time units.
//
// The car steers towards a point on the racing line further ahead the faster it goes, corrected for the track edges
// and the car in front, and sets its throttle from the next node's priority (slower into marked corners) and how
// hard it is steering. A car that keeps going slowly reverses for 13 frames (state 2). A car stuck on a node is reset
// after 100 frames, and turned upright after 20 if it is upside down with its wheels off the ground.
void AIControl(ptr32<void> pData, tTime time)
{
    GuestFrame frame(0x90);
    const ptr32<_sObject> pObj = pData.cast<_sObject>();
    _sObject &obj = *pObj;
    _sFPhysLibCar &physics = *obj.pPhysics;
    _sCar_AI &carAI = obj.carAI;
    AIUpdateObjectNode(pObj);
    const ptr32<_sAINode> node = carAI.pCurNode;
    if (node)
    {
        int16_t stuck = carAI.sStuckOnNodeCount;
        if (stuck == 0)
        {
            carAI.pStuckOnNode = node;
            guest_call<int32_t>(kPhysicsResetCar, pObj);
            stuck = 100;
            carAI.bAIState = 0;
            carAI.sStuckOnNodeCount = 100;
            carAI.iSlowSpeedAccum = 0;
        }
        if (stuck == 0x50 && obj.pPhysics->mat.Yy.v < 2048.0f && (obj.pPhysics->flags & 0x20) != 0)
        {
            carAI.pStuckOnNode = node;
            guest_call<uint32_t>(kVfxAddNew, pObj, 0, 0, 0x2a);
            guest_call<int32_t>(kPhysicsRightCar, pObj);
            carAI.bAIState = 0;
            carAI.iSlowSpeedAccum = 0;
        }
        const uint8 state = carAI.bAIState;
        if (state == 0)
        {
            ee_float speed = physics.speed;
            if (G(hudVarG).iReadySteadyGo != 0 || !(speed.v < rodataFloat(sym::lit4_327580).v))
                carAI.iSlowSpeedAccum = 0;
            else
            {
                int32_t pace = ee_ftoi(speed);
                if (pace < 0x578)
                    pace = 0x578;
                carAI.iSlowSpeedAccum = carAI.iSlowSpeedAccum + 3000 - pace;
                if (10000 < carAI.iSlowSpeedAccum)
                {
                    if (!carAI.pStuckOnNode)
                        carAI.pStuckOnNode = node;
                    carAI.bAIStateReturn = 0;
                    carAI.bAIState = 2;
                    carAI.sAIStateCount = 0xd;
                    speed = physics.speed;
                }
            }
            const ptr32<SVECTOR> looking = AINodeUpdateRacingLineAhead(pObj, ee_ftoi(speed * ee_float(0.0625f) + ee_float(200.0f)));
            if (looking)
                carAI.svLookingPoint = *looking;
            AINodeUpdateAngleToRacingLine(pObj);
            const auto clamp = [](int32_t v) { return v > 0x7f ? 0x7f : v < -0x7f ? -0x7f : v; };
            int32_t steer = clamp(carAI.cosAngleToRacingLine >> 4);
            const int32_t edges = AIAdjustForTrackEdges(pObj);
            const int32_t traffic = AIAdjustForTooCloseToCarAhead(pObj, steer + edges);
            steer = clamp(steer + edges + traffic);
            if (obj.weaponAffect == 0xd) // Hit by the weapon that swaps the steering.
            {
                const int32_t random = RandomGetNDRange(1000, 3000);
                if (time < obj.weaponAffectTime - random)
                    steer = -steer;
            }
            if (obj.skidOil != 0)
                steer >>= 1;
            obj.lightsOn = static_cast<int8>(obj.lightsOn & 0xfe);
            const int32_t hardness = steer < 0 ? -steer : steer;
            physics.inputSteerAngle = static_cast<int16>(steer);
            if (0x7d < hardness)
                obj.lightsOn = static_cast<int8>(obj.lightsOn | 1);
            int32_t throttle;
            if (hardness < 0x6a || !(rodataFloat(sym::lit4_327584).v < physics.speed.v))
            {
                switch (static_cast<uint8>(node->priority))
                {
                case 6: throttle = 0x60; break;
                case 7: throttle = 0x40; break;
                case 8: throttle = 0x20; break;
                case 9: throttle = 0x10; break;
                default: throttle = 0x7f; break;
                }
            }
            else
            {
                // Steering hard at speed: brake lights and half throttle, none for a car.
                throttle = 0x40;
                obj.lightsOn = static_cast<int8>(obj.lightsOn | 1);
                if (VfxAreWeInCar(pObj) != 0)
                    throttle = 0;
            }
            physics.inputEngineThrottle = static_cast<int16>(carAI.iTimeFinishedRace == 0 ? AIPlayCatchup(pObj, throttle) : throttle);
        }
        else if (state == 2)
        {
            // Reversing: full reverse throttle, steering the other way.
            int32_t steer = -static_cast<int32_t>(carAI.cosAngleToRacingLine) >> 4;
            physics.inputEngineThrottle = -0x7f;
            carAI.iSlowSpeedAccum = 0;
            if (0x30 < steer)
                steer = 0x30;
            if (steer < -0x30)
                steer = -0x30;
            physics.inputSteerAngle = static_cast<int16>(steer);
        }
    }
    // A timed state ends after sAIStateCount frames, returning to bAIStateReturn.
    const int16_t count = carAI.sAIStateCount;
    if (count != 0)
    {
        carAI.sAIStateCount = static_cast<int16>(count - 1);
        if (count == 1)
        {
            carAI.iSlowSpeedAccum = 0;
            carAI.bAIState = carAI.bAIStateReturn;
        }
    }
    guest_call(kObjectWeaponAffect, pObj, time);
    AITestWeapon(pObj, time);
    const ptr32<_sTask> task = obj.pTask;
    task->time = time + 100;
    guest_call(kTaskCachedInsert, task);
}

// Sorts the race order by distance raced (one pass of a bubble sort a frame; finished cars keep their places), then
// gives each car its position, the cars either side of it and the gaps to them. Cars close behind another alternate
// between the racing line and the overtaking line. When every human has finished, records their places, plays the
// finishing music and ends the race.
void AIDoRaceOrder()
{
    GuestFrame frame(0x50);
    sAIClass &ai = G(aiVarG);
    sObjectClass &objects = G(objectVarG);
    mainClass &main = G(mainVarG);
    for (int32_t i = static_cast<int32_t>(objects.noObjects) - 1; 0 < i; --i)
    {
        _sObject &later = *raceOrderAt(i).pObject;
        _sObject &earlier = *raceOrderAt(i - 1).pObject;
        if (later.carAI.iTimeFinishedRace == 0 && earlier.carAI.iTimeFinishedRace == 0 &&
            earlier.carAI.iTotalRacedDist < later.carAI.iTotalRacedDist)
        {
            std::swap(raceOrderAt(i - 1), raceOrderAt(i));
            raceOrderAt(i).pObject->iRacePos = static_cast<int16>(i);
        }
    }

    if (main.noHuman != 0)
    {
        uint32_t finished = 0;
        for (int32_t k = 0; k < main.noHuman; ++k)
            if (players::player(k).pObject->carAI.iTimeFinishedRace != 0 || online::gone(k))
                ++finished;
        if (finished == main.noHuman)
        {
            for (uint32_t u = 0; u < objects.noObjects; ++u)
            {
                const uint8 type = raceOrderAt(u).pObject->playerType;
                if (type == 0)
                    ai.player1CameIn = static_cast<uint16>(u + 1);
                else if (type == 1)
                    ai.player2CameIn = static_cast<uint16>(u + 1);
                else if (players::isExtra(type))
                    players::extra(players::indexOf(type)).cameIn = static_cast<uint16>(u + 1);
            }
            if (main.status != MAIN_RACE_OVER)
            {
                const bool won = online::on() ? players::isHere(raceOrderAt(0).pObject->playerType)
                                              : ai.player1CameIn == 1 || ai.player2CameIn == 1 || players::anExtraWon();
                guest_call(kRCMusicChain, won ? 0x67 : 0x66, 5);
                guest_call(kObjectAllRemoveWeapons);
            }
            main.status = MAIN_RACE_OVER;
        }
    }

    raceOrderAt(0).pObject->carAI.bOvertaking = 0;
    for (uint32_t u = 0; u < objects.noObjects; ++u)
    {
        _sRaceOrder &entry = raceOrderAt(u);
        _sObject &obj = *entry.pObject;
        _sCar_AI &carAI = obj.carAI;
        if (carAI.iTimeFinishedRace == 0 && 0 <= carAI.iLapsCompleted)
        {
            // The lap index is not checked: addressed as the original does.
            const int32_t start = *static_cast<int32_t *>(guest_host(guest_addr(&obj.iLapTimes[0]) + carAI.iLapsCompleted * 4u));
            obj.iLapTime = main.time - start;
        }
        obj.iRacePos = static_cast<int16>(u);
        const auto gap = [](int32_t a, int32_t b) { const int32_t d = a - b; return d < 1 ? b - a : d; };
        if (static_cast<int32_t>(u) < 1)
            carAI.pNearestObjInFront = nullptr;
        else
        {
            carAI.pNearestObjInFront = raceOrderAt(u - 1).pObject;
            carAI.distNearestCarInFront = gap(raceOrderAt(u - 1).pObject->carAI.iTotalRacedDist, carAI.iTotalRacedDist);
        }
        if (u < objects.noObjects - 1)
        {
            carAI.pNearestObjBehind = raceOrderAt(u + 1).pObject;
            carAI.distNearestCarBehind = gap(raceOrderAt(u + 1).pObject->carAI.iTotalRacedDist, carAI.iTotalRacedDist);
        }
        else
            carAI.pNearestObjBehind = nullptr;
        if (u != 0 && carAI.distNearestCarInFront < 0x5dc)
            carAI.bOvertaking = static_cast<uint8>(raceOrderAt(u - 1).pObject->carAI.bOvertaking ^ 1);
        entry.modelType = static_cast<uint8>(obj.pDef->type);
        entry.playerType = obj.playerType;
        if (obj.pRendObj->pRendObjHead == obj.pDef->pRendObjHeadAlt)
            entry.isAltRendObj = 1;
    }
}

// Enhancement (RC_TICK_LOG=2): a hash of the race state AIDoRaceOrder keeps and the cars' tints, logged at every logic
// tick to compare runs at the original frame rate.
uint32_t RcRaceStateHash()
{
    uint32_t h = 2166136261u;
    const auto mix = [&h](uint32_t v)
    {
        for (int b = 0; b < 4; ++b)
            h = (h ^ ((v >> (8 * b)) & 0xffu)) * 16777619u;
    };
    const sObjectClass &objects = G(objectVarG);
    for (uint32_t u = 0; u < objects.noObjects; ++u)
    {
        const _sObject &obj = *raceOrderAt(u).pObject;
        if (online::on()) // (PCs with other numbers of pictures have it elsewhere in memory)
            mix(static_cast<uint32_t>(obj.playerType == players::kComputer ? 100 : obj.playerType));
        else
            mix(guest_addr(&obj));
        mix(static_cast<uint32_t>(obj.iRacePos));
        mix(static_cast<uint32_t>(obj.carAI.iTotalRacedDist));
        mix(obj.carAI.bOvertaking);
        mix(static_cast<uint32_t>(obj.iLapTime));
        mix(static_cast<uint32_t>(obj.carAI.iTimeFinishedRace));
        if (!realtime()) // pacing B3: in real time the current tint is drawn state, stepped per frame
            mix(*static_cast<const uint32_t *>(guest_host(guest_addr(&obj) + 4u))); // tint
        mix(*static_cast<const uint32_t *>(guest_host(guest_addr(&obj) + 8u))); // target tint
    }
    // RC_HASH_PARTS=1 (pacing B1, a test aid): the same hash without the rand() state, which AINodeCreateLinkInfo seeds
    // from the system timer at the level load (so it differs from run to run with the load's timing).
    static const bool parts = std::getenv("RC_HASH_PARTS") != nullptr;
    if (parts)
    {
        static uint32_t tick = 0;
        std::fprintf(stderr, "[tick-hash-norand] %u %08x\n", tick++, h);
    }
    mix(randState());
    return h;
}

// RC_TICK_LOG (pacing B0b's checks): a [race-result] line as each car finishes (its place, finishing time, the object's
// slot), and with `all` every car's place, raced distance and finishing time (0: not finished), in race order.
void RcRaceResultLog(bool all)
{
    static uint32_t finished[64] = {};
    const sObjectClass &objects = G(objectVarG);
    if (objects.noObjects == 0)
        return;
    for (uint32_t u = 0; u < objects.noObjects && u < 64; ++u)
    {
        const _sObject &obj = *raceOrderAt(u).pObject;
        const uint32_t slot = (guest_addr(&obj) & 0xffffu);
        const uint32_t done = static_cast<uint32_t>(obj.carAI.iTimeFinishedRace);
        uint32_t &seen = finished[u];
        if (all && ps2x::checklog::on())
            ps2x::checklog::line("F order %u place %d distance %d time %u car %04x", u, static_cast<int>(obj.iRacePos),
                                 static_cast<int>(obj.carAI.iTotalRacedDist), done, slot);
        else if (done != 0u && seen == 0u && ps2x::checklog::on())
            ps2x::checklog::line("F finished place %d time %u car %04x", static_cast<int>(obj.iRacePos), done, slot);
        if (all)
            std::fprintf(stderr, "[race-result] order %u: place %d, distance %d, finished %u ms (object %04x)\n", u, static_cast<int>(obj.iRacePos),
                         static_cast<int>(obj.carAI.iTotalRacedDist), done, slot);
        else if (done != 0u && seen == 0u)
            std::fprintf(stderr, "[race-result] finished: place %d at %u ms (object %04x)\n", static_cast<int>(obj.iRacePos), done, slot);
    }
    if (all)
        std::fill(std::begin(finished), std::end(finished), 0u);
    else
        for (uint32_t u = 0; u < objects.noObjects && u < 64; ++u)
            finished[u] = finished[u] != 0u ? finished[u] : static_cast<uint32_t>(raceOrderAt(u).pObject->carAI.iTimeFinishedRace);
}

// Puts a car back on the track at its respawn node, moved times nodes on, and back a node at a time while any car
// is within 200 units of it. On the levels that mix land and water (9 and 11) the car turns into a boat or back with
// an effect. Plays the respawn sound, moves the camera behind the car for a human player and turns the car upright.
void AIRespawnFurther(ptr32<_sObject> pObj, int32 times)
{
    GuestFrame frame(0x80);
    _sFPhysLibCar &physics = *pObj->pPhysics;
    ptr32<_sAINode> node = AINodeGetReSpawnNode(pObj);
    if (!node)
        return;
    for (; times != 0; --times)
        node = node->next[0];
    const sObjectClass &objects = G(objectVarG);
    for (uint32_t u = 0; u < objects.noObjects; ++u)
    {
        const SVECTOR &pos = *VfxCarPositionPoi(objects.list[u]);
        const auto near = [](int16_t a, int16_t b) { return (a < b ? b - a : a - b) < 200; };
        if (near(node->centre.vx, pos.vx) && near(node->centre.vy, pos.vy) && near(node->centre.vz, pos.vz))
        {
            node = node->prev[0];
            u = 0; // The search starts again from the second car.
        }
    }
    _sCar_AI &carAI = pObj->carAI;
    carAI.pCurNode = node;
    const uint32_t kind = G(mainVarG).level % 12u;
    if (kind == 9 || kind == 11)
    {
        const bool inCar = VfxAreWeInCar(pObj) != 0;
        if (carAI.pCurNode->link.onwater == -1)
        {
            if (inCar && pObj->metamorphosis == 0)
                guest_call<uint32_t>(kVfxAddNew, pObj, 1, 0, 0x1b);
        }
        else if (!inCar && pObj->metamorphosis == 0)
            guest_call<uint32_t>(kVfxAddNew, pObj, 0, 0, 0x1b);
    }
    guest_call<int32_t>(kRevSfxPlay3D, 0x3a, 0xc4, 0x100, ptr32<void>(guest_addr(&pObj->pRendObj->pos)), players::soundFlags(pObj->playerType, 4), 5000);
    physics.pos.x = ee_itof(node->centre.vx << 8);
    physics.pos.y = ee_itof(node->centre.vy << 8);
    physics.pos.z = ee_itof(node->centre.vz << 8);
    const uint8 player = pObj->playerType;
    if (const int view = players::isHuman(player) ? players::viewOf(players::indexOf(player)) : -1; view >= 0)
        if (const ptr32<_sCamera> camera(players::cameraAddr(view)); camera->mode == CAMERA_MODE_GAME_FOLLOW_PLAYER)
            guest_call(kCameraPlaceAtAINode, camera.cast<void>(), node->prev[0], 0x50);
    guest_call<int32_t>(kPhysicsRightCar, pObj);
    carAI.bAIState = 0;
    carAI.sStuckOnNodeCount = 100;
    carAI.bAIStateReturn = 0;
    carAI.sAIStateCount = 0;
    carAI.iSlowSpeedAccum = 0;
}

} // namespace rc

RC_DECOMP_FN_SETUP(VfxAreWeInCar, rc::fuzz::aiCar)
RC_DECOMP_FN_SETUP(VfxCarPositionPoi, rc::fuzz::aiCar)
RC_DECOMP_FN_SETUP(VfxCarMatrixPoi, rc::fuzz::aiCar)
RC_DECOMP_FN_SETUP(VfxCarVelocityPoi, rc::fuzz::aiCar)
RC_DECOMP_FN(InputSetVibrationFlags)
RC_DECOMP_FN(InputHeld)
RC_DECOMP_FN(InputPressureHit)
RC_DECOMP_FN_SETUP(AIN_CarPositionPoi, rc::fuzz::aiCar)
RC_DECOMP_FN_SETUP(AIN_CarPositionVal, rc::fuzz::aiCar)
RC_DECOMP_FN_SETUP(AIN_CarMatrixPoi, rc::fuzz::aiCar)
RC_DECOMP_FN_SETUP(AIN_CarMatrixVal, rc::fuzz::aiMatrixAndCar)
RC_DECOMP_FN_SETUP(AINodeNearest, rc::fuzz::aiCar)
RC_DECOMP_FN_SETUP(AINodeNearestInRange, rc::fuzz::aiCar)
RC_DECOMP_FN_SETUP(AINodeInAnyNode, rc::fuzz::aiCar)
RC_DECOMP_FN_SETUP(AINodeDistanceAlong, rc::fuzz::aiCar)
RC_DECOMP_FN_SETUP(AINodeGetReSpawnNode, rc::fuzz::aiCar)
RC_DECOMP_FN_SETUP(AINodeGetNearestHeading, rc::fuzz::aiPoint)
RC_DECOMP_FN_SETUP(AINodeUpdateRacingLineAhead, rc::fuzz::aiCar)
RC_DECOMP_FN_SETUP(AINodeRouteFinder, rc::fuzz::aiCar)
RC_DECOMP_FN(AINodeTerm)
RC_DECOMP_FN(srand)
RC_DECOMP_FN(rand)
RC_DECOMP_FN(VecNormalise)
RC_DECOMP_FN(AINodeInit)
RC_DECOMP_FN_NOFUZZ(AINodeConstructDaemon)
RC_DECOMP_FN_NOFUZZ(AINodeCreateLinkInfo)
RC_DECOMP_FN_NOFUZZ(AINodeSetupClass)
RC_DECOMP_FN_SETUP_HEAP(AINodeUpdateRecursive, rc::fuzz::aiSearch)
RC_DECOMP_FN_SETUP_HEAP(AINodeBackTrackRecursive, rc::fuzz::aiSearch)
RC_DECOMP_FN_SETUP_HEAP(AINodeForwardTrackRecursive, rc::fuzz::aiSearch)
RC_DECOMP_FN_SETUP(AINodeChooseNodeRoute, rc::fuzz::aiCarAndFork)
RC_DECOMP_FN_SETUP_HEAP(AINodeUpdateCurrent, rc::fuzz::aiCar)
RC_DECOMP_FN_SETUP(AINodeUpdateAngleToRacingLine, rc::fuzz::aiCar)
RC_DECOMP_FN(AIInit)
RC_DECOMP_FN_SETUP(AIAdjustForTooCloseToCarAhead, rc::fuzz::aiCar)
RC_DECOMP_FN_SETUP(AIPlayCatchup, rc::fuzz::aiCar)
RC_DECOMP_FN_SETUP_HEAP(AIUpdateObjectNode, rc::fuzz::aiCar)
RC_DECOMP_FN_NOFUZZ(AISetupCars)
RC_DECOMP_FN_SETUP(AIAdjustForTrackEdges, rc::fuzz::aiCar)
RC_DECOMP_FN_SETUP(PlayerDetectBraking, rc::fuzz::aiCar)
RC_DECOMP_FN_SETUP(PlayerPhysicsVibrations, rc::fuzz::aiCar)
RC_DECOMP_FN(PlayerSetVibrate)
RC_DECOMP_FN(ProcessControlInput)
RC_DECOMP_FN_SETUP(PlayerCatchup, rc::fuzz::aiCar)
RC_DECOMP_FN(PlayerTerm)
RC_DECOMP_FN(PlayerInit)
RC_DECOMP_FN_SETUP(AIWeaponDecideToFire, rc::fuzz::aiCar)
RC_DECOMP_FN_NOFUZZ(AITestWeapon) // Spawns real weapons.
RC_DECOMP_FN_NOFUZZ(AIControl) // A copied car's task would join the real task list.
RC_DECOMP_FN_NOFUZZ(AIDoRaceOrder)
RC_DECOMP_FN_NOFUZZ(AIRespawnFurther) // Moves the real camera and plays sound.
RC_DECOMP_FN_SETUP_HEAP(AINodeUpdateFinishDistance, rc::fuzz::aiFinishDistance)
RC_DECOMP_FN_SETUP_HEAP(AINodeRender, rc::fuzz::aiNodeRender)
RC_DECOMP_FN_SETUP_HEAP(PlayerSpawnWeapon, rc::fuzz::playerCar)
RC_DECOMP_FN_SETUP_HEAP(PlayerTestWeapon, rc::fuzz::playerCar)
RC_DECOMP_FN_SETUP(PlayerGetInput, rc::fuzz::playerInput)
RC_DECOMP_FN_SETUP_HEAP(PlayerControl, rc::fuzz::playerCar)
