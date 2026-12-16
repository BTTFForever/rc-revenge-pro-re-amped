#include "Common.h"
#include "MemoryCard.h"
#include "runtime/ps2_io_trace.h"

#include <chrono>
#include <map>
#include <set>
#include <thread>
#ifdef _WIN32
#include <io.h> // _commit
// RC: declared here rather than through <windows.h>, whose names clash with the host backend's.
extern "C" __declspec(dllimport) int __stdcall MoveFileExW(const wchar_t *existing, const wchar_t *replacement,
                                                           unsigned long flags);
extern "C" __declspec(dllimport) void *__stdcall CreateFileW(const wchar_t *name, unsigned long access, unsigned long share,
                                                             void *security, unsigned long disposition, unsigned long flags,
                                                             void *templateFile);
extern "C" __declspec(dllimport) unsigned long __stdcall GetFinalPathNameByHandleW(void *file, wchar_t *path, unsigned long size,
                                                                                   unsigned long flags);
extern "C" __declspec(dllimport) int __stdcall CloseHandle(void *object);
#endif

namespace ps2_stubs
{
    namespace
    {
        constexpr int32_t kMcCmdGetInfo = 0x01;
        constexpr int32_t kMcCmdOpen = 0x02;
        constexpr int32_t kMcCmdClose = 0x03;
        constexpr int32_t kMcCmdSeek = 0x04;
        constexpr int32_t kMcCmdRead = 0x05;
        constexpr int32_t kMcCmdWrite = 0x06;
        constexpr int32_t kMcCmdFlush = 0x0A;
        constexpr int32_t kMcCmdMkdir = 0x0B;
        constexpr int32_t kMcCmdChdir = 0x0C;
        constexpr int32_t kMcCmdGetDir = 0x0D;
        constexpr int32_t kMcCmdSetFileInfo = 0x0E;
        constexpr int32_t kMcCmdDelete = 0x0F;
        constexpr int32_t kMcCmdFormat = 0x10;
        constexpr int32_t kMcCmdUnformat = 0x11;
        constexpr int32_t kMcCmdGetEntSpace = 0x12;
        constexpr int32_t kMcCmdRename = 0x13;

        constexpr int32_t kMcResultSucceed = 0;
        constexpr int32_t kMcResultChangedCard = -1;
        constexpr int32_t kMcResultNoFormat = -2;
        constexpr int32_t kMcResultFull = -3;    // RC: RC_CARD_FAULT full / writefail
        constexpr int32_t kMcResultNoCard = -10; // RC: RC_CARD_FAULT none / pull
        constexpr int32_t kMcResultNoEntry = -4;
        constexpr int32_t kMcResultDeniedPermit = -5;
        constexpr int32_t kMcResultNotEmpty = -6;
        constexpr int32_t kMcResultUpLimitHandle = -7;

        constexpr int32_t kMcTypePs2 = 2;
        constexpr int32_t kMcFormatted = 1;
        constexpr int32_t kMcUnformatted = 0;
        constexpr int32_t kMcFreeClusters = 0x2000;
        constexpr size_t kMcMaxPathLen = 1024;
        constexpr size_t kMcMaxOpenFiles = 32;

        constexpr uint16_t kMcAttrReadable = 0x0001;
        constexpr uint16_t kMcAttrWriteable = 0x0002;
        constexpr uint16_t kMcAttrFile = 0x0010;
        constexpr uint16_t kMcAttrSubdir = 0x0020;
        constexpr uint16_t kMcAttrClosed = 0x0080;
        constexpr uint16_t kMcAttrExists = 0x8000;

        struct SceMcStDateTime
        {
            uint8_t Resv2 = 0;
            uint8_t Sec = 0;
            uint8_t Min = 0;
            uint8_t Hour = 0;
            uint8_t Day = 0;
            uint8_t Month = 0;
            uint16_t Year = 0;
        };

        struct SceMcTblGetDir
        {
            SceMcStDateTime _Create{};
            SceMcStDateTime _Modify{};
            uint32_t FileSizeByte = 0;
            uint16_t AttrFile = 0;
            uint16_t Reserve1 = 0;
            uint32_t Reserve2 = 0;
            uint32_t PdaAplNo = 0;
            char EntryName[32]{};
        };

        static_assert(sizeof(SceMcTblGetDir) == 64, "sceMcTblGetDir size mismatch");

        // RC (batch C2): a file opened for writing is written to a hidden temporary file beside it (tempPath), made at
        // its first write from the file's bytes (none with O_TRUNC); sceMcClose renames it over the file. Until then
        // file is the card file itself, opened for reading (an open for writing is also the game's existence test).
        struct McOpenFile
        {
            FILE *file = nullptr;
            int32_t port = 0;
            std::filesystem::path hostPath;
            bool write = false;          // opened for writing
            bool append = false;         // O_APPEND: the temporary file's writes go at its end
            bool truncate = false;       // O_TRUNC: the file's new bytes start empty (committed even with no write)
            bool writeFailed = false;    // a write failed (or RC_CARD_FAULT writefail): new bytes dropped, close fails
            std::filesystem::path tempPath; // the temporary file, once a write made it
            std::filesystem::path backupPath; // the deleted file's backup this write replaces (see sceMcDelete)
        };

        struct McPortState
        {
            std::string currentDir = "/";
            bool formatted = true;
        };

        // RC: RC_CARD_FAULT (PADS_CARD_DESIGN.md 3.4, a test aid): a card state the host card never has by itself,
        // per port. Read from the variable once, or from the file it names after '@' whenever that file changes
        // (so a test can arm a fault, or take it back, while the game runs).
        enum class McFaultKind
        {
            Off,
            NoCard,      // none: no card in the port
            Unformatted, // unformatted until sceMcFormat
            New,         // the next sceMcGetInfo answers "another card" (-1), once
            Full,        // full[=<kb>]: that much free (0), new files and directories refused (-3)
            WriteFail,   // writefail: a write stops half way (-3) and its close fails (-3); the old file stays
            ReadFail,    // readfail: reads fail (-5)
            Pull,        // pull@<n>: the n-th command (not GetInfo) fails (-10), then the port is empty
        };

        struct McFault
        {
            McFaultKind kind = McFaultKind::Off;
            int32_t value = 0;     // full: free 1 KB clusters; pull: the command that fails
            int32_t commands = 0;  // pull: commands since it was armed
            bool spent = false;    // new: answered; unformatted: formatted; pull: pulled (the port is empty)
        };

        std::mutex g_mcStateMutex;
        int32_t g_mcNextFd = 1;
        int32_t g_mcLastCmd = 0;
        bool g_mcCommandPending = false;
        int32_t g_mcLastResult = 0;
        std::unordered_map<int32_t, McOpenFile> g_mcFiles;
        std::array<McPortState, 2> g_mcPorts{};
        std::array<McFault, 2> g_mcFaults{};
        int32_t g_cvMcFileCursor = 0;

        // RC: RC_CARD_TRACE (runtime/ps2_io_trace.h): each libmc call with its arguments and guest paths, the return
        // value, the command result it leaves for sceMcSync, what sceMcSync answers, a hash of the bytes read or
        // written, and the directory entries listed (name, size, attributes; not the dates, which follow host mtimes).
        struct McTraceCall;
        std::filesystem::path getMcRootPath(int32_t port);
        thread_local McTraceCall *t_mcTraceCall = nullptr;

        struct McTraceCall
        {
            const char *name;
            uint8_t *rdram;
            R5900Context *ctx;
            bool on;
            int argCount;
            uint32_t args[6]{};
            bool hasResult = false;
            int32_t cmd = 0;
            int32_t result = 0;
            std::string paths;
            uint64_t writeHash = 0u;

            // count: the arguments the function takes ($a0-$a3, $t0, $t1; the others are not logged).
            McTraceCall(const char *callName, int count, uint8_t *mem, R5900Context *context)
                : name(callName), rdram(mem), ctx(context), on(ps2_io_trace::cardOn()), argCount(count)
            {
                if (!on)
                    return;
                for (int i = 0; i < argCount && i < 6; ++i)
                    args[i] = getRegU32(ctx, 4 + i);
                const std::string_view n(name);
                const auto addPath = [&](uint32_t address)
                {
                    paths += " '";
                    paths += address ? readPs2CStringBounded(rdram, address, 256u) : std::string("(null)");
                    paths += "'";
                };
                if (n == "sceMcOpen" || n == "sceMcMkdir" || n == "sceMcChdir" || n == "sceMcDelete" ||
                    n == "sceMcGetDir" || n == "sceMcSetFileInfo")
                    addPath(args[2]);
                if (n == "sceMcRename")
                {
                    addPath(args[2]);
                    addPath(args[3]);
                }
                if (n == "sceMcWrite" && static_cast<int32_t>(args[2]) > 0)
                    writeHash = ps2_io_trace::hashBytes(getConstMemPtr(rdram, args[1]), args[2]);
                t_mcTraceCall = this;
            }

            ~McTraceCall()
            {
                if (!on)
                    return;
                t_mcTraceCall = nullptr;
                const std::string_view n(name);
                const int32_t ret = static_cast<int32_t>(getRegU32(ctx, 2));
                std::string extra;
                char text[160];
                if (hasResult)
                {
                    std::snprintf(text, sizeof(text), " cmd=%d res=%d", cmd, result);
                    extra += text;
                }
                const auto read32 = [&](uint32_t address) -> int32_t
                {
                    int32_t value = 0;
                    if (const uint8_t *p = address ? getConstMemPtr(rdram, address) : nullptr)
                        std::memcpy(&value, p, sizeof(value));
                    return value;
                };
                if (n == "sceMcSync" && ret == 1)
                {
                    std::snprintf(text, sizeof(text), " sync_cmd=%d sync_res=%d", read32(args[1]), read32(args[2]));
                    extra += text;
                }
                else if (n == "sceMcInit")
                {
                    extra += " root0='" + getMcRootPath(0).string() + "' root1='" + getMcRootPath(1).string() + "'";
                }
                else if (n == "sceMcGetInfo")
                {
                    std::snprintf(text, sizeof(text), " type=%d free=%d format=%d", read32(args[2]), read32(args[3]),
                                  read32(args[4]));
                    extra += text;
                }
                else if (n == "sceMcWrite")
                {
                    std::snprintf(text, sizeof(text), " data=%016llx", static_cast<unsigned long long>(writeHash));
                    extra += text;
                }
                else if (n == "sceMcRead" && hasResult && result > 0)
                {
                    std::snprintf(text, sizeof(text), " data=%016llx",
                                  static_cast<unsigned long long>(ps2_io_trace::hashBytes(getConstMemPtr(rdram, args[1]),
                                                                                           static_cast<uint32_t>(result))));
                    extra += text;
                }
                else if (n == "sceMcGetDir" && hasResult && result > 0 && args[5] != 0u)
                {
                    for (int32_t i = 0; i < result; ++i)
                    {
                        const uint8_t *entry = getConstMemPtr(rdram, args[5] + static_cast<uint32_t>(i) * 64u);
                        if (!entry)
                            break;
                        uint32_t size = 0;
                        uint16_t attr = 0;
                        std::memcpy(&size, entry + 16, 4);
                        std::memcpy(&attr, entry + 20, 2);
                        char entryName[33] = {};
                        std::memcpy(entryName, entry + 32, 32);
                        std::snprintf(text, sizeof(text), " [%s %u %04x]", entryName, size, attr);
                        extra += text;
                    }
                }
                char argText[80] = "";
                for (int i = 0, used = 0; i < argCount && i < 6; ++i)
                    used += std::snprintf(argText + used, sizeof(argText) - used, " %x", args[i]);
                ps2_io_trace::cardLine("M %llu %llu %s%s%s = %d%s", static_cast<unsigned long long>(ps2_io_trace::logicFrame()),
                                       static_cast<unsigned long long>(ps2_io_trace::field()), name, argText, paths.c_str(),
                                       ret, extra.c_str());
            }
        };

