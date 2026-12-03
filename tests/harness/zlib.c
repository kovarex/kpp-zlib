/* zlib's differential harness (docs/path-to-factorio.md, "Converting the C libraries"): built once
   with the C library and once converted with it, it must print the same bytes. It runs:
   - zlib.h's and zconf.h's macros, the converted zlib's constants, aliases and functions (interface());
   - adler32, crc32 and their _combine over buffers of pseudo-random bytes, every length to 1,100;
   - deflate at every level 0 to 9, the five strategies, zlib, gzip and raw streams, small and
     large windows and memory levels, fed and drained in pieces, with Z_SYNC_FLUSH, Z_FULL_FLUSH and
     Z_BLOCK, deflateParams in the middle, a preset dictionary and deflateBound; each stream inflated
     back in pieces, checked, and printed as its length and CRC;
   - compress2, uncompress2 and compressBound;
   - the gz* file functions: a file written with gzprintf, gzputs, gzputc and gzwrite, and read
     back with gzgets, gzgetc, gzungetc, gzread and gzseek;
   - inflate of truncated and corrupted streams (the error codes and messages);
   - what zlib refuses or adjusts (edges()): deflateInit2's and inflateInit2's parameters, a stream without its
     zfree, deflateParams from level 0, the gz modes, gzread's small reads and a truncated gzip file, and a
     raw stream damaged in its block header 300 ways;
   - more of them (edges2()): deflate's flushes with nothing new and deflateUsed, deflateParams from 6 to 0 and
     back, deflateBound, a gzip header of the caller's read back, inflate with Z_BLOCK, inflateSync after
     damage, and gzputs, gzwrite and gzgets at their limits;
   - and more (edges3()): files whose first bytes are nearly a gzip header's, gzeof and gzclose's results at the end
     of whole and truncated files, a write failing at gzclose, a gzip header's name and comment longer than the
     caller's room, inflateSync before any header, distances all 3, codes of 15 bits, and a window smaller than the
     stream's distances;
   - and more (edges4()): deflateParams back from level 0 after the window slid while storing, level 0's flushes with
     nothing new, gzputs' and gzprintf's results, inflate with Z_FINISH and too little room, deflateSetHeader on streams
     without a gzip wrapper, files of 1 and 3 bytes taken as they are, a gzip file read through a descriptor that starts
     after other bytes (gzrewind goes back to where it started), and gzread on a non-blocking pipe;
   - and more (edges5()): gzip files of several members, a member followed by bytes that begin no member (trailing
     garbage), by a lone header and by a damaged member, gzopen's "G" (gzip only), and inflateSync with no input
     left after each of a stream's first 400 bytes, then with the rest, literals whose codes deflate shortens to 15
     bits, several in one block, the data type deflate tells, dynamic blocks made by hand (one distance code of 1 bit,
     a code length code of one symbol, the end of block alone), a match back to the stream's first byte from a later
     call, and adler32 at BASE's edge;
   - the size of inflate's code tables (inflateCodesUsed()) after each inflate call of the streams above that are
     inflated in pieces, and of the files' below, summed: the tables inflate_table() makes, which decode the same
     with a sub-table larger than it needs;
   - every file the list file names (one path per line): a .png's IDAT stream inflated (another
     encoder's deflate), any other file deflated at levels 1, 6 and 9 and inflated back.

     zlib LISTFILE > output.txt (run.sh builds and compares both) */
#include "zlib.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !defined(_WIN32)
#include <fcntl.h>
#include <unistd.h>
#endif

static unsigned long long state = 0x9E3779B97F4A7C15ull;
static unsigned int nextRandom(void)
{
  state ^= state << 13;
  state ^= state >> 7;
  state ^= state << 17;
  return (unsigned int)(state >> 16);
}

/* Text-like bytes (compressible), or noise. */
static void fill(unsigned char* buffer, size_t length, int noise)
{
  static const char* words[] = {"entity", "inserter", "belt", " ", " ", "\n", "iron-plate", "copper", "=", "{", "}", "0", "1", "2"};
  size_t at = 0;
  while (at < length)
  {
    if (noise)
      buffer[at++] = (unsigned char)nextRandom();
    else
    {
      const char* word = words[nextRandom() % (sizeof(words) / sizeof(words[0]))];
      for (size_t k = 0; word[k] && at < length; ++k)
        buffer[at++] = (unsigned char)word[k];
    }
  }
}

static void checksums(void)
{
  unsigned char buffer[1100];
  uLong adler = adler32(0L, Z_NULL, 0), crc = crc32(0L, Z_NULL, 0), all = 0;
  fill(buffer, sizeof(buffer), 1);
  for (unsigned length = 0; length <= sizeof(buffer); ++length)
  {
    uLong a = adler32(1, buffer, length), c = crc32(0, buffer, length);
    all = crc32(all, (const Bytef*)&a, sizeof(a));
    all = crc32(all, (const Bytef*)&c, sizeof(c));
    uLong split = length / 3;
    uLong a1 = adler32(1, buffer, (uInt)split), a2 = adler32(1, buffer + split, (uInt)(length - split));
    uLong c1 = crc32(0, buffer, (uInt)split), c2 = crc32(0, buffer + split, (uInt)(length - split));
    if (adler32_combine(a1, a2, (z_off_t)(length - split)) != a || crc32_combine(c1, c2, (z_off_t)(length - split)) != c)
      printf("combine differs at %u\n", length);
  }
  adler = adler32_z(adler, buffer, sizeof(buffer));
  crc = crc32_z(crc, buffer, sizeof(buffer));
  printf("checksums: %08lx %08lx %08lx\n", adler, crc, all);
}

/* source deflated with these settings, in pieces; returns the stream (malloc'd), its length in *out. */
static unsigned char* deflateWith(const unsigned char* source, size_t length, int level, int windowBits, int memLevel, int strategy,
                                  int flushes, const unsigned char* dictionary, uInt dictionaryLength, size_t* out, int* rc)
{
  z_stream s;
  memset(&s, 0, sizeof(s));
  *rc = deflateInit2(&s, level, Z_DEFLATED, windowBits, memLevel, strategy);
  if (*rc != Z_OK)
  {
    *out = 0;
    return NULL;
  }
  if (dictionary)
    deflateSetDictionary(&s, dictionary, dictionaryLength);
  size_t capacity = deflateBound(&s, (uLong)length) + 64 + length / 4, written = 0;
  unsigned char* stream = (unsigned char*)malloc(capacity);
  size_t fed = 0;
  int pieces = 0;
  for (;;)
  {
    size_t piece = 1 + nextRandom() % 9000;
    if (piece > length - fed)
      piece = length - fed;
    s.next_in = (Bytef*)(source + fed);
    s.avail_in = (uInt)piece;
    fed += piece;
    int flush = fed == length ? Z_FINISH : Z_NO_FLUSH;
    if (flush == Z_NO_FLUSH && flushes)
    {
      unsigned int k = nextRandom() % 8;
      flush = k == 0 ? Z_SYNC_FLUSH : k == 1 ? Z_FULL_FLUSH : k == 2 ? Z_BLOCK : k == 3 ? Z_PARTIAL_FLUSH : Z_NO_FLUSH;
    }
    if (++pieces == 3 && flushes)
    {
      /* deflateParams compresses what is pending with the old level first: into a set output. */
      int params;
      do
      {
        if (written + 4096 > capacity)
        {
          capacity = capacity * 2 + 4096;
          stream = (unsigned char*)realloc(stream, capacity);
        }
        s.next_out = stream + written;
        s.avail_out = 4096;
        params = deflateParams(&s, (level + 4) % 10, strategy);
        written += 4096 - s.avail_out;
      } while (params == Z_BUF_ERROR);
    }
    do
    {
      if (written + 4096 > capacity)
      {
        capacity = capacity * 2 + 4096;
        stream = (unsigned char*)realloc(stream, capacity);
      }
      uInt room = (uInt)(1 + nextRandom() % 4096);
      s.next_out = stream + written;
      s.avail_out = room;
      *rc = deflate(&s, flush);
      written += room - s.avail_out;
    } while (s.avail_out == 0 || (flush == Z_FINISH && *rc != Z_STREAM_END));
    if (flush == Z_FINISH)
      break;
  }
  int pending = 0, bits = 0;
  deflatePending(&s, (unsigned*)&pending, &bits);
  int end = deflateEnd(&s);
  if (end != Z_OK)
    *rc = end;
  *out = written;
  return stream;
}

/* inflateCodesUsed() after each of inflateWith()'s inflate calls, summed. */
static unsigned long codeTables = 0;

/* stream inflated in pieces; returns the bytes (malloc'd), their count in *out, the last code in *rc. */
static unsigned char* inflateWith(const unsigned char* stream, size_t length, int windowBits, const unsigned char* dictionary,
                                  uInt dictionaryLength, size_t expected, size_t* out, int* rc)
{
  z_stream s;
  memset(&s, 0, sizeof(s));
  *rc = inflateInit2(&s, windowBits);
  size_t capacity = expected + 16, written = 0, fed = 0;
  unsigned char* result = (unsigned char*)malloc(capacity);
  while (*rc == Z_OK || *rc == Z_BUF_ERROR || *rc == Z_NEED_DICT)
  {
    size_t piece = 1 + nextRandom() % 5000;
    if (piece > length - fed)
      piece = length - fed;
    s.next_in = (Bytef*)(stream + fed);
    s.avail_in = (uInt)piece;
    fed += piece;
    int progress = 0;
    do
    {
      if (written + 4096 > capacity)
      {
        capacity = capacity * 2 + 4096;
        result = (unsigned char*)realloc(result, capacity);
      }
      uInt room = (uInt)(1 + nextRandom() % 4096);
      s.next_out = result + written;
      s.avail_out = room;
      *rc = inflate(&s, Z_NO_FLUSH);
      codeTables += inflateCodesUsed(&s);
      written += room - s.avail_out;
      progress = room != s.avail_out;
      if (*rc == Z_NEED_DICT && dictionary)
      {
        *rc = inflateSetDictionary(&s, dictionary, dictionaryLength);
        progress = 1;
        if (*rc == Z_OK)
          s.avail_out = 0; /* (inflate again) */
      }
    } while (s.avail_out == 0 && *rc == Z_OK);
    if (*rc == Z_STREAM_END || (fed == length && !progress && *rc != Z_OK))
      break;
    if (fed == length && !progress)
      break;
  }
  if (*rc != Z_STREAM_END && s.msg)
    printf("  inflate: %d %s\n", *rc, s.msg);
  inflateEnd(&s);
  *out = written;
  return result;
}

