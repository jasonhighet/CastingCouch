# CastingCouch

**Multi-Sample Harmonic Audition & Loop Stacking Engine for VST3 and Standalone**

CastingCouch is a JUCE 8 (C++20) VST3 plugin and standalone desktop application designed for Ableton Live 11/12+ producers. It combines an FTS5-enabled SQLite metadata indexer with 8 independent real-time polyphonic time-stretching and pitch-shifting voices powered by **Signalsmith Stretch**.

---

## Architecture & Key Features

1. **4-Stage Metadata Ingestion Pipeline (`Source/Metadata/MetadataParser.*`)**
   - **OneDrive Cloud-Placeholder Protection:** Uses Win32 `GetFileAttributesW` (`FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN`) to skip dehydrated OneDrive files during background scans without triggering unwanted cloud downloads.
   - **Stage 1 (`REGEX`):** Extracts BPM, Root Pitch Class (`0..11`), and Scale Mode (`major`/`minor`) from filenames, parent folders, and construction kit directories.
   - **Stage 2 (`ASD`):** Parses Ableton Live `.asd` companion files (`SampleData` / `BeatTrackState.Bpms` / `WarpMarker` structures) to recover Ableton's analyzed clip tempo.
   - **Stage 3 (`HEADER`):** Fast RIFF/WAV chunk parser reading `fmt `, `data`, `acid` (ACIDizer tempo & root note), and `smpl` (`dwMIDIUnityNote`) headers without decoding audio streams.
   - **Stage 4 (`INFERRED`):** Duration-to-bar heuristic estimator across bar lengths $N \in \{1, 2, 4, 8, 16, 32\}$ within a $1.5\%$ integer rounding margin for $70 \le \text{BPM} \le 180$.
   - **Loop vs. One-Shot Classification:** Automatically distinguishes stretchable loops from drum/instrument one-shots so one-shots transpose in pitch without warping duration by default.

2. **SQLite 3 + FTS5 Harmonic Proximity Engine (`Source/Database/SampleDatabase.*`)**
   - Stores indexed samples in `%LOCALAPPDATA%\CastingCouch\CastingCouchLibrary.db` with `WAL` journaling and `sample_fts` Full-Text Search triggers.
   - Evaluates minimal semitone distance $\text{Distance} \in [-6, +5]$ against the user's **Target Root**, **Target Mode**, and **Semitone Tolerance** ($\Delta_{\max} \in [0, 6]$) across **Strict**, **Relative Major/Minor**, and **Chromatic Open** modes.

3. **8-Slot Synchronized Audition Mixer (`Source/Audio/SlotVoice.*`, `Source/Audio/MixerEngine.*`)**
   - Pre-loads and resamples active slot audio into RAM off-thread and swaps asset pointers atomically (`std::atomic<LoadedAudioAsset*>`) for **zero memory allocations, zero locks, and zero file I/O** on `processBlock`.
   - Synchronizes to Ableton Live via `juce::AudioPlayHead::getPosition()` with quantized slot launches (`1 Bar`, `1/4`, `Immediate`) and independent local transport when the host is paused.
   - Supports MIDI triggering (`C1..G1` / notes `36..43` or `60..67`) for slots `01..08`.

4. **Dual-Mode Drag-and-Drop Export (`Source/Export/BounceExporter.*`)**
   - **Raw Mode (Default):** Drags the original on-disk file directly into Ableton Live.
   - **Rendered Mode (`Ctrl`/`Cmd` + Drag or Toolbar Toggle):** Offline renders the slot (or the entire 8-slot **Master Stack**) through Signalsmith Stretch at the project BPM and target key into `%LOCALAPPDATA%\CastingCouch\Bounces\` and initiates an OS file drag into Ableton Live.

5. **Host Parameters, Library Scans & Halloumi Shuffler**
   - **Key** (VST2 parameter 0) and **Mode** (parameter 1) are host parameters, so a host can set, map or automate the target key. Key has 13 choices, `Any, C, C#, ... B`: its normalised value is `choice / 12` (Any = 0, C = 1/12, D = 3/12, B = 1). Mode is `Minor` (0) or `Major` (1). Changing either re-transposes the loaded slots and the browser's key filter, as the toolbar's key boxes do.
   - **Library scans:** the standalone app scans the library folder for new and changed files on start-up. The plug-in doesn't (it runs inside the host's process, possibly during a set): press **Scan** for the same scan, or **Rescan** to read every file again.
   - **Halloumi Shuffler:** when the host is `Halloumi.Shuffler.exe`, the transport follows Shuffler's: it plays when Shuffler plays and stops when Shuffler pauses, and **PLAY** still starts it by hand while Shuffler is paused. In other hosts it runs on its own transport as before. Warped loops lock to the host's beat position, so a host that sends its bar-aligned position (`ppqPos`, beat 0 on bar 1) gets loops on its bars.

---

## Building (`VST2`, `VST3` & `Standalone`)

```powershell
# If Visual Studio's C++ workload & CMake are already installed:
.\build.ps1 -Configuration Release -InstallVst3

# To automatically install CMake + the Visual Studio C++ Desktop workload first:
.\build.ps1 -InstallBuildTools -Configuration Release -InstallVst3
```

The VST2 build is `build\CastingCouch_artefacts\Release\VST\CastingCouch.dll` (64-bit). Copy it to your host's VST2
plug-in folder; `deploy.ps1` doesn't install it. It is built with the clean-room compatibility headers in
`third_party/vst2compat`, not Steinberg's VST 2.4 SDK (see `third_party/README.md`), so it is for personal use only:
distributing a VST2 plug-in needs a licence from Steinberg.