        constexpr int32_t kCvMcSaveFileBytes = 0x838;
        constexpr int32_t kCvMcConfigFileBytes = 0x34;
        constexpr int32_t kCvMcIconInfoBytes = 0x3C4;
        constexpr int32_t kCvMcIconFileBytes = 0xB3F8;

        constexpr int32_t cvMcKilobytes(int32_t bytes)
        {
            return (bytes + 1023) / 1024;
        }

        constexpr int32_t kCvMcRequiredFreeKb =
            cvMcKilobytes(kCvMcSaveFileBytes) * 15 +
            cvMcKilobytes(kCvMcConfigFileBytes) +
            cvMcKilobytes(kCvMcIconInfoBytes) +
            cvMcKilobytes(kCvMcIconFileBytes) + 11;

        std::filesystem::path getMcRootPath(int32_t port)
        {
            // RC (batch C2): the card roots are known only once the runtime has the ELF's folder (IoPaths set from it).
            // Before that (the IOP's early sceMcInit, logic frame 0) there is no card root, never the working
            // directory, so a run started from another folder does not make mc0/mc1 there.
            const PS2Runtime::IoPaths &paths = PS2Runtime::getIoPaths();
            if (paths.elfPath.empty())
            {
                return {};
            }
            std::filesystem::path root = paths.mcRoot;
            if (root.empty())
            {
                if (paths.elfDirectory.empty())
                {
                    return {};
                }
                root = paths.elfDirectory / "mc0";
            }

            root = root.lexically_normal();
            if (port <= 0)
            {
                return root;
            }

            const std::filesystem::path parent = root.parent_path();
            const std::string leaf = root.filename().string();
            const std::string lowerLeaf = toLowerAscii(leaf);
            if (lowerLeaf == "mc0")
            {
                return (parent / "mc1").lexically_normal();
            }
            if (leaf.empty())
            {
                return (root / "mc1").lexically_normal();
            }

            return (parent / (leaf + "_slot" + std::to_string(port))).lexically_normal();
        }

        bool isValidMcPortSlot(int32_t port, int32_t slot)
        {
            return port >= 0 && port < static_cast<int32_t>(g_mcPorts.size()) && slot == 0 &&
                   !getMcRootPath(port).empty(); // RC: no card root yet, no card
        }

        void ensureMcRootExists(int32_t port)
        {
            const std::filesystem::path root = getMcRootPath(port);
            if (root.empty())
            {
                return;
            }
            std::error_code ec;
            std::filesystem::create_directories(root, ec);
        }

        // RC (batch C2): names a card listing never shows: this stub's temporary files (".<name>.rctmp"), its backups
        // of deleted files (".<name>.rcbak") and a PCSX2 folder card's index files, so a save directory copied out of
        // one works as it is.
        constexpr const char *kMcTempSuffix = ".rctmp";
        constexpr const char *kMcBackupSuffix = ".rcbak";

        bool hasMcHiddenSuffix(const std::string &name, const char *suffixText)
        {
            const size_t suffix = std::strlen(suffixText);
            return name.size() > suffix + 1u && name.front() == '.' &&
                   name.compare(name.size() - suffix, suffix, suffixText) == 0;
        }

        bool isMcTempName(const std::string &name)
        {
            return hasMcHiddenSuffix(name, kMcTempSuffix);
        }

        bool isMcBackupName(const std::string &name)
        {
            return hasMcHiddenSuffix(name, kMcBackupSuffix);
        }

        bool isMcHiddenName(const std::string &name)
        {
            return isMcTempName(name) || isMcBackupName(name) || name == "_pcsx2_superblock" ||
                   name == "_pcsx2_index";
        }

        std::filesystem::path mcTempPathFor(const std::filesystem::path &hostPath)
        {
            return hostPath.parent_path() / ("." + hostPath.filename().string() + kMcTempSuffix);
        }

        std::filesystem::path mcBackupPathFor(const std::filesystem::path &hostPath)
        {
            return hostPath.parent_path() / ("." + hostPath.filename().string() + kMcBackupSuffix);
        }

        // The file a backup (".<name>.rcbak") belongs to.
        std::filesystem::path mcBackedUpPathOf(const std::filesystem::path &backupPath)
        {
            const std::string name = backupPath.filename().string();
            return backupPath.parent_path() / name.substr(1u, name.size() - 1u - std::strlen(kMcBackupSuffix));
        }

        // Backups made in this run (a file deleted, its rewrite not yet closed): sceMcInit leaves them to the save.
        std::set<std::filesystem::path> g_mcLiveBackups;

        // (0.5) A track save overwritten under a new name: the game renames the save's directory, deletes the file that
        // still has the old name in it and writes the new one. g_mcRenamedDirs: a directory renamed in this run, and the
        // name it had; g_mcReplacements: the file to be written, and the deleted one's backup (a live backup too), which
        // goes when that file is written, or comes back under its name.
        std::map<std::filesystem::path, std::string> g_mcRenamedDirs;
        std::map<std::filesystem::path, std::filesystem::path> g_mcReplacements;

        // The backup was settled (removed or restored).
        void forgetMcBackup(const std::filesystem::path &backupPath)
        {
            g_mcLiveBackups.erase(backupPath);
            std::erase_if(g_mcReplacements, [&](const auto &item) { return item.second == backupPath; });
        }

        // A directory was renamed (both host paths): what is kept by path follows it.
        void noteMcDirectoryRename(const std::filesystem::path &from, const std::filesystem::path &to)
        {
            std::set<std::filesystem::path> live;
            for (const std::filesystem::path &path : g_mcLiveBackups)
            {
                live.insert(path.parent_path() == from ? to / path.filename() : path);
            }
            g_mcLiveBackups = std::move(live);
            std::map<std::filesystem::path, std::filesystem::path> replacements;
            for (const auto &[file, backup] : g_mcReplacements)
            {
                if (file.parent_path() == from)
                {
                    replacements[to / to.filename()] = to / backup.filename();
                }
                else
                {
                    replacements[file] = backup;
                }
            }
            g_mcReplacements = std::move(replacements);
            std::string name = from.filename().string();
            if (const auto before = g_mcRenamedDirs.find(from); before != g_mcRenamedDirs.end())
            {
                name = before->second; // renamed twice with the file not yet replaced
                g_mcRenamedDirs.erase(before);
            }
            g_mcRenamedDirs[to] = name;
        }

        // Whether `name` is another Track Editor track's name than the one whose directory this is ("BASLUS-20153T" /
        // "BESLES-50077T" and the track's name; a track save's directory and its track file have the same name).
        bool isOtherTrackName(const std::string &directory, const std::string &name)
        {
            constexpr size_t kPrefix = 13u;
            return directory.size() > kPrefix && name.size() > kPrefix && directory[0] == 'B' &&
                   directory[kPrefix - 1u] == 'T' && directory != name &&
                   directory.compare(0u, kPrefix, name, 0u, kPrefix) == 0;
        }

        // Moves one file over another: MoveFileEx (replace, write through) on Windows, else a rename.
        bool moveMcFileOver(const std::filesystem::path &from, const std::filesystem::path &to)
        {
#ifdef _WIN32
            if (MoveFileExW(from.wstring().c_str(), to.wstring().c_str(), 0x1u | 0x8u) != 0)
            {
                return true;
            }
#endif
            std::error_code ec;
            std::filesystem::rename(from, to, ec);
            return !ec;
        }

        // Puts a deleted file back from its backup (its rewrite failed or never closed).
        void restoreMcBackup(const std::filesystem::path &backupPath, const std::filesystem::path &hostPath,
                             const char *why)
        {
            const bool ok = moveMcFileOver(backupPath, hostPath);
            forgetMcBackup(backupPath);
            std::cerr << "[MC] " << why << ": " << hostPath.string()
                      << (ok ? " restored from its backup" : " could NOT be restored; its backup stays at " +
                                                                  backupPath.string())
                      << std::endl;
        }

        // Whether a directory holds nothing but hidden names (an empty directory to the game).
        bool isMcDirectoryEmpty(const std::filesystem::path &dir)
        {
            std::error_code ec;
            for (const auto &entry : std::filesystem::directory_iterator(dir, ec))
            {
                if (!isMcHiddenName(entry.path().filename().string()))
                {
                    return false;
                }
            }
            return !ec;
        }

        // Where a directory really is: tools/play.ps1's cards are junctions in a folder it deletes at the next start.
        // Empty if that cannot be told.
        std::filesystem::path realMcDirectory(const std::filesystem::path &dir)
        {
#ifdef _WIN32
            void *const handle = CreateFileW(dir.wstring().c_str(), 0u, 0x7u, nullptr, 3u, 0x02000000u, nullptr); // OPEN_EXISTING, BACKUP_SEMANTICS
            if (handle == reinterpret_cast<void *>(static_cast<intptr_t>(-1)))
            {
                return {};
            }
            std::wstring path(0x1000u, L'\0');
            const unsigned long length = GetFinalPathNameByHandleW(handle, path.data(), static_cast<unsigned long>(path.size()), 0u);
            CloseHandle(handle);
            if (length == 0u || length >= path.size())
            {
                return {};
            }
            path.resize(length);
            const std::wstring prefix = L"\\\\?\\"; // a path on a drive follows; a share has UNC there and keeps it
            if (path.compare(0u, prefix.size(), prefix) == 0 && path.size() > 5u && path[5] == L':')
            {
                path.erase(0u, prefix.size());
            }
            return path;
#else
            std::error_code ec;
            const std::filesystem::path path = std::filesystem::canonical(dir, ec);
            return ec ? std::filesystem::path() : path;
#endif
        }

