# Install

Download the latest Windows zip from the [releases](https://github.com/nyetlabs/ME7Sum/releases/latest). The file is `me7sum-<version>-win.zip`. It contains `me7sum.exe`, `me7sum.dll`, `ME7Check.exe`, and `README.md`.

The Linux and macOS archives are the command-line tool only. They do not contain the TunerPro DLL. Building from source is [BUILD.md](BUILD.md).

## Command line

Unzip the archive. Run `me7sum` and `ME7Check` from that directory, or add the directory to `PATH`. Checking and correcting a bin is [README.md](README.md).

## TunerPro RT

`me7sum.dll` is a 32-bit checksum plug-in. TunerPro RT will not load a 64-bit DLL. Use the DLL from the Windows zip.

TunerPro has no switch that runs this plug-in on a bin by itself. **Preferences** does not enable it. Copying the DLL only makes it available. A correction runs when the open XDF has a checksum whose plug-in is ME7Sum.

### Load

Copy `me7sum.dll` to `Documents\TunerPro Files\Plugins`. Create that folder if it is missing. Do not put the DLL in the TunerPro program directory. The DLL has to be there before TunerPro starts, so restart TunerPro after copying it.

**Help → Plug-ins** does not list it. That is expected, including when a save is already correcting bins. That menu is for datastream and hardware plug-ins only.

### Enable

With an XDF open, choose **XDF → View/Edit XDF Header Info** (Ctrl+F2), then **Checksums**, then **Add New**. **Plugin Module** lists **ME7Sum** when the DLL loaded. **Calculator** is the family. Data start, data end, store address, and store size stay 0. The plug-in ignores them and corrects that whole family. A throwaway XDF is enough. Save the XDF if the entry should persist. An unsaved header edit lasts for that session only.

| Slot | Calculator |
| --- | --- |
| `ME7VAG` | ME7.1 / ME7.5 |
| `ME72` | ME7.2 |
| `ME74` | ME7.4 |
| `ME78` | ME7.8 |
| `M38M59` | M3.8 / M5.9 |

Module id `{a3c91e07-5b46-4d18-9f2a-6e8d4c0b71f5}`.

On save, TunerPro runs that slot. A short file, the wrong slot, or a checksum that cannot be corrected fails the save. The plug-in text is `odd size`, `checksum slot does not match this image`, or the checksum lines for that bin.
