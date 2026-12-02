# Install

Download the latest Windows zip from the [releases](https://github.com/nyetlabs/ME7Sum/releases/latest). The file is `me7sum-<version>-win.zip`. It contains `me7sum.exe`, `me7sum.dll`, `ME7Check.exe`, and `README.md`.

The Linux and macOS archives are the command-line tool only. They do not contain the TunerPro DLL. Building from source is [BUILD.md](BUILD.md).

## Command line

Unzip the archive. Run `me7sum` and `ME7Check` from that directory, or add the directory to `PATH`. Checking and correcting a bin is [README.md](README.md).

## TunerPro RT

`me7sum.dll` is a 32-bit checksum plug-in. TunerPro RT will not load a 64-bit DLL. Use the DLL from the Windows zip.

Copy `me7sum.dll` to `Documents\TunerPro Files\Plugins`. Create that folder if it is missing. Do not put the DLL in the TunerPro program directory. The DLL has to be there before TunerPro starts, so restart TunerPro after copying it. **Help → Plug-ins** lists **ME7Sum** when the DLL loaded.

TunerPro does not choose a family from the bin. The open XDF names the plug-in and one slot. In the XDF header editor, open the **Checksums** tab, add a checksum, and select **ME7Sum** and the slot for that family. Leave the data range and the store address at zero. The plug-in ignores them and corrects the whole family in one pass.

| Slot | Family |
| --- | --- |
| `ME7VAG` | ME7.1 / ME7.5 |
| `ME72` | ME7.2 |
| `ME74` | ME7.4 |
| `ME78` | ME7.8 |
| `M38M59` | M3.8 / M5.9 |

Module id `{a3c91e07-5b46-4d18-9f2a-6e8d4c0b71f5}`.

On save, TunerPro runs that slot. A short file, the wrong slot, or a checksum that cannot be corrected fails the save. The plug-in text is `odd size`, `checksum slot does not match this image`, or the checksum lines for that bin.