        // (0.5) Files of another track in a track save's directory, left by an overwrite under a new name: the hidden
        // backup of the track replaced, or the file an earlier version of this program restored from it. The game never
        // opens them (it opens the file with the directory's name). Where that file is missing or empty, the overwrite
        // was cut short and this is the only copy of the track: it takes the directory's name, so the track loads. Else
        // the overwrite was finished: the old file is moved out of the card, into "replaced-tracks" beside the card's
        // folder, never deleted. Anything unexpected (another size) is left as it is.
        void settleOtherTracks(const std::filesystem::path &root, const std::vector<std::filesystem::path> &files)
        {
            for (const std::filesystem::path &path : files)
            {
                const std::filesystem::path dir = path.parent_path(), track = dir / dir.filename();
                const std::filesystem::path oldTrack = isMcBackupName(path.filename().string()) ? mcBackedUpPathOf(path) : path;
                std::error_code ec;
                const uintmax_t bytes = std::filesystem::file_size(path, ec);
                if (ec || bytes == 0u)
                {
                    continue;
                }
                const bool missing = !std::filesystem::exists(track, ec);
                const uintmax_t trackBytes = missing ? 0u : std::filesystem::file_size(track, ec);
                if (ec)
                {
                    continue;
                }
                if (trackBytes == 0u)
                {
                    restoreMcBackup(path, track, "a track's overwrite was left unfinished by the last run");
                    continue;
                }
                if (trackBytes != bytes)
                {
                    std::cerr << "[MC] left as it is (its size is not the track's): " << path.string() << std::endl;
                    continue;
                }
                const std::filesystem::path card = realMcDirectory(root);
                if (card.empty())
                {
                    continue;
                }
                const std::filesystem::path keep = card.parent_path() / "replaced-tracks" / root.filename() / dir.filename();
                std::filesystem::create_directories(keep, ec);
                std::filesystem::path to = keep / oldTrack.filename();
                for (int n = 2; std::filesystem::exists(to, ec) && n < 1000; ++n)
                {
                    to = keep / (oldTrack.filename().string() + "." + std::to_string(n));
                }
                if (!std::filesystem::exists(to, ec))
                {
                    std::filesystem::rename(path, to, ec);
                    std::cerr << "[MC] the old version of an overwritten track moved out of the card: " << path.string() << " -> "
                              << to.string() << (ec ? " (failed: " + ec.message() + ")" : std::string()) << std::endl;
                }
            }
        }

        // Removes temporary files an unfinished save left in the card's root and its directories (the files they
        // were to replace are whole: the rename never happened), and settles backups a run left (it ended between a
        // delete and the rewrite's close): a file missing or empty comes back from its backup, else the backup goes.
        void removeStaleMcTempFiles(int32_t port)
        {
            const std::filesystem::path root = getMcRootPath(port);
            std::error_code ec;
            if (root.empty() || !std::filesystem::is_directory(root, ec))
            {
                return;
            }
            std::vector<std::filesystem::path> stale, backups, otherTracks;
            const auto scan = [&](const std::filesystem::path &dir)
            {
                std::error_code dirEc;
                for (const auto &entry : std::filesystem::directory_iterator(dir, dirEc))
                {
                    std::error_code entryEc;
                    if (!entry.is_regular_file(entryEc))
                    {
                        continue;
                    }
                    const std::string name = entry.path().filename().string();
                    if (isMcTempName(name))
                    {
                        stale.push_back(entry.path());
                    }
                    else if (isMcBackupName(name) && g_mcLiveBackups.count(entry.path()) == 0u)
                    {
                        backups.push_back(entry.path());
                    }
                    else if (dir != root && isOtherTrackName(dir.filename().string(), name) && g_mcRenamedDirs.count(dir) == 0u)
                    {
                        otherTracks.push_back(entry.path());
                    }
                }
            };
            scan(root);
            for (const auto &entry : std::filesystem::directory_iterator(root, ec))
            {
                std::error_code entryEc;
                if (entry.is_directory(entryEc))
                {
                    scan(entry.path());
                }
            }
            for (const std::filesystem::path &path : stale)
            {
                std::error_code removeEc;
                std::filesystem::remove(path, removeEc);
                std::cerr << "[MC] removed a temporary file left by an unfinished save: " << path.string()
                          << (removeEc ? " (failed: " + removeEc.message() + ")" : std::string()) << std::endl;
            }
            settleOtherTracks(root, otherTracks);
            for (const std::filesystem::path &backupPath : backups)
            {
                const std::filesystem::path hostPath = mcBackedUpPathOf(backupPath);
                if (backupPath.parent_path() != root &&
                    isOtherTrackName(backupPath.parent_path().filename().string(), hostPath.filename().string()))
                {
                    settleOtherTracks(root, {backupPath});
                    continue;
                }
                std::error_code sizeEc;
                const bool missing = !std::filesystem::exists(hostPath, sizeEc);
                if (missing || std::filesystem::file_size(hostPath, sizeEc) == 0u)
                {
                    restoreMcBackup(backupPath, hostPath, "a save was left unfinished by the last run");
                }
                else
                {
                    std::error_code removeEc;
                    std::filesystem::remove(backupPath, removeEc);
                    std::cerr << "[MC] removed the backup of a save the last run rewrote: " << backupPath.string()
                              << std::endl;
                }
            }
        }