static void roundTrip(const char* what, const unsigned char* source, size_t length, int level, int windowBits, int memLevel, int strategy,
                      int flushes, int dictionary)
{
  unsigned char dict[300];
  fill(dict, sizeof(dict), 0);
  size_t compressedLength, inflatedLength;
  int rc, back;
  unsigned char* stream = deflateWith(source, length, level, windowBits, memLevel, strategy, flushes, dictionary ? dict : NULL,
                                      sizeof(dict), &compressedLength, &rc);
  if (!stream)
  {
    printf("%s: deflateInit2 %d\n", what, rc);
    return;
  }
  unsigned char* inflated = inflateWith(stream, compressedLength, windowBits, dictionary ? dict : NULL, sizeof(dict), length,
                                        &inflatedLength, &back);
  printf("%s level %d window %d mem %d strategy %d: %lu -> %lu, crc %08lx, rc %d %d, back %s\n", what, level, windowBits, memLevel,
         strategy, (unsigned long)length, (unsigned long)compressedLength, crc32(0, stream, (uInt)compressedLength), rc, back,
         inflatedLength == length && memcmp(inflated, source, length) == 0 ? "same" : "DIFFERENT");
  free(stream);
  free(inflated);
}

static void streams(void)
{
  size_t length = 300000;
  unsigned char* text = (unsigned char*)malloc(length);
  unsigned char* noise = (unsigned char*)malloc(length);
  fill(text, length, 0);
  fill(noise, length, 1);
  for (int level = 0; level <= 9; ++level)
    for (int strategy = 0; strategy <= Z_FIXED; ++strategy)
      roundTrip("text", text, 1 + nextRandom() % length, level, 15, 8, strategy, level % 2, 0);
  static const int windows[] = {9, 12, 15, 31, -15, -9, 25};
  for (int w = 0; w < 7; ++w)
    for (int memLevel = 1; memLevel <= 9; memLevel += 4)
      roundTrip("window", text, 70000 + nextRandom() % 100000, 6, windows[w], memLevel, Z_DEFAULT_STRATEGY, 1, 0);
  roundTrip("noise", noise, length, 6, 15, 8, Z_DEFAULT_STRATEGY, 1, 0);
  roundTrip("noise", noise, length, 9, 31, 9, Z_FILTERED, 0, 0);
  roundTrip("dictionary", text, 5000, 9, 15, 8, Z_DEFAULT_STRATEGY, 0, 1);
  roundTrip("empty", text, 0, 6, 15, 8, Z_DEFAULT_STRATEGY, 0, 0);

  uLongf bound = compressBound(100000), packed = bound;
  Bytef* buffer = (Bytef*)malloc(bound);
  int rc = compress2(buffer, &packed, text, 100000, 7);
  Bytef* back = (Bytef*)malloc(100000);
  uLongf backLength = 100000, used = packed;
  int rc2 = uncompress2(back, &backLength, buffer, &used);
  printf("compress2: bound %lu, %lu bytes rc %d crc %08lx; uncompress2 rc %d %lu of %lu used, %s\n", bound, packed, rc, crc32(0, buffer, packed), rc2,
         backLength, used, memcmp(back, text, 100000) == 0 ? "same" : "DIFFERENT");

  /* Truncated and corrupted streams. */
  size_t cut;
  for (int k = 0; k < 6; ++k)
  {
    size_t streamLength, outLength;
    int drc, irc;
    unsigned char* stream = deflateWith(text, 20000, 6, k % 2 ? 31 : 15, 8, Z_DEFAULT_STRATEGY, 0, NULL, 0, &streamLength, &drc);
    cut = k < 3 ? streamLength - 1 - nextRandom() % 50 : streamLength;
    if (k >= 3)
    {
      /* (one nextRandom a statement: C leaves the order of an expression's operands open) */
      size_t at = nextRandom() % streamLength;
      stream[at] ^= (unsigned char)(1 + nextRandom() % 255);
    }
    unsigned char* out = inflateWith(stream, cut, k % 2 ? 31 : 15, NULL, 0, 20000, &outLength, &irc);
    printf("damaged %d: %lu of %lu bytes, inflate %d, %lu out, crc %08lx\n", k, (unsigned long)cut, (unsigned long)streamLength, irc,
           (unsigned long)outLength, crc32(0, out, (uInt)outLength));
    free(stream);
    free(out);
  }
  free(buffer);
  free(back);
  free(text);
  free(noise);
}

static void gzipFiles(const char* directory)
{
  char path[4096];
  snprintf(path, sizeof(path), "%s\\zlib-harness.gz", directory);
  gzFile out = gzopen(path, "wb9");
  gzsetparams(out, 6, Z_DEFAULT_STRATEGY);
  for (int k = 0; k < 200; ++k)
    gzprintf(out, "line %d: %s %u\n", k, k % 3 ? "belt" : "inserter", nextRandom());
  gzputs(out, "a line by gzputs\n");
  gzputc(out, 'x');
  unsigned char block[5000];
  fill(block, sizeof(block), 0);
  gzwrite(out, block, sizeof(block));
  long written = gztell(out);
  int closed = gzclose(out);
  gzFile in = gzopen(path, "rb");
  char line[256];
  unsigned long linesHash = 0;
  int lines = 0;
  for (int k = 0; k < 201 && gzgets(in, line, sizeof(line)); ++k)
  {
    linesHash = crc32(linesHash, (const Bytef*)line, (uInt)strlen(line));
    ++lines;
  }
  int errnum = 0;
  const char* message = gzerror(in, &errnum);
  printf("gz read: %d lines, error %d %s\n", lines, errnum, message);
  int c = gzgetc(in);
  gzungetc(c, in);
  int again = gzgetc(in);
  unsigned char back[5000];
  int read = gzread(in, back, sizeof(back));
  long at = gztell(in);
  long rewound = gzseek(in, 100, SEEK_SET);
  int afterSeek = gzgetc(in);
  int eof = gzeof(in);
  gzclose(in);
  remove(path);
  printf("gz: %ld written, close %d, %d lines %08lx, getc %d %d, read %d %s, at %ld, seek %ld getc %d, eof %d\n", written, closed, lines, linesHash,
         c, again, read, memcmp(back, block, sizeof(block)) == 0 ? "same" : "DIFFERENT", at, rewound, afterSeek, eof);
}

static unsigned long readBig(const unsigned char* p) { return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) | ((unsigned long)p[2] << 8) | p[3]; }

static void file(const char* path)
{
  FILE* f = fopen(path, "rb");
  if (!f)
  {
    printf("%s: cannot open\n", path);
    return;
  }
  fseek(f, 0, SEEK_END);
  long size = ftell(f);
  fseek(f, 0, SEEK_SET);
  unsigned char* bytes = (unsigned char*)malloc(size + 1);
  size_t got = fread(bytes, 1, size, f);
  fclose(f);
  size_t length = strlen(path);
  if (length > 4 && strcmp(path + length - 4, ".png") == 0 && got > 8)
  {
    /* The IDAT chunks' data, one zlib stream. */
    unsigned char* idat = (unsigned char*)malloc(got);
    size_t idatLength = 0, at = 8;
    unsigned long width = 0, height = 0;
    while (at + 12 <= got)
    {
      unsigned long chunk = readBig(bytes + at);
      if (chunk > got - at - 12)
        break;
      if (memcmp(bytes + at + 4, "IHDR", 4) == 0 && chunk >= 8)
      {
        width = readBig(bytes + at + 8);
        height = readBig(bytes + at + 12);
      }
      if (memcmp(bytes + at + 4, "IDAT", 4) == 0)
      {
        memcpy(idat + idatLength, bytes + at + 8, chunk);
        idatLength += chunk;
      }
      at += chunk + 12;
    }
    size_t outLength;
    int rc;
    unsigned char* out = inflateWith(idat, idatLength, 15, NULL, 0, width * height * 4 + height + 1024, &outLength, &rc);
    printf("%s: %lux%lu, %lu IDAT bytes, inflate %d, %lu bytes, adler %08lx\n", path, width, height, (unsigned long)idatLength, rc,
           (unsigned long)outLength, adler32(1, out, (uInt)outLength));
    free(out);
    free(idat);
  }
  else
  {
    unsigned long sizes[3], crcs[3];
    int same = 1;
    for (int k = 0; k < 3; ++k)
    {
      static const int levels[] = {1, 6, 9};
      size_t streamLength, outLength;
      int drc, irc;
      unsigned char* stream = deflateWith(bytes, got, levels[k], 15, 8, Z_DEFAULT_STRATEGY, 0, NULL, 0, &streamLength, &drc);
      unsigned char* out = inflateWith(stream, streamLength, 15, NULL, 0, got, &outLength, &irc);
      same = same && outLength == got && memcmp(out, bytes, got) == 0 && irc == Z_STREAM_END;
      sizes[k] = (unsigned long)streamLength;
      crcs[k] = crc32(0, stream, (uInt)streamLength);
      free(stream);
      free(out);
    }
    printf("%s: %lu bytes, crc %08lx -> %lu %08lx, %lu %08lx, %lu %08lx, back %s\n", path, (unsigned long)got, crc32(0, bytes, (uInt)got), sizes[0],
           crcs[0], sizes[1], crcs[1], sizes[2], crcs[2], same ? "same" : "DIFFERENT");
  }
  free(bytes);
}

/* zlib.h's and zconf.h's macros, which the converted zlib has as constants, aliases and functions of
   its scope (design.md 16): each constant's value, size and signedness, ZLIB_VERSION and its size,
   the aliases' sizes, and Z_NULL as a pointer. */
static void constant(const char* name, long long value, size_t size, int isSigned)
{
  printf("%s = %lld, %u bytes, %s\n", name, value, (unsigned)size, isSigned ? "signed" : "unsigned");
}

