# Procedural data, fonts, tables and text in very few bytes (state of knowledge, November 2026)

Note on evidence. Web search returned little demoscene-specific material on font storage (no pouet/sizecoding.org/in4k page on fonts surfaced). To fill the gap I ran local measurements on the font found in `/home/claude/projects/pi5-llm-terminal/src/font.inc` (Spleen 8x16, glyphs 32..126, 1,520 bytes, which matches the brief) and on two small public fonts. These are marked **[measured here]**. They are ideal arithmetic-code lengths from a floating-point Python model, cold start, with no decoder-code cost included, so they are lower bounds on real packed size, not packer output. Scripts: `/tmp/fontexp/exp.py`, `exp2.py`, `exp3.py` (scratch, not saved in the repo).

## 1. How do 1k/4k/8k/64k productions store or generate fonts?

### Takeaway
No demoscene write-up with bytes-per-glyph figures for a full ASCII font was found; the documented practice on PC is to borrow the font from the platform (BIOS ROM font, Windows GDI). On this specific 8x16 font, measurement shows the bitmap already models down to about 365 to 435 bytes (3.8 to 4.6 bytes per glyph), so re-layouts (column-major, row planes, XOR delta, row trimming) and "thin skeleton plus bold pass" gain little or lose; only a much smaller base font (4x6, 5x7) or a 2D pixel model moves the number materially.

