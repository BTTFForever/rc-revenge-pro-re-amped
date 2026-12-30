# Parts also offered under the MIT licence

RC Revenge Pro: Re-Amped as a whole is GPL-3.0 (see [`LICENSE`](LICENSE)) and stays so. The files listed here are the
project's own code, and may **also** be used under the MIT licence below: take them under either licence, as you choose.

- **Revision:** the files as they are at commit `cff67efaceaac4d7ae3f2217f05feeef17edd392` (v0.5.1).
  Later versions of them are GPL-3.0 only, unless this list is updated.
- **Only the listed files.** Many of them include headers of the GPL-3.0 PS2Recomp runtime (`runtime/...`, `ps2_*.h`) or
  other files of this repository that are not listed. Those keep their own licence: a program that links them must follow
  it. To use a file elsewhere under MIT alone, replace what it includes from there.
- **Only what is ours to give.** The grant covers this project's own code. It gives no rights in the game, its data, its
  names or its text, nor in the PlayStation 2 SDK.

## Licence

MIT License

Copyright (c) 2026 BTTFForever

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

## The files

"The Software" above is these files:

### Slow-GPU guard

- `platform/gpu_guard.h`

### Function verification

- `decomp/rc_guest.h`
- `decomp/rc_decomp.h`
- `decomp/rc_decomp.cpp`
- `decomp/oracle/ram_dump.h`
- `decomp/oracle/rc_oracle.cpp`
- `tools/oracle.sh`
- `tools/shadow.sh`
- `tools/stabs2c.py`
- `tools/rcelf.py`
- `tools/gen_addrs.py`
- `tools/addr_convert.py`
- `tools/decomp_order.py`
- `tools/vu1dis.py`
- `tools/iso_extract.py`

### Graphics capture and replay

- `render/record/capture.cpp`
- `render/record/capture.h`
- `render/record/consumer.h`
- `render/record/emu_state.cpp`
- `render/record/emu_state.h`
- `render/record/format.h`
- `render/record/page_tracker.cpp`
- `render/record/page_tracker.h`
- `render/record/ram_image.cpp`
- `render/record/ram_image.h`
- `render/record/reader.cpp`
- `render/record/reader.h`
- `render/record/writer.cpp`
- `render/record/writer.h`
- `render/frame/dlst.h`
- `render/frame/frame_reader.cpp`
- `render/frame/frame_reader.h`
- `tools/rc_replay/rc_replay.cpp`
- `tools/rc_replay/emu.cpp`
- `tools/rc_replay/emu.h`
- `tools/rc_replay/tex.cpp`
- `tools/rc_replay/tex.h`
- `tools/rc_replay/tex_test.cpp`
- `tools/rc_replay/blit.cpp`
- `tools/rc_replay/blit.h`
- `tools/rc_replay/gif2d.cpp`
- `tools/rc_replay/gif2d.h`
- `tools/rc_replay/dlst.cpp`
- `tools/rc_replay/dlst.h`
- `tools/rc_replay/record_test.cpp`
- `tools/rc_replay/png.h`

### Frame pacing

- `decomp/rc_frame_tick.cpp`
- `decomp/rc_frame_tick.h`

### Controller feedback and prompts

- `decomp/rc_padfx.cpp`
- `decomp/rc_padfx.h`
- `decomp/rc_prompts.h`

### Settings and layout

- `decomp/rc_settings.cpp`
- `decomp/rc_settings.h`
- `decomp/rc_enhance_menu.cpp`
- `decomp/rc_widescreen.cpp`
- `decomp/rc_widescreen.h`
- `decomp/rc_split.cpp`
- `decomp/rc_split.h`

### Presentation and rendering

- `platform/vk_host.cpp`
- `platform/present.frag`
- `platform/present.vert`
- `platform/win_gpu.cpp`
- `render/tex/gif_walk.cpp`
- `render/tex/gif_walk.h`
- `render/tex/gs_memory.cpp`
- `render/tex/gs_memory.h`
- `render/tex/tex_cache.cpp`
- `render/tex/tex_cache.h`
- `render/tex/tex_shadow.cpp`
- `render/tex/tex_shadow.h`
- `render/gfx/draw2d_record.h`
- `render/gfx/draw3d_record.cpp`
- `render/gfx/draw3d_record.h`
- `render/gfx/tags.cpp`
- `render/gfx/tags.h`
- `render/gfx/whole_pixels.h`
- `render/live/kick_queue.cpp`
- `render/live/kick_queue.h`
- `render/live/live2d.cpp`
- `render/live/live2d.h`
- `render/live/live_host.cpp`
- `render/live/live_host.h`
- `render/blit/blit.frag`
- `render/blit/blit.vert`
- `render/blit/blit_presenter.cpp`
- `render/blit/blit_presenter.h`
- `render/blit/frame_blit.cpp`
- `render/blit/frame_blit.h`

### Audio and regression testing

- `audio/native_sound.cpp`
- `audio/native_sound.h`
- `audio/music_disc.cpp`
- `audio/music_disc.h`
- `audio/music_check.h`
- `audio/sdrdrv_check.h`
- `tools/audio_trace.py`
- `tools/audio_compare.py`
- `tools/audio_latency/audio_latency.cpp`
- `tools/rc_audio_replay/rc_audio_replay.cpp`
- `tools/pad_trace_diff.py`
- `tools/card_tree.py`
- `tools/shot_compare.py`
- `tools/watch_flashes.py`
- `tools/corpus/corpus.py`
- `tools/fps.py`
- `tools/perf_sample.py`
- `tools/perf_scene.sh`
- `tools/perf_session.sh`
- `tools/perf_table.py`

### Launcher, diagnostics and scripts

- `launcher/CMakeLists.txt`
- `launcher/disc_image.cpp`
- `launcher/disc_image.h`
- `launcher/main.cpp`
- `platform/crash_report.cpp`
- `platform/crash_text.h`
- `platform/win_icon.cpp`
- `decomp/rc_save_icon_draw.h`
- `tools/crash_lookup.py`
- `tools/play.ps1`
- `tools/play.sh`
- `tools/setup.ps1`
- `tools/setup.sh`
- `tools/release/build.ps1`
- `tools/release/build.sh`
- `tools/release/ffmpeg-windows.sh`

One exception inside a listed file: the class `Hash64` in `render/record/format.h` uses the lane step of PS2Recomp's
`GSRecording::HashVram`, and is GPL-3.0 only. Any other 64-bit hash can take its place.

## Not included, and why

Checked by comparing the code with the vendored projects, line by line and by structure, and by the notes on how each
part was written. When in doubt a file was left out.

- **Copied from or closely following GPL-3.0 code (PS2Recomp):** `audio/spu2_mixer.*` (IopSpu2), `render/record/picture.h`,
  `render/record/chain_walk.*`, `render/gs2d/` (its model and line rules follow the runtime's software GS),
  `render/vif/`, `render/tex/gs_layout.*`, `render/tex/tex_decode.*`, `platform/gs_off.*`, `platform/present_native.frag` (its FXAA is the runtime's,
  after Timothy Lottes' FXAA 3.11), `decomp/rc_speaker.*` (its sample decoder), and the `tools/rc_replay/` files that test these.
- **Reimplementations of the game's or Sony's code:** `decomp/src/`, `decomp/vu1/`, `decomp/shaders/`, `render/shape/`,
  `audio/music_host.*`, `audio/sdrdrv_host.*` and their shadows and replays, `decomp/rc_realtime.*` (the game's random generators).
- **Third-party code:** everything in `third_party/`, this project's changes there included. `ico_rhi`, `ico_platform` and
  `port_engine` are MIT already, from their own authors.
