<p align="center">
  <img src="docs/icon.png" width="128" alt="Loudmix icon">
</p>

<h1 align="center">Loudmix</h1>

<p align="center">
  <b>Your mic, supercharged.</b> Loudmix is a tiny virtual audio mixer for Windows.<br>
  Play any app into your mic, sound like a movie trailer with mic presets and a 10-band EQ, and hit the earrape button when the moment calls for it.<br>
  <b>One portable <code>.exe</code>. Nothing else to install.</b>
</p>

<p align="center">
  <a href="../../releases/latest"><b>⬇ Download the latest Loudmix.exe</b></a>
</p>

---

## Features

**🎵 Play apps into your mic**
Pick Brave, Spotify, a game or any other app, and your friends on Discord hear it along with your voice.
- Every app gets two sliders: **Friends** (how loud they hear it) and **You** (how loud you hear it).
- Only the apps you pick are sent. Your other sounds stay private.

**🎙️ Mic Studio**
- 18 built-in presets: Deep Voice, Villain, Broadcast, Clarity, Less Nasal, Radio Host, Bass Monster, Walkie Talkie, Telephone, Megaphone, ASMR Whisper, Demon Lord and more.
- An interactive 10-band EQ over a live view of your voice. Drag the dots to shape it.
- Save your own presets, keep 9 favorites one click away, and search them all.
- Record yourself for 8 seconds and play it back to hear exactly what your friends hear.

**🤖 AI noise removal**
Removes keyboards, fans and room noise from your mic. It uses the RNNoise model and runs on your own PC.

**🔊 Earrape, three ways**
| Style | Sound |
|---|---|
| **Clear** | Brutally loud, but people can still understand your words |
| **Crunchy** | Dirtier and heavier |
| **Destroyed** | Maximum chaos, the classic blown-out speaker |

Hold the button or a hotkey to blast, or lock it on. You can also blast the apps you're playing into your mic.

**🎛️ More**
- Noise gate and compressor
- Voice pitch, ±12 semitones
- Voice changer: Chipmunk, Demon, Robot and Radio
- Push-to-talk and push-to-mute
- Auto-duck: lowers the music while you talk
- Soundboard with hotkeys
- 5 color themes
- System tray

**🔄 Updates itself**
Loudmix checks this repository's Releases and updates with one click.
- Your settings, apps and sounds are kept.
- An update is only installed when its SHA-256 fingerprint matches.

## Getting started

1. Download `Loudmix.exe` from [Releases](../../releases/latest) and run it.
2. The first time, Loudmix offers to install **VB-CABLE**, the free virtual microphone it sends your audio through. Follow its setup, then restart your PC.
3. In Discord, or any other voice app, set your **Input Device** to **CABLE Output (VB-Audio Virtual Cable)**.
4. In Discord's Voice settings, turn off **Noise Suppression (Krisp)**, **Echo Cancellation** and **Automatic Gain Control**. Otherwise Discord squashes Loudmix's sound and filters out the music. Use Loudmix's own AI noise removal instead.

## Requirements

- Windows 11 or an up-to-date Windows 10, 64-bit. Playing apps into your mic uses Windows' per-app audio capture, which older Windows 10 builds don't have.
- CPU use is under 1%, and RAM use is about 70 MB.

## Building from source

Loudmix is native C++17 with Dear ImGui and Direct3D 11. It builds with the portable [Zig](https://ziglang.org/download/) toolchain (clang and mingw-w64), so you don't need Visual Studio.

1. Download Zig **0.17.1** for Windows x86_64.
2. Extract it to `third_party/zig/zig-x86_64-windows-0.17.1/`.
3. From Git Bash, run one of these:

```sh
./build.sh                                   # creates build/Loudmix.exe (updates off)
UPDATE_REPO=owner/repo ./build.sh            # creates a build that checks owner/repo for updates
```

The build links the C++ runtime statically, so the exe needs only DLLs that ship with Windows.

### Publishing an update

1. Raise `APP_VERSION` in `src/common.h`, plus `FILEVERSION` and `PRODUCTVERSION` in `res/app.rc`.
2. Run `UPDATE_REPO=owner/repo ./release.sh`. It builds the exe and writes `build/Loudmix.exe.sha256`.
3. Create a GitHub release tagged `vX.Y.Z` and attach **both** `Loudmix.exe` and `Loudmix.exe.sha256`.

Running copies find the new version within seconds of starting.

> **Note:** while this repository is private, GitHub hides its releases from the update checker. Updates reach other people only once the repository, or a separate releases repository, is public.

## Project layout

```
src/            app source: engine.cpp (audio engine), ui.cpp (interface), updater.cpp, ...
res/            icon, manifest, version info, RNNoise build config
tools/          icon generator and helper scripts
third_party/    Dear ImGui, RNNoise, VB-CABLE driver pack (Zig is not included)
build.sh        build script
release.sh      release script
```

## Credits

- **[VB-CABLE](https://vb-audio.com/Cable/)** by VB-Audio Software (www.vb-cable.com), the virtual audio cable driver.
  - VB-CABLE is donationware, and all participations are welcome.
  - The driver pack is included unmodified. Loudmix opens VB-Audio's own installer and never installs it silently.
  - Distributing VB-CABLE inside another product requires VB-Audio's agreement.
- **[Dear ImGui](https://github.com/ocornut/imgui)** by Omar Cornut, MIT license.
- **[RNNoise](https://github.com/xiph/rnnoise)** by Xiph.Org / Jean-Marc Valin, BSD license.