### Cited Findings
Platform fonts and published small encodings
- DOS size-coders get glyph bitmaps from the video BIOS instead of storing them: INT 10h AX=1130h returns a pointer to the ROM font (BH selects 8x14, 8x8, 8x16), and the 256-glyph map can be copied from that address — [OSDev VGA Fonts](https://OSDev.org/VGA_Fonts), [fysnet font page](https://www.fysnet.net/font.htm)
- Windows intros can ask the OS for glyphs: `wglUseFontBitmaps` builds one display list per glyph from a GDI font, each a single `glBitmap` call — [Microsoft docs](https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-wglusefontbitmapsw)
- Column-palette font: a 4x8 font for 64 characters stored as four 4-bit indices per glyph into a table of 16 one-byte column patterns: 128 bytes of glyphs plus 16 bytes of patterns, 144 bytes total (2 bytes per glyph). The author needed three iterations to choose the 16 patterns. Variable-length coding of the indices was judged not worth its decoder — [Hackaday, "Character generation in 144 bytes"](https://hackaday.com/2016/12/15/character-generation-in-144-bytes)
- From the same discussion: a 3x5 font needs 15 bits, so 2 bytes per glyph with no table; one project used a 3x5 font of 40 characters in 80 bytes with about 50 bytes of decode and output code and found it "readable but less pleasing than 4x8"; a plain 4x8 bitmap of the 94 printable glyphs is about 376 bytes — [Hackaday comments](https://hackaday.com/2016/12/15/character-generation-in-144-bytes)
- Hershey stroke fonts: the compact "Hurt" encoding uses one printable ASCII character per coordinate (so two bytes per vertex), with an explicit glyph length and left/right margins per glyph; it covers coordinates -49..44 only — [circuitousroot, Hershey encoding comparison](https://circuitousroot.com/oldstuff/hershey/encoding-comparison/index.html), [hershey font format](https://coolbutuseless.github.io/package/hershey/articles/hershey-font-format.html)
- KiCad-style stroke font (Hershey-derived): per glyph, two width bytes, then byte pairs for stroke coordinates, offset by 82 ('R'), with a pen-up marker — [Racket strokefont docs](https://docs.racket-lang.org/strokefont/index.html)
- Scale2x rule, for a centre pixel E with neighbours B (up), D (left), F (right), H (down): if B != H and D != F then E0 = (D==B ? D : E), E1 = (B==F ? F : E), E2 = (D==H ? D : E), E3 = (H==F ? F : E), else all four = E — [scale2x.it algorithm](https://www.scale2x.it/algorithm)
- General 4k advice on pouet: experiment with data layout (splitting interleaved lists into one list per field "sometimes compresses smaller"), and read the Crinkler report to find data blobs that cost more than expected — [pouet "Help with 4k"](https://www.pouet.net/topic.php?page=1&which=9195), [pouet "how to decrease size of 4kb intro"](https://pouet.net/topic.php?page=1&which=6751)
- Bitmap font compression gets less effective as glyphs get smaller; a Group-5-style 2D coder reaches over 10:1 only at very large point sizes — [bitbank blog, 2025](https://bitbanksoftware.blogspot.com/2025/07/building-better-bitmap-font-system.html)

Measured on the Spleen 8x16 font, 95 glyphs, 1,520 bytes **[measured here]**; font source [fcambus/spleen](https://github.com/fcambus/spleen)
- Structure: 2,769 of 12,160 pixels set (22.8%); rows 0 and 15 are blank in every glyph; only 45 distinct row bytes occur; order-0 byte entropy 587 bytes; 607 vertical row runs (6.39 per glyph).
- Layout versus a generic LZ coder (zlib -9 without header / raw LZMA2 / bzip2): row-major glyph by glyph 500 / 501 / 562; row planes (row r of all glyphs) 527 / 516 / 627; column-major 16-bit columns 681 / 674 / 744; vertical XOR delta 606 / 590 / 665. The existing row-major order is the best of the four; column-major is 36% worse.
- Dropping the two always-blank rows (8x14 stored): zlib 490 versus 500; under a mixed 2D model 372 versus 377. About 5 to 10 bytes.
- Row dictionary (6-bit index into 45 row patterns): 1,140 + 45 bytes before entropy coding. Row-run tokens (pattern, repeat count): 107 distinct tokens, order-0 entropy 421 bytes plus the token table. Neither beats a context model on the raw rows.
- Column palette as in the Hackaday scheme does not transfer: this font has 146 distinct 16-bit columns (292-byte table, plus 529 bytes of order-0 index entropy).
- "Skeleton plus bold pass": 81 of 95 glyphs equal a thinner bitmap OR-ed with itself shifted right one pixel (exceptions: `$ & 1 @ M N Q V W ^ m v w ~`). Storing the eroded bitmap: with a single 4-pixel context 459 bytes versus 590 (big gain for a weak model); with a mixed 2D model 355 versus 377, and 344 versus 365 with row-history contexts (about 20 bytes, before the 14 exceptions and the dilation code).

Measured on smaller base fonts, 95 glyphs **[measured here]**
- X11 5x7 (from the [u8g2 BDF collection](https://github.com/olikraus/u8g2/tree/master/tools/font/bdf)): 416 bytes bit-packed (4.38 per glyph); zlib 325; mixed 2D context model 242 to 245 bytes (about 2.6 per glyph).
- Tom Thumb in a 4x6 cell ([BDF from Robey Pointer](https://robey.lag.net/2010/01/23/tiny-monospace-font.html)): 285 bytes bit-packed (3.0 per glyph); zlib 251; mixed 2D context model 176 to 181 bytes (about 1.9 per glyph).

### Inferences
- Bytes per glyph, same 95 glyphs, best model in each case: 8x16 Spleen about 3.8 to 4.0; 5x7 about 2.6; 4x6 about 1.9. Against the 543 bytes the font costs today, a 5x7 base could save about 300 bytes of data and a 4x6 base about 365, before upscaling code. Against a well-tuned model on the present font (365 to 435) the saving shrinks to 120 to 250 bytes.
- An exact 2x integer upscale to 8x16 needs a 4x8 source cell, that is 3 usable columns plus a gap: Tom Thumb class. Scale2x only rounds diagonals; it adds no detail, so M, W, m, w, @, & stay at 3-pixel-wide legibility on screen. A 5x7 source does not map to 8x16 by an integer factor (5 to 8 is 1.6x), so it needs a non-uniform rule (for example a 7-wide bold pass: 5 columns to 6 with dilation, plus vertical doubling of 7 rows to 14); the result would look like a doubled-height 5x7 terminal font, readable but visibly cruder than Spleen.
- Stroke fonts are unlikely to win here. At two bytes per vertex (Hurt) or even one byte per vertex on a 4-bit grid, a typical glyph of 5 to 10 vertices costs 5 to 10 bytes raw, more than the 3.8 to 4.6 bytes per glyph the bitmap already achieves after modelling, and a line rasteriser with 2-pixel pen adds code. Stroke fonts pay off when glyphs must scale to many sizes, which the existing bitmap scaler already handles.
- Row trimming, column-major order, bit-plane order and XOR delta are not worth pursuing for this font; the measurements show losses or single-digit gains.
- The eroded-skeleton trick is only worthwhile if the packer's model stays weak (order-N byte contexts); a 2D model captures the same redundancy.

### Gaps
- No pouet, sizecoding.org or in4k page describing font storage in 4k/8k/64k intros was retrieved; searches returned generic results. Claims such as "64k intros ship a vector font or use the OS font" are common knowledge in the scene but are unsourced here.
- No sourced bytes-per-glyph figure for Hershey Simplex or for segment/turtle fonts was found. My recollection that the Hershey Simplex ASCII set averages roughly 10 to 20 vertices per glyph is unverified.
- No published measurement of Scale2x/EPX applied to fonts, and no readability study of upscaled 4x6 or 5x7 fonts, was found. Readability statements above are judgement.
- Symmetry coding (left-right mirror for A, H, M, O, T, U, V, W, X, Y and similar) was not measured.

## 2. Smallest readable complete ASCII fonts; any 8x16 font designed for compressibility?

### Takeaway
The floor for a complete, legible ASCII font is about 2 bytes per glyph raw (3x5, 15 bits), with 4x6 at 3 bytes and 5x7 at 4.4 bytes; context modelling cuts each by a further 35 to 40%. No 8x16 font designed for compressibility was found.

### Cited Findings
- Tom Thumb: derived from Brian Swetland's 4x6 font (3x5 usable pixels) made for a Palm Pilot VT100 emulator; lowercase given a consistent mid-height one pixel shorter than uppercase; includes ASCII plus some Latin-1; licence MIT, later also CC0 or CC-BY 3.0 — [Robey Pointer, "A very tiny, monospace, bitmap font"](https://robey.lag.net/2010/01/23/tiny-monospace-font.html)
- A 3x5 glyph fits a 15- or 16-bit integer — [OSDev forum, "Smallest possible bitmap font"](https://f.osdev.org/viewtopic.php?p=156875); 3x5 judged readable but less pleasing than 4x8, with 4x5 or 4x6 suggested for legibility — [Hackaday comments](https://hackaday.com/2016/12/15/character-generation-in-144-bytes)
- The Linux kernel carries a 4x6 console font (`font_mini_4x6.c`) — [kernel source](https://android.googlesource.com/kernel/common/+/769d14abd35e0/lib/fonts/font_mini_4x6.c)
- Sizes for 95 glyphs **[measured here]**: 4x6 Tom Thumb 285 bytes raw, 176 to 181 modelled; X11 5x7 416 bytes raw, 242 to 245 modelled; Spleen 8x16 1,520 raw, 365 to 377 modelled.
- Spleen 8x16 uses only 45 distinct row patterns and two-pixel-wide strokes in 81 of 95 glyphs **[measured here]**, which is why it compresses to about a quarter of its raw size.

### Inferences
- Spleen is already a compression-friendly 8x16 design (few row patterns, long vertical runs, uniform stroke width), although it was not designed for that purpose. A redesign aimed at compressibility would push the same properties further: every glyph an exact dilation of a 7-wide skeleton (removing the 14 exceptions), fewer distinct row patterns, shared bowls and stems between b/d/p/q, n/h/m/u, c/e/o. Since glyph shapes may change, this is a free variable. The measurable ceiling is unknown; a guess of 10 to 20% below the present modelled size is an estimate, not a result.
- Because the brief allows different glyph shapes, hand-tuning individual glyphs to reduce model cost (a per-glyph "cost in bits" report from the packer, then redrawing the most expensive glyphs) is a low-risk route that keeps the look.

### Gaps
- No "font in N bytes" size-coding competition entry covering full printable ASCII was found.
- No published 8x16 font advertised as designed for compressibility was found; searches for unscii, Terminus and Spleen compressibility notes returned nothing relevant.

## 3. Could a 2D-context predictor inside the context-mixing packer beat generic byte contexts on the 1.5 KB font, and by how much?

### Takeaway
Yes, but modestly against a well-configured byte model: measured ideal sizes are about 365 to 377 bytes for a mix of five to eight small 2D pixel contexts versus 407 to 433 for mixed byte contexts, a gain of 30 to 70 bytes; against the 543 bytes the font costs today the gap is up to about 170 bytes, some of which a better byte-context setup (row position within glyph) would also recover. Literature gave mechanisms but no figures for images this small.

### Cited Findings
- JBIG predicts each pixel with an adaptive arithmetic coder from a fixed template of ten neighbouring pixels on the current and previous lines; JBIG2 enlarges the template (at higher cost) — [US patent 8,948,526 background](https://image-ppubs.uspto.gov/dirsearch-public/print/downloadPdf/8948526), [JBIG2 overview paper](https://ics.uci.edu/~dhirschb/class/267/papers/jbig2.pdf)
- JBIG2's text mode gets most of its gain from a symbol dictionary (code each distinct glyph once, then positions and indices), not from the pixel template; that mechanism does not help when every glyph is stored exactly once — [JBIG2 overview paper](https://ics.uci.edu/~dhirschb/class/267/papers/jbig2.pdf)
- The classic PAQ image model conditions on the pixels directly to the left and above — [arXiv 1305.5486](https://arxiv.org/pdf/1305.5486); paq8px selects specialised models by data type (JPEG, BMP, x86, text, structured binary) — [Mahoney, Data Compression Explained](https://mattmahoney.net/dc/dce.html)
- On small inputs the initial-count parameter of an adaptive bit predictor matters: it "only has a large effect when the data size is small (relative to the model size)" — [Mahoney, Data Compression Explained, sect. 4.1.2](https://mattmahoney.net/dc/dce.html)
- A 2020 survey of sparse binary image coding lists JBIG, JBIG2, PAQ-style context mixing and others, and reports JBIG and JBIG2 generic modes performing similarly — [arXiv 2010.13634](https://arxiv.org/pdf/2010.13634)

Measured on Spleen 8x16, 1,520 bytes, adaptive counts, cold start, ideal code length **[measured here]**
- Single context, no mixing: order-0 bit 1,154; (W, N) 697; 4 pixels (W, NW, N, NE) 586; 7 pixels 484; JBIG-like 3-line template (11 pixels, 437 contexts touched) 468; 6 pixels plus column number (249 contexts) 441; 4 pixels plus column 507; 4 pixels plus row 527; 4 pixels plus same pixel of previous glyph 547.
- Logistic mixing of six 2D models (4-pixel, 7-pixel, 4-pixel+column, 4-pixel+row, 4-pixel+previous glyph, 11-pixel template), weight set chosen by column: 377 bytes at the best learning rate (387 to 403 at others). Adding two "whole previous row(s) plus row so far" contexts: 365 bytes.
- Byte-oriented bitwise context mixing on the same data: orders 0 to 2 mixed, 433 bytes; orders 0 to 3 plus a (row-in-glyph, previous byte) context, 407 bytes.
- Reference points: zlib 500, raw LZMA 501; current cost inside the packed program 543 bytes (figure from the brief, not measured here).

### Inferences
- Order-N byte contexts are already a 2D model in one direction for a row-major 8-pixel-wide font: "previous byte" is the full row above. The pixel model adds partial-row conditioning and column awareness, hence the small gap (377 versus 407 to 433).
- The cheapest first step is likely a byte-context tweak, not a pixel model: add a context of (byte offset mod 16, previous byte) for the font region, or at minimum make sure order-1 and order-2 contexts are not polluted by code statistics when the font starts. The measured byte-model figures (407 to 433) are 110 to 135 bytes under the present 543.
- A pixel model in the unpacker costs decoder code in every packed byte's path: a region switch, a context hash from neighbouring bits and extra mixer inputs. An estimate of 60 to 150 bytes of uncompressed AArch64 unpacker code is a guess. Net gain over a tuned byte model is therefore probably between slightly negative and +50 bytes; over the present 543, plausibly +60 to +120 bytes. All of these are estimates built on the measured ideal sizes.
- No "previous glyph" context helped (547 versus 586 for the plain 4-pixel context, and it is dominated by richer local contexts), so reordering glyphs by similarity is unlikely to pay.

### Gaps
- No paper reporting JBIG/JBIG2 bit rates on images of about 12,000 pixels was found; the standards literature targets full pages, where learning cost is negligible.
- The contexts of paq8px's 1-bit image model were not retrieved (the fetch of Mahoney's book was truncated before the relevant chapter, and searches did not surface the source).
- Real packer figures require implementing the context in the project's `cmpack`; the numbers above are floating-point ideals with different counter and mixer details from the real packer.

## 4. Procedural generation of tables (palettes, sine, CRC, keyboard maps, hardware init)

### Takeaway
Colour ramps are the clearest win: a linear ramp is fully described by a start colour and a per-step delta (6 to 8 bytes instead of 48), and the project source read during this research already stores its palettes that way; cosine palettes need 12 parameters and a cosine, which is worse for monotone ramps. For the keyboard map and register tables no sourced figures were found, and at about 100 bytes the expected gains are small.

### Cited Findings
- Cosine palette: colour(t) = a + b·cos(2π(c·t + d)) with a, b, c, d RGB vectors, 12 scalars in total; one line of code; all such palettes share the same rhythm; c must be a multiple of 0.5 to cycle exactly. Example: a = b = (0.5, 0.5, 0.5), c = (1, 1, 1), d = (0.00, 0.33, 0.67) — [Inigo Quilez, "Palettes"](https://iquilezles.org/articles/palettes/)
- A tiny pseudo-random generator for 4k intros can be built from a rotate, an xor and an add with a fixed seed in the code — [Linux 4k intro coding (asm06)](https://ftp.icm.edu.pl/pub/demos/resources/in4k/linux_4k_intro_coding_asm06.pdf)
- Splitting interleaved records into one list per field sometimes compresses smaller (relevant to (register, value) tables: store all registers, then all values) — [pouet "Help with 4k"](https://www.pouet.net/topic.php?page=1&which=9195)
- In the project tree examined (`/home/claude/projects/pi5-llm-terminal/src/con.inc`), each palette is two 32-bit words, a top colour and a step subtracted once per glyph row 15 times (for example `0x70f4ff, 0x020700`); one palette is computed, and four entries occupy 32 bytes in total **[read here]**. This differs from the "three 16-entry ramps, 192 bytes" in the brief, which may describe another version.

### Inferences
- If the 192-byte ramps still exist in the target build, replacing them with start plus step saves about 170 bytes unpacked; the packed saving is smaller because a linear ramp is highly predictable to a context mixer with a delta-style context (estimate: tens of bytes, not 170).
- A US keyboard map is mostly regular: HID usage IDs 4..29 map to 'a'..'z' and 30..38 to '1'..'9' by adding a constant, so only the punctuation keys and the shifted digit row need literal bytes (about 21 unshifted/shifted punctuation pairs plus `!@#$%^&*()`). For PS/2-style scancodes the rows `qwertyuiop`, `asdfghjkl`, `zxcvbnm` are stored as strings. Either way the irreducible content is roughly 40 to 60 characters, against about 100 now; after packing, the saving is perhaps 10 to 30 bytes minus a few instructions. Unsourced estimate.
- CRC and sine tables are the textbook cases for generation (a CRC-32 table is 1,024 bytes from an 8-iteration shift/xor loop of a few instructions), but neither appears in the stated data inventory.
- Hardware init and firmware request templates: with only "small tables", loops or delta coding are unlikely to beat the packer; the cheap measures are field-wise ordering, zero-run friendly layout (tags, sizes, zero padding generated by code instead of stored), and reusing one mailbox buffer builder for all requests.

### Gaps
- No source quantifying savings from generated keyboard maps or init tables in intros was found.
- No measurement of the ramps or the scancode table in the target build was made; the keyboard table was not located in the files inspected.

## 5. Text storage: dictionary and packing schemes versus relying on the context-mixing packer

### Takeaway
For a few hundred bytes of mixed-case messages with format specifiers, leave the text as plain ASCII and let the context mixer handle it: measured cold-start modelling gives about 4.0 bits per character, while Z-machine-style 5-bit packing expands this kind of text, and digram coding ahead of the packer does not pay for its table. The classic schemes were designed for machines with no entropy coder.

### Cited Findings
- Z-machine text: 2-byte words holding three 5-bit Z-characters plus an end bit; three alphabets with shift characters 4 and 5; Z-characters 1 to 3 introduce abbreviations, up to 96 in version 3 and later; a character outside the alphabets costs four Z-characters (escape plus a 10-bit ZSCII code) — [Z-Machine Standards Document, section 3](https://inform-fiction.org/zmachine/standards/current/sect03.html)
- Level 9's A-code compressor searched all messages for common strings and substituted dictionary codes; reported results range from "about 50%" to "56 to 58% of the uncompressed size" — [intfiction.org, Specification of Level 9 A-Code](https://intfiction.org/t/specification-of-level-9-a-code/51478?page=3), [The Digital Antiquarian on Level 9](https://www.filfre.net/tag/level-9/?order=asc)
- Digram (byte-pair, "DTE") coding is dictionary coding with two-byte entries, used in several NES games and test ROMs, sometimes recursively; 6-bit fixed packing is quoted as a 20% reduction; the page gives no decoder sizes — [NESdev wiki, Text compression](http://www.nesdev.org/wiki/Text_compression)
- 4k practice: content kept as plain ASCII "crinkles away way better" than a pre-encoded binary form — [pouet "how to decrease size of 4kb intro"](https://pouet.net/topic.php?page=1&which=6751)

Measured on 1,183 bytes of string literals extracted from the project's assembler sources (error messages, labels, printf-style formats; 98 distinct byte values; a superset of the roughly 600 bytes in the brief) **[measured here]**
- zlib -9: 673 bytes (4.55 bits per character).
- Bitwise context mixing, cold start: order 0 only 776; orders 0 to 1 645; orders 0 to 2 602 (4.07 bpc); orders 0 to 3 592 (4.00 bpc); orders 0 to 4 590.
- Z-machine-style 5-bit packing with shifts: 1,746 Z-characters, 1,164 bytes, about the same as raw, because of capitals, digits, `%` formats and newlines.
- 6-bit packing: 888 bytes (not applicable anyway with 98 distinct symbols).
- Greedy byte-pair coding (pairs used at least 4 times): 698 bytes of text plus a 120-byte table; context mixing on the result gives 571 plus the 120-byte table, worse than 592 for mixing the plain text.

### Inferences
- Scaled to 600 bytes, the text probably costs about 300 to 330 bytes packed (4.0 to 4.4 bpc; smaller samples learn less). Pre-coding cannot beat that without a decoder, and each scheme's decoder (20 to 60 bytes of AArch64, estimate) erodes any gain.
- Savings are more likely from the text itself: shorter and more uniform wording, a shared vocabulary across messages (repeats are nearly free for order-3+ contexts), consistent message templates (`E01 ...`, `E02 ...`), lowercase where acceptable, and placing all strings contiguously so that text statistics are not interleaved with code.
- A text-oriented context in the packer (for example a word-prefix hash, or a model weight set selected by "inside the string region") is the analogue of the 2D font model; with orders 0 to 4 already giving 590 against 592 for orders 0 to 3, there is little left for higher orders at this size. A pre-trained English prior would help most but its table costs more than it saves.

### Gaps
- The exact 600-byte string set of the target build was not isolated; the sample includes strings from more than one program in the tree.
- No published comparison of dictionary pre-coding versus context mixing on sub-kilobyte text was found; the evidence here is my own measurement plus an anecdotal pouet remark.
- A widely repeated figure that Infocom abbreviations saved about a further 10% appeared in a search summary without a traceable primary source and is not relied on.

## 6. ROM or firmware-provided fonts and text on Raspberry Pi 5

### Takeaway
Nothing documented lets a bare-metal program borrow a font or text renderer on the Pi 5: the mailbox property interface has framebuffer, palette and cursor tags but no font, console or text tag, and the bootloader's HDMI diagnostics screen exposes no interface. The font has to ship in the image.

### Cited Findings
- The documented mailbox property tags cover firmware revision, board info, memory, clocks, power, voltage, temperature, memory allocation, EDID, and framebuffer control (allocate/release buffer, blank, physical/virtual size, depth, pixel order, alpha mode, pitch, virtual offset, overscan, palette, cursor info/state, gamma). No tag relates to fonts, text or a console. The page does not mention the Pi 5 — [raspberrypi/firmware wiki, Mailbox property interface](https://github.com/raspberrypi/firmware/wiki/Mailbox-property-interface)
- "The firmware of the Raspberry Pi 5 supports only a small subset of the functions"; the wiki "does not describe all supported functions" and further tags are known only from Linux source — [Circle documentation, firmware access](https://circle-rpi.readthedocs.io/en/46.0/basic-system-services/firmware-access.html)
- On Pi 5 the firmware is stored in the bootloader EEPROM image; `start*.elf` and `fixup*.dat` in the boot partition are ignored — [Raspberry Pi documentation, config.txt](https://www.raspberrypi.com/documentation/computers/config_txt.html)
- The second-stage bootloader in SPI EEPROM (Pi 4 and 5) initialises HDMI and shows diagnostic output before the firmware and kernel take over — [Raspberry Pi white paper, Troubleshooting KMS HDMI output](https://pip-assets.raspberrypi.com/categories/1259-audio-camera-and-display/documents/RP-004341-WP-2-Troubleshooting%20KMS%20HDMI%20output.pdf); the diagnostics display can be disabled with `DISABLE_HDMI=1` — [Raspberry Pi documentation, hardware](https://www.raspberrypi.com/documentation/hardware/rpi5)
- Bare-metal framebuffer via the mailbox works on Pi 5, with reported quirks (returned values not always trustworthy, high mailbox latency, `framebuffer_ignore_alpha=1` needed in one setup) and a forum statement that there are no plans to extend the firmware framebuffer path — [Raspberry Pi forums t=372289](https://forums.raspberrypi.com/viewtopic.php?t=372289), [forums t=380434](https://forums.raspberrypi.com/viewtopic.php?t=380434), [main.lv Pi 5 bare-metal framebuffer write-up](https://main.lv/writeup/raspberry5_baremetal_framebuffer.md) (forum content seen through search summaries only, not fetched in full)

### Inferences
- The diagnostics screen's font lives inside the EEPROM bootloader image and is drawn before the kernel image runs. Its location is undocumented and changes with EEPROM updates, and whether the SPI flash is readable from the ARM side at run time was not established. Scraping it would be fragile and is not a supported resource.
- The 256-entry palette tag only matters for 8-bit framebuffers; it does not provide colour ramps for free in a 32-bit mode.
- The cursor tags give a firmware-composited cursor image on older models; support on Pi 5 is unverified and it would not replace glyph drawing.

### Gaps
- No Raspberry Pi document lists exactly which property tags the Pi 5 firmware implements.
- No statement was found, for or against, on reading the bootloader's font from ARM memory or SPI on the Pi 5.

## 7. Other "data from nothing" tricks: searched PRNG seeds, data in instruction immediates, code/data overlap

### Takeaway
These are established folklore at 256-byte scale, but no citable write-up with byte counts was retrieved, and none looks promising for structured data such as a font or English text inside a context-mixed 9 KB image.

### Cited Findings
- Tiny fixed-seed generators (rotate, xor, add) are a standard 4k building block — [Linux 4k intro coding (asm06)](https://ftp.icm.edu.pl/pub/demos/resources/in4k/linux_4k_intro_coding_asm06.pdf)
- Size-coders habitually trade computation for bytes ("brute-force approach ... since they can't afford those few extra bytes") — [Hugi 35, 256b intros round-table](https://hugi.scene.org/online/hugi35/hugi%2035%20-%20demoscene%20forum%20adok%20256b%20intros%20round-table.htm)
- Brute-force search over build options is treated as free bytes in 4k work — [Linux 4k intro coding (asm06)](https://ftp.icm.edu.pl/pub/demos/resources/in4k/linux_4k_intro_coding_asm06.pdf)

### Inferences
- Seed search has an information-theoretic limit: finding a seed that reproduces n specific bits takes about 2^n trials, so a 32-bit seed can stand in for at most about 4 bytes of exact data. It suits textures, noise and "any pleasing value" choices (for example searching ramp parameters or a dither pattern), not glyphs or messages that must be exact.
- Data in instruction immediates is natural on AArch64 for 16-bit chunks (`movz`/`movk` carry 16 bits each in a 4-byte instruction), which is worse density than a literal table but can win for a single 32- or 64-bit constant by avoiding a load and an address computation. Under a context mixer, what matters is predictability of the surrounding bits, so the effect has to be measured with the packer.
- Overlapping code and data is an x86 variable-length-encoding trick; fixed 4-byte AArch64 instructions leave almost no room for it. The AArch64 analogues are reusing a constant already present in code (a literal-pool word that doubles as a table entry) and reusing zero-initialised regions instead of storing zeros.
- For this program the packer-centred equivalents are more useful: ordering sections so similar data is adjacent, and searching model parameters or data orderings by brute force at build time, as Crinkler-style tools do.

### Gaps
- No sizecoding.org or pouet reference describing searched seeds, immediates as data, or code/data overlap with measured savings was retrieved; the section rests on general knowledge and should be treated as unsourced beyond the three citations.
- How Crinkler-style section reordering and model search would transfer to the project's own packer was not investigated here.