static void interface(void)
{
  constant("ZLIB_VERNUM", (long long)ZLIB_VERNUM, sizeof(ZLIB_VERNUM), ZLIB_VERNUM * 0 - 1 < 0);
  constant("ZLIB_VER_MAJOR", (long long)ZLIB_VER_MAJOR, sizeof(ZLIB_VER_MAJOR), ZLIB_VER_MAJOR * 0 - 1 < 0);
  constant("ZLIB_VER_MINOR", (long long)ZLIB_VER_MINOR, sizeof(ZLIB_VER_MINOR), ZLIB_VER_MINOR * 0 - 1 < 0);
  constant("ZLIB_VER_REVISION", (long long)ZLIB_VER_REVISION, sizeof(ZLIB_VER_REVISION), ZLIB_VER_REVISION * 0 - 1 < 0);
  constant("ZLIB_VER_SUBREVISION", (long long)ZLIB_VER_SUBREVISION, sizeof(ZLIB_VER_SUBREVISION), ZLIB_VER_SUBREVISION * 0 - 1 < 0);
  constant("Z_NO_FLUSH", (long long)Z_NO_FLUSH, sizeof(Z_NO_FLUSH), Z_NO_FLUSH * 0 - 1 < 0);
  constant("Z_PARTIAL_FLUSH", (long long)Z_PARTIAL_FLUSH, sizeof(Z_PARTIAL_FLUSH), Z_PARTIAL_FLUSH * 0 - 1 < 0);
  constant("Z_SYNC_FLUSH", (long long)Z_SYNC_FLUSH, sizeof(Z_SYNC_FLUSH), Z_SYNC_FLUSH * 0 - 1 < 0);
  constant("Z_FULL_FLUSH", (long long)Z_FULL_FLUSH, sizeof(Z_FULL_FLUSH), Z_FULL_FLUSH * 0 - 1 < 0);
  constant("Z_FINISH", (long long)Z_FINISH, sizeof(Z_FINISH), Z_FINISH * 0 - 1 < 0);
  constant("Z_BLOCK", (long long)Z_BLOCK, sizeof(Z_BLOCK), Z_BLOCK * 0 - 1 < 0);
  constant("Z_TREES", (long long)Z_TREES, sizeof(Z_TREES), Z_TREES * 0 - 1 < 0);
  constant("Z_OK", (long long)Z_OK, sizeof(Z_OK), Z_OK * 0 - 1 < 0);
  constant("Z_STREAM_END", (long long)Z_STREAM_END, sizeof(Z_STREAM_END), Z_STREAM_END * 0 - 1 < 0);
  constant("Z_NEED_DICT", (long long)Z_NEED_DICT, sizeof(Z_NEED_DICT), Z_NEED_DICT * 0 - 1 < 0);
  constant("Z_ERRNO", (long long)Z_ERRNO, sizeof(Z_ERRNO), Z_ERRNO * 0 - 1 < 0);
  constant("Z_STREAM_ERROR", (long long)Z_STREAM_ERROR, sizeof(Z_STREAM_ERROR), Z_STREAM_ERROR * 0 - 1 < 0);
  constant("Z_DATA_ERROR", (long long)Z_DATA_ERROR, sizeof(Z_DATA_ERROR), Z_DATA_ERROR * 0 - 1 < 0);
  constant("Z_MEM_ERROR", (long long)Z_MEM_ERROR, sizeof(Z_MEM_ERROR), Z_MEM_ERROR * 0 - 1 < 0);
  constant("Z_BUF_ERROR", (long long)Z_BUF_ERROR, sizeof(Z_BUF_ERROR), Z_BUF_ERROR * 0 - 1 < 0);
  constant("Z_VERSION_ERROR", (long long)Z_VERSION_ERROR, sizeof(Z_VERSION_ERROR), Z_VERSION_ERROR * 0 - 1 < 0);
  constant("Z_NO_COMPRESSION", (long long)Z_NO_COMPRESSION, sizeof(Z_NO_COMPRESSION), Z_NO_COMPRESSION * 0 - 1 < 0);
  constant("Z_BEST_SPEED", (long long)Z_BEST_SPEED, sizeof(Z_BEST_SPEED), Z_BEST_SPEED * 0 - 1 < 0);
  constant("Z_BEST_COMPRESSION", (long long)Z_BEST_COMPRESSION, sizeof(Z_BEST_COMPRESSION), Z_BEST_COMPRESSION * 0 - 1 < 0);
  constant("Z_DEFAULT_COMPRESSION", (long long)Z_DEFAULT_COMPRESSION, sizeof(Z_DEFAULT_COMPRESSION), Z_DEFAULT_COMPRESSION * 0 - 1 < 0);
  constant("Z_FILTERED", (long long)Z_FILTERED, sizeof(Z_FILTERED), Z_FILTERED * 0 - 1 < 0);
  constant("Z_HUFFMAN_ONLY", (long long)Z_HUFFMAN_ONLY, sizeof(Z_HUFFMAN_ONLY), Z_HUFFMAN_ONLY * 0 - 1 < 0);
  constant("Z_RLE", (long long)Z_RLE, sizeof(Z_RLE), Z_RLE * 0 - 1 < 0);
  constant("Z_FIXED", (long long)Z_FIXED, sizeof(Z_FIXED), Z_FIXED * 0 - 1 < 0);
  constant("Z_DEFAULT_STRATEGY", (long long)Z_DEFAULT_STRATEGY, sizeof(Z_DEFAULT_STRATEGY), Z_DEFAULT_STRATEGY * 0 - 1 < 0);
  constant("Z_BINARY", (long long)Z_BINARY, sizeof(Z_BINARY), Z_BINARY * 0 - 1 < 0);
  constant("Z_TEXT", (long long)Z_TEXT, sizeof(Z_TEXT), Z_TEXT * 0 - 1 < 0);
  constant("Z_ASCII", (long long)Z_ASCII, sizeof(Z_ASCII), Z_ASCII * 0 - 1 < 0);
  constant("Z_UNKNOWN", (long long)Z_UNKNOWN, sizeof(Z_UNKNOWN), Z_UNKNOWN * 0 - 1 < 0);
  constant("Z_DEFLATED", (long long)Z_DEFLATED, sizeof(Z_DEFLATED), Z_DEFLATED * 0 - 1 < 0);
  constant("MAX_MEM_LEVEL", (long long)MAX_MEM_LEVEL, sizeof(MAX_MEM_LEVEL), MAX_MEM_LEVEL * 0 - 1 < 0);
  constant("MAX_WBITS", (long long)MAX_WBITS, sizeof(MAX_WBITS), MAX_WBITS * 0 - 1 < 0);
  printf("ZLIB_VERSION %s, %u bytes\n", ZLIB_VERSION, (unsigned)sizeof(ZLIB_VERSION));
  printf("z_off_t %u bytes, z_off64_t %u bytes, uLong %u bytes, uInt %u bytes, Bytef %u bytes\n", (unsigned)sizeof(z_off_t), (unsigned)sizeof(z_off64_t),
         (unsigned)sizeof(uLong), (unsigned)sizeof(uInt), (unsigned)sizeof(Bytef));
  void* none = Z_NULL;
  printf("Z_NULL %s\n", none == 0 ? "null" : "not null");
}

/* What zlib refuses or adjusts: deflateInit2's and inflateInit2's parameters (each code, and what a stream made or read
   with them is), a stream whose allocator pair lost zfree, deflateParams from level 0 and with no room, the gz modes'
   levels and strategies, gzread's small and empty reads, a truncated gzip file read in pieces (its deferred error),
   and a raw deflate stream damaged in its first bytes in many ways (inflate's checks of a block header). */
static void inflateOnce(const unsigned char* stream, size_t length, int windowBits, const char* what)
{
  z_stream s;
  memset(&s, 0, sizeof(s));
  int init = inflateInit2(&s, windowBits);
  unsigned char out[6000];
  int rc = 0;
  if (init == Z_OK)
  {
    s.next_in = (Bytef*)stream;
    s.avail_in = (uInt)length;
    s.next_out = out;
    s.avail_out = sizeof(out);
    rc = inflate(&s, Z_FINISH);
  }
  unsigned long total = init == Z_OK ? s.total_out : 0;
  printf("%s: init %d, inflate %d, %lu out, crc %08lx, %s\n", what, init, rc, total, crc32(0, out, (uInt)total), s.msg ? s.msg : "no message");
  if (init == Z_OK)
    inflateEnd(&s);
}

