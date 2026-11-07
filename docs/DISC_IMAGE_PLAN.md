# Plan: playing from the disc image

Status: planned (2026-11-06), not started. The research behind it is
summarised here. File and line references are as of commit 9f6d0f7 and of
melee-pc as it stood then.

## Goal

The player points GalaxyQuest at their own Super Mario Galaxy disc image
(ISO, RVZ, WBFS, CISO, GCZ, NKit) on the headset or the desktop, and plays.
No extractor, no Python, no Dolphin, no converted folder made on a PC. The
desktop installer (docs/DESKTOP_INSTALLER.md) stays as a fallback until this
replaces it.

## Where things stand

- **Cooking:** `tools/cook/cook.py` walks the extracted disc's `files/`
  (`plan`, :237).
  - `.arc`/`.szs` files are Yaz0-decompressed and their RARC is converted
    (`cook_archive`, :164).
  - `.bcsv`, `.tbl` and `.ast` are converted on their own; `.thp` headers are
    patched; everything else (`.aw` wave banks) is copied.
- **What conversion is:** almost all of it is a structural big- to
  little-endian swap, field by field, following the decomp's loader structs
  (`cook_blob`, :48):
  - RARC, with nested Yaz0 decompressed and the archive laid out again, so
    sizes change (`_relayout`, :66);
  - J3D, by block. Display lists, textures and palettes stay big-endian,
    since the GX recorder decodes them that way (`gx_recorder.cpp:4-7`);
  - KCL, whose octree is walked while still big-endian (`kcl.py:42-70`);
  - BCSV, layouts (RLYT/RLAN/RFNT/TPL/BTI), BMG, CANM, JPC, JAudio (BAA,
    BST/BSTN/BSC/WSYS/IBNK, CIT, BMT/BME, BRS, BCT, CSW), AST headers and
    BLCK chain, THP headers.
- **Two pieces that aren't byte order:**
  - `collision.py` rebuilds the KCL and `.pa` of MoonPlanet,
    FullMoonPlanet and HeavensDoorBlackHolePlanet from their models' own
    triangles (a VR fix);
  - `dol_data.py` pulls the error archive and the StoryEvent and GalaxyID
    tables out of `sys/main.dol`; `platform/src/dvd/dol_data.cpp` loads them.
- **The runtime reads a converted folder:**
  - `platform/src/dvd/dvd.cpp` maps each `fst.bin` entry to
    `<root>/files/<path>` (:251), takes the size from `stat` (:258) and
    reads with `pread` (:369). `DVDFastOpen` reports the converted size
    (:453).
  - `port_dvd_identify` checks that `Message.arc` exists (:128-140), and
    the setup screen calls a folder converted when `Coin.arc` starts with
    "CRAR" (`vr_setup.cpp:298-304`).
- **Sizes (the USA disc):**

  | Files | Count | On the disc | Converted |
  |---|---|---|---|
  | Archives (`.arc`) | 2,232 | 205 MB | 311 MB |
  | Movies (`.thp`) | 9 | 2,284 MB | 2,284 MB |
  | Music streams (`.ast`) | 74 | 715 MB | 715 MB |
  | Wave banks (`.aw`) | 50 | 23 MB | 23 MB |
  | Total | | 3.23 GB | 3.33 GB |

  The largest converted archive is `StarManFort.arc`, at 2.95 MB.

## How melee-pc does it

- **The image:** melee-pc reads disc images through **nod**, a Rust library
  with a C API, licensed MIT or Apache-2.0 and so compatible with
  GalaxyQuest's Unlicense. It covers ISO, RVZ/WIA, WBFS, CISO, GCZ, NKit2
  and TGC.
  - Integration is in aurora's `extern/aurora/lib/dolphin/dvd/dvd.cpp`:
    - raw images are memory-mapped with `MADV_WILLNEED`, others streamed
      (:740-826);
    - 2-4 preloader threads decompress blocks (:831-837);
    - the DATA partition is opened (:848), and there's a nod handle per file
      in `DVDFastOpen` (:1290).
  - The version is pinned in `cmake/AuroraDependencyVersions.cmake:25`
    (v2.0.0-alpha.12).
  - On Android nod is built from source with Corrosion
    (`docs/building.md:171-172`, `cmake/AuroraNodProvider.cmake:43-82`).
