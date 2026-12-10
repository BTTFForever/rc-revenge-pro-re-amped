# Using this project as a reference for your own PS2 port

RC Revenge Pro: Re-Amped started from other people's work: PS2Recomp, the Shadow of the Colossus fork, the God of War
recomp, ico-pc and ps2-port-engine (see the README's Credits). This page is for anyone starting the next one,
whether you are porting a game by hand, with an AI coding assistant, or both. It says what to read, what you can take,
and how the work was organised.

The short version: read [`PORTING_REUSE_AUDIT.md`](../PORTING_REUSE_AUDIT.md) first. It classifies every part of this
project as **generic** (works for any PS2 game), **adaptable** (the method or most of the code carries over) or
**game-specific**, says where each lives, what ties it to this game, and what splitting it out would take.

## What you can take

- **The PS2Recomp runtime with this project's changes** (`third_party/ps2recomp`, changes marked `RC:`): host
  controllers (SDL3, bindings, DualSense and Steam Controller effects), host libpad and libmc with traces, safe card
  writes and save backups, the host IOP mode, sound hooks, DXGI presentation and frame pacing. A handful of constants
  in it are still this game's; the audit lists them (section 11.1).
- **The decompilation harness** (`decomp/rc_guest.h`, `decomp/rc_decomp.*`, the oracle, the address tools): game
  code rewritten in C++ while still running against the original's memory, checked function by function against the
  recompiled original. This game's executable shipped with debug symbols; most retail games don't, so expect to build
  your headers in Ghidra.
- **Native sound**: an SPU2 mixer (`audio/spu2_mixer.*`) that any game can use, and a host for Sony's libsd/sdrdrv
  protocol. Your game's own sound driver, if it has one, needs its own host.
- **The Vulkan renderer**: the GS model, texture decoding, frame recording and replay, the Vulkan window, the GPU
  guard and the stale-frame presenter are generic. The VU1 programs, the screen layout and some draw details are this
  game's; the audit's section 5.2 says exactly which.
- **Test tools**: `rc_replay`, the frame-record format, pad traces and `.pad` recordings replayed exactly, card tree
  comparison, sound comparison, and the virtual-pad approach to testing without touching the desktop.
- **The launcher, release scripts and packaging** (`launcher/`, `tools/release/`).

The audit's section 14 lists what can be copied on day one with only name edits.

## How the work was done

Every piece followed the same pattern: **trace, baseline, replace, prove it matches**.

1. **Trace** the boundary you are about to replace, behind an off-by-default switch.
2. **Baseline**: record that trace on the original path for a fixed list of scenarios, in every region. Two runs of
   the same script must already match; if they don't, fix that first.
3. **Replace** it with the new piece behind a switch that keeps the original path (`RC_AUDIO=emu`, `RC_IOP=emu`,
   `RC_RENDERER=gs`, `RC_DECOMP=0`).
4. **Prove** it matches: an offline replay against the baseline (bit for bit where possible), and an independent
   re-check. Only then make it the default, with an automatic fallback.

The order this project converged on, and the reasons, are in the audit's section 10. The planning documents show what
each stage looked like in practice. Each one opens with a measured "how it works today" section, then the design,
the decisions taken, batches of work with a named check each, and the risks:
[`TRUE_NATIVE_PLAN.md`](../TRUE_NATIVE_PLAN.md) (the overall plan), [`RENDERER_PLAN.md`](../RENDERER_PLAN.md),
[`AUDIO_DESIGN.md`](../AUDIO_DESIGN.md), [`PADS_CARD_DESIGN.md`](../PADS_CARD_DESIGN.md) and
[`REALTIME_PACING_DESIGN.md`](../REALTIME_PACING_DESIGN.md). [`NOTES.md`](../NOTES.md) is the running log: every
change, with what was measured and how it was checked.

The aim throughout was a PC version as the original developers might make one today, not a perfect copy of the PS2's
quirks. Bit-exact checking is a tool for moving code safely, not the goal.

## Licence

This project is GPL-3.0, because the PS2Recomp runtime it links against is. Code you take from `third_party/ps2recomp`
or from this project's own folders brings the GPL-3.0 with it. `third_party/ico_platform`, `third_party/ico_rhi` and
`third_party/port_engine` are MIT. The audit's section 15 covers FFmpeg, SDL3 and the other dependencies. Please credit
the projects you build on, as this one credits its sources.

No game data is in this repository, and none should be in yours.

## Working with an AI coding assistant

Most of this project was built with Claude Code, working in batches: an orchestrating session planned, delegated
each batch to a sub-agent, re-checked the result itself and committed it. `AGENT_USAGE.md` logs every batch. If you
work that way too:

- Give the new project's session this repository as a **read-only reference**. Either add this folder to the session
  or clone the repository into a `reference/` folder of your project. Don't link the two codebases until the shared
  parts are split out (the audit's sections 12 and 13).
- An assistant's memory of one project doesn't carry over to another, so put your standing rules in the new project's
  `CLAUDE.md` (or your assistant's equivalent). A template follows. Fill in the angle brackets and delete what doesn't
  apply.

### `CLAUDE.md` template for a new PS2 port

```markdown
# <Game name>: PC port

A native PC port of the PS2 game <Game name> (<region IDs>), from a PS2Recomp static recompilation, with the game's
code decompiled into C++ over time. Goal: <e.g. a PC version as the developers would make it today, not 100% PS2
accuracy>. Platforms: <Windows / Linux>.

## Reference project
RC Revenge Pro: Re-Amped (https://github.com/BTTFForever/rc-revenge-pro-re-amped) is a finished port built the same
way. It is in `<path or reference/rc-revenge-pro>`: read-only, never edited from here.
- Read its `PORTING_REUSE_AUDIT.md` before starting any area. It says what is generic, adaptable or RC-only, and what
  to copy on day one (section 14).
- Follow its playbook (audit section 10): trace, baseline, replace, prove it matches. Keep the original path behind
  a switch until the replacement is proven.
- Read its design document for an area (PADS_CARD_DESIGN, AUDIO_DESIGN, RENDERER_PLAN, REALTIME_PACING_DESIGN) only
  when starting that area, and check its claims against this game: they describe RC Revenge Pro.
- Code copied from it is GPL-3.0; keep its notices and credit it in the README.
- Keep this game's specifics out of shared code: put them in a per-game config or behind a marked hook, so shared
  pieces can be lifted out later.

## Git
- Run `git config core.autocrlf false` before the first commit; keep LF line endings.
- Commit as <name> <<email>>. Commit and push at each milestone.
- Publishing (tags, releases, release pages) only with my explicit OK.

## Builds
- <toolchain setup, e.g. MSYS2 PATH>; `cmake --build <dir> -j <n>`. At most -j <n>, one build at a time.
- Don't build while the game is running (the build replaces the exe); never stop my game.

## Testing
- Never inject keyboard or mouse input into the desktop, and never bring windows to the front or change focus.
  Test with the game's virtual pads, scripted input and `.pad` recordings.
- Tests use scratch config and save folders, never my real ones.
- Test both regions.

## Agents
- Default model for sub-agents: <model>. Ask me before using <more expensive model>.
- Log every agent batch in AGENT_USAGE.md (date, model, task, tokens, tool uses, duration, results, my re-check).
- Re-check each agent's result yourself (build, your own run, screenshots) before committing.

## Decisions
- Major or player-facing decisions come to me first. Write the options and a recommendation into the design
  document, then ask.
```