static void edges(void)
{
  unsigned char text[20000];
  fill(text, sizeof(text), 0);
  static const int deflateCases[][5] = {
    {6, Z_DEFLATED, 8, 8, 0}, {6, Z_DEFLATED, -8, 8, 0}, {6, Z_DEFLATED, 24, 8, 0}, {6, Z_DEFLATED, 7, 8, 0},
    {6, Z_DEFLATED, 16, 8, 0}, {6, Z_DEFLATED, -16, 8, 0}, {6, Z_DEFLATED, 32, 8, 0}, {-2, Z_DEFLATED, 15, 8, 0},
    {10, Z_DEFLATED, 15, 8, 0}, {-1, Z_DEFLATED, 15, 8, 0}, {6, Z_DEFLATED, 15, 0, 0}, {6, Z_DEFLATED, 15, 10, 0},
    {6, Z_DEFLATED, 15, 9, -1}, {6, Z_DEFLATED, 15, 9, Z_FIXED + 1}, {6, 7, 15, 8, 0}, {0, Z_DEFLATED, 9, 1, Z_FIXED},
    {1, Z_DEFLATED, 9, 1, Z_RLE}, {2, Z_DEFLATED, 31, 2, Z_HUFFMAN_ONLY}};
  unsigned char zlibStream[2000];
  unsigned long zlibLength = 0;
  for (int k = 0; k < (int)(sizeof(deflateCases) / sizeof(deflateCases[0])); ++k)
  {
    z_stream s;
    memset(&s, 0, sizeof(s));
    int rc = deflateInit2(&s, deflateCases[k][0], deflateCases[k][1], deflateCases[k][2], deflateCases[k][3], deflateCases[k][4]);
    unsigned char out[2000];
    int drc = 0;
    unsigned long total = 0;
    if (rc == Z_OK)
    {
      s.next_in = text;
      s.avail_in = 1000;
      s.next_out = out;
      s.avail_out = sizeof(out);
      drc = deflate(&s, Z_FINISH);
      total = s.total_out;
      deflateEnd(&s);
    }
    if (k == 0)
    {
      memcpy(zlibStream, out, total);
      zlibLength = total;
    }
    printf("deflateInit2(%d, %d, %d, %d, %d): %d, deflate %d, %lu bytes, crc %08lx\n", deflateCases[k][0], deflateCases[k][1],
           deflateCases[k][2], deflateCases[k][3], deflateCases[k][4], rc, drc, total, crc32(0, out, (uInt)total));
  }
  /* (zlibStream: windowBits 8 asked, 9 written: its header says a 512-byte window) */
  static const int windows[] = {0, 7, 8, 9, 15, 16, -7, -8, -9, -15, -16, 23, 24, 31, 32, 39, 40, 47, 48, 63, 64, 79};
  for (int k = 0; k < (int)(sizeof(windows) / sizeof(windows[0])); ++k)
  {
    char what[64];
    snprintf(what, sizeof(what), "inflateInit2(%d)", windows[k]);
    inflateOnce(zlibStream, zlibLength, windows[k], what);
  }

  /* A stream whose zfree is gone is no stream: inflate and deflate refuse it (Z_STREAM_ERROR), with room to write. */
  {
    unsigned char room[64];
    z_stream s;
    memset(&s, 0, sizeof(s));
    int init = inflateInit(&s);
    free_func keep = s.zfree;
    s.zfree = Z_NULL;
    s.next_out = room;
    s.avail_out = sizeof(room);
    int half = inflate(&s, Z_NO_FLUSH);
    s.zfree = keep;
    int end = inflateEnd(&s);
    z_stream d;
    memset(&d, 0, sizeof(d));
    int dinit = deflateInit(&d, 6);
    keep = d.zfree;
    d.zfree = Z_NULL;
    d.next_out = room;
    d.avail_out = sizeof(room);
    int dhalf = deflate(&d, Z_NO_FLUSH);
    d.zfree = keep;
    int dend = deflateEnd(&d);
    printf("without zfree: inflate %d %d %d, deflate %d %d %d\n", init, half, end, dinit, dhalf, dend);
  }

  /* deflateParams from level 0 (its hash rebuilt for the new level), and with no room for what is pending. */
  for (int to = 1; to <= 9; to += 4)
  {
    z_stream s;
    memset(&s, 0, sizeof(s));
    deflateInit(&s, 0);
    unsigned char out[30000];
    s.next_in = text;
    s.avail_in = 12000;
    s.next_out = out;
    s.avail_out = sizeof(out);
    int first = deflate(&s, Z_NO_FLUSH);
    int params = deflateParams(&s, to, Z_DEFAULT_STRATEGY);
    s.next_in = text + 12000;
    s.avail_in = 8000;
    int last = deflate(&s, Z_FINISH);
    unsigned long total = s.total_out;
    deflateEnd(&s);
    unsigned char back[20000];
    uLongf backLength = sizeof(back);
    int un = uncompress(back, &backLength, out, total);
    printf("deflateParams 0 to %d: %d %d %d, %lu bytes crc %08lx, uncompress %d %s\n", to, first, params, last, total, crc32(0, out, (uInt)total),
           un, backLength == sizeof(back) && memcmp(back, text, sizeof(back)) == 0 ? "same" : "DIFFERENT");
  }
  {
    z_stream s;
    memset(&s, 0, sizeof(s));
    deflateInit(&s, 6);
    unsigned char out[8];
    s.next_in = text;
    s.avail_in = 5000;
    s.next_out = out;
    s.avail_out = sizeof(out);
    int first = deflate(&s, Z_NO_FLUSH);
    s.avail_out = 0;
    int params = deflateParams(&s, 1, Z_FILTERED);
    deflateEnd(&s);
    printf("deflateParams with no room: %d %d\n", first, params);
  }

  /* The gz modes: a level, a strategy (f h R F), transparent (T), as the written file's size and CRC. */
  static const char* modes[] = {"wb", "wb0", "wb1", "wb5", "wb9", "wbf", "wb2h", "wbR", "wbF", "wbT", "wb7f"};
  for (int k = 0; k < (int)(sizeof(modes) / sizeof(modes[0])); ++k)
  {
    gzFile out = gzopen("zlib-mode.gz", modes[k]);
    int wrote = gzwrite(out, text, sizeof(text));
    int closed = gzclose(out);
    FILE* f = fopen("zlib-mode.gz", "rb");
    unsigned char bytes[30000];
    size_t size = fread(bytes, 1, sizeof(bytes), f);
    fclose(f);
    /* (bytes 4 to 9 of a gzip header: its time, 0 here, its flags and the OS byte, which is the system's) */
    printf("gzopen \"%s\": wrote %d, close %d, %lu bytes, crc %08lx\n", modes[k], wrote, closed, (unsigned long)size,
           size > 10 && bytes[0] == 0x1f ? crc32(crc32(0, bytes, 9), bytes + 10, (uInt)(size - 10)) : crc32(0, bytes, (uInt)size));
  }

  /* gzread: nothing asked, then 1, 7, 300 and 5000 bytes; then the file truncated, read 1000 bytes at a time. */
  {
    gzFile out = gzopen("zlib-read.gz", "wb6");
    gzwrite(out, text, sizeof(text));
    gzclose(out);
    gzFile in = gzopen("zlib-read.gz", "rb");
    unsigned char got[6000];
    int none = gzread(in, got, 0);
    int one = gzread(in, got, 1);
    int seven = gzread(in, got + 1, 7);
    int more = gzread(in, got + 8, 300);
    int most = gzread(in, got + 308, 5000);
    int c = gzgetc(in);
    printf("gzread 0 1 7 300 5000: %d %d %d %d %d, %s, then getc %d at %ld\n", none, one, seven, more, most,
           memcmp(got, text, 5308) == 0 ? "same" : "DIFFERENT", c, gztell(in));
    gzclose(in);
    FILE* f = fopen("zlib-read.gz", "rb");
    unsigned char bytes[30000];
    size_t size = fread(bytes, 1, sizeof(bytes), f);
    fclose(f);
    f = fopen("zlib-read.gz", "wb");
    fwrite(bytes, 1, size / 2, f);
    fclose(f);
    in = gzopen("zlib-read.gz", "rb");
    char codes[400] = "";
    for (int k = 0; k < 30; ++k)
    {
      int n = gzread(in, got, 1000);
      int errnum = 0;
      gzerror(in, &errnum);
      char piece[24];
      snprintf(piece, sizeof(piece), " %d/%d", n, errnum);
      strcat(codes, piece);
      if (n <= 0)
        break;
    }
    int errnum = 0;
    const char* message = gzerror(in, &errnum);
    printf("truncated gzip read:%s; %s, eof %d\n", codes, message, gzeof(in));
    gzclose(in);
    remove("zlib-read.gz");
    remove("zlib-mode.gz");
  }

  /* A raw stream (a dynamic block) with 1 to 3 of its first 40 bytes changed, 300 ways. */
  {
    size_t streamLength;
    int drc;
    unsigned char* stream = deflateWith(text, 3000, 9, -15, 8, Z_DEFAULT_STRATEGY, 0, NULL, 0, &streamLength, &drc);
    unsigned char damaged[4000];
    for (int k = 0; k < 300; ++k)
    {
      memcpy(damaged, stream, streamLength);
      int changes = 1 + (int)(nextRandom() % 3);
      for (int c = 0; c < changes; ++c)
      {
        size_t at = nextRandom() % (streamLength < 40 ? streamLength : 40);
        damaged[at] ^= (unsigned char)(1 + nextRandom() % 255);
      }
      char what[32];
      snprintf(what, sizeof(what), "header damage %d", k);
      inflateOnce(damaged, streamLength, -15, what);
    }
    free(stream);
  }
}

/* More of what the planted bugs showed unchecked: deflate's flushes with nothing new and deflateUsed, deflateParams from
   level 6 to 0 and back, deflateBound for each kind of stream, a gzip header of the caller's read back, inflate with
   Z_BLOCK (where each block ends), inflateSync after damage, and gzputs, gzwrite and gzgets at their limits. */
static void edges2(void)
{
  unsigned char text[20000];
  fill(text, sizeof(text), 0);
  static unsigned char out[40000];

  {
    z_stream s;
    memset(&s, 0, sizeof(s));
    deflateInit(&s, 6);
    s.next_in = text;
    s.avail_in = 3000;
    s.next_out = out;
    s.avail_out = sizeof(out);
    int a = deflate(&s, Z_SYNC_FLUSH);
    int used = -1, used2 = -1;
    int u = deflateUsed(&s, &used);
    int b = deflate(&s, Z_SYNC_FLUSH);
    int c = deflate(&s, Z_FULL_FLUSH);
    s.next_in = text + 3000;
    s.avail_in = 777;
    int d = deflate(&s, Z_BLOCK);
    deflateUsed(&s, &used2);
    int e = deflate(&s, Z_FINISH);
    int f = deflate(&s, Z_FINISH);
    printf("deflate's flushes: %d %d %d %d %d %d, used %d %d (%d), %lu bytes crc %08lx\n", a, b, c, d, e, f, used, used2, u, s.total_out,
           crc32(0, out, (uInt)s.total_out));
    deflateEnd(&s);
  }

  {
    z_stream s;
    memset(&s, 0, sizeof(s));
    deflateInit(&s, 6);
    s.next_in = text;
    s.avail_in = 8000;
    s.next_out = out;
    s.avail_out = sizeof(out);
    int a = deflate(&s, Z_NO_FLUSH);
    int p1 = deflateParams(&s, 0, Z_DEFAULT_STRATEGY);
    s.next_in = text + 8000;
    s.avail_in = 6000;
    int b = deflate(&s, Z_NO_FLUSH);
    int p2 = deflateParams(&s, 6, Z_DEFAULT_STRATEGY);
    s.next_in = text + 14000;
    s.avail_in = 6000;
    int c = deflate(&s, Z_FINISH);
    unsigned long total = s.total_out;
    deflateEnd(&s);
    static unsigned char back[20000];
    uLongf backLength = sizeof(back);
    int un = uncompress(back, &backLength, out, total);
    printf("deflateParams 6 to 0 to 6: %d %d %d %d %d, %lu bytes crc %08lx, uncompress %d %s\n", a, p1, b, p2, c, total,
           crc32(0, out, (uInt)total), un, backLength == sizeof(back) && memcmp(back, text, sizeof(back)) == 0 ? "same" : "DIFFERENT");
  }

  char name[] = "zlib-harness.txt";
  char comment[] = "a comment of the harness";
  unsigned char extra[6] = {'K', 'P', 2, 0, 'o', 'k'};
  gz_header head;
  memset(&head, 0, sizeof(head));
  head.text = 1;
  head.time = 1234567;
  head.os = 3;
  head.extra = extra;
  head.extra_len = sizeof(extra);
  head.name = (Bytef*)name;
  head.comment = (Bytef*)comment;
  head.hcrc = 1;
  {
    static const uLong lengths[] = {0, 1, 1000, 100000, 50000000};
    printf("deflateBound(no stream):");
    for (int n = 0; n < 5; ++n)
      printf(" %lu", deflateBound(Z_NULL, lengths[n]));
    printf("\n");
    static const int sets[][4] = {{6, 15, 8, 0}, {6, -15, 8, 0}, {6, 31, 8, 0}, {9, 9, 9, Z_FILTERED}, {1, 15, 1, 0}, {6, 15, 2, Z_FIXED},
                                  {6, 31, 8, Z_RLE}};
    for (int k = 0; k < 7; ++k)
    {
      z_stream s;
      memset(&s, 0, sizeof(s));
      deflateInit2(&s, sets[k][0], Z_DEFLATED, sets[k][1], sets[k][2], sets[k][3]);
      if (k == 2)
        deflateSetHeader(&s, &head);
      if (k == 0)
        deflateSetDictionary(&s, text, 300);
      printf("deflateBound(%d, %d, %d, %d):", sets[k][0], sets[k][1], sets[k][2], sets[k][3]);
      for (int n = 0; n < 5; ++n)
        printf(" %lu", deflateBound(&s, lengths[n]));
      printf("\n");
      deflateEnd(&s);
    }
  }

  {
    z_stream s;
    memset(&s, 0, sizeof(s));
    deflateInit2(&s, 6, Z_DEFLATED, 31, 8, Z_DEFAULT_STRATEGY);
    int set = deflateSetHeader(&s, &head);
    s.next_in = text;
    s.avail_in = 5000;
    s.next_out = out;
    s.avail_out = sizeof(out);
    int rc = deflate(&s, Z_FINISH);
    unsigned long total = s.total_out;
    deflateEnd(&s);
    z_stream i;
    memset(&i, 0, sizeof(i));
    inflateInit2(&i, 31);
    gz_header got;
    memset(&got, 0, sizeof(got));
    unsigned char gotExtra[4];
    char gotName[64], gotComment[10];
    got.extra = gotExtra;
    got.extra_max = sizeof(gotExtra);
    got.name = (Bytef*)gotName;
    got.name_max = sizeof(gotName);
    got.comment = (Bytef*)gotComment;
    got.comm_max = sizeof(gotComment);
    int gh = inflateGetHeader(&i, &got);
    static unsigned char back[6000];
    i.next_out = back;
    i.avail_out = sizeof(back);
    int irc = Z_OK;
    size_t fed = 0;
    while (irc == Z_OK && fed < total)
    {
      i.next_in = out + fed;
      i.avail_in = total - fed < 7 ? (uInt)(total - fed) : 7;
      fed += i.avail_in;
      irc = inflate(&i, Z_NO_FLUSH);
    }
    printf("gzip header: set %d, deflate %d, %lu bytes crc %08lx; get %d, inflate %d, done %d, text %d time %lu os %d extra %u %02x%02x%02x%02x, "
           "name %s, comment %.10s, hcrc %d, %lu out %s\n", set, rc, total, crc32(0, out, (uInt)total), gh, irc, got.done, got.text,
           got.time, got.os, got.extra_len, gotExtra[0], gotExtra[1], gotExtra[2], gotExtra[3], gotName, gotComment, got.hcrc, i.total_out,
           i.total_out == 5000 && memcmp(back, text, 5000) == 0 ? "same" : "DIFFERENT");
    inflateEnd(&i);
  }

  {
    size_t streamLength;
    int drc;
    unsigned char* stream = deflateWith(text, 20000, 6, 15, 8, Z_DEFAULT_STRATEGY, 1, NULL, 0, &streamLength, &drc);
    z_stream s;
    memset(&s, 0, sizeof(s));
    inflateInit(&s);
    static unsigned char back[20000];
    s.next_in = stream;
    s.avail_in = (uInt)streamLength;
    s.next_out = back;
    s.avail_out = sizeof(back);
    printf("inflate Z_BLOCK:");
    for (int k = 0; k < 60; ++k)
    {
      int rc = inflate(&s, Z_BLOCK);
      printf(" %d/%lu/%d", rc, s.total_out, s.data_type);
      if (rc != Z_OK)
        break;
    }
    printf(", %s\n", s.total_out == 20000 && memcmp(back, text, 20000) == 0 ? "same" : "DIFFERENT");
    inflateEnd(&s);
    free(stream);
  }

  {
    z_stream s;
    memset(&s, 0, sizeof(s));
    deflateInit(&s, 6);
    s.next_out = out;
    s.avail_out = sizeof(out);
    s.next_in = text;
    s.avail_in = 5000;
    deflate(&s, Z_FULL_FLUSH);
    unsigned long first = s.total_out;
    s.next_in = text + 5000;
    s.avail_in = 5000;
    deflate(&s, Z_FULL_FLUSH);
    unsigned long second = s.total_out;
    s.next_in = text + 10000;
    s.avail_in = 10000;
    deflate(&s, Z_FINISH);
    unsigned long total = s.total_out;
    deflateEnd(&s);
    out[first / 2] ^= 0x5a;
    z_stream i;
    memset(&i, 0, sizeof(i));
    inflateInit(&i);
    static unsigned char back[30000];
    i.next_in = out;
    i.avail_in = (uInt)(first / 2 + 20);
    i.next_out = back;
    i.avail_out = sizeof(back);
    int damaged = inflate(&i, Z_NO_FLUSH);
    unsigned long before = i.total_out;
    int sync = Z_DATA_ERROR, calls = 0;
    size_t at = (size_t)(i.next_in - out);
    while (sync != Z_OK && at < total && calls < 1000)
    {
      i.next_in = out + at;
      i.avail_in = total - at < 3 ? (uInt)(total - at) : 3;
      sync = inflateSync(&i);
      at = (size_t)(i.next_in - out);
      ++calls;
    }
    unsigned long synced = i.total_in;
    i.avail_in = (uInt)(total - at);
    unsigned long restStart = i.total_out;
    int rest = inflate(&i, Z_FINISH);
    printf("inflateSync: blocks end at %lu %lu of %lu; damaged %d after %lu out, sync %d after %d calls at %lu in, rest %d, %lu out %s\n", first,
           second, total, damaged, before, sync, calls, synced, rest, i.total_out - restStart,
           i.total_out - restStart == 10000 && memcmp(back + restStart, text + 10000, 10000) == 0 ? "same" : "DIFFERENT");
    inflateEnd(&i);
  }

  {
    gzFile lines = gzopen("zlib-lines.gz", "wb");
    int empty = gzputs(lines, "");
    int none = gzwrite(lines, text, 0);
    char line[200];
    for (int k = 0; k < 40; ++k)
    {
      int n = 0;
      for (; n < k * 3; ++n)
        line[n] = (char)('a' + (text[k * 50 + n] % 26));
      line[n++] = '\n';
      gzwrite(lines, line, (unsigned)n);
    }
    gzclose(lines);
    gzFile big = gzopen("zlib-big.gz", "wb");
    int huge = gzwrite(big, text, 0x80000000u);
    int errnum = 0;
    const char* message = gzerror(big, &errnum);
    printf("gzputs \"\" %d, gzwrite of 0 %d, of 2^31 %d: %d %s\n", empty, none, huge, errnum, message);
    gzclose(big);
    remove("zlib-big.gz");
    static const int sizes[] = {1, 2, 5, 10, 64};
    printf("gzgets:");
    for (int k = 0; k < 5; ++k)
    {
      gzFile in = gzopen("zlib-lines.gz", "rb");
      char buffer[64];
      unsigned long hash = 0;
      int count = 0;
      while (count < 2000 && gzgets(in, buffer, sizes[k]))
      {
        hash = crc32(hash, (const Bytef*)buffer, (uInt)strlen(buffer));
        ++count;
      }
      printf(" %d: %d %08lx", sizes[k], count, hash);
      gzclose(in);
    }
    printf("\n");
    remove("zlib-lines.gz");
  }
}

