# MechWarrior 2 Audio Subsystem Observations

## 1. Executive Summary

MechWarrior 2 ATI 3D Rage Edition implements its audio subsystem via two primary channels:
1. **Interactive Sound Effects (`SNDS` / `.SFL`)**: 411 digital audio assets stored within `MW2.PRJ`.
2. **Dynamic CD-DA Red Book Audio (`MUS` / `.MUS`)**: 26 CD-DA soundtrack cues referencing data/audio tracks on the game CD (and extracted WAV tracks under `audio/`).

Digital sound playback in the original game was implemented through the 32-bit Miles Sound System (`WAIL32.DLL`), mapped via the initialization sequence `SimMain -> FUN_10030bf0 (FirstAudio)`.

---

## 2. Digital Sound Format (`SFLX`)

All 411 `SNDS` entries in `MW2.PRJ` use the `SFLX` container format:

### Header Specification (14 bytes)

| Offset | Type | Description |
| --- | --- | --- |
| `0x00` | `char[4]` | Container signature: `"SFLX"` (`0x53, 0x46, 0x4c, 0x58`) |
| `0x04` | `uint32` | Total container length minus 4 |
| `0x08` | `uint32` | Sample block descriptor count / chunk size |
| `0x0c` | `uint16` | Block alignment size (typically 128 / `0x0080`) |
| `0x0e+`| `uint8[]` | Raw 8-bit unsigned mono PCM audio samples |

### Audio Characteristics
- **Channels**: 1 (Mono)
- **Sample Rate**: 11,025 Hz (governed by global `DAT_10183a5c` initialized to `0x2b11` = 11,025 Hz)
- **Sample Format**: 8-bit unsigned PCM (`0x80` = 128 midpoint / silence)
- **Duration**: Ranging from short 0.1s mechanical clicks to multi-second "Bitching Betty" cockpit voice warnings and mission briefing dialog (e.g. `MECMGUN4` = 1.17s, `AQUA00BS` = 6.38s).

---

## 3. Master Audio Dictionaries (`TABL`)

Symbolic lookup for sound effects and music cues is resolved through two master tables in `MW2.PRJ`:
- `TABL:11` (`SNDTABLE.TBL`): 4,956 bytes
- `TABL:12` (`MUSTABLE.TBL`): 336 bytes

### Two's Complement Negation Cipher
Each entry in `SNDTABLE.TBL` and `MUSTABLE.TBL` is exactly 12 bytes:
- Bytes `0..9`: 10-byte name string encoded using two's complement byte negation:
  $$\text{ASCII\_char} = (-c) \bmod 256 = (256 - c) \bmod 256$$
- Bytes `10..11`: 16-bit little-endian asset resource ID.

### Coverage
- **`SNDTABLE.TBL`**: Decodes all 411 sound effects mapping names like `ALLPOINT`, `MECMGUN4`, `BET1`..`BET14` to their `SNDS` resource ID.
- **`MUSTABLE.TBL`**: Decodes all 26 music cues (`TRACK0`..`TRACK26`) mapping to `MUS` IDs 1..26.

---

## 4. CD-DA Music Descriptors (`MUS`)

All 26 `MUS` resources in `MW2.PRJ` are plain ASCII text descriptors formatted as:
```text
<track_number> <loop_flag>\r\n
```
For example:
- `TRACK0.MUS` (`MUS:1`): `0 0`
- `TRACK10.MUS` (`MUS:2`): `10 0`
- `TRACK2.MUS` (`MUS:12`): `2 0`

These track indices directly map to tracks 2 through 26 on the physical mixed-mode CD (and the 26 pre-extracted WAV tracks in `extracted/audio/`).

---

## 5. Software Mixer Architecture

The reconstruction implements `SoundManager`:
- Configurable multichannel mixing (default 16 virtual channels).
- 8-bit unsigned PCM accumulation into floating-point audio mixing buffers.
- Independent per-channel volume attenuation ($[0.0, 1.0]$), stereo panning ($[0.0, 1.0]$), looping, and playback cursors.
- Exporter utility `sound_to_wav()` generating standard RIFF WAVE files for debugging and asset extraction.
