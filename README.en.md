# speed roll

[简体中文](README.md) | **English**

> [!IMPORTANT]
> **The Windows portable build is unsigned.** On first launch, SmartScreen may say “Windows protected your PC” or show an unknown publisher. A reputation warning is neither a malware detection nor proof the file is safe. Download only from the [project's GitHub Releases](https://github.com/dogjayaa/speed-roll/releases). **If the hash differs or Defender detects a threat, do not run the file or turn off protection.**

speed roll is a small native C++17 / Win32 tray app for Windows x64. Slow scrolling keeps its original feel; fast scrolling adds distance without replacing the original vertical wheel input. There are no third-party runtime DLLs.

![Tuning, presets and the response curve](preview-tuning-en.png)

## Get started

1. Download the EXE or extract the portable ZIP to a writable directory. To upgrade, exit the old version from the tray and replace only the EXE. Keep your `config.ini`.
2. Start the app. It opens in the notification area, not as a main window. Double-click its tray icon for settings; right-click for modes, exclusions and Exit.
3. Starting with **1.0.6**, the first launch uses Simplified Chinese on a Chinese Windows UI and English otherwise. Click **English** or **简体中文** at the top of either settings page to switch immediately. It remembers the choice without saving or discarding your other edits.

## Verify a download

In the folder containing the downloaded EXE, run this command with its actual filename:

```powershell
Get-FileHash -Algorithm SHA256 -LiteralPath '.\speed-roll-1.0.6-win64.exe'
```

Compare `Hash` with the **EXE SHA-256 for the same release**. For the ZIP, extract `speed roll.exe` first and hash that file, not the archive. Only consider **More info → Run anyway** when the source is trusted, the hash matches, and the only warning is about an unrecognized app. On a managed device, ask your administrator. Even OV or EV signing does not guarantee an immediate SmartScreen reputation; see [Microsoft's explanation](https://learn.microsoft.com/windows/apps/package-and-deploy/smartscreen-reputation).

## Modes and controls

**Normal** passes unmodified vertical wheel input through. **Accelerated** starts enabled: after the first notch, the default curve activates after three more fast notches in the same direction. Speed and distance are measured per 120 wheel units, not per input message. Reversing or slowing down resets the streak. With zoom protection on, Ctrl/Alt bypass acceleration.

| Gesture | Action |
| --- | --- |
| Press Forward and Back together | Switch between normal and accelerated modes |
| Hold Forward and scroll up / down | Jump to the top / bottom using Ctrl+Home / Ctrl+End |
| Hold Back and scroll | Scroll horizontally |
| Click either side button alone | Keep the usual forward / back action |

**Tuning:** Gentle, Balanced and Swift change the four vertical parameters. Edit values directly or use the steppers; the graph previews the draft. **General:** manage zoom protection, startup and excluded applications. Switching pages keeps the draft. **Save and apply** commits it; **Cancel** discards it. Changing the language or mode is immediate.

![General settings and excluded applications](preview-general-en.png)

## Configuration

The portable version stores `config.ini` beside the EXE. The MSIX version uses `%LOCALAPPDATA%\Packages\<package-family-name>\LocalState\config.ini`. Configuration is per distribution; it is not automatically migrated.

| Key | Default | Range / meaning |
| --- | --- | --- |
| `FastThreshold` | 100 ms | 1–5000 ms per notch |
| `MinFastTicks` | 3 | 1–24 consecutive fast notches |
| `MaxMultiplier` | 8 | 1–100× |
| `CurvePower` | 1.8 | 0.1–10; higher values concentrate gain at faster speeds |
| `HorizontalMultiplier` | 1 | 0.1–20×; fractional distances accumulate |
| `PreventZoomOverrun` | 1 | Keep native scrolling with Ctrl/Alt |
| `GlobalDisabled` | 0 | Disable scroll enhancement for all apps |
| `DisabledProcesses` | empty | Semicolon-separated, case-insensitive executable names; one per line in the UI |
| `Language` | Windows UI language | `en` or `zh-CN`; remove the key and restart to follow Windows again |

Resetting defaults leaves language and startup unchanged. The portable build manages startup through the current user's `Run` registry key. MSIX uses a declared startup task: open **General → Manage Windows startup apps** to manage it in Windows.

## Build and test

From the repository root, use PowerShell and a 64-bit MinGW-w64 toolchain with `g++`, `windres` and `strip`:

```powershell
.\build.ps1
.\tests\run.ps1
```

The build embeds the icon and version resource, creates `speed roll.exe`, and copies it to the sibling `speed-roll-runtime` directory. You can override `-Compiler`, `-Strip`, `-RuntimeDir` or `-OutputName`. Regression tests exercise wheel distance, timing, cancellation, native controls and language switching at 100% and 150% scale without installing a global hook.

## Build an MSIX

Install the Windows SDK with `MakeAppx.exe`, then run:

```powershell
.\packaging\build-msix.ps1
```

Pass `-MakeAppx 'full path to makeappx.exe'` for a nonstandard SDK location. The script builds the x64 executable, creates app icons, validates and packs the manifest, then unpacks and hashes each input file. The default `build\msix\*local-preview.msix` is **unsigned and uses a local test identity**. It is not a Store listing or an installer ready for general distribution.

For a Store submission, reserve the app in Partner Center and supply its exact product identity:

```powershell
.\packaging\build-msix.ps1 -IdentityName '<Package/Identity/Name>' -Publisher '<Package/Identity/Publisher>' -PublisherDisplayName '<Package/Properties/PublisherDisplayName>'
```

Upload the resulting `*store.msix` for review. Explain the `runFullTrust` capability: this is a Win32 tray app using a mouse hook and simulated input in the user's session. Tell reviewers to double-click the tray icon. Test persistence, startup and scrolling in an installed package before submitting. This script does not sign the package, install a certificate or submit anything to the Store.

## Implementation notes

The mouse hook queues extra notches for a worker; each batch is tied to its foreground window and current settings. The worker spaces notches with a 5 ms target interval and caps pending output at 64. Focus changes, direction changes or zoom protection invalidate old work. Simulated input is tagged to prevent feedback loops. For optional diagnostics, place `diagnostics.on` next to `config.ini`; the app writes timing summaries to `diagnostics.log` there. The project targets Windows x64 and the published builds use MinGW-w64.