/* A file's bytes written as they are. */
static void writeFile(const char* path, const unsigned char* bytes, size_t length)
{
  FILE* f = fopen(path, "wb");
  if (!f)
    return;
  fwrite(bytes, 1, length, f);
  fclose(f);
}

/* A file read with the gz functions (gzopen's MODE) in pieces of 1,000 bytes: the count, CRC, gzeof before and after
   the last read, gzerror's code and message, and gzclose's result. */
static void gzReadMode(const char* what, const char* path, const char* mode)
{
  gzFile in = gzopen(path, mode);
  if (!in)
  {
    printf("%s: gzopen failed\n", what);
    return;
  }
  static unsigned char buffer[1000];
  unsigned long crc = 0, total = 0;
  int got, eofBefore = 0;
  while ((got = gzread(in, buffer, sizeof(buffer))) > 0)
  {
    crc = crc32(crc, buffer, (uInt)got);
    total += (unsigned long)got;
    eofBefore = gzeof(in);
  }
  int eofAfter = gzeof(in);
  int errnum = 0;
  char message[200];
  snprintf(message, sizeof(message), "%s", gzerror(in, &errnum));
  int direct = gzdirect(in);
  printf("%s: %lu bytes %08lx, last %d, eof %d %d, direct %d, error %d \"%s\", close %d\n", what, total, crc, got, eofBefore, eofAfter,
         direct, errnum, message, gzclose(in));
}

static void gzReadAll(const char* what, const char* path) { gzReadMode(what, path, "rb"); }

/* The rest of what the harness's planted bugs found unchecked (tools/plant.py of the library pilot): files gzread
   takes as they are (their first bytes nearly a gzip header's), gzeof at the end, gzclose_r's result on a whole and a
   truncated file, files taken as they are whose ends meet gzread's reads, a small write before a large one,
   gzclose_w's write failing, a gzip header's name and comment longer than the caller's room, inflateSync before any
   header, a stream stopped in its check value, a stream whose distances are all 3, literals of Fibonacci frequencies
   (codes of 15 bits), and a raw stream inflated with a window smaller than its distances. */
