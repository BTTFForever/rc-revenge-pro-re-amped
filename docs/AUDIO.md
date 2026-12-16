# Sound

[Back to the README](../README.md)

## Native sound

From 0.4 on the port makes the game's sound itself. Up to 0.3 the disc's own sound modules ran on an emulated PS2
I/O processor, in front of an emulated PS2 sound chip, and the result went through a buffer of the port's to the sound
card. Now the game's sound calls are answered by PC versions of those modules (written from their code), one mixer
makes the samples (the same model of the sound chip as before), and an SDL3 audio stream plays them, asked for by the
sound device itself every 10 ms.

What changes for you:

- **Less delay.** From the game starting a sound to Windows handing it to the sound device took about 115 ms in 0.3
  (106 to 127, growing during a long race). It now takes about 35 to 45 ms at the Normal setting, so menu sounds,
  the start lights and knocks are closer to the button press, the picture and the rumble.
- **The same sound.** The effects, the music, their pitch and volume, the pause menu's fade and the game's Dolby
  Surround mode come out of the same mixer model as before; the two paths were compared scene by scene. The loudness
  is the same as in 0.3 too. There is still no reverb (0.3 had none either); it is planned as a setting.
- **Less work for the game.** The game's thread spent about 0.3 ms of every frame on sound; it now spends under
  0.01 ms. The mixing runs on the sound device's thread.
- **Devices.** The sound is made to follow the Windows default output device when it changes, and to reopen it if
  the device goes away. This was tested only by simulating a lost device, not yet with a real one.
- The Dolby Surround screen is no longer shown in the intro. The game's **Sound Mode** option (Mono, Stereo, Dolby
  Surround) is unchanged.

The figures are from the development machine (Windows 11, a USB sound adapter, shared mode); what comes after Windows
(the driver and the converter) is the same on both paths and is not in them. Details: NOTES.md "Native sound batch 5"
to "batch 8", and [AUDIO_DESIGN.md](../AUDIO_DESIGN.md).

## Audio latency: Normal or Low

**Game Options > Audio options** in the front end and **Audio Setup** in the pause menu have the row **Audio
latency** (`audio_latency=normal|low` in the settings file). It applies at once.

- **Normal** (the default) keeps 10 ms of sound queued ahead of the device.
- **Low** keeps 5 ms: 5 ms less delay (about 30 to 40 ms in all), and less margin. If the game holds the mixer for a
  moment just when the device asks, Normal has enough queued to cover it and Low plays a few milliseconds of faded
  silence. That has not happened in any test race, 5-minute ones included, so Low is safe to try; if you ever hear a
  click at a load, go back to Normal.

From one start of the game to the next the delay can differ by 10 ms at either setting (how the Windows output settles
when it is opened), which is more than the setting itself changes.

## The emulated path, in development builds only

The releases 0.4 to 0.4.2 still held the old path, as a fallback. From 0.5 the releases are built without the emulated I/O
processor it needs, so native sound is the only one. An `audio_engine=emu` line in
`%APPDATA%\rc-revenge-pro\settings.ini`, or `RC_AUDIO=emu`, is then ignored: the game starts with native sound and
`session.log` says `[settings] sound engine emu unavailable`. If the native sound misbehaves on your PC, please report it,
with your `session.log`.

Builds made from the source keep the old path, unchanged, as the reference the native one is checked against; the same
settings choose it there. On it Audio latency means what it did in 0.3: about 43 ms of sound buffered at Normal and about
21 at Low, where a stall can cut the sound briefly; the whole delay is about 115 ms at Normal and 86 at Low.

## Test switches

`RC_AUDIO`, `RC_AUDIO_LATENCY`, `RC_AUDIO_NATIVE_GAIN`, the statistics line, the dump, the latency marks and the
loopback recorder are in [Environment variables and test aids](TESTING.md#sound).