- **What doesn't carry over:** melee-pc reads big-endian data in place, with
  GCC's C-only `scalar_storage_order("big-endian")` attribute
  (`src/pc/disc.h:10`). Petari is C++ and maps its data as native structs,
  so GalaxyQuest has to keep converting. The conversion moves into the app.
- **Caching:** an in-memory LRU of whole archives (`src/pc/file_cache.cpp`).
- **Encryption:** Melee is a GameCube disc, unencrypted, so melee-pc never
  needed the Wii key.

## Decisions

- **Formats: all of nod's, with the Wii common key.** Galaxy's data
  partition is AES-128-CBC encrypted, and its title key is itself encrypted
  with the common key.
  - nod carries the retail, Korean and vWii common keys
    (`nod/src/disc/wii.rs:50`) and decrypts the title key when it opens a
    partition (`disc/reader.rs:455`), so we add no key material of our own.
  - We distribute as Dolphin does: from GitHub, not a store. Nintendo's 2023
    move against Dolphin was a DMCA §1201 opinion that stopped its Steam
    release; Dolphin itself kept the key and stayed up. The user's view is
    that we stand where Dolphin stands. Revisit if GalaxyQuest is ever
    submitted to Meta's store.
  - (The alternative was RVZ/WIA only, whose partitions are stored
    decrypted: no key, but a patch to nod's partition open, and ISO users
    would convert with Dolphin first.)
- **Conversion: once, in the app, on first launch.** Archives and the dol
  data are converted into app storage, with a progress panel. Converting
  per file on open was the other option. It changes the runtime more:
  `DVDFastOpen` must report the converted size, so whole files would be
  converted on the game thread. So it's kept only as a possible later step.
- **Movies and music: read from the image, unconverted.** Their few header
  fields are read big-endian under `TARGET_PC` (`THPSimplePlayerWrapper.cpp`,
  `THPAudio.c`, `JASAramStream.cpp:237-247`), or patched as they're read:
  AST block positions are easy to compute, and THP needs a small frame index
  built once. That's 3 GB never copied.
- **Converter: C++, sharing one source between app and tools.** cook.py
  stays as the reference and the validator. The C++ converter's output is
  compared with Python's file by file (`validate.py`) until they match on
  every file, then the tools switch over.

## Work

1. **The converter in C++** (1.5-2 weeks).
   - Port each of `tools/cook/`'s formats into `platform/src/cook/`. Start
     with Yaz0 and RARC with relayout, then J3D, KCL, BCSV, layouts, BMG,
     JPC and JAudio, then THP and AST. Port `collision.py`'s rebuilds and
     `dol_data.py` too.
   - Add a host tool, `tools/cook_native` (built with `build-linux`), that
     cooks an extracted folder the same way. Diff its output against
     `cook.py` with `validate.py` across the whole disc; it is ready when
     every file matches.
2. **nod** (3-5 days, mostly Android).
   - Bring in melee-pc's `AuroraNodProvider.cmake` approach: Corrosion,
     nod's pinned version, vendored zstd, lzma, bzip2 and zlib. Expect
     1-3 MB more in the `.so`.
   - Desktop and Android builds both. The `melee-xr` distrobox needs a Rust
     toolchain with the `aarch64-linux-android` target.
3. **A disc image source for `dvd.cpp`** (3-4 days).
   - Open the image with nod (a memory map where possible) and read the DATA
     partition's FST.
   - Converted archives and the dol data come from the cache folder; THP,
     AST and AW come from the image directly.
   - Identification: read the game ID from the image header (RMGE01,
     RMGP01, RMGJ01, RMGK01) instead of probing for `Message.arc`.
