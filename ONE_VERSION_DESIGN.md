# One game for both discs

Asked for by the user on 2027-01-02: stop building a USA game and a Europe game; one program that plays from either disc, and
where the two differ, one way for everybody. Status: all three stages
built (2027-01-02, NOTES.md "The Europe disc in the USA program", "One way for both discs", "One game file in the package").

## What the discs have in common (measured 2027-01-02)

Every file of the two discs was compared, the level files (`BB/*/*.BBK`) unpacked.

| Part | USA against Europe |
| --- | --- |
| Menus, podium, Track Editor (levels 97 to 101) | The same size at the same address. Level 101 is identical; 97 to 99 differ in 16 to 25 words. All four languages are on both discs |
| Race levels, sounds | Identical |
| Race levels, textures | Small differences, or one or more 16 KB tiles fewer in Europe |
| Race levels, data | 32 bytes shorter in Europe, except levels 5, 8, 11, 17, 20, 23 and the same six 24 higher: 98 to 480 KB shorter: the track's models are packed again, 0.2 to 2% less is drawn, nothing seen missing, races identical |
| Music, films, effects code | Identical (Europe has one unused picture more; the music module differs in 4 bytes, a clock time) |
| Executable's code | 101 of 2,486 functions differ, all native and read already (NOTES.md "All changed functions native in Europe") |
| Executable's data | The same objects; from `.data` on 0x280 later, a few in another order; a handful of values differ |

So the differences are in the program, not in what is on the discs.

## The design

One program, built for the USA layout. With a Europe disc, its executable's data is moved to the USA addresses when the game
starts (by the symbol map `tools/rcelf.py` already makes; the pointers in it are moved too). Everything after that is the same
program. Only that table goes into the release: no game data, as now.

- Gone: `RC_VERSION_EU` (about 80 places), `RC_VERSION_VARIANT`, `output_eu/`, `functions_eu.csv`, `config_eu.toml`,
  `decomp/generated/eu/`, `build-eu`, the second executable in the release (about half its size).
- Stays: the disc's own name and check (either SHA-1), and the disc's own level files.

## Which way for everybody

| Difference | One way | Why |
| --- | --- | --- |
| Screen of 240 or 256 lines, and the panels' places | USA's | The menus were laid out for it and have the right shape in it; Europe's is stretched to fit already |
| Race and menu speed | 60 a second | So in both since 0.4 |
| Language | All four for everybody: Windows' language at the first start, then a row in Options. Europe's language page at every start goes | The USA disc has the texts, with no way to choose them |
| Split screen | The line in the middle (Europe's) | Done 2027-01-02 |
| A damaged save | Asks whether to overwrite it, with No chosen | USA's wrote over it as if there were none, Europe's refused to save: this loses nothing unasked and nobody is stuck |
| A loaded track | USA's "loaded" message | Says what happened |
| Level files | Each disc's own | They are the player's disc. A race is the same with either, so the two can meet online (2027-01-03) |

## Saves

The USA game writes `BASLUS-20153...` and the Europe game `BESLES-50077...` on the card, and the launcher keeps each game's cards
in its own folder. The layout inside is the same. The one game reads both names, and keeps using the cards folder of the
disc it is started with, so nobody's progress or tracks move or get lost. Nothing is deleted or renamed.

## Stages

1. **The Europe disc in the USA program.** The data moved at start, races and menus from a Europe disc; the six pairs of levels
   looked at; the recorded races of both discs as the check.
2. **One way.** The language row, card names, the messages; `RC_VERSION_EU` and the second build taken out.
3. **Launcher, release, docs, tests.** One executable, one package; either disc picked as now; the corpus for both discs with one
   build.

Each stage is played by the user before the next.
