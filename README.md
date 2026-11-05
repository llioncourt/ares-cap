# ares-cap

Headless capture frontend for the [ares](https://github.com/ares-emulator/ares) emulator (v134), made for Silicon Forge trailers.

It loads a Master System, Mega Drive or Mega 32X ROM, runs N frames with no window, and writes the core's own video and audio to disk, driving the joypad from a frame-indexed script. Video goes straight into ffmpeg (H.264, CRF 8, native resolution); audio is s16le stereo 48 kHz straight from the core's resampler. The frame rate written in the sidecar `.json` is derived from the core's own audio/video ratio, so Master System comes out at 59.92 fps and the Mega Drive at 59.92 fps without guessing. No BIOS is needed: ares embeds the 32X boot ROMs and the Mega Drive TMSS; the Master System core only needs a BIOS when there is no cartridge.

## Usage

```
ares-cap --rom <file> --frames <n> --out <base> [--system "Mega Drive"|"Mega 32X"|"Master System"] [--input <script>] [--region NTSC-U|NTSC-J|PAL]
```

Outputs `<base>_video.mp4` (video only), `<base>.pcm` (s16le 2ch 48000) and `<base>.json` (canvas size, frame count, exact fps). `tools/mux.py <base> [--scale N] [--crf 12]` joins them into `<base>.mp4`, with optional nearest-neighbour integer scaling.

The system is guessed from the extension (`.sms`, `.md/.bin/.gen`, `.32x`) or from the archive contents for `.zip`.

### Input script

One event per line: `<frame> <port 1|2> <button> <0|1>` (1 = press, 0 = release). Buttons: `up down left right a b c x y z mode start` on Mega Drive / 32X, `up down left right 1 2 pause` on Master System (`pause` is the console button). Events are applied at frame boundaries, so a script is deterministic and replayable.

`tools/gmv2cap.py movie.gmv script.txt [--offset N]` converts a Gens movie file into this script format. Note that a TAS recorded on Gens will usually not stay in sync on ares, because ares emulates the Z80/68000 bus timing that Gens did not; the converter is there for experiments, not for guaranteed playback.

### MAME input recordings (Golden Axe 32X)

`tools/inp2cap.py recording.inp script.txt [--offset N] [--active LOG]` converts a MAME 0.264 recording of `goldnaxeud` into this script format for the Golden Axe 32X port, with the port's buttons (A magic, B jump, C attack). Coins are left out (the port is free play), and so are the Start presses that did nothing on the arcade (no credit, or the player already in the game), which on the port would start a game or pause it; `--active` takes the log `tools/inp_active.lua` writes when MAME plays the same recording, so only the presses that started or continued a game are kept. The events keep the arcade's frame numbers: the port starts the arcade program later than MAME and drops frames at other moments, so `--offset` has to line the start up and the game may still drift from the recording.

### Debugging (Mega Drive / 32X)

```
--no-video                    no ffmpeg and no video file (faster; frames still counted)
--save-state <frame> <file>   write the machine's state once <frame> frames are done; the
                              message gives the frame it is at (ares runs to a point it can
                              save at): pass that one to --load-state
--load-state <file> <frame>   start from that state, counting frames from <frame>; the
                              script's events up to <frame> are applied first
--trace-68k <frame>           from <frame> on, the 68000's instructions with their
                              registers (ares's tracer) into a ring of --trace-lines
                              lines (default 300000), written to <out>_68k.txt at the end
--trace-stop <lo>-<hi>        (hex) the ring stops 256 lines after an instruction there
--dump <memory> <file>        at the end, one of the core's debugger memories by name
                              ("CPU RAM": the 68000's work RAM)
```

A crash late in a long run: `--save-state` a few hundred frames before it once, then
`--load-state` with `--trace-68k` and `--trace-stop` on a range the 68000 should never
run from once the game is running (32X on: `000100-3FFFFF`, no cartridge there) for the
instructions that led there. A state belongs to the ares build that wrote it.

## Windows package (`win/`)

`SETUP.bat` downloads a portable Python (embeddable, standard library only) and a portable ffmpeg into `tools\` next to the scripts; nothing is installed system-wide and nothing touches PATH or the registry. `CAPTURE.bat <rom> <frames> <out> [input.txt] [scale]` runs the capture and the mux in one go. `ares-cap.exe` is a static MinGW-w64 build and depends only on Windows system DLLs.

## Building

Drop `src/` into a checkout of ares v134 as `ares/ares-cap/` and run `make` inside it:

```
git clone --depth 1 --branch v134 https://github.com/ares-emulator/ares.git
cp -r src ares/ares-cap
make -C ares/ares-cap -j4
```

Linux needs g++, libX11/libXext dev headers. For the Windows binary from Linux:

```
make -C ares/ares-cap -j4 platform=windows compiler=x86_64-w64-mingw32-g++-posix console=true object.path=obj-win output.path=out-win
```

The makefile builds only the `ms` and `md` cores; add others to `cores :=` and the matching `load()` branch in `ares-cap.cpp` if needed.

## Notes

- ares renders the Mega Drive at 1280x448 internally; ares-cap downsamples by the screen's own scale factors (320x224 for H40, 256x224 for H32). Resolution switches mid-game are fitted to the first frame's canvas.
- The ffmpeg process is spawned through a pipe; `ffmpeg` must be on PATH (the Windows batch file sets it).
- Disk use is modest (H.264 CRF 8): about 35 MB for 7 minutes of Mega Drive footage plus 80 MB of PCM.
