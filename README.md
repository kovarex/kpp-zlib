# zlib for kpp

[zlib](https://zlib.net) 1.3.2, the deflate and gzip compression library by Jean-loup Gailly and Mark Adler,
converted to [kpp](https://github.com/kovarex/kpp) by kpp's converter: a port. This is an altered version of zlib,
not the original: its C sources were converted to kpp, as described below. zlib's licence is in [LICENSE](LICENSE),
the port's own files' in [LICENSE-kpp](LICENSE-kpp).

```kpp
// build.kpp
project.use("zlib", "1.3.2");

// a program
zlib::z_stream stream;
zlib::deflateInit(&stream, zlib::Z_BEST_COMPRESSION);
u32 crc = zlib::crc32(0, bytes.data(), bytes.size());
```

The library is scoped ([kpp's design.md](https://github.com/kovarex/kpp/blob/master/docs/design.md) 16): a program
writes its names `zlib::deflate`, `zlib::Z_OK`, `zlib::z_stream`. Its C functions keep their C names, which C code
built with the program calls through `include/zlib.h` (the library's C include directory, `cInclude("include")`), as C
code calls C zlib.

## What a release holds, and this repository

A release (`kpp publish`) holds build.kpp, `src/` (the converted kpp), `include/` (upstream's `zlib.h` and `zconf.h`,
unchanged), this README, LICENSE and LICENSE-kpp. The repository also keeps:

- `upstream/`: the files of upstream's release that the conversion reads, unchanged, and `upstream.json`: the
  release's URL, its archive's SHA-256 (`bb329a0a2cd0274d05519d61c667c062e06990d72e125ee2dfa8de64f0119d16`, as
  `upstream()` in build.kpp gives it) and each file's SHA-256.
- `convert/`: the recipe of the conversion (kpp's converter reads it: its `--overrides`).
- `tests/`: the library's tests (`kpp --test` here) and its differential harness (`tests/harness/run.sh`).

## How src/ was made

kpp's [tools/ports/convert.py](https://github.com/kovarex/kpp/blob/master/tools/ports/README.md) made it from
`upstream/` and `convert/`, with kpp 0.2.2125 (commit 7b7d2e99, the version build.kpp's `converter` names), run in
kpp's repository:

```
python tools/ports/convert.py PORT --target linux --target windows-gnu=LLVM_MINGW/bin/clang
```

Its converter (its C rules: `kpp --convert --c-sources`) converted upstream's 15 `.c` and 11 `.h` files three times,
as zlib is built for Windows, Linux and FreeBSD (x86-64), and made the three one text, the code of one platform under
`if constexpr (config::platform == ...)` and `when (...)`; then two passes, from builds for Linux and for Windows
(llvm-mingw's clang): each literal `0` that is a pointer written `nullptr` (15, in infback.kpp's `NEXT()`), and every
name the unused checks report kept with `[[maybe_unused]]` (none). `--check` with the same targets makes it again and
compares: this `src/` is what it gives. The configuration, `convert/`:

- `defines.txt`: `verbose=-1`, and crc32.c's braids `N=5` and `W=8` (its defaults for 64-bit words).
- `undefined.txt`: the names the `#if` lines test that no build of zlib defines here (other compilers and systems,
  `ZLIB_DEBUG`, `Z_SOLO`, `Z_PREFIX`, ...). The conversion fails on any other undefined name.
- `interface.txt`: `zlib.h` and `zconf.h` are the library's scope; `private-names.txt`: inflate.h's `OS`.
- `source-edits.txt`, the one hand edit, made before the converter reads the files: gzguts.h includes `unistd.h`
  on Linux and FreeBSD, for the gz functions' `lseek`, `read`, `write` and `close`. Upstream's configure and CMake
  define `HAVE_UNISTD_H` there instead, which makes `zconf.h` include it and also makes `z_off_t` `off_t`; the port
  keeps `z_off_t` `long long` on every platform, as the `zconf.h` of `include/` has it for C code.

The game Factorio used this conversion's input before the port existed: its copy of zlib is upstream 1.3.2 with
three format strings changed in `ZLIB_DEBUG` code, which no build here compiles.

## Tests

- `kpp --test` here: six tests of the interface as a program calls it: crc32's and adler32's check values, deflate's
  bytes for a short text against C zlib's, round trips through `compress2` and `uncompress` at every level, a gzip
  stream deflated and inflated in pieces, damaged streams, and the gz file functions. They pass on Linux, debug and
  release.
- `tests/harness/run.sh`, the differential harness: `tests/harness/zlib.c` built once with upstream's C (`upstream/`)
  and once converted to kpp for the same platform with this port, run on the same files (upstream's and
  `tests/harness/inputs/`'s PNG files); the two outputs must be the same bytes:
  - zlib's constants and sizes, and checksums of every length to 1,100 bytes;
  - deflate at every level, strategy, window and memory level, fed and drained in pieces with each flush, with
    `deflateParams` in the middle, preset dictionaries and `deflateBound`, each stream inflated back in pieces;
  - the gz file functions, damaged streams, and each input file deflated and inflated;
  - the size of inflate's code tables after each call (`inflateCodesUsed()`, summed over the streams inflated in
    pieces and the input files): a table larger than it needs decodes the same, and only its size shows it;
  - the edge cases (`edges()` to `edges5()`): what `deflateInit2` and `inflateInit2` refuse; `deflateParams` from and
    back to level 0, with the window slid while storing; deflate's flushes with nothing new; gzip headers whose name and
    comment are longer than the caller's room, and `deflateSetHeader` on streams without a gzip wrapper; inflate with
    `Z_BLOCK`; `inflateSync` before any header, after damage, and with no input left after each of a stream's first 400
    bytes; a raw stream damaged in its block header 300 ways; streams whose distances are all 3, of 15-bit codes, and
    with distances past a smaller window; literals whose codes deflate must shorten to 15 bits, several in one block;
    the data type deflate tells for each kind of byte; dynamic blocks made by hand (one distance code of 1 bit, a code
    length code of one symbol, a block of nothing but its end); a match back to a stream's first byte, decoded in a
    later call; files `gzread` takes as they are (1 to 24,577 bytes, some nearly gzip), truncated gzip files and
    `gzclose`'s results on them; gzip files of two members, a member followed by bytes that begin no member (trailing
    garbage, which `gzread` takes as the end), by a lone header and by a damaged member, and `gzopen`'s `G` (gzip only);
    a write failing at `gzclose`; a gzip file read through a descriptor that starts after other bytes; `gzread` on a
    non-blocking pipe; and `adler32` where its sums reach 65,521.

  On Linux (clang 19, kpp 0.2.2125): the same 592 lines from C and kpp, with kpp's debug and release builds.
- Planted bugs, how much of the conversion the harness checks: kpp's
  [tools/ports/plant.py](https://github.com/kovarex/kpp/blob/master/tools/ports/README.md#planted-bugs) changes one
  operator at a time on a line of `src/` that the harness runs (517 such lines here) and runs the harness. Seed 808's
  40 bugs (`python tools/ports/plant.py PORT 40 808`, in kpp's repository): 34 caught, 6 survived; seed 909's: 35
  caught, 5 survived; each built. Their outputs are in `tests/harness/planted/`. The 11 survivors change nothing zlib
  gives:
  - a comparison whose two sides, when equal, give the same result either way (3, such as
    `if (get > max) get = max;` made `>=`);
  - `compressBound`'s and `deflateBound`'s tests of whether their sum wrapped (`bound < sourceLen` made `<=`), whose
    two sides are never equal (3);
  - adler32's and crc32's paths for long inputs not taken at the one length where they begin: the same sums (2);
  - `s->level > 0` made `>=` in code that level 0 never runs (1);
  - the window slid one call earlier or later when the input fills it exactly (2), which no stream showed: zlib's C
    so changed, 120 streams each that go from level 6 to 0 and back.

  The harness's edge cases and the code tables' size were written for the survivors of earlier samples, on other
  seeds, and of these seeds' first runs.

Not checked yet: the harness on Windows and FreeBSD.

## Known gaps

- `zlib::z_off64_t` is missing on Linux and FreeBSD: there `zconf.h` defines it as `z_off_t`, a macro that kpp's
  converter writes out where zlib uses it rather than an alias of the scope (on Windows it is `long long`, an
  alias). Write `zlib::z_off_t`, which is the same type there.
- The converter gives a converted C file's `main` C linkage, which kpp refuses for a program's entry: the harness
  takes it out of the converted driver.

## Licence

`src/` (zlib converted), `include/` and `upstream/` are zlib's, under zlib's licence: [LICENSE](LICENSE), upstream's
file. The port's own files, build.kpp, this README, `convert/` and `tests/`, are under the Apache License 2.0 with
LLVM exceptions, as kpp is: [LICENSE-kpp](LICENSE-kpp); `tests/harness/inputs/` holds kpp's file icons. So the
release's licence is `Zlib AND Apache-2.0 WITH LLVM-exception` ([kpp's
library-registry.md](https://github.com/kovarex/kpp/blob/master/docs/library-registry.md), "Licensing"), and neither
asks a program built with it to carry a notice.