static void edges3(void)
{
  unsigned char* text = (unsigned char*)malloc(40000);
  fill(text, 40000, 0);
  {
    static const unsigned char starts[][4] = {{31, 0, 8, 0}, {0, 139, 8, 0}, {31, 139, 8, 32}, {31, 139, 7, 0}, {31, 139, 8, 31}};
    for (int k = 0; k < 5; ++k)
    {
      unsigned char bytes[600];
      memcpy(bytes, starts[k], 4);
      memcpy(bytes + 4, text, sizeof(bytes) - 4);
      writeFile("zlib-almost.gz", bytes, sizeof(bytes));
      char what[64];
      snprintf(what, sizeof(what), "almost gzip %02x %02x %02x %02x", starts[k][0], starts[k][1], starts[k][2], starts[k][3]);
      gzReadAll(what, "zlib-almost.gz");
    }
    /* files taken as they are whose ends meet gzread's reads of the file exactly (8,192 bytes, then 16,384 at a
       time), and an empty one */
    static const int lengths[] = {0, 8192, 24576, 24577};
    unsigned char* bytes = (unsigned char*)malloc(24577);
    for (int k = 0; k < 24577; ++k)
      bytes[k] = (unsigned char)('a' + nextRandom() % 26);
    for (int k = 0; k < 4; ++k)
    {
      writeFile("zlib-almost.gz", bytes, (size_t)lengths[k]);
      char what[64];
      snprintf(what, sizeof(what), "as it is, %d bytes", lengths[k]);
      gzReadAll(what, "zlib-almost.gz");
    }
    free(bytes);
    remove("zlib-almost.gz");
  }
  {
    gzFile out = gzopen("zlib-whole.gz", "wb");
    int small = gzwrite(out, text, 10);
    int large = gzwrite(out, text + 10, 30000);
    int closed = gzclose(out);
    printf("small then large write: %d %d, close %d\n", small, large, closed);
    gzReadAll("whole", "zlib-whole.gz");
    FILE* f = fopen("zlib-whole.gz", "rb");
    static unsigned char gz[40000];
    size_t length = f ? fread(gz, 1, sizeof(gz), f) : 0;
    if (f)
      fclose(f);
    writeFile("zlib-cut.gz", gz, length - 6);
    gzReadAll("cut", "zlib-cut.gz");
    writeFile("zlib-cut.gz", gz, length / 2);
    gzReadAll("half", "zlib-cut.gz");
    gzFile half = gzopen("zlib-cut.gz", "rb");
    static unsigned char all[40000];
    int got = half ? gzread(half, all, sizeof(all)) : -1;
    int errnum = 0;
    if (half)
      gzerror(half, &errnum);
    printf("half in one read: %d, error %d, close %d\n", got, errnum, half ? gzclose(half) : -1);
    remove("zlib-cut.gz");
    FILE* readOnly = fopen("zlib-whole.gz", "rb");
    gzFile failing = readOnly ? gzdopen(fileno(readOnly), "wb") : NULL;
    int put = failing ? gzwrite(failing, text, 1000) : -1;
    int failed = failing ? gzclose(failing) : -1;
    printf("writing to a read-only descriptor: %d, close %d\n", put, failed);
    if (readOnly)
      fclose(readOnly);
    remove("zlib-whole.gz");
  }
  {
    z_stream s;
    memset(&s, 0, sizeof(s));
    deflateInit2(&s, 6, Z_DEFLATED, 31, 8, Z_DEFAULT_STRATEGY);
    gz_header header;
    memset(&header, 0, sizeof(header));
    header.name = (Bytef*)"a-name-of-twenty-two!";
    header.comment = (Bytef*)"comment!";
    deflateSetHeader(&s, &header);
    static unsigned char out[3000];
    s.next_in = text;
    s.avail_in = 1000;
    s.next_out = out;
    s.avail_out = sizeof(out);
    deflate(&s, Z_FINISH);
    unsigned long total = s.total_out;
    deflateEnd(&s);
    z_stream i;
    memset(&i, 0, sizeof(i));
    inflateInit2(&i, 31);
    gz_header got;
    memset(&got, 0, sizeof(got));
    unsigned char name[32], comment[32];
    memset(name, '.', sizeof(name));
    memset(comment, '.', sizeof(comment));
    got.name = name;
    got.name_max = 8;
    got.comment = comment;
    got.comm_max = 5;
    inflateGetHeader(&i, &got);
    static unsigned char back[3000];
    i.next_in = out;
    i.avail_in = (uInt)total;
    i.next_out = back;
    i.avail_out = sizeof(back);
    int rc = inflate(&i, Z_FINISH);
    printf("gzip header in little room: %d, done %d, name %.12s, comment %.12s\n", rc, got.done, (const char*)name, (const char*)comment);
    inflateEnd(&i);
  }
  {
    z_stream s;
    memset(&s, 0, sizeof(s));
    deflateInit(&s, 6);
    static unsigned char out[30000];
    unsigned long flushes[3];
    s.next_out = out;
    s.avail_out = sizeof(out);
    for (int k = 0; k < 3; ++k)
    {
      s.next_in = text + k * 5000;
      s.avail_in = 5000;
      deflate(&s, k < 2 ? Z_FULL_FLUSH : Z_FINISH);
      flushes[k] = s.total_out;
    }
    deflateEnd(&s);
    z_stream i;
    memset(&i, 0, sizeof(i));
    inflateInit(&i);
    i.next_in = out + 7;
    i.avail_in = (uInt)(flushes[2] - 7);
    int sync = inflateSync(&i);
    static unsigned char back[20000];
    i.next_out = back;
    i.avail_out = sizeof(back);
    int rc = inflate(&i, Z_FINISH);
    printf("inflateSync before a header: flushes end at %lu %lu %lu; sync %d, inflate %d, %lu out %s, %u in left, %s\n", flushes[0], flushes[1],
           flushes[2], sync, rc, i.total_out, i.total_out == 10000 && memcmp(back, text + 5000, 10000) == 0 ? "same" : "DIFFERENT", i.avail_in,
           i.msg ? i.msg : "no message");
    inflateEnd(&i);
    /* the whole stream but its last two bytes inflated with Z_FINISH: it stops in its check value, and inflate keeps no
       window of a stream it finished in one call */
    z_stream c;
    memset(&c, 0, sizeof(c));
    inflateInit(&c);
    c.next_in = out;
    c.avail_in = (uInt)(flushes[2] - 2);
    static unsigned char whole[20000];
    c.next_out = whole;
    c.avail_out = sizeof(whole);
    int stopped = inflate(&c, Z_FINISH);
    static unsigned char dictionary[32768];
    uInt dictionaryLength = 0;
    int got = inflateGetDictionary(&c, dictionary, &dictionaryLength);
    printf("stopped in the check value: %d, %lu out, dictionary %d %u\n", stopped, c.total_out, got, dictionaryLength);
    inflateEnd(&c);
  }
  {
    unsigned char* abc = (unsigned char*)malloc(30000);
    for (int k = 0; k < 30000; ++k)
      abc[k] = (unsigned char)("abc"[k % 3]);
    printf("distances of 3:");
    for (int level = 1; level <= 9; ++level)
    {
      uLong length = compressBound(30000);
      unsigned char* packed = (unsigned char*)malloc(length);
      int rc = compress2(packed, &length, abc, 30000, level);
      printf(" %d: %d %lu %08lx", level, rc, length, crc32(0, packed, (uInt)length));
      free(packed);
    }
    printf("\n");
    free(abc);
  }
  {
    /* literals only (Z_HUFFMAN_ONLY), byte k appearing fib(k + 1) times: Huffman codes longer than 15 bits, which
       deflate limits to 15 */
    unsigned long counts[23], length = 0;
    for (int k = 0; k < 23; ++k)
    {
      counts[k] = k < 2 ? 1 : counts[k - 1] + counts[k - 2];
      length += counts[k];
    }
    unsigned char* fib = (unsigned char*)malloc(length);
    unsigned long at = 0;
    for (int k = 0; k < 23; ++k)
      for (unsigned long n = 0; n < counts[k]; ++n)
        fib[at++] = (unsigned char)('A' + k);
    for (unsigned long k = length - 1; k > 0; --k)
    {
      unsigned long j = nextRandom() % (k + 1);
      unsigned char t = fib[k];
      fib[k] = fib[j];
      fib[j] = t;
    }
    z_stream s;
    memset(&s, 0, sizeof(s));
    deflateInit2(&s, 9, Z_DEFLATED, 15, 9, Z_HUFFMAN_ONLY);
    uLong bound = deflateBound(&s, length);
    unsigned char* packed = (unsigned char*)malloc(bound);
    s.next_in = fib;
    s.avail_in = (uInt)length;
    s.next_out = packed;
    s.avail_out = (uInt)bound;
    int rc = deflate(&s, Z_FINISH);
    unsigned long packedLength = s.total_out;
    deflateEnd(&s);
    unsigned char* back = (unsigned char*)malloc(length);
    uLong backLength = length;
    int un = uncompress(back, &backLength, packed, packedLength);
    printf("fibonacci literals: %lu bytes, deflate %d, %lu bytes %08lx, uncompress %d %lu %s\n", length, rc, packedLength,
           crc32(0, packed, (uInt)packedLength), un, backLength, backLength == length && memcmp(back, fib, length) == 0 ? "same" : "DIFFERENT");
    free(back);
    free(packed);
    free(fib);
  }
  {
    /* 800 bytes of noise, then distances of 600, more than a window of 512 bytes holds: the window has wrapped and
       been filled since, in pieces of 100 bytes, by the time the first is decoded */
    unsigned char* repeated = (unsigned char*)malloc(18000);
    for (int k = 0; k < 18000; ++k)
      repeated[k] = k < 800 ? (unsigned char)nextRandom() : repeated[k - 600];
    z_stream s;
    memset(&s, 0, sizeof(s));
    deflateInit2(&s, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY);
    static unsigned char packed[20000];
    s.next_in = repeated;
    s.avail_in = 18000;
    s.next_out = packed;
    s.avail_out = sizeof(packed);
    deflate(&s, Z_FINISH);
    unsigned long packedLength = s.total_out;
    deflateEnd(&s);
    for (int bits = 9; bits <= 10; ++bits)
    {
      z_stream i;
      memset(&i, 0, sizeof(i));
      inflateInit2(&i, -bits);
      static unsigned char back[18000];
      i.next_in = packed;
      i.avail_in = (uInt)packedLength;
      int rc = Z_OK, calls = 0;
      while (rc == Z_OK && i.total_out < sizeof(back) && calls < 1000)
      {
        i.next_out = back + i.total_out;
        i.avail_out = sizeof(back) - i.total_out < 100 ? (uInt)(sizeof(back) - i.total_out) : 100;
        rc = inflate(&i, Z_NO_FLUSH);
        ++calls;
      }
      printf("a window of %d bits for distances of 600 after 800 bytes: %d after %d calls, %lu out %08lx, %s\n", bits, rc, calls, i.total_out,
             crc32(0, back, (uInt)i.total_out), i.msg ? i.msg : "no message");
      inflateEnd(&i);
    }
    free(repeated);
  }
  free(text);
}

/* What later samples of planted bugs showed unchecked (kpp's tools/ports/plant.py): deflateParams back from level 0
   after the window slid while storing (the hash cleared), level 0's flushes with nothing new, gzputs' and gzprintf's
   results, inflate with Z_FINISH and too little room, deflateSetHeader on streams without a gzip wrapper, files of 1
   and 3 bytes taken as they are, a gzip file read through a descriptor that starts after other bytes (gzrewind goes
   back there), and gzread on a non-blocking pipe that holds too few bytes to tell gzip from not. */