        // The temporary file over the card file: MoveFileEx (replace, write through), retried a few times (an
        // antivirus scanner or a sync client can hold the file a moment), then copied into the file in place.
        bool commitMcTempFile(const std::filesystem::path &tempPath, const std::filesystem::path &hostPath)
        {
            std::error_code ec;
            for (int attempt = 0; attempt < 5; ++attempt)
            {
                if (attempt > 0)
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(10 << attempt));
                }
#ifdef _WIN32
                if (MoveFileExW(tempPath.wstring().c_str(), hostPath.wstring().c_str(), 0x1u | 0x8u) != 0)
                {
                    return true; // MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH
                }
#else
                std::filesystem::rename(tempPath, hostPath, ec);
                if (!ec)
                {
                    return true;
                }
#endif
            }
            std::filesystem::copy_file(tempPath, hostPath, std::filesystem::copy_options::overwrite_existing, ec);
            std::cerr << "[MC] could not rename " << tempPath.string() << " over " << hostPath.string() << "; "
                      << (ec ? "the copy in place failed too: " + ec.message() : std::string("copied in place instead"))
                      << std::endl;
            if (ec)
            {
                return false;
            }
            std::filesystem::remove(tempPath, ec);
            return true;
        }

        // Closes an open file. commit: a written file's new bytes replace the card file's; else (or after a failed
        // write) they are dropped and the old file is left whole. Returns whether the close (and commit) worked.
        bool closeMcOpenFile(McOpenFile &openFile, bool commit)
        {
            bool ok = true;
            if (openFile.write && openFile.truncate && openFile.tempPath.empty() && commit && !openFile.writeFailed)
            {
                // O_TRUNC with nothing written: the file becomes empty, through an empty temporary file as well.
                openFile.tempPath = mcTempPathFor(openFile.hostPath);
                if (FILE *empty = std::fopen(openFile.tempPath.string().c_str(), "wb"))
                {
                    std::fclose(empty);
                }
                else
                {
                    openFile.tempPath.clear();
                    ok = false;
                }
            }
            if (openFile.file)
            {
                if (!openFile.tempPath.empty())
                {
                    ok = std::fflush(openFile.file) == 0 && ok;
#ifdef _WIN32
                    ok = _commit(_fileno(openFile.file)) == 0 && ok;
#endif
                }
                ok = std::fclose(openFile.file) == 0 && ok;
                openFile.file = nullptr;
            }
            if (!openFile.tempPath.empty())
            {
                std::error_code ec;
                if (commit && ok && !openFile.writeFailed)
                {
                    ok = commitMcTempFile(openFile.tempPath, openFile.hostPath);
                }
                else
                {
                    ok = false;
                }
                if (std::filesystem::exists(openFile.tempPath, ec))
                {
                    std::filesystem::remove(openFile.tempPath, ec);
                }
                openFile.tempPath.clear();
            }
            ok = ok && !openFile.writeFailed;
            if (!openFile.backupPath.empty())
            {
                // The rewrite of a deleted file: its backup goes once the new file is in place, else it comes back.
                if (commit && ok)
                {
                    std::error_code ec;
                    std::filesystem::remove(openFile.backupPath, ec);
                    forgetMcBackup(openFile.backupPath);
                }
                else
                {
                    restoreMcBackup(openFile.backupPath, openFile.hostPath,
                                    commit ? "a save's rewrite failed" : "a save's rewrite was not finished");
                }
                openFile.backupPath.clear();
            }
            return ok;
        }

        // After a failed write: the temporary file goes at once, as the game may never close the file (it gives up on
        // a file whose write failed). The card file keeps what it held when it was opened; later writes and the close
        // fail.
        void dropMcWrittenBytes(McOpenFile &openFile)
        {
            if (openFile.file)
            {
                std::fclose(openFile.file);
                openFile.file = nullptr;
            }
            if (!openFile.tempPath.empty())
            {
                std::error_code ec;
                std::filesystem::remove(openFile.tempPath, ec);
                openFile.tempPath.clear();
            }
            if (!openFile.backupPath.empty())
            {
                restoreMcBackup(openFile.backupPath, openFile.hostPath, "a save's rewrite failed");
                openFile.backupPath.clear();
            }
        }

        // A file opened for writing gets its temporary file at its first write: the card file's bytes (none with
        // O_TRUNC) copied, the position kept. False if it cannot be made (the write fails, the file is untouched).
        bool ensureMcTempFile(McOpenFile &openFile)
        {
            if (!openFile.write || !openFile.tempPath.empty())
            {
                return true;
            }
            const long position = openFile.file ? std::ftell(openFile.file) : 0L;
            const std::filesystem::path tempPath = mcTempPathFor(openFile.hostPath);
            std::error_code ec;
            if (openFile.truncate)
            {
                if (FILE *empty = std::fopen(tempPath.string().c_str(), "wb"))
                {
                    std::fclose(empty);
                }
                else
                {
                    return false;
                }
            }
            else if (!std::filesystem::copy_file(openFile.hostPath, tempPath,
                                                 std::filesystem::copy_options::overwrite_existing, ec) ||
                     ec)
            {
                std::filesystem::remove(tempPath, ec);
                return false;
            }
            FILE *temp = std::fopen(tempPath.string().c_str(), "r+b");
            if (!temp)
            {
                std::filesystem::remove(tempPath, ec);
                return false;
            }
            if (openFile.file)
            {
                std::fclose(openFile.file);
            }
            openFile.file = temp;
            openFile.tempPath = tempPath;
            if (openFile.append)
            {
                std::fseek(temp, 0L, SEEK_END);
            }
            else
            {
                std::fseek(temp, std::max(position, 0L), SEEK_SET);
            }
            return true;
        }

        // ---- RC_CARD_FAULT ----

        void parseMcFaultSpec(const std::string &spec, std::array<McFault, 2> &out)
        {
            out = {};
            size_t start = 0;
            while (start < spec.size())
            {
                size_t end = spec.find_first_of(",;\r\n", start);
                if (end == std::string::npos)
                {
                    end = spec.size();
                }
                std::string item = spec.substr(start, end - start);
                start = end + 1;
                const size_t first = item.find_first_not_of(" \t");
                if (first == std::string::npos)
                {
                    continue;
                }
                item = item.substr(first, item.find_last_not_of(" \t") + 1 - first);
                const size_t colon = item.find(':');
                const std::string portText = colon == std::string::npos ? std::string() : item.substr(0, colon);
                const std::string state = colon == std::string::npos ? item : item.substr(colon + 1);
                if (portText != "0" && portText != "1")
                {
                    std::cerr << "[MC] RC_CARD_FAULT: '" << item << "' needs a port, 0 or 1 (as 0:none)" << std::endl;
                    continue;
                }
                McFault fault;
                if (state == "none")
                    fault.kind = McFaultKind::NoCard;
                else if (state == "unformatted")
                    fault.kind = McFaultKind::Unformatted;
                else if (state == "new")
                    fault.kind = McFaultKind::New;
                else if (state == "full" || state.rfind("full=", 0) == 0)
                {
                    fault.kind = McFaultKind::Full;
                    fault.value = state.size() > 5u ? std::max(0, std::atoi(state.c_str() + 5)) : 0;
                }
                else if (state == "writefail")
                    fault.kind = McFaultKind::WriteFail;
                else if (state == "readfail")
                    fault.kind = McFaultKind::ReadFail;
                else if (state.rfind("pull@", 0) == 0 && std::atoi(state.c_str() + 5) > 0)
                {
                    fault.kind = McFaultKind::Pull;
                    fault.value = std::atoi(state.c_str() + 5);
                }
                else if (state != "off")
                {
                    std::cerr << "[MC] RC_CARD_FAULT: unknown state '" << state << "'" << std::endl;
                    continue;
                }
                out[portText == "1" ? 1u : 0u] = fault;
            }
        }

        void applyMcFaultFormatLocked(size_t port)
        {
            const McFault &fault = g_mcFaults[port];
            if (fault.kind == McFaultKind::Unformatted && !fault.spent)
            {
                g_mcPorts[port].formatted = false;
            }
        }

        void closeMcFilesForPortLocked(int32_t port, bool commit);

        // Reads RC_CARD_FAULT once, or the file it names after '@' (at most every 100 ms, and arms again when its text
        // changes). Called at the start of every libmc call, under g_mcStateMutex.
        void refreshMcFaultsLocked()
        {
            static const std::string variable = []
            {
                const char *value = std::getenv("RC_CARD_FAULT");
                return std::string(value ? value : "");
            }();
            if (variable.empty())
            {
                return;
            }
            static bool first = true;
            static std::string lastSpec;
            std::string spec;
            if (variable.front() == '@')
            {
                static auto lastRead = std::chrono::steady_clock::time_point{};
                const auto now = std::chrono::steady_clock::now();
                if (!first && now - lastRead < std::chrono::milliseconds(100))
                {
                    return;
                }
                lastRead = now;
                std::ifstream file(variable.substr(1), std::ios::binary);
                spec.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
            }
            else
            {
                if (!first)
                {
                    return;
                }
                spec = variable;
            }
            if (!first && spec == lastSpec)
            {
                return;
            }
            first = false;
            lastSpec = spec;
            std::array<McFault, 2> faults{};
            parseMcFaultSpec(spec, faults);
            static const char *const names[] = {"off", "none", "unformatted", "new", "full", "writefail", "readfail", "pull"};
            for (size_t port = 0; port < g_mcFaults.size(); ++port)
            {
                const McFault old = g_mcFaults[port];
                g_mcFaults[port] = faults[port];
                if (old.kind == McFaultKind::Unformatted && !old.spent)
                {
                    g_mcPorts[port].formatted = true; // taken back before a format
                }
                if (faults[port].kind == McFaultKind::NoCard)
                {
                    closeMcFilesForPortLocked(static_cast<int32_t>(port), false); // the card left: unwritten bytes lost
                }
                applyMcFaultFormatLocked(port);
                std::cerr << "[MC] RC_CARD_FAULT port " << port << ": " << names[static_cast<int>(faults[port].kind)];
                if (faults[port].kind == McFaultKind::Full)
                    std::cerr << " (" << faults[port].value << " KB free)";
                if (faults[port].kind == McFaultKind::Pull)
                    std::cerr << " at command " << faults[port].value;
                std::cerr << std::endl;
            }
        }

        // The port has no card (none, or pulled).
        bool mcPortEmptyLocked(int32_t port)
        {
            if (port < 0 || port >= static_cast<int32_t>(g_mcFaults.size()))
            {
                return false;
            }
            const McFault &fault = g_mcFaults[static_cast<size_t>(port)];
            return fault.kind == McFaultKind::NoCard || (fault.kind == McFaultKind::Pull && fault.spent);
        }

        // A card command (any but GetInfo, whose polls follow the wall clock) on a port: false, with *result -10, if
        // the port is empty or this is the command pull@<n> fails (the port then stays empty and its open files lose
        // what was written to them).
        bool mcCommandAllowedLocked(int32_t port, int32_t *result)
        {
            if (port < 0 || port >= static_cast<int32_t>(g_mcFaults.size()))
            {
                return true;
            }
            McFault &fault = g_mcFaults[static_cast<size_t>(port)];
            if (fault.kind == McFaultKind::Pull && !fault.spent && ++fault.commands >= fault.value)
            {
                fault.spent = true;
                std::cerr << "[MC] RC_CARD_FAULT port " << port << ": pulled at command " << fault.commands << std::endl;
                closeMcFilesForPortLocked(port, false);
            }
            if (mcPortEmptyLocked(port))
            {
                *result = kMcResultNoCard;
                return false;
            }
            return true;
        }

        McFaultKind mcFaultLocked(int32_t port)
        {
            if (port < 0 || port >= static_cast<int32_t>(g_mcFaults.size()))
            {
                return McFaultKind::Off;
            }
            return g_mcFaults[static_cast<size_t>(port)].kind;
        }

        std::vector<std::string> splitMcPathComponents(const std::string &value)
        {
            std::vector<std::string> parts;
            std::string current;
            for (char c : value)
            {
                if (c == '/' || c == '\\')
                {
                    if (!current.empty())
                    {
                        parts.push_back(current);
                        current.clear();
                    }
                }
                else
                {
                    current.push_back(c);
                }
            }

            if (!current.empty())
            {
                parts.push_back(current);
            }

            return parts;
        }

        std::string joinMcPathComponents(const std::vector<std::string> &parts)
        {
            if (parts.empty())
            {
                return "/";
            }

            std::string joined = "/";
            for (size_t i = 0; i < parts.size(); ++i)
            {
                if (i != 0u)
                {
                    joined.push_back('/');
                }
                joined.append(parts[i]);
            }
            return joined;
        }

        std::string normalizeGuestMcPathLocked(int32_t port, std::string path)
        {
            std::replace(path.begin(), path.end(), '\\', '/');
            const std::string lower = toLowerAscii(path);
            if (lower.rfind("mc0:", 0) == 0 || lower.rfind("mc1:", 0) == 0)
            {
                path = path.substr(4);
            }

            const bool absolute = !path.empty() && path.front() == '/';
            std::vector<std::string> parts;
            if (!absolute && port >= 0 && port < static_cast<int32_t>(g_mcPorts.size()))
            {
                parts = splitMcPathComponents(g_mcPorts[static_cast<size_t>(port)].currentDir);
            }

            for (const std::string &part : splitMcPathComponents(path))
            {
                if (part.empty() || part == ".")
                {
                    continue;
                }

                if (part == "..")
                {
                    if (!parts.empty())
                    {
                        parts.pop_back();
                    }
                    continue;
                }

                parts.push_back(part);
            }

            return joinMcPathComponents(parts);
        }

        std::filesystem::path guestMcPathToHostPath(int32_t port, const std::string &guestPath)
        {
            std::filesystem::path resolved = getMcRootPath(port);
            if (guestPath.size() > 1u)
            {
                resolved /= std::filesystem::path(guestPath.substr(1));
            }
            return resolved.lexically_normal();
        }

        bool localtimeSafeMc(const std::time_t *value, std::tm *out)
        {
#ifdef _WIN32
            return localtime_s(out, value) == 0;
#else
            return localtime_r(value, out) != nullptr;
#endif
        }

        std::time_t fileTimeToTimeTMc(std::filesystem::file_time_type value)
        {
            const auto systemTime = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                value - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
            return std::chrono::system_clock::to_time_t(systemTime);
        }

        void writeMcCString(uint8_t *rdram, uint32_t addr, const std::string &value)
        {
            if (addr == 0u)
            {
                return;
            }

            uint8_t *dst = getMemPtr(rdram, addr);
            if (!dst)
            {
                return;
            }

            std::memcpy(dst, value.c_str(), value.size() + 1u);
        }

        void writeMcDateTime(SceMcStDateTime &out, std::time_t value)
        {
            std::tm tm{};
            if (!localtimeSafeMc(&value, &tm))
            {
                std::memset(&out, 0, sizeof(out));
                return;
            }

            out.Resv2 = 0;
            out.Sec = static_cast<uint8_t>(tm.tm_sec);
            out.Min = static_cast<uint8_t>(tm.tm_min);
            out.Hour = static_cast<uint8_t>(tm.tm_hour);
            out.Day = static_cast<uint8_t>(tm.tm_mday);
            out.Month = static_cast<uint8_t>(tm.tm_mon + 1);
            out.Year = static_cast<uint16_t>(tm.tm_year + 1900);
        }

        void fillMcDirTableEntry(SceMcTblGetDir &entry,
                                 const std::string &name,
                                 bool isDirectory,
                                 uint32_t sizeBytes,
                                 std::time_t modifiedTime)
        {
            std::memset(&entry, 0, sizeof(entry));
            writeMcDateTime(entry._Create, modifiedTime);
            writeMcDateTime(entry._Modify, modifiedTime);
            entry.FileSizeByte = isDirectory ? 0u : sizeBytes;
            entry.AttrFile = static_cast<uint16_t>(kMcAttrReadable |
                                                   kMcAttrWriteable |
                                                   (isDirectory ? kMcAttrSubdir : kMcAttrFile) |
                                                   kMcAttrClosed |
                                                   kMcAttrExists);
            std::strncpy(entry.EntryName, name.c_str(), sizeof(entry.EntryName) - 1u);
            entry.EntryName[sizeof(entry.EntryName) - 1u] = '\0';
        }

        bool wildcardMatch(const std::string &pattern, const std::string &value)
        {
            size_t patternPos = 0u;
            size_t valuePos = 0u;
            size_t starPos = std::string::npos;
            size_t matchPos = 0u;

            while (valuePos < value.size())
            {
                if (patternPos < pattern.size() &&
                    (pattern[patternPos] == '?' || pattern[patternPos] == value[valuePos]))
                {
                    ++patternPos;
                    ++valuePos;
                }
                else if (patternPos < pattern.size() && pattern[patternPos] == '*')
                {
                    starPos = patternPos++;
                    matchPos = valuePos;
                }
                else if (starPos != std::string::npos)
                {
                    patternPos = starPos + 1u;
                    valuePos = ++matchPos;
                }
                else
                {
                    return false;
                }
            }

            while (patternPos < pattern.size() && pattern[patternPos] == '*')
            {
                ++patternPos;
            }

            return patternPos == pattern.size();
        }

        void setMcCommandResultLocked(int32_t cmd, int32_t result)
        {
            if (McTraceCall *trace = t_mcTraceCall) // RC: RC_CARD_TRACE
            {
                trace->hasResult = true;
                trace->cmd = cmd;
                trace->result = result;
            }
            g_mcLastCmd = cmd;
            g_mcLastResult = result;
            g_mcCommandPending = true;
        }

        // RC: closing files outside sceMcClose (Init, End, Format, a pulled card) drops what was written to them; the
        // card files stay as they were.
        void closeMcFilesLocked()
        {
            for (auto &[fd, openFile] : g_mcFiles)
            {
                closeMcOpenFile(openFile, false);
            }
            g_mcFiles.clear();
        }

        void closeMcFilesForPortLocked(int32_t port, bool commit)
        {
            for (auto it = g_mcFiles.begin(); it != g_mcFiles.end();)
            {
                if (it->second.port == port)
                {
                    closeMcOpenFile(it->second, commit);
                    it = g_mcFiles.erase(it);
                }
                else
                {
                    ++it;
                }
            }
        }

        int32_t allocateMcFdLocked(McOpenFile &&openFile)
        {
            if (!openFile.file)
            {
                return kMcResultDeniedPermit;
            }
            if (g_mcFiles.size() >= kMcMaxOpenFiles)
            {
                return kMcResultUpLimitHandle;
            }

            for (int attempt = 0; attempt < 0x10000; ++attempt)
            {
                if (g_mcNextFd <= 0)
                {
                    g_mcNextFd = 1;
                }

                const int32_t fd = g_mcNextFd++;
                if (g_mcFiles.find(fd) != g_mcFiles.end())
                {
                    continue;
                }

                g_mcFiles.emplace(fd, std::move(openFile));
                return fd;
            }

            return kMcResultUpLimitHandle;
        }

        // RC (batch C2): opens the card file itself; nothing in it changes here. A new file is made empty (as on a
        // card); an existing one opened for writing is opened for update, so a read-only file still refuses, and its
        // writes go to the temporary file (ensureMcTempFile), O_TRUNC and O_APPEND included.
        McOpenFile openMcHostFile(const std::filesystem::path &hostPath, uint32_t flags, int32_t port)
        {
            const uint32_t access = flags & PS2_FIO_O_RDWR;
            const bool write = (access == PS2_FIO_O_WRONLY) || (access == PS2_FIO_O_RDWR);
            const bool create = (flags & PS2_FIO_O_CREAT) != 0u;

            std::error_code ec;
            const bool exists = std::filesystem::exists(hostPath, ec) && !ec;

            McOpenFile openFile;
            openFile.port = port;
            openFile.hostPath = hostPath;
            openFile.write = write;
            openFile.append = write && (flags & PS2_FIO_O_APPEND) != 0u;
            openFile.truncate = write && (flags & PS2_FIO_O_TRUNC) != 0u;
            const char *mode = "rb";
            if (write)
            {
                mode = (create && !exists) ? "w+b" : "r+b";
            }
            openFile.file = std::fopen(hostPath.string().c_str(), mode);
            if (openFile.file && write)
            {
                // RC (batch C2): writing a file the game deleted in this run: the rewrite owns its backup.
                const std::filesystem::path backupPath = mcBackupPathFor(hostPath);
                if (g_mcLiveBackups.count(backupPath) != 0u && std::filesystem::exists(backupPath, ec))
                {
                    openFile.backupPath = backupPath;
                }
                else if (const auto replaced = g_mcReplacements.find(hostPath); replaced != g_mcReplacements.end())
                {
                    openFile.backupPath = replaced->second; // the same track under its old name (0.5)
                }
            }
            return openFile;
        }
    }

    MemoryCardDebugSnapshot getMemoryCardDebugSnapshot()
    {
        MemoryCardDebugSnapshot snapshot{};
        std::lock_guard<std::mutex> lock(g_mcStateMutex);
        snapshot.nextFd = g_mcNextFd;
        snapshot.lastCmd = g_mcLastCmd;
        snapshot.lastResult = g_mcLastResult;
        snapshot.cvFileCursor = g_cvMcFileCursor;

        for (size_t i = 0; i < g_mcPorts.size(); ++i)
        {
            snapshot.ports[i].port = static_cast<int32_t>(i);
            snapshot.ports[i].currentDir = g_mcPorts[i].currentDir;
            snapshot.ports[i].formatted = g_mcPorts[i].formatted;
            snapshot.ports[i].rootPath = getMcRootPath(static_cast<int32_t>(i));
        }

        snapshot.openFiles.reserve(g_mcFiles.size());
        for (const auto &[fd, file] : g_mcFiles)
        {
            MemoryCardDebugOpenFile row{};
            row.fd = fd;
            row.port = file.port;
            row.hostPath = file.hostPath;
            snapshot.openFiles.push_back(std::move(row));
        }
        std::sort(snapshot.openFiles.begin(), snapshot.openFiles.end(), [](const MemoryCardDebugOpenFile &a, const MemoryCardDebugOpenFile &b)
                  { return a.fd < b.fd; });
        return snapshot;
    }

    void sceMcChangeThreadPriority(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcChangeThreadPriority", 1, rdram, ctx);
        setReturnS32(ctx, 0);
    }

    void sceMcChdir(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcChdir", 4, rdram, ctx);
        const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
        const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));
        const uint32_t pathAddr = getRegU32(ctx, 6);
        const uint32_t currentDirAddr = getRegU32(ctx, 7);
        const std::string requestedDir =
            (pathAddr != 0u) ? readPs2CStringBounded(rdram, pathAddr, kMcMaxPathLen) : std::string{};

        std::string currentDir = "/";
        int32_t result = kMcResultNoEntry;
        {
            std::lock_guard<std::mutex> lock(g_mcStateMutex);
            refreshMcFaultsLocked(); // RC: RC_CARD_FAULT
            if (isValidMcPortSlot(port, slot) && mcCommandAllowedLocked(port, &result))
            {
                McPortState &state = g_mcPorts[static_cast<size_t>(port)];
                currentDir = state.currentDir;
                if (!state.formatted)
                {
                    result = kMcResultNoFormat;
                }
                else
                {
                    ensureMcRootExists(port);
                    const std::string resolvedDir =
                        requestedDir.empty() ? state.currentDir : normalizeGuestMcPathLocked(port, requestedDir);
                    const std::filesystem::path hostDir = guestMcPathToHostPath(port, resolvedDir);
                    std::error_code ec;
                    if (std::filesystem::exists(hostDir, ec) && !ec &&
                        std::filesystem::is_directory(hostDir, ec))
                    {
                        state.currentDir = resolvedDir;
                        currentDir = resolvedDir;
                        result = kMcResultSucceed;
                    }
                }
            }

            setMcCommandResultLocked(kMcCmdChdir, result);
        }

        RUNTIME_LOG("[MC] Chdir port=" << port << " '" << requestedDir
                                       << "' -> result=" << result << " cwd='" << currentDir << "'");
        writeMcCString(rdram, currentDirAddr, currentDir);
        setReturnS32(ctx, 0);
    }

    void sceMcClose(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcClose", 1, rdram, ctx);
        const int32_t fd = static_cast<int32_t>(getRegU32(ctx, 4));
        int32_t result = kMcResultNoEntry;
        {
            std::lock_guard<std::mutex> lock(g_mcStateMutex);
            refreshMcFaultsLocked(); // RC: RC_CARD_FAULT
            auto it = g_mcFiles.find(fd);
            if (it != g_mcFiles.end() && mcCommandAllowedLocked(it->second.port, &result))
            {
                // RC (batch C2): a written file's temporary file replaces it now (a failed write: -3, the old file
                // stays).
                const bool writeFailed = it->second.writeFailed;
                if (closeMcOpenFile(it->second, true))
                {
                    result = kMcResultSucceed;
                }
                else
                {
                    result = writeFailed ? kMcResultFull : kMcResultDeniedPermit;
                }
                g_mcFiles.erase(it);
            }
            else if (it = g_mcFiles.find(fd); it != g_mcFiles.end()) // again: a card pulled at this command closed its files
            {
                closeMcOpenFile(it->second, false); // the card is gone: the descriptor goes with it
                g_mcFiles.erase(it);
            }
            setMcCommandResultLocked(kMcCmdClose, result);
        }
        setReturnS32(ctx, 0);
    }

    void sceMcDelete(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcDelete", 3, rdram, ctx);
        const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
        const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));
        const std::string path = readPs2CStringBounded(rdram, getRegU32(ctx, 6), kMcMaxPathLen);

        int32_t result = kMcResultNoEntry;
        {
            std::lock_guard<std::mutex> lock(g_mcStateMutex);
            refreshMcFaultsLocked(); // RC: RC_CARD_FAULT
            if (isValidMcPortSlot(port, slot) && mcCommandAllowedLocked(port, &result))
            {
                McPortState &state = g_mcPorts[static_cast<size_t>(port)];
                if (!state.formatted)
                {
                    result = kMcResultNoFormat;
                }
                else
                {
                    const std::string guestPath = normalizeGuestMcPathLocked(port, path);
                    if (guestPath != "/")
                    {
                        const std::filesystem::path hostPath = guestMcPathToHostPath(port, guestPath);
                        std::error_code ec;
                        if (std::filesystem::exists(hostPath, ec) && !ec)
                        {
                            const bool isDirectory = std::filesystem::is_directory(hostPath, ec);
                            if (isDirectory && !isMcDirectoryEmpty(hostPath))
                            {
                                result = kMcResultNotEmpty;
                            }
                            else if (isDirectory)
                            {
                                // RC (batch C2): a directory the game sees as empty may still hold hidden names (a
                                // PCSX2 index, a temporary file): they go with it.
                                std::filesystem::remove_all(hostPath, ec);
                                result = ec ? kMcResultDeniedPermit : kMcResultSucceed;
                            }
                            else if (moveMcFileOver(hostPath, mcBackupPathFor(hostPath)))
                            {
                                // RC (batch C2, the user's choice of 2026-12-10): the game deletes a save's file before
                                // writing it again; the file is kept as a hidden backup until the rewrite closes, and
                                // comes back if it fails or never closes (sceMcClose, a pulled card, the next start).
                                g_mcLiveBackups.insert(mcBackupPathFor(hostPath));
                                const std::filesystem::path dir = hostPath.parent_path();
                                if (const auto renamed = g_mcRenamedDirs.find(dir);
                                    renamed != g_mcRenamedDirs.end() && renamed->second == hostPath.filename().string())
                                {
                                    g_mcReplacements[dir / dir.filename()] = mcBackupPathFor(hostPath);
                                    g_mcRenamedDirs.erase(renamed);
                                }
                                result = kMcResultSucceed;
                            }
                            else
                            {
                                result = kMcResultDeniedPermit;
                            }
                        }
                    }
                }
            }

            setMcCommandResultLocked(kMcCmdDelete, result);
        }
        setReturnS32(ctx, 0);
    }

    void sceMcEnd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcEnd", 0, rdram, ctx);
        {
            std::lock_guard<std::mutex> lock(g_mcStateMutex);
            closeMcFilesLocked();
            g_mcNextFd = 1;
            g_mcLastCmd = 0;
            g_mcLastResult = 0;
            g_mcCommandPending = false;
            for (McPortState &state : g_mcPorts)
            {
                state.currentDir = "/";
            }
        }

        // libmc teardown is just a local state reset in this immediate runtime model.
        setReturnS32(ctx, 0);
    }

    void sceMcFlush(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcFlush", 1, rdram, ctx);
        const int32_t fd = static_cast<int32_t>(getRegU32(ctx, 4));
        int32_t result = kMcResultNoEntry;
        {
            std::lock_guard<std::mutex> lock(g_mcStateMutex);
            refreshMcFaultsLocked(); // RC: RC_CARD_FAULT
            auto it = g_mcFiles.find(fd);
            if (it != g_mcFiles.end() && mcCommandAllowedLocked(it->second.port, &result) && it->second.file)
            {
                // RC: the temporary file's bytes to the host (it replaces the card file at the close).
                result = (std::fflush(it->second.file) == 0) ? kMcResultSucceed : kMcResultDeniedPermit;
            }
            setMcCommandResultLocked(kMcCmdFlush, result);
        }
        setReturnS32(ctx, 0);
    }

    void sceMcFormat(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcFormat", 2, rdram, ctx);
        const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
        const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));

        int32_t result = kMcResultNoEntry;
        {
            std::lock_guard<std::mutex> lock(g_mcStateMutex);
            refreshMcFaultsLocked(); // RC: RC_CARD_FAULT
            if (isValidMcPortSlot(port, slot) && mcCommandAllowedLocked(port, &result))
            {
                // RC (batch C2, design decision 8): a format never deletes anything. The card folder may hold other
                // files, and the host card is always formatted: this only clears the unformatted mark.
                closeMcFilesForPortLocked(port, false);
                const std::filesystem::path root = getMcRootPath(port);
                std::error_code ec;
                std::filesystem::create_directories(root, ec);
                if (std::filesystem::is_directory(root, ec))
                {
                    McPortState &state = g_mcPorts[static_cast<size_t>(port)];
                    state.currentDir = "/";
                    state.formatted = true;
                    if (g_mcFaults[static_cast<size_t>(port)].kind == McFaultKind::Unformatted)
                    {
                        g_mcFaults[static_cast<size_t>(port)].spent = true;
                    }
                    result = kMcResultSucceed;
                }
            }

            setMcCommandResultLocked(kMcCmdFormat, result);
        }
        setReturnS32(ctx, 0);
    }

    void sceMcGetDir(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcGetDir", 6, rdram, ctx);
        const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
        const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));
        const std::string rawPath = readPs2CStringBounded(rdram, getRegU32(ctx, 6), kMcMaxPathLen);
        const int32_t maxEntries = static_cast<int32_t>(getRegU32(ctx, 8));
        const uint32_t tableAddr = getRegU32(ctx, 9);

        std::vector<SceMcTblGetDir> entries;
        int32_t result = kMcResultNoEntry;
        {
            std::lock_guard<std::mutex> lock(g_mcStateMutex);
            refreshMcFaultsLocked(); // RC: RC_CARD_FAULT
            if (isValidMcPortSlot(port, slot) && mcCommandAllowedLocked(port, &result))
            {
                McPortState &state = g_mcPorts[static_cast<size_t>(port)];
                if (!state.formatted)
                {
                    result = kMcResultNoFormat;
                }
                else
                {
                    ensureMcRootExists(port);
                    const std::string guestQuery =
                        normalizeGuestMcPathLocked(port, rawPath.empty() ? "." : rawPath);
                    const bool hasWildcard =
                        guestQuery.find('*') != std::string::npos || guestQuery.find('?') != std::string::npos;

                    const std::filesystem::path queryRel =
                        (guestQuery.size() > 1u) ? std::filesystem::path(guestQuery.substr(1)) : std::filesystem::path{};

                    std::filesystem::path parentRel;
                    std::string pattern;
                    if (hasWildcard)
                    {
                        parentRel = queryRel.parent_path();
                        pattern = queryRel.filename().string();
                    }
                    else
                    {
                        const std::filesystem::path queryHostPath = guestMcPathToHostPath(port, guestQuery);
                        std::error_code queryEc;
                        if (std::filesystem::exists(queryHostPath, queryEc) && !queryEc &&
                            std::filesystem::is_directory(queryHostPath, queryEc))
                        {
                            parentRel = queryRel;
                            pattern = "*";
                        }
                        else
                        {
                            parentRel = queryRel.parent_path();
                            pattern = queryRel.filename().string();
                        }
                    }

                    if (pattern.empty())
                    {
                        pattern = "*";
                    }

                    std::filesystem::path hostDir = getMcRootPath(port);
                    if (!parentRel.empty())
                    {
                        hostDir /= parentRel;
                    }
                    hostDir = hostDir.lexically_normal();

                    std::error_code ec;
                    if (std::filesystem::exists(hostDir, ec) && !ec &&
                        std::filesystem::is_directory(hostDir, ec))
                    {
                        const std::time_t now = std::time(nullptr);
                        auto appendSpecial = [&](const std::string &name)
                        {
                            if (!wildcardMatch(pattern, name))
                            {
                                return;
                            }
                            SceMcTblGetDir entry{};
                            fillMcDirTableEntry(entry, name, true, 0u, now);
                            entries.push_back(entry);
                        };

                        appendSpecial(".");
                        appendSpecial("..");

                        std::vector<std::filesystem::directory_entry> dirEntries;
                        for (const auto &entry : std::filesystem::directory_iterator(
                                 hostDir, std::filesystem::directory_options::skip_permission_denied, ec))
                        {
                            if (ec)
                            {
                                break;
                            }
                            dirEntries.push_back(entry);
                        }

                        std::sort(dirEntries.begin(), dirEntries.end(),
                                  [](const std::filesystem::directory_entry &lhs,
                                     const std::filesystem::directory_entry &rhs)
                                  {
                                      return toLowerAscii(lhs.path().filename().string()) <
                                             toLowerAscii(rhs.path().filename().string());
                                  });

                        for (const auto &entry : dirEntries)
                        {
                            const std::string name = entry.path().filename().string();
                            if (isMcHiddenName(name) || !wildcardMatch(pattern, name)) // RC: temporary, PCSX2 files
                            {
                                continue;
                            }

                            std::error_code entryEc;
                            const bool isDirectory = entry.is_directory(entryEc) && !entryEc;
                            const uint32_t sizeBytes =
                                isDirectory ? 0u : static_cast<uint32_t>(entry.file_size(entryEc));
                            entryEc.clear();
                            const std::time_t modifiedTime = fileTimeToTimeTMc(entry.last_write_time(entryEc));
                            SceMcTblGetDir tableEntry{};
                            fillMcDirTableEntry(tableEntry,
                                                name,
                                                isDirectory,
                                                sizeBytes,
                                                entryEc ? now : modifiedTime);
                            entries.push_back(tableEntry);
                        }

                        const size_t entryCount =
                            std::min(entries.size(), maxEntries > 0 ? static_cast<size_t>(maxEntries) : 0u);
                        if (entryCount == 0u || tableAddr == 0u)
                        {
                            result = static_cast<int32_t>(entryCount);
                        }
                        else if (uint8_t *dst = getMemPtr(rdram, tableAddr))
                        {
                            std::memcpy(dst, entries.data(), entryCount * sizeof(SceMcTblGetDir));
                            result = static_cast<int32_t>(entryCount);
                        }
                        else
                        {
                            result = kMcResultDeniedPermit;
                        }
                    }
                }
            }

            setMcCommandResultLocked(kMcCmdGetDir, result);
        }
        RUNTIME_LOG("[MC] GetDir port=" << port << " '" << rawPath
                                        << "' maxent=" << maxEntries << " -> result=" << result);
        setReturnS32(ctx, 0);
    }

    void sceMcGetEntSpace(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcGetEntSpace", 3, rdram, ctx);
        {
            std::lock_guard<std::mutex> lock(g_mcStateMutex);
            setMcCommandResultLocked(kMcCmdGetEntSpace, 1024);
        }
        setReturnS32(ctx, 0);
    }

    void sceMcGetInfo(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcGetInfo", 5, rdram, ctx);
        const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
        const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));
        const uint32_t typePtr = getRegU32(ctx, 6);
        const uint32_t freePtr = getRegU32(ctx, 7);
        const uint32_t formatPtr = getRegU32(ctx, 8);

        int32_t cardType = 0;
        int32_t freeBlocks = 0;
        int32_t format = kMcUnformatted;
        int32_t result = kMcResultNoEntry;

        {
            std::lock_guard<std::mutex> lock(g_mcStateMutex);
            refreshMcFaultsLocked(); // RC: RC_CARD_FAULT
            if (isValidMcPortSlot(port, slot) && mcPortEmptyLocked(port))
            {
                result = kMcResultNoCard; // RC: no card: type 0
            }
            else if (isValidMcPortSlot(port, slot))
            {
                McPortState &state = g_mcPorts[static_cast<size_t>(port)];
                cardType = kMcTypePs2;
                freeBlocks = state.formatted ? kMcFreeClusters : 0;
                format = state.formatted ? kMcFormatted : kMcUnformatted;
                result = state.formatted ? kMcResultSucceed : kMcResultNoFormat;
                McFault &fault = g_mcFaults[static_cast<size_t>(port)];
                if (fault.kind == McFaultKind::Full && state.formatted)
                {
                    freeBlocks = fault.value; // RC: RC_CARD_FAULT full
                }
                if (fault.kind == McFaultKind::New && !fault.spent && state.formatted)
                {
                    fault.spent = true; // RC: RC_CARD_FAULT new: another card, once
                    result = kMcResultChangedCard;
                }
            }

            setMcCommandResultLocked(kMcCmdGetInfo, result);
        }

        if (typePtr != 0u)
        {
            if (uint8_t *out = getMemPtr(rdram, typePtr))
            {
                std::memcpy(out, &cardType, sizeof(cardType));
            }
        }
        if (freePtr != 0u)
        {
            if (uint8_t *out = getMemPtr(rdram, freePtr))
            {
                std::memcpy(out, &freeBlocks, sizeof(freeBlocks));
            }
        }
        if (formatPtr != 0u)
        {
            if (uint8_t *out = getMemPtr(rdram, formatPtr))
            {
                std::memcpy(out, &format, sizeof(format));
            }
        }

        RUNTIME_LOG("[MC] GetInfo port=" << port << " type=" << cardType
                                         << " free=" << freeBlocks << " format=" << format
                                         << " result=" << result);
        setReturnS32(ctx, 0);
    }

    void sceMcGetSlotMax(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcGetSlotMax", 1, rdram, ctx);
        setReturnS32(ctx, 1);
    }

    void sceMcInit(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcInit", 0, rdram, ctx);
        {
            std::lock_guard<std::mutex> lock(g_mcStateMutex);
            refreshMcFaultsLocked(); // RC: RC_CARD_FAULT
            closeMcFilesLocked();
            g_mcNextFd = 1;
            g_mcLastCmd = 0;
            g_mcLastResult = 0;
            g_mcCommandPending = false;
            for (size_t port = 0; port < g_mcPorts.size(); ++port)
            {
                g_mcPorts[port].currentDir = "/";
                g_mcPorts[port].formatted = true;
                applyMcFaultFormatLocked(port);
            }
            // RC (batch C2): the roots are made only once known (never under the working directory), and a temporary
            // file an unfinished save left behind is removed (the file it was to replace is whole).
            for (int32_t port = 0; port < static_cast<int32_t>(g_mcPorts.size()); ++port)
            {
                ensureMcRootExists(port);
                removeStaleMcTempFiles(port);
            }
        }
        setReturnS32(ctx, 0);
    }

    void sceMcMkdir(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcMkdir", 3, rdram, ctx);
        const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
        const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));
        const std::string path = readPs2CStringBounded(rdram, getRegU32(ctx, 6), kMcMaxPathLen);

        int32_t result = kMcResultNoEntry;
        {
            std::lock_guard<std::mutex> lock(g_mcStateMutex);
            refreshMcFaultsLocked(); // RC: RC_CARD_FAULT
            if (isValidMcPortSlot(port, slot) && mcCommandAllowedLocked(port, &result))
            {
                McPortState &state = g_mcPorts[static_cast<size_t>(port)];
                if (!state.formatted)
                {
                    result = kMcResultNoFormat;
                }
                else
                {
                    ensureMcRootExists(port);
                    const std::string guestPath = normalizeGuestMcPathLocked(port, path);
                    const std::filesystem::path hostPath = guestMcPathToHostPath(port, guestPath);
                    std::error_code ec;
                    if (std::filesystem::exists(hostPath, ec) && !ec)
                    {
                        result = std::filesystem::is_directory(hostPath, ec) ? kMcResultSucceed : kMcResultDeniedPermit;
                    }
                    else if (mcFaultLocked(port) == McFaultKind::Full)
                    {
                        result = kMcResultFull; // RC: RC_CARD_FAULT full
                    }
                    else if (std::filesystem::create_directory(hostPath, ec) && !ec)
                    {
                        result = kMcResultSucceed;
                    }
                    else
                    {
                        result = std::filesystem::exists(hostPath.parent_path(), ec) && !ec
                                     ? kMcResultDeniedPermit
                                     : kMcResultNoEntry;
                    }
                }
            }

            setMcCommandResultLocked(kMcCmdMkdir, result);
        }
        setReturnS32(ctx, 0);
    }

    void sceMcOpen(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcOpen", 4, rdram, ctx);
        const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
        const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));
        const std::string path = readPs2CStringBounded(rdram, getRegU32(ctx, 6), kMcMaxPathLen);
        const uint32_t flags = getRegU32(ctx, 7);

        int32_t result = kMcResultNoEntry;
        {
            std::lock_guard<std::mutex> lock(g_mcStateMutex);
            refreshMcFaultsLocked(); // RC: RC_CARD_FAULT
            if (isValidMcPortSlot(port, slot) && mcCommandAllowedLocked(port, &result))
            {
                McPortState &state = g_mcPorts[static_cast<size_t>(port)];
                if (!state.formatted)
                {
                    result = kMcResultNoFormat;
                }
                else
                {
                    const std::string guestPath = normalizeGuestMcPathLocked(port, path);
                    const std::filesystem::path hostPath = guestMcPathToHostPath(port, guestPath);
                    std::error_code ec;
                    const bool create = (flags & PS2_FIO_O_CREAT) != 0u;
                    const bool exists = std::filesystem::exists(hostPath, ec) && !ec;
                    if (guestPath == "/")
                    {
                        result = kMcResultDeniedPermit;
                    }
                    else if (exists && std::filesystem::is_directory(hostPath, ec))
                    {
                        result = kMcResultDeniedPermit;
                    }
                    else if (!exists && !create)
                    {
                        result = kMcResultNoEntry;
                    }
                    else if (!std::filesystem::exists(hostPath.parent_path(), ec) || ec)
                    {
                        result = kMcResultNoEntry;
                    }
                    else if (!exists && mcFaultLocked(port) == McFaultKind::Full)
                    {
                        result = kMcResultFull; // RC: RC_CARD_FAULT full
                    }
                    else
                    {
                        McOpenFile openFile = openMcHostFile(hostPath, flags, port);
                        if (!openFile.file)
                        {
                            result = exists ? kMcResultDeniedPermit : kMcResultNoEntry;
                        }
                        else
                        {
                            FILE *file = openFile.file;
                            result = allocateMcFdLocked(std::move(openFile));
                            if (result < 0)
                            {
                                std::fclose(file);
                            }
                        }
                    }
                }
            }
            setMcCommandResultLocked(kMcCmdOpen, result);
        }
        setReturnS32(ctx, 0);
    }

    void sceMcRead(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcRead", 3, rdram, ctx);
        const int32_t fd = static_cast<int32_t>(getRegU32(ctx, 4));
        const uint32_t dstAddr = getRegU32(ctx, 5);
        const int32_t size = static_cast<int32_t>(getRegU32(ctx, 6));
        uint8_t *dst = (size > 0) ? getMemPtr(rdram, dstAddr) : nullptr;

        int32_t result = kMcResultNoEntry;
        {
            std::lock_guard<std::mutex> lock(g_mcStateMutex);
            refreshMcFaultsLocked(); // RC: RC_CARD_FAULT
            auto it = g_mcFiles.find(fd);
            if (it != g_mcFiles.end() && !mcCommandAllowedLocked(it->second.port, &result))
            {
            }
            else if (size <= 0)
            {
                result = 0;
            }
            else if (it == g_mcFiles.end() || !it->second.file)
            {
                result = kMcResultNoEntry;
            }
            else if (!dst)
            {
                result = kMcResultDeniedPermit;
            }
            else if (mcFaultLocked(it->second.port) == McFaultKind::ReadFail)
            {
                result = kMcResultDeniedPermit; // RC: RC_CARD_FAULT readfail
            }
            else
            {
                const size_t bytesRead = std::fread(dst, 1u, static_cast<size_t>(size), it->second.file);
                result = std::ferror(it->second.file) ? kMcResultDeniedPermit : static_cast<int32_t>(bytesRead);
                if (std::ferror(it->second.file))
                {
                    std::clearerr(it->second.file);
                }
            }

            setMcCommandResultLocked(kMcCmdRead, result);
        }
        setReturnS32(ctx, 0);
    }

    void sceMcRename(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcRename", 4, rdram, ctx);
        const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
        const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));
        const std::string oldPath = readPs2CStringBounded(rdram, getRegU32(ctx, 6), kMcMaxPathLen);
        const std::string newPath = readPs2CStringBounded(rdram, getRegU32(ctx, 7), kMcMaxPathLen);

        int32_t result = kMcResultNoEntry;
        {
            std::lock_guard<std::mutex> lock(g_mcStateMutex);
            refreshMcFaultsLocked(); // RC: RC_CARD_FAULT
            if (isValidMcPortSlot(port, slot) && mcCommandAllowedLocked(port, &result))
            {
                McPortState &state = g_mcPorts[static_cast<size_t>(port)];
                if (!state.formatted)
                {
                    result = kMcResultNoFormat;
                }
                else
                {
                    const std::filesystem::path oldHostPath =
                        guestMcPathToHostPath(port, normalizeGuestMcPathLocked(port, oldPath));
                    const std::filesystem::path newHostPath =
                        guestMcPathToHostPath(port, normalizeGuestMcPathLocked(port, newPath));
                    std::error_code ec;
                    if (std::filesystem::exists(oldHostPath, ec) && !ec &&
                        std::filesystem::exists(newHostPath.parent_path(), ec) && !ec)
                    {
                        std::filesystem::rename(oldHostPath, newHostPath, ec);
                        result = ec ? kMcResultDeniedPermit : kMcResultSucceed;
                        if (!ec && std::filesystem::is_directory(newHostPath, ec))
                        {
                            noteMcDirectoryRename(oldHostPath, newHostPath);
                        }
                    }
                }
            }

            setMcCommandResultLocked(kMcCmdRename, result);
        }
        setReturnS32(ctx, 0);
    }

    void sceMcSeek(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcSeek", 3, rdram, ctx);
        const int32_t fd = static_cast<int32_t>(getRegU32(ctx, 4));
        const int32_t offset = static_cast<int32_t>(getRegU32(ctx, 5));
        const int32_t origin = static_cast<int32_t>(getRegU32(ctx, 6));

        int32_t result = kMcResultNoEntry;
        {
            std::lock_guard<std::mutex> lock(g_mcStateMutex);
            refreshMcFaultsLocked(); // RC: RC_CARD_FAULT
            auto it = g_mcFiles.find(fd);
            if (it != g_mcFiles.end() && mcCommandAllowedLocked(it->second.port, &result) && it->second.file)
            {
                int whence = SEEK_SET;
                if (origin == PS2_FIO_SEEK_CUR)
                {
                    whence = SEEK_CUR;
                }
                else if (origin == PS2_FIO_SEEK_END)
                {
                    whence = SEEK_END;
                }

                if (std::fseek(it->second.file, offset, whence) == 0)
                {
                    const long position = std::ftell(it->second.file);
                    result = (position >= 0) ? static_cast<int32_t>(position) : kMcResultDeniedPermit;
                }
                else
                {
                    result = kMcResultDeniedPermit;
                }
            }

            setMcCommandResultLocked(kMcCmdSeek, result);
        }
        setReturnS32(ctx, 0);
    }

    void sceMcSetFileInfo(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcSetFileInfo", 5, rdram, ctx);
        const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
        const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));
        const std::string path = readPs2CStringBounded(rdram, getRegU32(ctx, 6), kMcMaxPathLen);

        int32_t result = kMcResultNoEntry;
        {
            std::lock_guard<std::mutex> lock(g_mcStateMutex);
            refreshMcFaultsLocked(); // RC: RC_CARD_FAULT
            if (isValidMcPortSlot(port, slot) && mcCommandAllowedLocked(port, &result))
            {
                McPortState &state = g_mcPorts[static_cast<size_t>(port)];
                if (!state.formatted)
                {
                    result = kMcResultNoFormat;
                }
                else
                {
                    const std::filesystem::path hostPath =
                        guestMcPathToHostPath(port, normalizeGuestMcPathLocked(port, path));
                    std::error_code ec;
                    if (std::filesystem::exists(hostPath, ec) && !ec)
                    {
                        result = kMcResultSucceed;
                    }
                }
            }

            setMcCommandResultLocked(kMcCmdSetFileInfo, result);
        }
        setReturnS32(ctx, 0);
    }

    void sceMcSync(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcSync", 3, rdram, ctx);
        const uint32_t cmdPtr = getRegU32(ctx, 5);
        const uint32_t resultPtr = getRegU32(ctx, 6);
        int32_t cmd = 0;
        int32_t result = 0;
        bool hadPending = false;
        {
            std::lock_guard<std::mutex> lock(g_mcStateMutex);
            hadPending = g_mcCommandPending;
            g_mcCommandPending = false;
            cmd = g_mcLastCmd;
            result = g_mcLastResult;
        }

        // libmc semantics: -1 means no async operation was executing; games rely
        // on it to tell idle polling apart from command completion.
        if (!hadPending)
        {
            setReturnS32(ctx, -1);
            return;
        }

        RUNTIME_LOG("[MC] Sync cmd=" << cmd << " result=" << result);

        if (cmdPtr != 0u)
        {
            if (uint8_t *out = getMemPtr(rdram, cmdPtr))
            {
                std::memcpy(out, &cmd, sizeof(cmd));
            }
        }
        if (resultPtr != 0u)
        {
            if (uint8_t *out = getMemPtr(rdram, resultPtr))
            {
                std::memcpy(out, &result, sizeof(result));
            }
        }

        // 1 = command finished in this runtime's immediate model.
        setReturnS32(ctx, 1);
    }

    void sceMcUnformat(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcUnformat", 2, rdram, ctx);
        const int32_t port = static_cast<int32_t>(getRegU32(ctx, 4));
        const int32_t slot = static_cast<int32_t>(getRegU32(ctx, 5));

        int32_t result = kMcResultNoEntry;
        {
            std::lock_guard<std::mutex> lock(g_mcStateMutex);
            refreshMcFaultsLocked(); // RC: RC_CARD_FAULT
            if (isValidMcPortSlot(port, slot) && mcCommandAllowedLocked(port, &result))
            {
                // RC (batch C2): marks the card unformatted until sceMcFormat or sceMcInit, deleting nothing (the
                // game never calls it; it used to delete the whole card folder).
                closeMcFilesForPortLocked(port, false);
                McPortState &state = g_mcPorts[static_cast<size_t>(port)];
                state.currentDir = "/";
                state.formatted = false;
                result = kMcResultSucceed;
            }

            setMcCommandResultLocked(kMcCmdUnformat, result);
        }
        setReturnS32(ctx, 0);
    }

    void sceMcWrite(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        McTraceCall mcTraceCall("sceMcWrite", 3, rdram, ctx);
        const int32_t fd = static_cast<int32_t>(getRegU32(ctx, 4));
        const uint32_t srcAddr = getRegU32(ctx, 5);
        const int32_t size = static_cast<int32_t>(getRegU32(ctx, 6));
        const uint8_t *src = (size > 0) ? getConstMemPtr(rdram, srcAddr) : nullptr;

        int32_t result = kMcResultNoEntry;
        {
            std::lock_guard<std::mutex> lock(g_mcStateMutex);
            refreshMcFaultsLocked(); // RC: RC_CARD_FAULT
            auto it = g_mcFiles.find(fd);
            if (it != g_mcFiles.end() && !mcCommandAllowedLocked(it->second.port, &result))
            {
            }
            else if (size <= 0)
            {
                result = 0;
            }
            else if (it != g_mcFiles.end() && it->second.writeFailed)
            {
                result = kMcResultFull; // RC: a write already failed on this file (its new bytes were dropped)
            }
            else if (it == g_mcFiles.end() || !it->second.file)
            {
                result = kMcResultNoEntry;
            }
            else if (!src)
            {
                result = kMcResultDeniedPermit;
            }
            else if (!it->second.write)
            {
                result = kMcResultDeniedPermit; // opened for reading only
            }
            else if (!ensureMcTempFile(it->second))
            {
                result = kMcResultDeniedPermit; // RC: no temporary file; the card file is untouched
            }
            else if (mcFaultLocked(it->second.port) == McFaultKind::WriteFail)
            {
                // RC: RC_CARD_FAULT writefail: half the bytes reach the temporary file, then the write fails and they
                // are dropped; the close fails too.
                std::fwrite(src, 1u, static_cast<size_t>(size) / 2u, it->second.file);
                it->second.writeFailed = true;
                dropMcWrittenBytes(it->second);
                result = kMcResultFull;
            }
            else
            {
                const size_t bytesWritten = std::fwrite(src, 1u, static_cast<size_t>(size), it->second.file);
                if (!std::ferror(it->second.file) && std::fflush(it->second.file) == 0)
                {
                    result = static_cast<int32_t>(bytesWritten);
                }
                else
                {
                    // RC: the host write failed (a full disk, say): as on a card that fills up mid-write.
                    std::cerr << "[MC] a write to " << it->second.hostPath.string()
                              << " failed; the save's new bytes are dropped" << std::endl;
                    it->second.writeFailed = true;
                    dropMcWrittenBytes(it->second);
                    result = kMcResultFull;
                }
            }

            setMcCommandResultLocked(kMcCmdWrite, result);
        }
        setReturnS32(ctx, 0);
    }

    void mcCallMessageTypeSe(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void mcCheckReadStartConfigFile(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void mcCheckReadStartSaveFile(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void mcCheckWriteStartConfigFile(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void mcCheckWriteStartSaveFile(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void mcCreateConfigInit(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void mcCreateFileSelectWindow(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void mcCreateIconInit(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void mcCreateSaveFileInit(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void mcDispFileName(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void mcDispFileNumber(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void mcDisplayFileSelectWindow(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void mcDisplaySelectFileInfo(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void mcDisplaySelectFileInfoMesCount(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void mcDispWindowCurSol(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void mcDispWindowFoundtion(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void mceGetInfoApdx(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void mceIntrReadFixAlign(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void mceStorePwd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void mcGetConfigCapacitySize(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, kCvMcConfigFileBytes);
    }

    void mcGetFileSelectWindowCursol(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, g_cvMcFileCursor);
    }

    void mcGetFreeCapacitySize(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, kCvMcRequiredFreeKb);
    }

    void mcGetIconCapacitySize(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, kCvMcIconInfoBytes);
    }

    void mcGetIconFileCapacitySize(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, kCvMcIconFileBytes);
    }

    void mcGetPortSelectDirInfo(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void mcGetSaveFileCapacitySize(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, kCvMcSaveFileBytes);
    }

    void mcGetStringEnd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t strAddr = getRegU32(ctx, 4);
        const std::string value = readPs2CStringBounded(rdram, runtime, strAddr, 1024);
        setReturnU32(ctx, strAddr + static_cast<uint32_t>(value.size()));
    }

    void mcMoveFileSelectWindowCursor(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const int32_t delta = static_cast<int32_t>(getRegU32(ctx, 5));
        g_cvMcFileCursor += delta;
        g_cvMcFileCursor = std::clamp(g_cvMcFileCursor, -1, 15);
        setReturnS32(ctx, 0);
    }

    void mcNewCreateConfigFile(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void mcNewCreateIcon(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void mcNewCreateSaveFile(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void mcReadIconData(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void mcReadStartConfigFile(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void mcReadStartSaveFile(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void mcSelectFileInfoInit(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        g_cvMcFileCursor = 0;
        setReturnS32(ctx, 1);
    }

    void mcSelectSaveFileCheck(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void mcSetFileSelectWindowCursol(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        g_cvMcFileCursor = static_cast<int32_t>(getRegU32(ctx, 5));
        g_cvMcFileCursor = std::clamp(g_cvMcFileCursor, -1, 15);
        setReturnS32(ctx, 0);
    }

    void mcSetFileSelectWindowCursolInit(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        g_cvMcFileCursor = 0;
        setReturnS32(ctx, 0);
    }

    void mcSetStringSaveFile(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void mcSetTyepWriteMode(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }

    void mcWriteIconData(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void mcWriteStartConfigFile(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }

    void mcWriteStartSaveFile(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 1);
    }
}
