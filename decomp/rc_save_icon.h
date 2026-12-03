#pragma once

// The game's memory card icon (the van the PS2's memory card browser shows for a game save) as the window's icon. No game
// art ships: it is drawn from the running game, which read it from the player's disc, and written to icon.ico in the
// working folder (the launcher's data folder for the release), where the next start and the launcher's Start menu
// shortcut find it.
namespace rc::saveIcon {

// After the front end has handed the load/save code its icons (FrontEndSetupMenus): draw the game save icon, write
// icon.ico when it changed and make it the window's icon. Once per run.
void capture();

// Set by the Windows platform code (platform/win_icon.cpp): make the .ico at this path the window's icon. Null elsewhere.
extern void (*applyWindowIcon)(const char *path);

} // namespace rc::saveIcon
