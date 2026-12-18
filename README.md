# Mic Leveler

A zero-latency automatic gain control (AGC) plugin for spoken word (podcasts, streams, audiobooks),
for Windows, macOS and Linux (VST3, Audio Unit on macOS, plus a Standalone app). Put it first on
your microphone, before EQ, compressor and gate. It slowly turns your voice up or down so it always
arrives at the same loudness, whether your interface gain was set lower or hotter today, or you are
talking quieter or louder. Everything after it then sees the same level every day.

![Mic Leveler](docs/plugin_window.png)

## Download

| | |
|---|---|
| **Windows** 10 or later, 64-bit | [**Download for Windows**](../../releases/latest/download/MicLeveler-windows-x64.zip) |
| **macOS** 11 or later, Apple Silicon and Intel | [**Download for macOS**](../../releases/latest/download/MicLeveler-macos-universal.zip) |
| **Linux** 64-bit (Ubuntu 22.04, Debian 12, Fedora 36 or newer) | [**Download for Linux**](../../releases/latest/download/MicLeveler-linux-x64.tar.gz) |

Older versions: [all releases](../../releases)

## Install

### Windows

1. Open the downloaded zip file and click **Extract all**.
2. In the extracted folder, copy the folder **Mic Leveler.vst3**.
3. Open File Explorer, paste `C:\Program Files\Common Files\VST3` into its address bar, press Enter,
   and paste the folder there. Allow it when Windows asks for administrator permission.
4. Start your DAW and let it scan for new plugins.

To use Mic Leveler without a DAW, start **Mic Leveler.exe** from the extracted folder. If Windows
says "Windows protected your PC", click **More info**, then **Run anyway**.

### macOS

1. Double-click the downloaded zip file to unpack it (Safari may already have done that).
2. Open **Terminal**: press ⌘ Space, type `Terminal` and press Return.
3. Type `bash ` (with a space after it), drag the file **install.sh** from the unpacked folder into
   the Terminal window, and press Return.
4. Start your DAW and let it scan for new plugins.

This installs the VST3 and Audio Unit plugins and puts the Mic Leveler app into your Applications
folder. Mic Leveler isn't notarised by Apple (that needs a paid developer account), so macOS would
block it if you copied it by hand. The installer tells macOS to allow it.

### Linux

1. Extract the downloaded archive (right-click it, **Extract here**).
2. Right-click in the extracted folder, choose **Open in Terminal**, type `./install.sh` and press Enter.
3. Start your DAW and let it scan for new plugins.

The Standalone app is the file **Mic Leveler** in the extracted folder.

To uninstall, delete `Mic Leveler.vst3` from the VST3 folder again (Windows), or run the installer
with `--uninstall` (macOS, Linux).

## Use

1. Insert **Mic Leveler** as the **first** plugin on your mic track, before EQ, compressor, gate and
   limiter. To record the leveled signal, put it on the track's input FX (REAPER: *Input FX*).
   To keep the raw recording and level it afterwards, use it as a normal track effect. Offline
   rendering gives the same result as live use.
2. Speak. After about half a second of speech the gain jumps to the right level, and from then on
   it follows you gently. The window shows the last 10 seconds: input and output loudness, the
   target, the gain it applies, and when it heard speech.
3. Set your gate and compressor thresholds once, after the leveler. Your voice now always arrives
   at the same level, so the same settings work every day.

For live streams: OBS's built-in "VST 2.x Plug-in" filter only loads VST2 plugins, and Mic Leveler is
a VST3. Use a VST3 host filter in OBS, or run your mic through a DAW or Voicemeeter before OBS.

| Control | Meaning |
|---|---|
| Target | How loud your speech comes out (default -20 LUFS). A loudness meter on the output reads about this value. -20 leaves headroom for EQ and compression; -23 to -18 is the useful range for spoken word |
| Response | How quickly it follows your level, counted in seconds of speech (default 3 s). 2–3 s for streams and podcasts, 5–10 s for audiobooks to keep the narration's natural dynamics. Below about 1.5 s it starts riding individual phrases, which is the compressor's job |
| Max Boost | The most it ever turns you up (default +24 dB). Lower it in a noisy room: turning the voice up also turns the noise up |
| Max Cut | The most it ever turns you down (default -18 dB) |
| Speech Gate | Anything quieter is never treated as speech (default -60 LUFS). In a loud room, raise it until "Speech detected" stays off while you are silent |
| Re-learn | Forgets your learned level and measures again from your next words, e.g. after changing the interface gain or the mic position |
| Freeze gain | Locks the gain where it is |

Tips:
* If a recording starts with you talking, the first half second is still at the old gain. Leave a
  second of silence at the start.
* The leveler can't remove noise that is already in the signal. When it turns you up by 12 dB, the
  room noise is 12 dB louder too, but only by as much as your voice needed. A gate after it takes
  care of the pauses.
* A mic on one side of a stereo input reads like a mono signal: the loudness is taken from the
  louder channel, and both channels get the same gain.

## How it works

* **Measuring.** The input is K-weighted (ITU-R BS.1770, like a LUFS meter), and its loudness over
  the last 400 ms is measured every 25 ms.
* **Speech detection.** A moment counts as speech only if it is above the Speech Gate, at least
  10 dB above the background noise (which is tracked continuously: it falls quickly and rises
  slowly), and no more than 20 dB below your recent loudest moments. Breaths, room reverb tails and
  silence are left out. In pauses nothing is updated, so the gain holds still and room noise is
  never turned up between sentences.