static void edges4(void)
{
  unsigned char* text = (unsigned char*)malloc(200000);
  fill(text, 200000, 0);
  {
    /* 6 to 0 to 6: 40,000 bytes of text, 160,000 of noise stored in pieces of 20,000 (the window slides while
       storing: the hash is cleared when the level goes back to 6), then the first 30,000 bytes again; the bytes made
       from a seed of their own (hash entries left stale change the matches only for some contents) */
    unsigned long long saved = state;
    state = 0x9E3779B97F4A7C15ull;
    unsigned char* data = (unsigned char*)malloc(230000);
    fill(data, 40000, 0);
    fill(data + 40000, 160000, 1);
    memcpy(data + 200000, data, 30000);
    state = saved;
    unsigned char* out = (unsigned char*)malloc(260000);
    unsigned char* back = (unsigned char*)malloc(230000);
    z_stream s;
    memset(&s, 0, sizeof(s));
    deflateInit(&s, 6);
    s.next_in = data;
    s.avail_in = 40000;
    s.next_out = out;
    s.avail_out = 260000;
    int a = deflate(&s, Z_NO_FLUSH);
    int p1 = deflateParams(&s, 0, Z_DEFAULT_STRATEGY);
    int b = Z_OK;
    for (unsigned fed = 0; fed < 160000 && b == Z_OK; fed += 20000)
    {
      s.next_in = data + 40000 + fed;
      s.avail_in = 20000;
      b = deflate(&s, Z_NO_FLUSH);
    }
    int p2 = deflateParams(&s, 6, Z_DEFAULT_STRATEGY);
    s.next_in = data + 200000;
    s.avail_in = 30000;
    int c = deflate(&s, Z_FINISH);
    unsigned long total = s.total_out;
    deflateEnd(&s);
    uLongf backLength = 230000;
    int un = uncompress(back, &backLength, out, total);
    printf("deflateParams 6 to 0 to 6 around 160000 stored bytes: %d %d %d %d %d, %lu bytes crc %08lx, uncompress %d %s\n", a, p1, b, p2, c,
           total, crc32(0, out, (uInt)total), un, backLength == 230000 && memcmp(back, data, 230000) == 0 ? "same" : "DIFFERENT");
    free(back);
    free(out);
    free(data);
  }
  {
    gz_header head;
    memset(&head, 0, sizeof(head));
    static const int bits[] = {15, -15};
    for (int k = 0; k < 2; ++k)
    {
      z_stream s;
      memset(&s, 0, sizeof(s));
      deflateInit2(&s, 6, Z_DEFLATED, bits[k], 8, Z_DEFAULT_STRATEGY);
      printf("deflateSetHeader with windowBits %d: %d\n", bits[k], deflateSetHeader(&s, &head));
      deflateEnd(&s);
    }
    printf("deflateSetHeader of no stream: %d\n", deflateSetHeader(NULL, &head));
  }
  {
    /* level 0: flushes with nothing new after a sync flush (no stored block for them but Z_SYNC_FLUSH's and
       Z_FULL_FLUSH's own empty one) */
    static unsigned char stored[4000];
    z_stream s;
    memset(&s, 0, sizeof(s));
    deflateInit(&s, 0);
    s.next_in = text;
    s.avail_in = 1000;
    s.next_out = stored;
    s.avail_out = sizeof(stored);
    printf("level 0, flushes with nothing new: %d %lu", deflate(&s, Z_SYNC_FLUSH), s.total_out);
    static const int flushes[] = {Z_SYNC_FLUSH, Z_FULL_FLUSH, Z_BLOCK, Z_PARTIAL_FLUSH, Z_FINISH};
    for (int k = 0; k < 5; ++k)
    {
      int rc = deflate(&s, flushes[k]);
      printf(", %d %lu", rc, s.total_out);
    }
    unsigned long total = s.total_out;
    deflateEnd(&s);
    static unsigned char back[1000];
    uLongf backLength = sizeof(back);
    int un = uncompress(back, &backLength, stored, total);
    printf("; crc %08lx, uncompress %d %s\n", crc32(0, stored, (uInt)total), un,
           backLength == sizeof(back) && memcmp(back, text, sizeof(back)) == 0 ? "same" : "DIFFERENT");
  }
  {
    /* gzputs' and gzprintf's results: the length written, 0 for an empty string */
    gzFile g = gzopen("zlib-puts.gz", "wb");
    int line = g ? gzputs(g, "a line by gzputs\n") : -2;
    int empty = g ? gzputs(g, "") : -2;
    int printed = g ? gzprintf(g, "%s %d\n", "a line by gzprintf", 42) : -2;
    printf("gzputs: %d %d, gzprintf %d, close %d\n", line, empty, printed, g ? gzclose(g) : -2);
    remove("zlib-puts.gz");
  }
  {
    /* inflate with Z_FINISH and too little room, called again with more (its window kept between the calls) */
    static unsigned char packed[30000], back[40000];
    uLongf packedLength = sizeof(packed);
    compress2(packed, &packedLength, text, 40000, 6);
    z_stream i;
    memset(&i, 0, sizeof(i));
    inflateInit(&i);
    i.next_in = packed;
    i.avail_in = (uInt)packedLength;
    int rc = Z_BUF_ERROR, calls = 0;
    while (rc == Z_BUF_ERROR && calls < 100)
    {
      i.next_out = back + i.total_out;
      i.avail_out = 1000;
      rc = inflate(&i, Z_FINISH);
      ++calls;
    }
    printf("inflate with Z_FINISH in pieces of 1,000: %d after %d calls, %lu out %s, %s\n", rc, calls, i.total_out,
           i.total_out == 40000 && memcmp(back, text, 40000) == 0 ? "same" : "DIFFERENT", i.msg ? i.msg : "no message");
    inflateEnd(&i);
  }
  for (int length = 1; length <= 3; length += 2)
  {
    writeFile("zlib-almost.gz", (const unsigned char*)"abc", (size_t)length);
    char what[64];
    snprintf(what, sizeof(what), "as it is, %d bytes", length);
    gzReadAll(what, "zlib-almost.gz");
  }
  remove("zlib-almost.gz");
#if !defined(_WIN32)
  {
    /* 100 bytes, then a gzip file of 30,000 */
    gzFile w = gzopen("zlib-after.gz", "wb");
    if (w)
    {
      gzwrite(w, text, 30000);
      gzclose(w);
    }
    unsigned char* bytes = (unsigned char*)malloc(40000);
    FILE* f = fopen("zlib-after.gz", "rb");
    size_t length = f ? fread(bytes, 1, 40000, f) : 0;
    if (f)
      fclose(f);
    f = fopen("zlib-after.gz", "wb");
    if (f)
    {
      fwrite(text + 100000, 1, 100, f);
      fwrite(bytes, 1, length, f);
      fclose(f);
    }
    f = fopen("zlib-after.gz", "rb");
    if (f)
    {
      fseek(f, 100, SEEK_SET);
      gzFile in = gzdopen(dup(fileno(f)), "rb");
      static unsigned char all[40000];
      int first = gzread(in, all, sizeof(all));
      unsigned long crc = first > 0 ? crc32(0, all, (uInt)first) : 0;
      int rewound = gzrewind(in);
      int second = gzread(in, all, sizeof(all));
      unsigned long again = second > 0 ? crc32(0, all, (uInt)second) : 0;
      long sought = (long)gzseek(in, 1000, SEEK_SET);
      int third = gzread(in, all, 100);
      printf("a gzip file after 100 bytes: %d %08lx, rewind %d, %d %08lx, seek %ld, %d %08lx, direct %d, close %d\n", first, crc, rewound, second,
             again, sought, third, third > 0 ? crc32(0, all, (uInt)third) : 0, gzdirect(in), gzclose(in));
      fclose(f);
    }
    remove("zlib-after.gz");

    /* a non-blocking pipe: 3 bytes, then a fourth (not gzip), then 3 more and its end; then a gzip stream whose first
       2 bytes come first */
    for (int gzip = 0; gzip < 2; ++gzip)
    {
      int fds[2];
      if (pipe(fds) != 0)
        continue;
      fcntl(fds[0], F_SETFL, fcntl(fds[0], F_GETFL) | O_NONBLOCK);
      gzFile in = gzdopen(fds[0], "rb");
      static const unsigned char plain[] = "abcdefg";
      const unsigned char* data = gzip ? bytes : plain;
      size_t size = gzip ? length : 7;
      size_t at[] = {gzip ? 2 : 3, gzip ? 3 : 4, size};
      size_t sent = 0;
      unsigned char got[40000];
      size_t have = 0;
      printf("a non-blocking pipe (%s):", gzip ? "gzip" : "not gzip");
      for (int k = 0; k < 3; ++k)
      {
        if (write(fds[1], data + sent, at[k] - sent) < 0)
          printf(" write failed");
        sent = at[k];
        if (k == 2)
          close(fds[1]);
        int n = gzread(in, got + have, (unsigned)(sizeof(got) - have));
        int errnum = 0;
        gzerror(in, &errnum);
        if (n > 0)
          have += (size_t)n;
        printf(" %lu bytes in: %d, error %d;", (unsigned long)sent, n, errnum);
      }
      int n = gzread(in, got + have, (unsigned)(sizeof(got) - have));
      if (n > 0)
        have += (size_t)n;
      printf(" then %d: %lu bytes %08lx, eof %d, direct %d, close %d\n", n, (unsigned long)have, crc32(0, got, (uInt)have), gzeof(in),
             gzdirect(in), gzclose(in));
    }
    free(bytes);
  }
#endif
  free(text);
}

/* A deflate stream made by hand from TEXT into RAW (zeroed first): fields written LSB first, as RFC 1951 orders them.
   A group of digits is a field, its bits written from the last (its least significant); a group after 'b' is extra
   bits, written the same way; a group after 'c' is a Huffman code, written from its first bit; spaces separate
   groups. Returns the number of bits. */
static unsigned handMade(const char* text, unsigned char* raw, size_t size)
{
  memset(raw, 0, size);
  unsigned bit = 0;
  for (const char* c = text; *c;)
  {
    if (*c == ' ')
    {
      ++c;
      continue;
    }
    int code = *c == 'c';
    if (code || *c == 'b')
      ++c;
    const char* start = c;
    while (*c == '0' || *c == '1')
      ++c;
    int count = (int)(c - start);
    for (int i = 0; i < count && bit / 8 < size; ++i)
    {
      if ((code ? start[i] : start[count - 1 - i]) == '1')
        raw[bit >> 3] |= (unsigned char)(1u << (bit & 7));
      ++bit;
    }
  }
  return bit;
}

/* gzip files of several members (RFC 1952: a file is one or more members, which gzread reads one after another): two
   members, the second written by gzopen's "a"; a member and then bytes that begin no member (trailing garbage, which
   gzread takes as the end), a gzip header with no valid block after it, a header's first two bytes alone, zeros, and
   a second member damaged after its first bytes of output; gzopen's "G" (gzip only, never taken as it is) on a file
   that is not gzip, on an empty file and on members with garbage after them. Then inflateSync with no input left
   after each of the first 400 bytes of a stream, where inflate stops holding some of their bits (inflateSync looks
   for the sync marker in them first), and again with the rest of the stream. */
