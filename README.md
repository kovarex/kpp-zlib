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

kpp 0.2.2125's converter (commit 7b7d2e99, its C rules: `kpp --convert --c-sources`) converted upstream's 15 `.c` and
11 `.h` files three times, as zlib is built for Windows, Linux and FreeBSD (x86-64), and made the three one text,
the code of one platform under `if constexpr (config::platform == ...)` and `when (...)`; then two passes, as kpp's
programs/factorio/convert.cmd runs them on the game's libraries: each literal `0` that is a pointer written
`nullptr` (15, in infback.kpp's `NEXT()`), and every name the unused checks report kept with `[[maybe_unused]]`
(none). The configuration, `convert/`:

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
  and once converted to kpp with this port, run on the same files (upstream's and `tests/harness/inputs/`'s PNG
  files); the two outputs must be the same bytes: zlib's constants and sizes, checksums of every length to 1,100
  bytes, deflate at every level, strategy, window and memory level fed and drained in pieces with each flush, preset
  dictionaries, the gz file functions, damaged streams, and each input file deflated and inflated. On Linux (clang
  19, kpp 0.2.2125): the same 161 lines from C and kpp, with kpp's debug and release builds.

Not checked yet: the harness on Windows and FreeBSD, and planted bugs (how many changed lines of `src/` the harness
catches).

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