* **Your level.** Speech updates a running estimate of your speaking level. At first it is a plain
  average, so it settles within about a second; then an exponential average with the Response time
  constant. Readings more than 8 dB away from your usual level are ignored, so a laugh, a cough or a
  bump against the mic barely moves the gain. If the level stays that far away for 1.5 s of speech,
  it is a real change (the interface knob, a different distance to the mic), and the estimate
  catches up with a 1 s time constant until it is within 3 dB. The average is taken in dB and
  corrected for how dynamic your voice is, so that it matches what a loudness meter reads.
* **Gain.** Target minus your level, limited by Max Boost and Max Cut, smoothed and ramped sample
  by sample, so it never clicks. Latency is **0 samples**, and the result does not depend on the
  host's block size or sample rate.

The DSP is in [Source/LevelerCore.h](Source/LevelerCore.h) and has no JUCE dependency.

## Results

Speech (a synthesised voice reading a text, 80 s) run through the leveler with the default
settings. Output loudness measured with an independent BS.1770 meter, 5 s after the start:

| Input | Output |
|---|---|
| -40 LUFS (interface gain far too low) | -20.06 LUFS |
| -32 LUFS | -20.06 LUFS |
| -20 LUFS | -20.07 LUFS |
| -12 LUFS (interface gain far too high) | -20.07 LUFS |

One session with level changes, below: a quiet start at -34 LUFS, a 4 s pause, the interface gain
turned up by 20 dB, then the speaker getting 10 dB quieter over 25 s.

![Session test](docs/session_test.png)

| | |
|---|---|
| Quiet start (-34 LUFS) | -20.3 LUFS |
| After the +20 dB jump | -20.1 LUFS, back within 3 dB of the target after 5.5 s |
| Speaker fading by 10 dB | -21.7 LUFS (it follows with a lag of about 2 dB at Response 3 s) |
| Gain change during the 4 s pause | 0.03 dB |
| A 1.5 s shout 12 dB louder than normal | gain lowered by 0.6 dB |
| Noisy room (noise 22 dB below the voice), 5 s pause | gain moved 0.03 dB, output -20.2 LUFS |
| 44.1 kHz instead of 48 kHz | within 0.1 dB |

Things it does not do:
* **Compress.** It changes the gain over seconds, not within words. Loud syllables and plosives are
  still there for your compressor and limiter to handle.
* **Remove noise.** See the tips above.

## Build

Requires CMake 3.22 or later and a C++17 compiler. JUCE 9.0.7 is used from `external/JUCE` if it is
there; otherwise CMake downloads it.

**Windows** (Visual Studio 2019 or later with the C++ workload):

```powershell
cmake -S . -B build
cmake --build build --config Release
```

**macOS** (Xcode command line tools). Add `-DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"` for a
universal binary:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

**Linux** (Debian/Ubuntu package names; other distributions have the same libraries):

```sh
sudo apt install g++ cmake pkg-config libasound2-dev libjack-jackd2-dev libfreetype-dev \
    libfontconfig1-dev libx11-dev libxcomposite-dev libxcursor-dev libxext-dev libxinerama-dev \
    libxrandr-dev libxrender-dev libxi-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

The plugins end up in `build/MicLeveler_artefacts/Release/` (`VST3/`, `AU/`, `Standalone/`).

GitHub Actions builds and tests every push on all three platforms; the packages of each run are under
**Actions → Build → (the run) → Artifacts**. Pushing a tag like `v1.0.0` also creates a draft release
with the three packages.

### Installing your own build

Windows: `tools\install-vst3.ps1` copies the VST3 to `C:\Program Files\Common Files\VST3`,
replacing an older version (it asks for administrator rights). macOS and Linux: `tools/install.sh`
copies the VST3 (and the AU on macOS) to your user's plugin folders. Rescan plugins in your DAW
afterwards.

While developing, run either one once with `-Link` / `--link` instead. That puts a link in the
plugin folder pointing at the build output, so every new build is picked up automatically.
Windows can't replace a plugin while a DAW has it loaded: close the DAW before installing or, with
`-Link`, before building (otherwise the build fails because the file is in use).

## Testing

`MicLevelerTest` (built alongside) has a self-test that needs no recordings. It generates
speech-like audio and checks the leveling: four input levels from -40 to -12 LUFS, a pause, a +20 dB
jump, a fading speaker, a shout, a noisy room, Max Boost, Freeze, a mic on one stereo channel,
44.1/48/96 kHz, block sizes from 1 to 4096 samples, and silence. It then hosts the built VST3 like a
DAW would and checks its parameters, mono and stereo layouts, zero latency, that its output matches
the DSP core, and that its state is restored exactly. CI runs it on every platform:

```sh
ctest --test-dir build -C Release --output-on-failure
```

(On a Linux machine without a display, prefix it with `xvfb-run -a`.)

With a recording of real speech (any length, sample rate and channel count; numpy and scipy
needed, matplotlib for the plot), `tests/run_tests.py` builds the test cases above from it and
checks the results with its own BS.1770 meter (`MicLevelerTest.exe` on Windows):

```sh
python tests/run_tests.py build/MicLevelerTest_artefacts/Release/MicLevelerTest speech.wav test-output
```

`MicLevelerTest` also runs the leveler over a file, writing the result and a CSV log of the gain,
and takes a picture of the plugin window while a file plays through it:

```sh
build/MicLevelerTest_artefacts/Release/MicLevelerTest process in.wav out.wav log.csv [target response maxBoost maxCut gate blockSize]
build/MicLevelerTest_artefacts/Release/MicLevelerTest screenshot in.wav window.png
```

## License

Mic Leveler is free software under the [GNU Affero General Public License v3.0](LICENSE). It is
built on [JUCE](https://juce.com), which is used under the same licence. The licences of the
third-party code that JUCE puts into the binaries are listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
