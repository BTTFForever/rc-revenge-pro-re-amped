#pragma once

// The 3D's draws as typed records for the Vulkan renderer (NATIVE_3D_DESIGN.md). The frame's list of calls
// (gRdr.pDmaTag, one entry per Rdr_AddDmaCall) stays as the order of the draws. A draw path that hands its draws over
// directly leaves a record for its entry, and an entry whose tag calls address 0: whoever walks the list takes the record
// there instead of following the call. Written by the game's thread (decomp/rc_draw3d.h), read on it at the frame's kick
// (the runtime's walk, the kick queue's copy), and from the copy on the reader's thread.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace rc::rd::draw3d
{
    enum class Kind : uint8_t
    {
        None,
        State, // six GS registers, as the GIF packet (7 quadwords, A+D) the loaded program's direct entry sends
        Mesh,  // data that does not change from picture to picture: a mesh, a VU1 program
        Draw,  // a mesh's constants: the steps of a template, with their own bytes
    };

    // A PS2 packet taken apart once: the codes that do something, and their data in one piece.
    struct Mesh : std::enable_shared_from_this<Mesh>
    {
        struct Step
        {
            uint32_t code = 0;  // a VIF code
            uint32_t at = 0;    // its place in the packet's stream
            uint32_t data = 0, bytes = 0; // its data in `bytes` below
            uint32_t source = 0; // the guest address they came from
        };
        std::vector<Step> steps;
        std::vector<uint8_t> bytes;
        uint32_t streamBytes = 0;
        // (Way B2, NATIVE_3D_DESIGN.md 6) A mesh kept from picture to picture (rc_draw3d.cpp meshAt): a number no other
        // mesh has had in this run, so the renderer can keep its bytes on the graphics card under it. 0: a packet built
        // anew every picture, or a template (its bytes are not the draw's).
        uint64_t serial = 0;
    };

    // (Way B2) The kept meshes the renderer may still need, by serial. The reader thread names those its draws use
    // (keepMesh, with the display cycle); the renderer takes the bytes of one it has not uploaded yet (keptMesh). One not
    // named for 1,200 cycles is let go. Thread-safe.
    void keepMesh(const Mesh &mesh, uint64_t cycle);
    std::shared_ptr<const Mesh> keptMesh(uint64_t serial);
    // A new serial (rc_draw3d.cpp).
    uint64_t nextMeshSerial();

    struct Record
    {
        Kind kind = Kind::None;
        uint16_t entry = 0;       // the VU1 program's entry that the draw starts
        uint32_t streamBytes = 0; // the length of the PS2 packet it stands for, so the stream's offsets stay the same
        uint32_t runAt = 0;       // where in it the program is started (a run's place in the stream)
        uint32_t data = 0, bytes = 0; // its bytes in Frame::bytes
        std::shared_ptr<const Mesh> mesh; // Mesh, Draw: the steps (Mesh: and the bytes)
    };

    // A frame's records, one a list entry.
    struct Frame
    {
        uint32_t first = 0; // the first entry's guest address
        std::vector<Record> records;
        std::vector<uint8_t> bytes;

        void clear(uint32_t address)
        {
            first = address;
            records.clear();
            bytes.clear();
        }
        const Record *at(uint32_t tagAddress) const
        {
            const uint32_t i = (tagAddress - first) / 16u;
            return tagAddress >= first && i < records.size() && records[i].kind != Kind::None ? &records[i] : nullptr;
        }
    };

    // The game's frames in the making and in flight: the list has two halves, for even and odd frames.
    Frame &frame(uint32_t half);
    // The frame that holds the list entry at a guest address, if there is one.
    const Frame *frameOf(uint32_t tagAddress);
    // Counts the times guest memory was replaced whole (a save state loaded): copies of it made before are stale.
    uint32_t &memoryEpoch();
}
