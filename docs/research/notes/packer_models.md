# Compression models and decompressor designs of demoscene executable packers (state: Nov 2026)

Reference point for all comparisons: target is 20,464 bytes AArch64, currently 9,213 bytes packed = 45.0% = 3.60 bits per input byte (bpb), plus a 1,016-byte unpacker.

Source-quality legend used below: **[src]** = read directly from the tool's source code in this session (repos cloned at HEAD, Nov 2026); **[doc]** = tool's own manual/README; **[author]** = author's write-up or comment; **[3rd]** = third-party description. Anything I could not source is in Gaps, including things I recall but did not verify.

## 1. Crinkler: model structure, counters, weights, hashing, boost, transforms, reordering, ratios, decompressor size, 2.x additions

### Takeaway
Crinkler is deliberately primitive on the modelling side (PAQ1-style count pairs, linear mixing in the count domain with static power-of-two weights, no collision detection, no learned mixer, no SSE) and gets its results from offline search: per-part model-set selection from 256 sparse masks, hash-size tuning, and section reordering scored by real compressed size. Its 4k decompressor is about 210-220 bytes of x86; the user's packer already has a strictly richer online model, so the things Crinkler has that the user may lack are the offline ones: separate model sets per part (code/data), counter reset between parts, layout search, and the extra confidence ("boost") for contexts that have only ever seen one bit value.

### Cited Findings

