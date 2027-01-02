# Synopsis
ME7Sum is a tool written in C for checksum testing/correction of Bosch ME7.x firmware binary image dumps.

Supported ECU families:
- **Bosch ME7.1 / ME7.5** — 512 KB/1 MB layout (Volkswagen, Audi, Seat, Skoda)
- **Bosch ME7.2** — 512 KB layout (Porsche)
- **Bosch ME7.4** — 512 KB layout (Peugeot and Citroën)
- **Bosch ME7.8** — 1 MB layout (Porsche)
- **Bosch M3.8 / M5.9** — 128 KB and 256 KB, Intel MCS-96

It is published under the BSD open source license, the most unrestrictive freeware license possible. No warranty implied or given.

The latest binary releases are always available [here](https://github.com/nyetlabs/ME7Sum/releases/latest).

# Running
To check image.bin:
```
ME7Check image.bin
me7sum image.bin
```

To output corrected checksums:
```
me7sum image.bin out.bin
```

**If you do not supply "out.bin", ME7Sum will only check "image.bin" for errors - it will not make any corrections**

A check exits 1 when any error remains. With `out.bin`, me7sum exits 1 only when a correction could not be written.

Options:

- `-h`, `-?`, `--help` — show this help and exit
- `-V` — print the version and exit
- `-v` — increase verbosity (repeatable)
- `-q` — decrease verbosity
- `-r <report.txt>` — write a checksum report (not allowed with an output image)
- `--step N` — stop after processing step N (not allowed with an output image)
- `-e`, `--epk` — print ROM identification and exit (not allowed with an output image)

Note that if me7sum cannot completely detect checksum/CRC locations correctly, it will not output a file!

**Always use me7sum on a original version of your bin first to make sure it is compatible!**

**Make sure to check all corrected bins with ME7Check.exe before flashing them!**

# TunerPro

`me7sum.dll` is a 32-bit TunerPro RT checksum plug-in. Install steps are [INSTALL.md](INSTALL.md). Each calculator corrects that family in place. The XDF data range and store address are ignored.

Module id `{a3c91e07-5b46-4d18-9f2a-6e8d4c0b71f5}`.

- ME7.1 / ME7.5
- ME7.2
- ME7.4
- ME7.8
- M3.8 / M5.9

# ME7.2 Support

Detected from the ROMSYS header: 512 KB, no EPK, `flash_top` `0x00837FFF`. VAG 512 KB uses `0x0087FFFF` and stays on that path.

Part number is the Bosch hardware number. Software version is the last 8 characters of the calibration id, which is also printed in full. On the `0261204790` images that is `67303621`, `74003603`, and `91003718`, and the DME number is `99661860500`.

Word-pair sums, the calibration CRC32, the ident CRC32, and both multipoint word sums are checked. The CRC32 table at `0x1FC00` holds those two CRCs: calibration `0x10000-0x1FC03` stored at `0x1FC0E`, and ident `0x1FC66-0x1FCBF` stored at `0x1FC1A`. RSA, background word sums, and the main program word sum are not present.

# ME7.8 Support

Detected from the ROMSYS header: 1 MB, `flash_top` `0x00837FFF`. VAG 1 MB
uses `0x008FFFFF` and stays on that path. The Bosch identification string
is printed as an EPK, including the leading digits, for example
`38/1/ME7.8/4/156//E6700/Dst_00/040401/`.

Same software-version rule as ME7.2. The checked images are `0261206241` / `56016700` / `99661860601` and `0261208300` / `A8225B04` / `99761860303`.

Word-pair sums, the calibration CRC32, the ident CRC32, and multipoint word sum block 2 are checked. The CRC32 table is the same as ME7.2. Images with table count 3 also check the high-page CRC32 over `0xF0000-0xFFFFF` stored at `0x1FC26`. Block 1 and the VAG-only sums are not present.

# ME7.4 Support

ME7.4 is auto-detected from the ROMSYS header. Checked on one stock image, hardware `0261208376`, software `1037374859`, code `299BFK41`. There is no EPK. When the ECUID part slot is not a part number, me7sum prints the Bosch hardware number there.

Checksums verified and corrected:

- **startup word pair** — `word[0x8000] + word[0xFFFE]` stored at `0x8038`
- **param page word pair** — `word[0x10000] + word[0x1FFFE]` stored at `0x1FFEA`, range `0x810000-0x81FFFE`
- **boot CRC32** — `0x808000-0x80F9FF` stored at `0x80FFF0`
- **calibration CRC32** — `0x810000-0x81FFED` stored at `0x81FFFA`
- **program CRC32** — `0x800000-0x807FFF` then `0x820000-0x87FFFF` stored at `0x81FFF2`
- **multipoint word sum** — block 2, 34 descriptors at `0x18000`, 16 bytes each

The CRC is reflected CRC32 with the standard table. The multipoint walk stops after 34 descriptors (`index < 0x22` in `mp_checksum`). `flash_top` is `0x0080FFFF`. The program-page slot at `0x803C` is unused. RSA, the VAG main program checksum, and multipoint block 1 are not present. Other ME7.4 images that do not match this header stay on the VAG path.

# M3.8 / M5.9 Support

Detected from a 128 KB or 256 KB file whose ident block at `0xBF06` contains the software version field `/1/M3.8` or `/1/M5.9`. 128 KB is M3.8. 256 KB is M5.9. There is no ROMSYS header and no RSA.

One byte sum is checked, stored big-endian at `0xBF00`. It covers `0x200`-`0xBEFF`, skipping `0x400`-`0x4FF` and `0x1B00`-`0x1BFF`. The third hole starts at `0x1F00`. Its length is the `ADD` immediate after that compare: `0x120` skips through `0x201F`, and `0x100` stops at `0x2000`. The sum then covers 16 KB windows from `0xC000`. A 256 KB file uses 12 windows, through `0x3BFFF`. A 128 KB file uses 5, through `0x1FFFF`.

# Known Issues
**DO NOT USE ON TUNER MODIFIED BINARIES!**

Many tuners modify the CRC/Checksum algorithms to discourage modification of their tunes. ME7Sum most likely will not detect such modifications.

ME7Check may detect such modifications, but there is no way for it to be 100% sure.

Never use ME7Sum on a file that you your self did not write.

**Some files may require ME7Sum to be run on them iteratively, [see Issue 7](https://github.com/nyetlabs/ME7Sum/issues/7).**

If ME7Check fails on a ME7Sum fixed file after a single pass, please post or email me the file. You may be able to get all the checksums properly fixed by re-running ME7Sum on its own outputted file.

ME7Check should not fail on RSA corrected bins. If it does, please email the binary to me or post on Nefmoto.

DO NOT FLASH ANY BINS without a backup ECU or a way to restore a known good bin or you may be stranded!

# Building
See [BUILD.md](BUILD.md) for full build instructions and dependencies (Linux, Windows, Cygwin, macOS).

Quick start: under Unix or Cygwin, `make` should work (Debian: `libgmp-dev`; Cygwin: `libgmp-devel`). Under Windows MSVC/nmake, run `build clean` then `build`. Under macOS, `brew install pkg-config gmp` then `make`.

# Contributing
Feel free to contribute to the project! See [RELEASE.md](RELEASE.md) for the release process and GitHub workflow behavior.

- **nyet's ME7Sum**: [Nefmoto](http://nefariousmotorsports.com/forum/index.php?topic=3347.0title=) | [GitHub](https://github.com/nyetlabs/ME7Sum/)
- **360trev's ME7Sum**: [Nefmoto](http://nefariousmotorsports.com/forum/index.php?topic=2993.0title=) | [GitHub](https://github.com/360trev/ME7Sum/)
