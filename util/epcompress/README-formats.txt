epcompress - Enterprise compression formats
============================================

Build the epcompress target with utils=1 (epcompress.exe for MinGW).
The default compressor is M2. Compression levels -1 to -9 and -X are
independent of the format selected by -m.

Mode   Z80 source in z80_asm/         Output options
M0     decompress_m0.s                raw, archive, program
M1     decompress_m1.s                raw, archive
M2     decompress_m2.s                raw, archive, program, extension
M3     decompress_m3.s                raw, archive, program, extension
M4     decompress_m4.s                raw, archive
M5     decompress_zlib.s              raw, archive, alias -mz
M6     decompress_m6.s                raw, archive, default encoding only

Use -raw for binary data or -a for a multi-file archive. Supply the same
mode when testing (-t) and extracting (-x), especially for M1, M4 and M6
which have no automatic detection. For example:

    epcompress -raw -m4 input.bin packed.m4
    epcompress -t -raw -m4 packed.m4
    epcompress -x -raw -m4 packed.m4 restored.bin

M4 has a second decoder, decompress_m4_small.s, for size-sensitive loaders.
Both use a 156-byte table. See the assembly headers for placement constraints,
register usage and build options. Set an origin before including routines
that leave ORG to the caller. Supply the compressed address in HL and the
destination in DE. Allow space for both buffers, decoder, stack and tables.
Keep M5 offsets within 32768 bytes for standard zlib compatibility.

The default M6 description is FG0L,G,,12345678,0123456789ABCDEF. The fields
select stream flags, length codes and offset codes for matches of length
one, two and three or more. An empty offset field disables that length.
The flags select forward/backward order (F/B), grouped or nine-bit literals
(G/9), flag inversion (0/1) and bit shifting (L/R). Custom -m6:ENCODING
streams require the same description on extraction and a matching target
decoder. The stream omits this description.

Run the portable CLI regression test with Python 3:
    python3 util/epcompress/test_epcompress.py ./epcompress

Restored assembly routines originate from Istvan Varga's ep128emu,
commit 080cccdf30730447b95388802f86783e521e564a, util/epcompress/z80_asm.
The M3 routines are supplied by the existing source tree. See COPYING.