static void edges5(void)
{
  unsigned char* text = (unsigned char*)malloc(30000);
  fill(text, 30000, 0);
  gzFile out = gzopen("zlib-members.gz", "wb6");
  gzwrite(out, text, 20000);
  gzclose(out);
  unsigned char* bytes = (unsigned char*)malloc(80000);
  FILE* f = fopen("zlib-members.gz", "rb");
  size_t length = f ? fread(bytes, 1, 30000, f) : 0;
  if (f)
    fclose(f);
  out = gzopen("zlib-members.gz", "ab");
  gzwrite(out, text + 20000, 10000);
  gzclose(out);
  gzReadAll("two members", "zlib-members.gz");
  gzReadMode("two members, G", "zlib-members.gz", "rbG");
  {
    /* the first member, then each of these */
    static const unsigned char garbage[] = "this is not a gzip member";
    static const unsigned char header[] = {31, 139, 8, 0, 0, 0, 0, 0, 0, 3, 0xff, 0xff};
    static const unsigned char start[] = {31, 139};
    unsigned char zeros[512];
    memset(zeros, 0, sizeof(zeros));
    const unsigned char* tails[] = {garbage, header, start, zeros};
    const size_t sizes[] = {sizeof(garbage) - 1, sizeof(header), sizeof(start), sizeof(zeros)};
    const char* names[] = {"garbage", "a header and an invalid block", "a header's first two bytes", "512 zeros"};
    for (int k = 0; k < 4; ++k)
    {
      memcpy(bytes + length, tails[k], sizes[k]);
      writeFile("zlib-members.gz", bytes, length + sizes[k]);
      char what[96];
      snprintf(what, sizeof(what), "a member, then %s", names[k]);
      gzReadAll(what, "zlib-members.gz");
      if (k == 0)
        gzReadMode("a member, then garbage, G", "zlib-members.gz", "rbG");
    }
    /* the member twice, the second damaged 2,000 bytes into its compressed data */
    memcpy(bytes + length, bytes, length);
    bytes[length + 2000] ^= 0x55;
    writeFile("zlib-members.gz", bytes, 2 * length);
    gzReadAll("a member, then a damaged one", "zlib-members.gz");
  }
  writeFile("zlib-members.gz", text, 500);
  gzReadMode("not gzip, G", "zlib-members.gz", "rbG");
  writeFile("zlib-members.gz", text, 0);
  gzReadMode("empty, G", "zlib-members.gz", "rbG");
  remove("zlib-members.gz");

  /* a zlib stream of 2,000 bytes of text with a full flush every 50 (each one ends in a sync marker, 00 00 ff ff),
     cut after each of its first 400 bytes: inflate's result, inflateSync's with nothing more, inflateSync's with the
     rest of the stream, and inflate's to its end, as letters ('f' + the code: a Z_BUF_ERROR, c Z_DATA_ERROR, f Z_OK,
     g Z_STREAM_END), a line of 100 cuts; then the bytes inflated after the syncs, their count and CRC */
  {
    z_stream d;
    memset(&d, 0, sizeof(d));
    deflateInit(&d, 6);
    d.next_out = bytes;
    d.avail_out = 80000;
    for (int k = 0; k < 40; ++k)
    {
      d.next_in = text + k * 50;
      d.avail_in = 50;
      deflate(&d, Z_FULL_FLUSH);
    }
    deflate(&d, Z_FINISH);
    unsigned long streamLength = d.total_out;
    deflateEnd(&d);
    unsigned char* back = (unsigned char*)malloc(4000);
    unsigned long total = 0, crc = 0;
    char codes[500];
    int n = 0;
    for (unsigned cut = 1; cut <= 400 && cut < streamLength; ++cut)
    {
      z_stream s;
      memset(&s, 0, sizeof(s));
      inflateInit(&s);
      s.next_in = bytes;
      s.avail_in = cut;
      s.next_out = back;
      s.avail_out = 4000;
      int first = inflate(&s, Z_NO_FLUSH);
      int sync = inflateSync(&s);
      uLong before = s.total_out;
      s.next_in = bytes + cut;
      s.avail_in = (uInt)(streamLength - cut);
      int again = inflateSync(&s);
      int end = again == Z_OK ? inflate(&s, Z_FINISH) : again;
      total += s.total_out - before;
      crc = crc32(crc, back + before, (uInt)(s.total_out - before));
      inflateEnd(&s);
      codes[n++] = (char)('f' + first);
      codes[n++] = (char)('f' + sync);
      codes[n++] = (char)('f' + again);
      codes[n++] = (char)('f' + end);
      if (cut % 100 == 0)
      {
        codes[n] = 0;
        printf("inflateSync after %u to %u bytes of %lu: %s\n", cut - 99, cut, streamLength, codes);
        n = 0;
      }
    }
    printf("inflateSync: %lu bytes after the syncs, crc %08lx\n", total, crc);
    free(back);
  }

  /* literals only (Z_HUFFMAN_ONLY), byte k appearing fib(k + 2) times for 20 bytes, so that with the end of block's
     1 the counts are Fibonacci's from its start: one block of 28,655 literals whose Huffman tree is a chain 20 codes
     deep, which deflate shortens to 15 bits (edges3's counts, which have one more 1, make two chains, half as deep) */
  {
    unsigned long counts[20], length = 0;
    for (int k = 0; k < 20; ++k)
    {
      counts[k] = k < 2 ? (unsigned long)k + 1 : counts[k - 1] + counts[k - 2];
      length += counts[k];
    }
    unsigned char* fib = (unsigned char*)malloc(length);
    unsigned long at = 0;
    for (int k = 0; k < 20; ++k)
      for (unsigned long n = 0; n < counts[k]; ++n)
        fib[at++] = (unsigned char)('a' + k);
    for (unsigned long k = length - 1; k > 0; --k)
    {
      unsigned long j = nextRandom() % (k + 1);
      unsigned char t = fib[k];
      fib[k] = fib[j];
      fib[j] = t;
    }
    z_stream s;
    memset(&s, 0, sizeof(s));
    deflateInit2(&s, 9, Z_DEFLATED, 15, 9, Z_HUFFMAN_ONLY);
    s.next_in = fib;
    s.avail_in = (uInt)length;
    s.next_out = bytes;
    s.avail_out = 80000;
    int rc = deflate(&s, Z_FINISH);
    unsigned long packedLength = s.total_out;
    deflateEnd(&s);
    unsigned char* back = (unsigned char*)malloc(length);
    uLong backLength = length;
    int un = uncompress(back, &backLength, bytes, packedLength);
    printf("fibonacci literals in one block: %lu bytes, deflate %d, %lu bytes %08lx, uncompress %d %lu %s\n", length, rc,
           packedLength, crc32(0, bytes, (uInt)packedLength), un, (unsigned long)backLength,
           un == Z_OK && backLength == length && memcmp(back, fib, length) == 0 ? "same" : "DIFFERENT");
    free(back);
    free(fib);
  }

  /* the data type deflate tells (strm->data_type, from the literals of its first block): text, text with a byte that
     is never text (0 to 6, 14 to 25, 28 to 31), with one that is (7 to 13 are only partly: 9, 10 and 13 are text),
     and bytes of 128 and more */
  {
    static const unsigned char bytes31[] = {31, 0, 6, 7, 8, 9, 10, 13, 14, 25, 26, 27, 128, 255};
    printf("data_type:");
    for (int k = -1; k < (int)sizeof(bytes31); ++k)
    {
      unsigned char data[200];
      memcpy(data, text, sizeof(data));
      if (k >= 0)
        data[100] = bytes31[k];
      z_stream s;
      memset(&s, 0, sizeof(s));
      deflateInit(&s, 6);
      s.next_in = data;
      s.avail_in = sizeof(data);
      s.next_out = bytes;
      s.avail_out = 80000;
      deflate(&s, Z_FINISH);
      printf(" %d:%d", k >= 0 ? bytes31[k] : -1, s.data_type);
      deflateEnd(&s);
    }
    printf("\n");
  }

  /* dynamic blocks made by hand, of code lengths zlib's deflate never writes: one distance code, of 1 bit (RFC 1951
     allows it: "abbbb" from a, b and a match of 3 at distance 1); a code length code of one symbol (inflate refuses
     it); and a literal/length code of the end of block alone, with no distance codes */
  {
    /* each: the header, the code length code's lengths in RFC 1951's order (3 bits each), then the code lengths as
       that code's symbols with their extra bits, then the data's codes (handMade()) */
    static const char* const streams[] = {
      /* BFINAL 1, BTYPE 2, HLIT 1 (258), HDIST 0 (1), HCLEN 14 (18): 18:1 bit, 2:2, 1:2 (codes 18 0, 1 10, 2 11);
         97 zeros (18 + 86), 2, 2, 157 zeros (18 + 127, 18 + 8), 2, 2 (lit 97 98 256 257: 00 01 10 11), 1 (distance
         0: 0); then 97 98 257 0 256 */
      "1 10 00001 00000 1110 000 000 001 000 000 000 000 000 000 000 000 000 000 000 000 010 000 010 "
      "c0 b1010110 c11 c11 c0 b1111111 c0 b0001000 c11 c11 c10 "
      "c00 c01 c11 c0 c10",
      /* the same with a code length code of 18 alone (1 bit), then 258 zeros (18 + 127, 18 + 109) */
      "1 10 00000 00000 1110 000 000 001 000 000 000 000 000 000 000 000 000 000 000 000 000 000 000 "
      "c0 b1111111 c0 b1101101",
      /* HLIT 0, HDIST 0, HCLEN 14: 18:1 bit, 0:2, 1:2 (18 0, 0 10, 1 11); 256 zeros (18 + 127, 18 + 107), 1 (256:
         0), 0 (the one distance's length: 18 cannot say a single zero); then 256 */
      "1 10 00000 00000 1110 000 000 001 010 000 000 000 000 000 000 000 000 000 000 000 000 000 010 "
      "c0 b1111111 c0 b1101011 c11 c10 "
      "c0",
    };
    for (int k = 0; k < 3; ++k)
    {
      unsigned char raw[64];
      unsigned bit = handMade(streams[k], raw, sizeof(raw));
      unsigned char out[64];
      z_stream s;
      memset(&s, 0, sizeof(s));
      inflateInit2(&s, -15);
      s.next_in = raw;
      s.avail_in = (bit + 7) / 8;
      s.next_out = out;
      s.avail_out = sizeof(out);
      int rc = inflate(&s, Z_FINISH);
      printf("a hand-made dynamic block %d (%u bits): %d, %lu out \"%.*s\", %s\n", k, bit, rc, s.total_out, (int)s.total_out,
             (const char*)out, s.msg ? s.msg : "no message");
      inflateEnd(&s);
    }
  }

  /* a match back to the stream's first byte, part of whose bytes an earlier call of inflate wrote (zlib's deflate
     never writes one: its hash chains take position 0 for none): a fixed block made by hand of "abcdefgh", a match of
     8 at distance 8 and 40 x's, inflated in two calls, the first given 1 to 6 of its bytes, into 100 bytes (inflate
     decodes the match) and into 300 (inflate_fast does): the match's distance reaches the window's first byte */
  {
    /* BFINAL 1, BTYPE 1; literals 0x30 + byte (8 bits); length 8: code 262 (7 bits: 0000110); distance 8: code 5
       (00101) and its extra bit 1; end of block: 0000000 */
    char text[700] = "1 01 c10010001 c10010010 c10010011 c10010100 c10010101 c10010110 c10010111 c10011000 c0000110 c00101 b1";
    for (int k = 0; k < 40; ++k)
      strcat(text, " c10101000");
    strcat(text, " c0000000");
    unsigned char raw[64];
    unsigned bits = handMade(text, raw, sizeof(raw));
    char expected[57] = "abcdefghabcdefgh";
    memset(expected + 16, 'x', 40);
    printf("a match back to the first byte (%u bits):", bits);
    for (unsigned room = 100; room <= 300; room += 200)
      for (unsigned cut = 1; cut <= 6; ++cut)
      {
        unsigned char back[300];
        z_stream s;
        memset(&s, 0, sizeof(s));
        inflateInit2(&s, -15);
        s.next_in = raw;
        s.avail_in = cut;
        s.next_out = back;
        s.avail_out = room;
        int a = inflate(&s, Z_NO_FLUSH);
        uLong firstOut = s.total_out;
        s.avail_in = (bits + 7) / 8 - cut;
        int b = inflate(&s, Z_NO_FLUSH);
        printf(" %u/%u: %d %lu, %d %lu %s%s", room, cut, a, firstOut, b, s.total_out,
               s.total_out == 56 && memcmp(back, expected, 56) == 0 ? "same" : "DIFFERENT", s.msg ? s.msg : "");
        inflateEnd(&s);
      }
    printf("\n");
  }

  /* adler32 of one and of two bytes from running values whose sums reach BASE (65,521) exactly, or pass it */
  {
    static const unsigned char two[] = {7, 255};
    static const unsigned long starts[][2] = {{100, 65414}, {65514, 5}, {65520, 65520}, {0, 65520}, {1, 65520}, {65520, 0}};
    printf("adler32 near BASE:");
    for (int k = 0; k < 6; ++k)
    {
      uLong start = (uLong)starts[k][0] | ((uLong)starts[k][1] << 16);
      printf(" %08lx %08lx %08lx", adler32(start, two, 1), adler32(start, two + 1, 1), adler32(start, two, 2));
    }
    printf("\n");
  }
  free(bytes);
  free(text);
}

int main(int argc, char** argv)
{
  interface();
  printf("zlib %s, flags %lx\n", zlibVersion(), zlibCompileFlags());
  checksums();
  streams();
  edges();
  edges2();
  edges3();
  edges4();
  edges5();
  printf("inflate's code tables: %lu entries, summed after each call\n", codeTables);
  if (argc < 2)
    return 0;
  char directory[4096];
  snprintf(directory, sizeof(directory), "%s", argv[1]);
  char* slash = strrchr(directory, '\\');
  if (slash)
    *slash = 0;
  else
    strcpy(directory, ".");
  gzipFiles(directory);
  FILE* list = fopen(argv[1], "r");
  if (!list)
  {
    printf("cannot open %s\n", argv[1]);
    return 1;
  }
  char line[4096];
  while (fgets(line, sizeof(line), list))
  {
    size_t n = strlen(line);
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r'))
      line[--n] = 0;
    if (n > 0)
      file(line);
  }
  fclose(list);
  printf("inflate's code tables, with the files': %lu entries\n", codeTables);
  return 0;
}