4. **First launch** (2-3 days).
   - Convert every `.arc`, `.tbl` and `.bcsv`, plus the dol data, into app
     storage: `files/cooked/<game id>/` on the headset, beside the settings
     on the desktop.
   - Use a worker pool of one thread per core, drawn as a progress panel in
     the setup screen. A version stamp recooks on a converter or disc
     change.
   - Estimate (not measured): 10-30 s on the Quest 3 for about 205 MB in
     and 315 MB out.
5. **Movies and music from the image** (2-3 days). Big-endian header
   reads, or patched reads, for THP and AST, as decided above.
6. **The setup screen** (1-2 days).
   - Extend its scan of shared storage (`vr_setup.cpp:115-141`; the app
     already holds MANAGE_EXTERNAL_STORAGE, `xr_app.cpp:2269-2284`) to
     `.iso`, `.rvz`, `.wia`, `.wbfs`, `.ciso`, `.gcz` and `.nkit.iso`.
   - Open them by POSIX path; mmap works on `/sdcard` paths.
   - A system file picker (a `content://` URI and a passed file descriptor,
     as melee-pc does) would need a Java activity; the app is a
     NativeActivity with `hasCode="false"`. Not needed while the scan works.
7. **Tools and docs** (1-2 days).
   - `petari_headless`, `tools/scenario.sh` and `tools/headset.sh` accept an
     image (`DATA=<image>`), keeping cooked folders as an option.
   - Update TECHNICAL.md, TESTING.md and CONTROLS.md, and
     DESKTOP_INSTALLER.md (now a fallback).

Total: roughly 3-5 weeks.

## Compromises

- **Legal:** the APK carries nod's copy of the Wii common key (decided
  above).
- **Build:** a Rust toolchain in both builds.
- **First launch:** an estimated 10-30 s of conversion and about 315 MB of
  app storage, beside the user's image (3.4 GB as RVZ, 4.4 GB as ISO).
  Today's 3.3 GB converted folder and the PC-side work (Python, DolphinTool,
  16 GB of scratch space) go away.
- **Runtime:**
  - a second DVD backend;
  - big-endian or patched reads for THP and AST;
  - new disc identification.
  - Measure loading from compressed images on the headset, expected not to
    matter:
    - the game reads whole archives at scene changes, plus AST at about
      0.1 MB/s and THP at about 1-2 MB/s;
    - zstd decompresses at about 1 GB/s per core, and AES uses ARMv8's
      crypto instructions;
    - LZMA-compressed RVZ is about 10x slower than zstd, which should still
      be fine.
- **Loose extracted folders:** these still work through the converter's
  folder mode, the same C++ code.
- **Verified vs estimated:**
  - Verified: the converter is a linear pass using only Python's standard
    library (plus ctypes for `native/yaz0.c`), so nothing in it resists a
    C++ port.
  - Estimated, not measured: the conversion time on the Quest and the
    effort figures.

## References

- melee-pc (`~/projects/melee-pc`): `extern/aurora/lib/dolphin/dvd/dvd.cpp`,
  `cmake/AuroraNodProvider.cmake`, `src/pc/disc_open.c`,
  `src/pc/file_cache.cpp`, `docs/building.md`, `docs/architecture.md`.
- nod: <https://github.com/encounter/nod> (MIT or Apache-2.0).
- GalaxyQuest:
  - the converter: `tools/cook/` (cook.py, rarc_swap.py, j3d.py, kcl.py,
    collision.py, dol_data.py, thp.py, validate.py);
  - the runtime: `platform/src/dvd/dvd.cpp`, `platform/src/dvd/dol_data.cpp`,
    `platform/src/xr/vr_setup.cpp`.
- Dolphin and the common key (2023):
  - <https://www.thesixthaxis.com/2023/07/20/heres-what-really-happened-to-dolphin-steam-release/>