Model structure
- Context = previous 8 bytes selected by an 8-bit sparse mask, plus the already-decoded bits of the current byte. Mask 0x00 = current bits only, 0x80 = previous byte, 0xFF = all 8 previous bytes; 256 candidate models. [3rd, with corrections from Blueberry in comments] — [code4k: Crinkler secrets (2010)](https://code4k.blogspot.com/2010/12/crinkler-secrets-4k-intro-executable.html)
- `MAX_CONTEXT_LENGTH = 8`, `DEFAULT_BASEPROB = 10`. [src] — [Crinkler Compressor.h](https://github.com/runestubbe/Crinkler/blob/master/source/Compressor/Compressor.h)
- There is no position-in-instruction context and no match model in Crinkler; the only context inputs are the masked bytes and the partial byte (hash function below takes nothing else). [src] — [Crinkler Model.cpp](https://github.com/runestubbe/Crinkler/blob/master/source/Compressor/Model.cpp)
- Example model set chosen for a real 4k code section (ergon): masks {0x00,0x20,0x60,0x40,0x80,0x90,0x58,0x4a,0xc0,0xa8,0xa2,0xc5,0x9e,0xed} with weight exponents {0,0,0,1,2,2,2,2,3,3,3,4,6,6} — 14 models for code; the data section used 20 models with exponents up to 5. [3rd, measured on one intro] — [code4k](https://code4k.blogspot.com/2010/12/crinkler-secrets-4k-intro-executable.html)

Counter representation and update
- Each context cell is two 8-bit counts (n0, n1), 2 bytes per hash slot. [src: decompressor clears table with `rep stosw` and indexes `edi + edx*2`] — [Crinkler header30.asm](https://github.com/runestubbe/Crinkler/blob/master/source/Crinkler/modules/header30.asm)
- Update rule as implemented in the 4k decompressor: one count is `shr 1` (floor-halved; a `rcl` undoes the shift when the result would be zero, so a count of 1 stays 1), then the count for the observed bit is incremented. No clamp by default, so counts wrap at 256; `/SATURATE` patches in a clamp at 255. [src] — [Crinkler header30.asm](https://github.com/runestubbe/Crinkler/blob/master/source/Crinkler/modules/header30.asm)
- The 2010 blog describes the rule as "increment n_y; if n_(1-y) > 2 then n_(1-y) = n_(1-y)/2 + 1". This differs slightly from the current source (halve if > 1, no +1); the source is authoritative for current versions. — [code4k](https://code4k.blogspot.com/2010/12/crinkler-secrets-4k-intro-executable.html); contradicted in detail by [header30.asm](https://github.com/runestubbe/Crinkler/blob/master/source/Crinkler/modules/header30.asm)

Mixing, weights and their storage
- Mixing is linear in the count domain: p(1) = (base + sum_i n1_i << w_i) / (2*base + sum_i (n0_i+n1_i) << w_i). The decompressor seeds both accumulators with the base probability 10, then for each model adds `count << cl` to the zero and one sums. Weights are therefore static powers of two (shift amounts), not learned online. [src] — [Crinkler header30.asm](https://github.com/runestubbe/Crinkler/blob/master/source/Crinkler/modules/header30.asm)
- Weight storage: one 32-bit mask per part. The decoder shifts the mask left one bit per step; a 1 bit increments the current weight, a 0 bit means "next model uses the current weight", zero remainder terminates. Models are therefore stored sorted by weight, one mask byte each. Total model description = 4 bytes + 1 byte per model per part. [src] — [Crinkler header30.asm](https://github.com/runestubbe/Crinkler/blob/master/source/Crinkler/modules/header30.asm), [ModelList.cpp](https://github.com/runestubbe/Crinkler/blob/master/source/Compressor/ModelList.cpp)
- Model selection (compressor side): walk the 256 masks in bit-mirrored order (00, 80, 40, C0, 20, ...); add a model if it improves size, then try removing each existing model. FAST mode uses a heuristic weight (number of bits set in the mask); SLOW re-optimises weights at every comparison. [author, via blog] — [code4k](https://code4k.blogspot.com/2010/12/crinkler-secrets-4k-intro-executable.html)

The "boost" for deterministic contexts
- If either count in the cell is zero, the model's weight shift is increased by 2 (contribution x4): decompressor does `scasb / je .boost / add [edi],al / jne .notboost / .boost: inc ecx; inc ecx`. Compressor mirror: `int boost = (e->w.prob[0] == 0 || e->w.prob[1] == 0) ? 2 : 0;`. [src] — [header30.asm](https://github.com/runestubbe/Crinkler/blob/master/source/Crinkler/modules/header30.asm), [CompressionState.cpp](https://github.com/runestubbe/Crinkler/blob/master/source/Compressor/CompressionState.cpp)
- Reported value of the boost: about 1-2% of compressed size. [3rd] — [code4k](https://code4k.blogspot.com/2010/12/crinkler-secrets-4k-intro-executable.html)
- In the 1k (`/TINYHEADER`) decompressor the boost factor, both base probabilities (separately for 0 and 1) and the model mask are tunable header constants searched by the compressor (`_BoostFactorPtr`, `_BaseProbPtr0`, `_BaseProbPtr1`, `_ModelMask`). [src] — [header22_1k.asm](https://github.com/runestubbe/Crinkler/blob/master/source/Crinkler/modules/header22_1k.asm), [Crinkler.cpp](https://github.com/runestubbe/Crinkler/blob/master/source/Crinkler/Crinkler.cpp)

Hash table
- Hash = CRC32C (SSE4.2 `crc32` instruction) seeded with the mask, over the partial current byte (with a leading 1 marker bit) and each selected previous byte; slot = hash mod table size; no checksum, no collision detection, no replacement policy. [src] — [Model.cpp](https://github.com/runestubbe/Crinkler/blob/master/source/Compressor/Model.cpp), [header30.asm](https://github.com/runestubbe/Crinkler/blob/master/source/Crinkler/modules/header30.asm)
- Collisions are handled offline: the compressor tries `HASHTRIES` different table sizes within the `HASHSIZE` budget and keeps the one that happens to collide least harmfully. Defaults since 2.1: HASHSIZE 500 MB, HASHTRIES 100. Gain from the search: "rarely more than a few bytes". [doc] — [Crinkler manual](https://github.com/runestubbe/Crinkler/blob/master/doc/manual.txt)
- The hash table is cleared at each part boundary (`_ClearHash` path at block end). [src] — [header30.asm](https://github.com/runestubbe/Crinkler/blob/master/source/Crinkler/modules/header30.asm)

Coder
- Binary arithmetic coder, 33-bit precision in the description, renormalisation threshold 0x80000000; decoder "only 18 asm instructions". Split point is computed by an integer divide of the two accumulated sums (`interval * zero_prob / total_prob`), not from a 12-bit probability. [3rd + src] — [code4k](https://code4k.blogspot.com/2010/12/crinkler-secrets-4k-intro-executable.html), [AritCode.cpp](https://github.com/runestubbe/Crinkler/blob/master/source/Compressor/AritCode.cpp)

Code/data separation
- The image is split into parts — by default code, an optional text part, and general data — each compressed with its own model set and weight mask. [doc] — [Crinkler manual](https://github.com/runestubbe/Crinkler/blob/master/doc/manual.txt)
- Reported gain from separate models plus resetting the counters between code and data: 2-4% (about 100-150 bytes on a 4k). [3rd] — [code4k](https://code4k.blogspot.com/2010/12/crinkler-secrets-4k-intro-executable.html)

Call transform
- `/TRANSFORM:CALLS` turns E8 relative call offsets into offsets absolute from start of code so repeated calls to one function become identical byte strings. Cost about 20 bytes of detransform code; net saving "up to about 50 bytes" on a full 4k (about 1.2%). [doc] — [Crinkler manual](https://github.com/runestubbe/Crinkler/blob/master/doc/manual.txt)
- The detransform only touches an E8 whose 32-bit operand is a sign-extended 16-bit value (`mov eax,[edi] / cwde / cmp eax,[edi] / jne`), which acts as the false-positive filter; it loops a fixed count of calls. Only E8 is handled, not E9/Jcc. [src] — [calltrans.asm](https://github.com/runestubbe/Crinkler/blob/master/source/Crinkler/modules/calltrans.asm)

Section reordering
- Initial heuristic order: initialised before uninitialised; code before non-code; then by alignment, then by raw size, then by content (memcmp) so identical/similar hunks are adjacent; import and entry hunks pinned at the front. [src] — [HeuristicHunkSorter.cpp](https://github.com/runestubbe/Crinkler/blob/master/source/Crinkler/HeuristicHunkSorter.cpp)
- `/ORDERTRIES:n` then does a randomised search (move a hunk before/after another, keep if the estimated compressed size drops, else restore), scored by the real model. Off by default; "rarely improves noticeably after a few thousand iterations". Granularity is the linker hunk (function/data item with `/Gy`-style sections), not the instruction. [doc + src] — [Crinkler manual](https://github.com/runestubbe/Crinkler/blob/master/doc/manual.txt), [EmpiricalHunkSorter.cpp](https://github.com/runestubbe/Crinkler/blob/master/source/Crinkler/EmpiricalHunkSorter.cpp)
- Reordering data so similar values group together "can save about 100 bytes" on a 4k. [3rd] — [code4k](https://code4k.blogspot.com/2010/12/crinkler-secrets-4k-intro-executable.html)

Ratios (measured, one intro, 2010)
- ergon, 9,796 bytes linked input: Crinkler 3,652 (2.98 bpb); paq8l 3,521 (2.88 bpb, -3.6%); 7z PPMd 4,334 (+18.7%); 7z LZMA 4,380 (3.58 bpb, +19.9%); Deflate 4,526 (+23.9%). Final exe 4,070 bytes including 432 bytes of PE header + decompressor. [3rd, measured] — [code4k](https://code4k.blogspot.com/2010/12/crinkler-secrets-4k-intro-executable.html)

Decompressor size
- "Around 210-220 bytes" of x86-32 for the 4k decompressor (model loop + arithmetic decoder); 432 bytes for decompressor plus PE header plus import code. — [code4k](https://code4k.blogspot.com/2010/12/crinkler-secrets-4k-intro-executable.html); the same 210-220 figure is repeated in [Mahoney, Data Compression Explained](https://mattmahoney.net/dc/dce.html)
- The decompressor is interleaved into unused PE header fields (the source annotates which header fields each instruction run overlays). [src] — [header30.asm](https://github.com/runestubbe/Crinkler/blob/master/source/Crinkler/modules/header30.asm)

What 2.x added
- 2.0 (2015): `/TINYHEADER` (alternative 1k decompressor that gathers statistics by linear search over already-decoded data instead of a hash table, O(n^2) time, "impractical for files much larger than 1k"), `/TINYIMPORT`, `/SATURATE`, `/UNALIGNCODE`, `/EXPORT`, `/FALLBACKDLL`; header 2 bytes smaller. [doc] — [Crinkler manual](https://github.com/runestubbe/Crinkler/blob/master/doc/manual.txt)
- 2.1 (2018): new model estimation 8-12x faster, reordering 3-4x faster, `/COMPMODE:VERYSLOW` ("a few extra bytes"), SLOW became default, HASHSIZE 500/HASHTRIES 100 defaults, `/REUSE`. 2.2 (2019): TINYHEADER decompressor 6 bytes smaller. 2.3 (2020): open-sourced (zlib licence), TINYHEADER another 3 bytes smaller. No change to the 4k model itself is listed in 2.x. [doc] — [Crinkler manual](https://github.com/runestubbe/Crinkler/blob/master/doc/manual.txt)

### Inferences
- Crinkler's per-bit model is weaker than the user's (no learned mixer, no bit-position weight sets, no match model, no instruction-phase context). The fact that paq8l beats it by only 3.6% on a 9.8 KB x86 image suggests that at this size class the choice of contexts and layout dominates and heavy machinery (large model counts, SSE chains) pays little; that is consistent with the user's 9-11 searched sparse models being the right scale.
- Three Crinkler features plausibly missing from the user's packer, in likely order of value: (a) separate parts with separate searched model sets and a counter/hash reset between code, font and strings (Crinkler reports 2-4%); the user's position-in-instruction context is meaningless inside the 1.5 KB font and the string data; (b) layout search over function/data ordering scored by the real coder (about 100 bytes on a 4k is quoted); (c) explicit extra confidence for deterministic contexts. The user's 4-bit adaptive count partly covers (c), but a count-pair or run/determinism flag fed to the mixer as an additional input or as a mixer-selector is the standard PAQ-family equivalent.
- Crinkler's 16-bit window on the call transform is equivalent, for AArch64, to converting BL imm26 from relative to absolute word index; with one 20 KB code section every BL fits, so no false-positive filter is needed.

### Gaps
- No 2.x-era published benchmark of Crinkler against other packers was found; the only measured table is from 2010 (Crinkler 1.x).
- I could not open Blueberry/Mentor seminar slides or pouet threads in this session; the manual's "Compression tweak for greatly improved compression ratio" changelog line (1.x) was seen but not which version or what the tweak was.
- Exact byte count of the current 2.3 4k header/decompressor was not measured (would need assembling `header30.asm`).

## 2. kkrunchy and disfilter (x86 instruction-splitting transform)

### Takeaway
ryg reports that the full disfilter (stream splitting plus call-target handling) makes x86 code about 20% smaller after compression with either an LZ or a context-mixing back end, with about half of that (10%) coming from the relative-to-absolute call conversion alone. The splitting is by field role, but opcode and ModRM are deliberately kept together because they are strongly correlated.

### Cited Findings
- Two back ends: an LZ77 + arithmetic coding packer (2003-2005, depacker "about 300 bytes" of hand-optimised x86) and a PAQ7-derived context-mixing packer (2006-2008) with a neural-network mixer and custom models using about 5.5 MB instead of hundreds of MB; depacker about 1.5 KB; more than 120 KB/s on a P4 2.4 GHz versus roughly 5 KB/s for PAQ7. [author] — [ryg: x86 code compression in kkrunchy](https://fgiesen.wordpress.com/2011/01/24/x86-code-compression-in-kkrunchy/)
- Streams: prefix/opcode/ModRM bytes stay together in one stream; jump/call 32-bit offsets, 8-bit displacements (further split by the ModRM base register), other displacements and immediates go to separate streams; a header stores each stream's length. [author] — [ryg](https://fgiesen.wordpress.com/2011/01/24/x86-code-compression-in-kkrunchy/)
- Call handling: relative to absolute conversion "usually reduces the final compressed size by about 10%". On top of that, a 255-entry call-target cache (LRU, earlier FIFO): a hit emits one index byte, a miss emits 255 plus the 32-bit target; indices and verbatim targets go in separate streams; addresses following RET and INT3 padding are speculatively inserted as likely function starts. Typical hit rate 70-80%, each hit saving 3 bytes pre-compression. [author] — [ryg](https://fgiesen.wordpress.com/2011/01/24/x86-code-compression-in-kkrunchy/)
- Jump tables: at least 12 consecutive aligned code addresses are detected and escaped. [author] — [ryg](https://fgiesen.wordpress.com/2011/01/24/x86-code-compression-in-kkrunchy/)
- Overall: all transforms together give about 20% smaller output than no preprocessing, for both back ends, and the author states this also holds for ZIP, RAR, LZMA and PAQ. The filter is about 900 bytes of code and data before compression. Recompressing kkrieger with the CM engine saved "over 10k". [author, claim from experience rather than a published table] — [ryg](https://fgiesen.wordpress.com/2011/01/24/x86-code-compression-in-kkrunchy/)
- Comment-level data: CM hash tables total 5.5 MB versus Crinkler's more than 100 MB; total overhead (headers plus depackers) "a bit more than 2k". [author comment] — [ryg](https://fgiesen.wordpress.com/2011/01/24/x86-code-compression-in-kkrunchy/)
- paq8px's current x86 model is explicitly "based on the previous paq* exe models and on DisFilter", i.e. the disfilter decode tables were moved inside the predictor instead of being a stream-splitting pre-pass. [src header comment] — [paq8px ExeModel.hpp](https://github.com/hxim/paq8px/blob/master/src/model/ExeModel.hpp)

### Inferences
- No per-stream breakdown (opcode vs ModRM vs displacement vs immediate) of the 20% was published in the article; only the 10% for call targets is isolated, leaving roughly 10% for everything else combined.
- For a fixed-width ISA, physical stream splitting is unnecessary when the model already has an instruction-phase context: the user's "byte position inside the 4-byte instruction" context and position-selected mixer weights give the main benefit of splitting (separate statistics per field) without the cost of stream headers. What splitting still offers that phase contexts do not is adjacency: in a split layout the previous byte of a context is the same field of the previous instruction. The user gets that with sparse masks that reach bytes -4..-8, which the 8-byte window just covers for two instructions back (bytes -4 and -8) but not three.
- The disfilter trick most likely to transfer to AArch64 is the call-target one: BL absolute conversion (10% on x86, where calls are 5 bytes with 4 high-entropy offset bytes) and possibly an MTF/cache index for targets. On AArch64 the BL immediate is 26 bits inside one word, so the gain should be in the same direction but is unmeasured here.

### Gaps
- No table attributing gains to each individual stream exists in the source; anyone quoting per-stream percentages for disfilter is extrapolating.
- The farbrausch public source (fr_public) was not re-read in this session; details above are from the blog post only.

## 3. Shrinkler, upkr, oneKpaq, ZX0/ZX7/Exomizer/aPLib/LZSA, squishy, ARM/RISC-V-oriented packers

### Takeaway
These split into two families: tiny LZ + adaptive-bit-coder designs (Shrinkler, upkr; decompressors in the 100-250 byte range, order-0 literal contexts plus a parity/alignment context) and PAQ1-style pure context mixing with offline model selection (oneKpaq: 128-165 byte x86 decompressor, claimed within 1-3% of Crinkler). None of them models more than Crinkler does; their interest for the user is how little decompressor they need, and that the only ISA-awareness in Shrinkler is a 1-bit "position parity" context — the same idea as the user's position-in-instruction context.

### Cited Findings

Shrinkler (Blueberry, Amiga 68k)
- LZ77 with a repeated-offset slot, coded by an adaptive binary range coder. Contexts: literal/reference flag has one context per parity of the byte position; "repeated offset" flag has one context; literal bits use parity x all higher bits of the same byte = 510 contexts; offsets and lengths are coded as variable-length numbers with one context per prefix bit and per data-bit index in each group. Total 1 + 4x256 = 1,025 contexts. [src] — [Shrinkler LZEncoder.h](https://github.com/askeksa/Shrinkler/blob/master/cruncher/LZEncoder.h)
- Probabilities are 16-bit, initialised to 0x8000, updated with shift 4 (`prob -= prob >> 4` or the symmetric increase); no counts, no mixing. [src] — [Shrinkler RangeCoder.h](https://github.com/askeksa/Shrinkler/blob/master/cruncher/RangeCoder.h)
- Parity context exists because 68k instructions are 16-bit aligned; it can be disabled for byte data (`--bytes`, decompressor flag D7 = 0). The decompressor uses 3 KB of stack for the context table. [src] — [ShrinklerDecompress.S](https://github.com/askeksa/Shrinkler/blob/master/decrunchers/ShrinklerDecompress.S)
- Prebuilt Amiga executable headers that include the decompressor: MiniHeader 180 bytes (188 with cache flush), Header2 216/232 bytes, OverlapHeader 236/244 bytes. These are whole loader stubs (hunk handling included), not the bare decompression routine. [src: file sizes of `decrunchers_bin/*.bin`] — [Shrinkler repo](https://github.com/askeksa/Shrinkler)
- Parsing is optimal-ish with iterated cost estimation (suffix-array match finder, "reference edge" map), quality presets -1..-9. [doc] — [Shrinkler README](https://github.com/askeksa/Shrinkler)

upkr (exoticorn)
- "Loosely based on Shrinkler" but with rANS/rABS instead of a range coder and, by default, without the parity distinction; `-p 2` or `-p 4` enables 2 or 4 parity (alignment) contexts. Ratio "on par with Shrinkler". [doc] — [upkr README](https://github.com/exoticorn/upkr)
- Contexts: is-match, has-offset, 255 literal contexts (bit position + already decoded high bits), plus interlaced Elias-gamma offset and length with a "has bit N" and a "bit N" context per position: 1 + 255 + 1 + 2x32 + 2x32 = 385 one-byte probabilities. Update `prob += (256 - prob + 8) >> 4` / `prob -= (prob + 8) >> 4`; 8-bit probabilities, rANS state updated by a multiply per bit. [src] — [upkr c_unpacker/unpack.c](https://github.com/exoticorn/upkr/blob/master/c_unpacker/unpack.c)
- Ships asm unpackers for ARM32, ARMv6-M (Thumb), RISC-V 32/64, Z80 and 16-bit x86; the Z80 one is described as about twice as fast as and smaller than the Shrinkler Z80 unpacker. `-p 4` is the direct fixed-width-RISC feature (4 alignment classes). [doc + src] — [upkr README](https://github.com/exoticorn/upkr), [asm_unpackers](https://github.com/exoticorn/upkr/tree/master/asm_unpackers)

oneKpaq (Temisu)
- PAQ-family context mixing: "PAQ1 count boosting" plus logistic mixing; context is an 8-byte window plus decoded bits with mask bits, 255 candidate models; static model set chosen offline; weights are powers of 1/2^n; hashless (the decoder rescans the already-decoded data for each model at every bit, like Crinkler's TINYHEADER), so slow but nearly memory-free. [doc] — [oneKpaq README](https://github.com/temisu/oneKpaq)
- Decompressor sizes (x86-32): 128 bytes single-section small decoder, 150 multi-section small, 143 single fast, 165 multi fast; +12 bytes setup when freestanding. [doc] — [oneKpaq README](https://github.com/temisu/oneKpaq)
- Author's belief: within 1-3% of Crinkler's ratio; explicitly not claimed better. Design goal: decompression under 10 seconds; compressor search levels take minutes, hours or a day. [author claim, not a benchmark] — [oneKpaq README](https://github.com/temisu/oneKpaq)
- Implementation detail: per model the decoder accumulates count pairs by scanning for mask matches, halving one count and decrementing/adjusting the other on each hit, then folds each model in with an x87 divide; a single global `shift` byte tuned by the compressor rescales counts. [src] — [onekpaq_decompressor32.asm](https://github.com/temisu/oneKpaq/blob/master/onekpaq_decompressor32.asm)

ZX0 and relatives
- ZX0 v2: optimal-parse LZ with three block types (literals, copy from last offset, copy from new offset), interlaced Elias gamma for lengths and offset MSB, 7-bit offset LSB; no entropy coder. Z80 decompressors: 68 bytes (standard), 126 (turbo), 187 (fast), 673 (mega). ZX1 trades about 1.5% ratio for about 15% speed. [doc] — [ZX0 README](https://github.com/einar-saukas/ZX0)

squishy (Logicoma)
- Logicoma's 64k executable compressor, developed since 2016, "much heavier compression engine" than the 1k/4k/8k tools; contains two compressors, both with statistical components. [author slides, seen only via search snippet] — [ferris, 64k compression slides](https://docs.google.com/presentation/d/1R5rUtGlJdMhkZoLYLzVKF4iV__APYYpxRoowaX8_anQ/export?format=pdf)
- Generally produces smaller files than kkrunchy but is significantly slower. [3rd, no numbers] — [64k-scene resources](https://64k-scene.github.io/resources.html)
- ferris notes squishy's decompressor stub is itself compressed by a small first-stage LZ unpacker. [author] — [ferris: C64 4k intro packer deep dive](https://yupferris.github.io/blog/2020/08/31/c64-4k-intro-packer-deep-dive)

### Inferences
- Staged decompression (squishy; kkrunchy stores its 900-byte filter compressed) is directly relevant to a 1,016-byte unpacker: a 130-250 byte LZ/bit-coder first stage (upkr class) that unpacks the CM unpacker could recover a few hundred bytes if the CM unpacker compresses by 35-45%, which is typical for code under upkr/Shrinkler-class packers. Break-even depends on the AArch64 size of the first stage; upkr's ARM32 unpacker exists in source but its byte size was not confirmed here.
- oneKpaq and Crinkler TINYHEADER show that the hash table, checksums and counter cells can be removed from the decoder entirely when O(n^2) time is acceptable. At 20 KB x 8 bits x about 10 models x a 20 KB scan per model this is roughly 3x10^10 byte comparisons, which is beyond "about a second" on a Pi-class core, so the hashless design does not fit this target without restricting the scan.
- Relative to LZMA: the only measured data point collected is Crinkler at 16.6% smaller than 7z LZMA on a 9.8 KB x86 image (3,652 vs 4,380). Shrinkler/upkr are generally regarded as LZMA-class (adaptive binary contexts over an LZ parse, simpler context set than LZMA), so a searched CM should be expected to beat them by a low-double-digit percentage on code.

### Gaps
- Measured byte sizes of upkr's ARM32, ARMv6-M and RISC-V unpackers are not stated in the README; the Makefile has a `sizes` target but I did not build it. From memory they are in the 100-200 byte range, unverified.
- No sourced numbers obtained in this session for Exomizer, aPLib, LZSA or ZX7 decompressor sizes or ratios (the ZX0 README only links an external comparison). From memory: ZX7 standard Z80 decoder 69 bytes; LZSA2 and aPLib sit between ZX7 and ZX0 in ratio; all are pure LZ and all lose clearly to Shrinkler/upkr — unverified here.
- squishy's actual model (contexts, mixer, x86 filter) could not be read: the slide PDF export failed to download. Nothing specific about it should be asserted.
- I found no demoscene packer with an AArch64-specific model or an AArch64-native context-mixing decompressor. upkr (generic, with parity contexts) is the only one found that ships ARM/RISC-V unpackers. Absence of evidence after a short search, not proof of absence.
- Shrinkler vs LZMA/xz measured comparison: none found in the README.

## 4. PAQ/lpaq/ZPAQ/paq8px: executable models, SSE/APM, 2-layer mixing, state machines vs probability+count, indirect contexts

### Takeaway
The PAQ-family components the user's design does not have are: (1) indirect modelling — context maps to a 1-byte bit-history state, and an adaptive table maps state to probability; (2) more than one mixer input per context (confidence/run/determinism inputs in addition to stretch(p)); (3) several mixer weight-set selectors combined by a second mixer layer; (4) APM/SSE stages on the final probability. Published evidence says (1) is a clear win (about 5% on a mixed corpus at order 3); the size of the others on sub-32 KB inputs is not documented anywhere I could find, and the Crinkler-vs-paq8l gap of 3.6% bounds how much all of them together bought over a very crude model on one 9.8 KB x86 image.

### Cited Findings

Counters: direct (probability + count) vs indirect (bit-history state)
- Direct adaptive-rate counter as used in ZPAQ CM: `p += (bit - p) / (count + 1.5)` with count capped at a configurable LIMIT (4..1020); "a large LIMIT works best for stationary data, a smaller LIMIT works better for mixed data". ZPAQ packs a 22-bit prediction and a 10-bit count in 32 bits. — [Mahoney, DCE](https://mattmahoney.net/dc/dce.html)
- Indirect model: the context selects a 1-byte bit history (state encoding n0, n1 and the last bit; 219 reachable states in ZPAQ), and a second adaptive table maps the state to a probability, initialised to (n1+0.5)/(n0+n1+1) and trained at a fixed rate of 1/4096 of the error. Nonstationary discount: when one count is large and the other is incremented, the larger is reduced (to at most 7 in the regime described). — [Mahoney, DCE](https://mattmahoney.net/dc/dce.html)
- Measured benefit: order-3 indirect vs direct on the Calgary corpus, same 2^28 table: 964,942 vs 1,017,354 bytes (5.2% smaller), and the indirect cell is 1 byte instead of 4. — [Mahoney, DCE](https://mattmahoney.net/dc/dce.html)
- Indirect tables use an 8-bit checksum per nibble-aligned bucket (15 bit-history slots per bucket in ZPAQ) to detect collisions; about 1.2% of collisions go undetected "with a very small effect on compression". Crinkler-style tables have none. — [Mahoney, DCE](https://mattmahoney.net/dc/dce.html)

Mixing
- Logistic mixing: p = squash(sum w_i * stretch(p_i)); update w_i += lr * (y - p) * stretch(p_i), lr typically around 0.01 (ZPAQ range 1/4096..1/16); weights may be negative; the weight set can be selected by a small context (e.g. order 0). Mattern (2012) showed this minimises KL divergence/coding cost under a geometric-mixture view. — [Mahoney, DCE](https://mattmahoney.net/dc/dce.html)
- Two-layer mixing in practice: ZPAQ max config runs two mixers with different selector contexts into a context-free MIX2, followed by SSE stages. — [Mahoney, DCE](https://mattmahoney.net/dc/dce.html)
- paq8px's x86 model alone declares 6 mixer weight-set selectors with 1024, 1024, 1024, 8192, 8192, 8192 contexts (27,648 total), all derived from decoded instruction state, feeding the shared final mixer layer. — [paq8px ExeModel.hpp](https://github.com/hxim/paq8px/blob/master/src/model/ExeModel.hpp)

SSE/APM
- An APM maps (small context, quantised stretch(p)) to a refined probability; input quantised to typically 32 or 64 buckets, sometimes with interpolation between the two nearest buckets (ZPAQ clamps the stretched input, uses its low 6 bits as the interpolation weight and updates by a user-set fraction); on update the bucket(s) typically move about 1% towards the outcome. PAQ2 used 64 buckets without interpolation, PAQ3 32 with interpolation. — [Mahoney, DCE](https://mattmahoney.net/dc/dce.html)
- No numeric gain for SSE is given in DCE, and none specifically for small inputs. — [Mahoney, DCE](https://mattmahoney.net/dc/dce.html)

Match model
- Standard form: find the most recent occurrence of the order-6..8 context hash, predict the next bit of the byte that followed, with strength growing with match length (DCE gives probability 1 - 1/(8L) that the next bit repeats for a match of L bytes); the match hash table is typically 1/4 the size of the history buffer. — [Mahoney, DCE](https://mattmahoney.net/dc/dce.html)

Executable-specific models
- PAQ6 added an x86 jump/call address model; PAQ8A replaced it with the E8/E9 relative-to-absolute pre-transform. — [Mahoney, DCE](https://mattmahoney.net/dc/dce.html)
- paq8px ExeModel (current): a full x86/x64 instruction decoder runs inside the predictor (state machine: Start, prefixes, opcode maps including 0F38/0F3A, ReadModRM, ReadSIB, Read8/16/32 for displacement and immediates, Error). Decoded fields per instruction: prefix, opcode, ModRM, SIB, REX, flags, size and an operand-type "category". It keeps a cache of the last 32 decoded instructions (`CacheSize = 32`), an opcode mask and a category mask history, and requires 8 consecutive valid instructions before treating data as code. Predictors: 20 hashed contexts (`nCM1 = 10`, `nCM2 = 10`) in a ContextMap2 plus one IndirectMap, producing 142 mixer inputs — about 7 mixer inputs per context (prediction, run statistics and byte-history inputs), not one. The class comment summarises the sparse contexts as built from prefixes, opcode, ModRM Mod and R/M fields and SIB scale. — [paq8px ExeModel.hpp](https://github.com/hxim/paq8px/blob/master/src/model/ExeModel.hpp)
- A paq8pxv fork lists an ARM executable transform among its detected types (no numbers found). — [kaitz/paq8pxv](https://github.com/kaitz/paq8pxv)
- Crinkler as seen by Mahoney: "PAQ1-style linear mixing with sparse models and static weights tuned by the compressor", no collision detection, 8-bit counter pairs. — [Mahoney, DCE](https://mattmahoney.net/dc/dce.html)

Measured small-input comparison across model sophistication
- 9,796-byte x86 image: Crinkler (static linear mix of 14-20 count-pair models, per-part) 3,652; paq8l (hundreds of inputs, indirect states, NN mixer, SSE, x86 model) 3,521, a 3.6% difference. — [code4k](https://code4k.blogspot.com/2010/12/crinkler-secrets-4k-intro-executable.html)
- kkrunchy's PAQ7-derived model vs a "paq8l-light" variant without filters: reader-reported 0.6% difference. [reader comment, weak] — [ryg](https://fgiesen.wordpress.com/2011/01/24/x86-code-compression-in-kkrunchy/)

### Inferences
- Feature gap list against the user's coder (12-bit probability + 4-bit count per cell, one stretch input per model, one mixer layer with weight sets keyed by bit position and byte position):
  1. Indirect bit-history path. Cheapest form for a size-coded unpacker: keep the direct cell, and add a tiny per-model table indexed by the cell's (count, quantised p) or by a 2-count pair that outputs a learned probability or a learned confidence. This is what the "boost" approximates statically in Crinkler and what StateMap does adaptively in lpaq/paq8.
  2. Extra mixer inputs per context expressing confidence: paq8px's ContextMap2 gives about 7 inputs per context. The low-cost subset is a second input that is nonzero only when the context is deterministic so far (only one bit value seen), scaled by count. With 4-bit counts the user already stores what is needed.
  3. Mixer selector diversity: the user selects weights by bit position and byte phase only. paq8px selects by decoded instruction state (opcode class etc.). For AArch64 a natural selector is the instruction class from the previous instruction's top byte or the already-decoded top bits of the current instruction (for little-endian A64 the opcode-bearing byte is byte 3, decoded last unless the transform reorders bytes — see section 5 inference).
  4. One APM on the final probability keyed by (byte phase, bits so far) or by order-1; DCE gives no small-file figure, and each APM costs roughly 60-100 bytes of AArch64 decoder; expected gain on 20 KB is uncertain and may be under 1%.
  5. A 2-layer mixer: most likely the worst gain-per-decoder-byte of the list at this size, since learned weights have few bits (164 K coded bits total) to converge.
- The 5.2% indirect-vs-direct figure is for text-heavy data at order 3 with 268 MB tables; it shows direction, not magnitude, for 20 KB of code.
- The fact that paq8l with a dedicated x86 model only beat Crinkler by 3.6% suggests diminishing returns from generic PAQ machinery; the remaining headroom for the user is more likely in ISA-specific contexts (section 5) than in more stages.

### Gaps
- lpaq1's exact structure (orders 1-4, 6 plus word and match model, 7 mixer inputs, weight set selected by the partial byte, nibble-bucketed checksummed hash tables, two APMs on order-1 and hashed order-3 averaged with the mixer output) is recalled from memory; `lpaq1.c` returned 404 in this session, so treat that description as unverified.
- No published ablation was found for SSE/APM or 2-layer mixing on inputs under 32 KB. All gain statements for those on small inputs are inference.
- paq8px ExeModel function bodies (the exact hash composition of the 20 contexts and which state feeds each of the 6 mixer selectors) were not read; only the header. cmix reuses paq8-family exe modelling as far as I recall, unverified.
- No encode.su thread with ARM64-specific context-model results was found by search (site search was not directly possible).

## 5. AArch64 / fixed-width RISC code compression: filters, field-wise models, research compressors

### Takeaway
Public, measured results for AArch64-specific statistical modelling are almost absent; what exists is (a) BCJ-style filters in xz/7-Zip that convert only BL and ADRP to absolute form, with gains stated qualitatively or as about 5% on a kernel, and (b) older academic "code compression" work on ARM/MIPS (SAMC, split-stream Huffman) that reaches 45-55% under random-access constraints that do not apply here. Field-wise instruction-aware context mixing for A64 appears to be unpublished territory, so the user's own experiments are the state of the art for this niche.

### Cited Findings

ARM64 BCJ filter (xz 5.4.0, 2022; 7-Zip 23.00, 2023; Linux kernel xz 2024)
- Converts "ARM64 relative addresses in the BL and ADRP immediates to absolute values to increase redundancy". BL: full 26-bit immediate (+-128 MiB) converted. ADRP: only values within +-512 MiB converted, to limit false positives in non-code data. — [xz arm64.c](https://github.com/tukaani-project/xz/blob/master/src/liblzma/simple/arm64.c)
- Negative result stated in the source: "Converting B or ADR instructions was also tested but it's not useful. A majority of the jumps for the B instruction are very small (+/- 0xFF). These are typical for loops and if-statements. Encoding them to their absolute address reduces redundancy since many of the small relative jump values are repeated, but very few of the absolute addresses are." — [xz arm64.c](https://github.com/tukaani-project/xz/blob/master/src/liblzma/simple/arm64.c)
- "The positive effect of ADRP conversion is smaller than that of BL." No measured ratios in the source. — [xz arm64.c](https://github.com/tukaani-project/xz/blob/master/src/liblzma/simple/arm64.c)
- Kernel patch series adding ARM64 and RISC-V BCJ filters to the in-kernel xz mentions a kernel size effect of about 5% versus unfiltered xz; the search snippet does not make clear which architecture the figure belongs to. — [LKML: xz: Add ARM64 BCJ filter](https://lore.kernel.org/lkml/20240320183846.19475-9-lasse.collin@tukaani.org/), [LKML: adjust arch-specific options](https://lkml.iu.edu/hypermail/linux/kernel/2403.2/04262.html)
- 7-Zip 23.00 added an ARM64 filter and automatic per-file filter selection; release notes give no percentage. — [ghacks on 7-Zip 23.00](https://www.ghacks.net/2023/05/08/7-zip-23-00-beta-improves-executable-compressing/)

Academic code compression (older; x86 and embedded RISC)
- PPMexe (Drinić, Kirovski, Vo; DCC 2002, ACM TOPLAS 2007): PPM plus two pre-passes — instruction rescheduling to improve prediction, and heuristic partitioning of the binary into streams with high autocorrelation — plus a supersymbol alphabet; x86 binaries 18-24% smaller than PPMD (journal abstract; the 2002 conference abstract says 16-23%). Measured on large applications, not small ones. — [ACM TOPLAS record](https://api.crossref.org/works/10.1145%2F1180475.1180478), [CiNii record](https://cir.nii.ac.jp/crid/1363388844398900608?lang=en)
- SAMC (Lekatsas and Wolf, semi-adaptive Markov + arithmetic coding, per-field bit models for RISC): about 55% compression ratio on ARM, as cited by a later ARM7 paper. Huffman-based split-field schemes: 45% on ARM and 42% on MIPS including decoder-table overhead; IBM CCRP baseline 73% on MIPS. These systems require block-level random access for execute-in-place, which costs ratio. [secondary citations, older (1990s-2000s)] — [Code compression for ARM7 embedded systems](https://www.academia.edu/89097939/Code_compression_for_ARM7_embedded_systems), [Huffman based code compression techniques](https://www.academia.edu/78217846/Huffman_based_code_compression_techniques_for_embedded_processors), [KIT thesis](https://publikationen.bibliothek.kit.edu/1000017922/1319910)

Demoscene precedent for alignment-aware contexts on fixed/aligned ISAs
- Shrinkler's 2-way parity context for 16-bit-aligned 68k and upkr's `-p 2` / `-p 4` parity contexts are the only ISA-shape features in those packers. — [Shrinkler LZEncoder.h](https://github.com/askeksa/Shrinkler/blob/master/cruncher/LZEncoder.h), [upkr README](https://github.com/exoticorn/upkr)

### Inferences
- The xz negative result on B/ADR is a property of LZ matching (wants repeated byte strings) and should be re-tested rather than assumed for a context mixer: a CM can exploit either form. For BL the absolute form is still expected to win because a call target then correlates with nothing but itself (same bytes for every call to one function), which sparse and match models pick up; for conditional branches and B the relative form keeps small, repeated values. This matches Crinkler/kkrunchy practice (calls only).
- A64-specific modelling options not found in any published packer, listed for the synthesis as untested ideas grounded in the cited x86 work:
  - Byte order within the word: A64 is little-endian, so the opcode-bearing byte (bits 31..24) is decoded last in natural order. Decoding it first (byte-reversing each instruction word as a pre-transform, a 3-instruction de-transform using REV) lets the other three bytes be conditioned on the instruction class, mirroring ryg's observation that opcode/ModRM drive everything else. The user's sparse search can then pick "byte +1/+2/+3 of the current word" as contexts.
  - Field-aligned contexts instead of byte-aligned: Rd (bits 4..0), Rn (9..5), Rm (20..16) and imm12 (21..10) straddle byte boundaries, so byte-hashed contexts split registers across cells. Contexts built from the previous instruction's Rd, or from "same field of instruction -1/-2", need bit-field extraction of a 32-bit word rather than a byte mask. This is the A64 analogue of disfilter's per-field streams and of paq8px's Mod/R/M contexts.
  - Mixer weight-set selection by instruction class (top bits of the word, once decoded first) in addition to bit and byte position; analogue of paq8px's six instruction-state mixer selectors.
  - BL targets: absolute conversion, optionally an MRU cache index as in kkrunchy (70-80% hit rates reported on x86).
  - ADRP+ADD/LDR pairs and literal references: absolute conversion of ADRP had a smaller effect than BL in xz; in a 20 KB single-page-ish binary most ADRP immediates are 0 or 1 and already cheap.
- PPMexe's "instruction rescheduling" (reordering independent instructions to improve predictability) and Crinkler's hunk reordering are both layout transforms that cost zero decoder bytes; for hand-written AArch64 assembly the equivalents are function ordering, consistent register allocation conventions and canonical instruction ordering in prologues/epilogues.

### Gaps
- No published bits-per-instruction figures for context-mixing compression of AArch64 code were found. No paper or forum result on field-wise A64 models was found.
- No measured before/after percentages for the xz or 7-Zip ARM64 filter on user-space AArch64 binaries were retrieved (LKML page returned 403; only a search snippet with "about 5%" was seen).
- Zstd and Brotli: no ARM64 BCJ-style filter or ARM64-specific dictionary result was found in this session; I did not find evidence either way and did not search specifically enough to assert absence. From memory zstd has no built-in BCJ filters, unverified.
- BCJ2-style multi-stream split for ARM64 (separate stream for call targets) in 7-Zip: not found; from memory BCJ2 remains x86-only, unverified.
- RISC-V: xz 5.6 and the kernel gained a RISC-V BCJ filter (seen in the same LKML series title), details and numbers not retrieved.

## 6. Achievable bits per byte for well-modelled machine code of this size class; headroom over 3.60 bpb

### Takeaway
The only directly comparable measured figures found are for x86: about 2.9-3.0 bpb for a 9.8 KB intro image under Crinkler/paq8l, with LZMA at 3.58 bpb on the same file. The user's 3.60 bpb on AArch64 is numerically where LZMA sits on that x86 sample, but the two are not comparable across ISAs or content mixes, so no sourced A64 target exists; reported technique gains suggest single-digit to low-double-digit percentage headroom from transforms and layout rather than from heavier modelling.

### Cited Findings
- x86 4k intro image, 9,796 bytes (code + data + music/shader content): Crinkler 3,652 bytes = 37.3% = 2.98 bpb; paq8l 3,521 = 35.9% = 2.88 bpb; LZMA 4,380 = 44.7% = 3.58 bpb; Deflate 4,526 = 46.2% = 3.70 bpb. [measured, 2010, one file] — [code4k](https://code4k.blogspot.com/2010/12/crinkler-secrets-4k-intro-executable.html)
- Reported incremental gains for individual techniques (all x86):
  - call relative-to-absolute: about 10% of final size (kkrunchy, 64k-class code) — [ryg](https://fgiesen.wordpress.com/2011/01/24/x86-code-compression-in-kkrunchy/); about 1.2% net ("up to about 50 bytes" on 4k, after 20 bytes of detransform) in Crinkler — [Crinkler manual](https://github.com/runestubbe/Crinkler/blob/master/doc/manual.txt)
  - full instruction-field splitting plus call cache: about 20% total — [ryg](https://fgiesen.wordpress.com/2011/01/24/x86-code-compression-in-kkrunchy/)
  - separate models and counter reset per part: 2-4%; data reordering: about 100 bytes on 4k (about 2.5%); deterministic boost: 1-2% — [code4k](https://code4k.blogspot.com/2010/12/crinkler-secrets-4k-intro-executable.html)
  - hash-size search: a few bytes; VERYSLOW model search over SLOW: a few bytes — [Crinkler manual](https://github.com/runestubbe/Crinkler/blob/master/doc/manual.txt)
  - instruction rescheduling + stream partitioning on top of PPM: 18-24% vs PPMD on large x86 binaries — [PPMexe, TOPLAS 2007](https://api.crossref.org/works/10.1145%2F1180475.1180478)
- Older ARM figures under random-access constraints: SAMC about 55%, split-field Huffman 45% (4.4 and 3.6 bpb), not comparable to a whole-image adaptive CM. — [ARM7 paper](https://www.academia.edu/89097939/Code_compression_for_ARM7_embedded_systems), [Huffman paper](https://www.academia.edu/78217846/Huffman_based_code_compression_techniques_for_embedded_processors)
- Decompressor cost reference points on native CPUs: Crinkler 4k about 210-220 bytes x86 (432 with PE header/imports) — [code4k](https://code4k.blogspot.com/2010/12/crinkler-secrets-4k-intro-executable.html); oneKpaq 128-165 bytes x86 — [oneKpaq README](https://github.com/temisu/oneKpaq); kkrunchy LZ about 300 bytes, kkrunchy CM about 1.5 KB plus 900-byte filter — [ryg](https://fgiesen.wordpress.com/2011/01/24/x86-code-compression-in-kkrunchy/); Shrinkler Amiga stubs 180-244 bytes — [Shrinkler repo](https://github.com/askeksa/Shrinkler); ZX0 68 bytes Z80 (LZ only) — [ZX0 README](https://github.com/einar-saukas/ZX0).

### Inferences
- The user's unpacker (1,016 bytes) is closer to kkrunchy's CM depacker (about 1.5 KB x86, learned NN mixer) than to Crinkler's (about 215 bytes x86, static weights). Crinkler-class decoders are small because they have no stretch/squash tables, no mixer weights or update, no checksums, and 2-byte cells; on AArch64 with 4-byte instructions a Crinkler-equivalent loop would be roughly 55-70 instructions = 220-280 bytes (my estimate from the instruction count of `header30.asm`'s model loop and coder, not a measurement). The relevant trade for the user is therefore total = data + unpacker: a learned mixer must buy more than about 700 bytes of data (7.6% of 9,213) over a static-weight count-domain mixer to justify its decoder, or the unpacker must itself be packed by a small first stage.
- Density argument (not sourced, flagged as reasoning): A64 code carries less information per byte than x86 (fixed 4-byte words, many constant or near-constant bit fields), so a well-fitted model should reach fewer bits per byte on pure A64 code than on pure x86 code. But the user's 20,464 bytes include a 1.5 KB bitmap font and tables that are near-incompressible by code models; if the font costs about 5-6 bpb it alone accounts for roughly 1,000 of the 9,213 bytes, leaving the code near 3.4 bpb = about 13.6 bits per instruction. Whether 11-12 bits per instruction is reachable is not answerable from published data.
- Summing independent reported gains is not valid (they overlap), but a defensible ordering of expected payoff for this target is: per-part model sets with reset (2-4% reported) and word-byte reordering/field contexts (unmeasured, the A64 analogue of the 10% "everything except calls" half of disfilter), then BL absolute conversion (1-10% reported on x86 depending on call density), layout search (about 2%), deterministic-context confidence input (1-2%), then APM/2-layer (unquantified). That places plausible total headroom at roughly 5-12% of 9,213 bytes (about 450-1,100 bytes) — an estimate assembled from x86 reports, not a measured A64 result.

### Gaps
- No published bpb figure for context-mixed AArch64 code of any size was found; the headroom estimate above cannot be validated against literature.
- No per-content-type breakdown (code vs font vs strings) exists for the target in public sources, naturally; the per-part split of the 9,213 bytes should be measured locally (the coder's per-byte cost heatmap, as upkr's `--heatmap` and Crinkler's HTML report do) before choosing among the options.
- Typical ratios for recent 4k intros (2020s) were not collected; the single 2010 data point is all that was sourced.
