# Model file format (P5L3, version 3)

Made by `tools/convert.py` from a GGUF file, read by `src/engine.inc`, `src/tok.inc` and `src/chat.inc`. All numbers are little-endian. All positions are bytes from the start of the model file. On the SD card the file starts at block 0x90000.

The file holds everything the program needs to know about the model, so the program has no model-specific code or tables.

The checksums described below are always in the file. The Pi 5 build checks them; the Pi 4 release (`NOCRC`) does not read them. The Pi 4 release also needs the start state: it has no path for a file without one.

## Order of the parts

1. Header.
2. Shared part: token table, merge table, byte table, prompt parts, rotation table, the norms, attention matrices and router of every layer, output norm, output layer, embedding table, start state, layer records, checksum table. The program reads this before the chat starts. It ends on a 512-byte boundary.
3. Experts: expert 0 of every layer, then expert 1 of every layer, and so on. The program reads an expert when a token first needs it, and reads the rest in this order while it waits for input. With `--experts-at` the converter leaves a gap between the shared part and the experts, so that the experts start at a chosen position of the file; the Pi 4 image uses this. The positions in the layer records include the gap.

When the converter is given usage statistics (`--stats`, made by `tools/seqeval.py`), it numbers the experts of each layer by how often they are used, most used first, and stores the router rows in the same order. The file order is then the order of importance. `--keep-experts N` leaves out all but the first N of each layer. The program does not know about either: it sees a model with N experts per layer.

The magic number changes whenever an older program could not read the file. Version 1 files (`P5LM`) stored the experts layer by layer and had no start state. Version 2 (`P5L2`) stored the start state as floats.

## Header (4,096 bytes)

| Offset | Size | Content |
|---|---|---|
| 0 | 4 | Magic `P5L3` (0x334C3550) |
| 4 | 4 | Version, 3 |
| 8 | 8 | File size in bytes (multiple of 512) |
| 16 | 4 | CRC-32 (the zlib one) of the shared part behind the header |
| 20 | 4 | Flags. Bit 0: base model with a thinking mode |
| 24 | 4 | Layers |
| 28 | 4 | Width of the hidden state (n_embd) |
| 32 | 4 | Attention heads |
| 36 | 4 | Key/value heads |
| 40 | 4 | Size of one head (128) |
| 44 | 4 | Rows of the gate and up matrices (per expert) |
| 48 | 4 | Experts per layer in this file (1 for a dense model) |
| 52 | 4 | Experts used per token (1 for a dense model) |
| 56 | 4 | Tokens in the vocabulary |
| 60 | 4 | Longest context in tokens |
| 64 | 4 | Epsilon of the norms (float) |
| 68 | 4 | 1 / sqrt(head size) (float) |
| 72 | 8 | Position of the start state, 0 if there is none |
| 80 | 8 | Position of the rotation table |
| 88 | 8 | Position of the layer records |
| 96 | 8 | Position of the output norm weights |
| 104 | 24 | Matrix descriptor of the output layer |
| 128 | 8 | Position of the token table |
| 136 | 8 | Position of the merge table |
| 144 | 4 | Merge table size minus 1 (the size is a power of two) |
| 152 | 8 | Position of the byte table |
| 160 | 8 | Position of the fixed prompt parts |
| 168 | 12 | Token numbers: end of sequence, `<|im_end|>`, `<|endoftext|>` |
| 192 | 64 | Model name, zero-terminated text |
| 256 | 24 | Matrix descriptor of the embedding table |
| 280 | 8 | Size of header and shared part in bytes |
| 288 | 8 | Position of the checksum table: one CRC-32 per expert, at index layer x experts per layer + expert |

## Matrix descriptor (24 bytes)

| Offset | Size | Content |
|---|---|---|
| 0 | 8 | Position of the first row |
| 8 | 4 | Rows |
| 12 | 4 | Columns (multiple of 256) |
| 16 | 4 | Type: 2, 3, 4 or 8 (see below), 32 = float |
| 20 | 4 | Bytes per row |

## Layer record (256 bytes)

| Offset | Content |
|---|---|
| 0 | Position of the attention norm weights (n_embd floats) |
| 8 | Position of the query norm weights (head size floats) |
| 16 | Position of the key norm weights |
| 24 | Position of the feed-forward norm weights |
| 32 | Position of the router matrix (experts x n_embd floats), 0 for a dense model |
| 40 | Bytes from one expert of this layer to its next one (the size of one expert of every layer together) |
| 48, 72, 96, 120 | Descriptors of the query, key, value and output matrices |
| 144, 168, 192 | Descriptors of the gate, up and down matrices of expert 0 |
| 216 | Bytes of one expert of this layer |

Expert e's matrices are at the positions in the descriptors plus e times the expert distance. The three matrices of one expert follow each other, so one expert is one contiguous piece of the file (about 1.5 MB in the 30B model). Its checksum covers exactly that piece.

## Quantized rows

A row is a sequence of blocks of 256 weights. Inside a block the weights come in 16 sub-blocks of 16. Every weight is

    weight = d * scale[sub-block] * code  -  dmin * min[sub-block]

which is the arithmetic of llama.cpp's K-quant formats. The converter takes code, scale, min, d and dmin out of the GGUF block and stores the same numbers in another arrangement. No weight changes.

Codes are stored in groups of 64 (four sub-blocks). In a group, byte position `16k + 4j + t` belongs to weight `16j + 4k + t` (j = sub-block 0..3, k = 0..3, t = 0..3). A 16-byte NEON register loaded from position 16k then holds four weights of each sub-block, one sub-block per 32-bit lane, and the dot-product instruction leaves one sum per sub-block in the result.

| Type | From GGUF | Bytes per block | Layout |
|---|---|---|---|
| 2 | Q2_K | 84 | d and dmin as 16-bit floats; 16 bytes with scale in the low and min in the high 4 bits; 4 groups of 16 bytes, each byte holding the 2-bit codes of positions k = 0..3 |
| 3 | Q3_K | 114 | d as 16-bit float; 16 signed scale bytes; 4 groups of 16 bytes (low 2 bits as in type 2) + 8 bytes (the third bits, 4 per code byte). Codes 0..7 stand for -4..3, which is done as min = 4 x scale and dmin = d |
| 4 | IQ4_XS | 146 | d as 16-bit float; 16 signed scale bytes; 4 groups of 32 bytes. A code is a 4-bit number into the 16-entry value table of IQ4 (-127 ... 113), which the kernel looks up. In a group the first 16 bytes hold positions k = 0 (low half) and k = 1 (high half), the next 16 bytes k = 2 and k = 3 |
| 8 | Q4_K, Q5_K, Q6_K | 296 | d and dmin as 32-bit floats; 16 signed scale bytes; 16 min bytes; 256 signed code bytes |

Type 8 costs 9.25 bits per weight and is only used for the few small matrices that the 30B file stores in 5 or 6 bits (0.03B of 30.5B weights).

## Other tables

| Table | Content |
|---|---|
| Embedding | A quantized matrix like any other, one row per token. The program unpacks a row by running the row kernel on an input that is 1 at one position. Models with tied weights point this descriptor at the output layer |
| Start state | The key/value cache as it is after the first prompt list (system prompt and the opening of the user's turn). Per layer: the keys of all its positions, then the values, in the cache's own form: per position and key/value head a float scale followed by head size signed bytes (number = byte x scale). The program copies it into the cache when a chat starts. Computed by `tools/ref.py` with the engine's arithmetic |
| Rotation | Per position: head size / 2 cosines, then as many sines, of position x base^(-i / (head size / 2)) |
| Token table | Vocabulary + 1 offsets (32 bits), then the bytes of all tokens. Token i is the bytes from offset[i] to offset[i+1]. Control tokens are empty |
| Merge table | Open-addressing hash table of 16-byte entries: left token, right token, rank, merged token. Empty entries have left = 0xFFFFFFFF. Slot = ((left x 0x9E3779B1 + right x 0x85EBCA6B) mod 2^32) >> 7, masked; the next slot on a collision |
| Byte table | 128 token numbers: the token of each single ASCII character |
| Prompt parts | Three lists, each a count followed by token numbers: start of a chat (system prompt and the opening of the user's turn), end of the user's turn (opening of the answer), end of the answer (opening of the next user turn) |

## Vocabulary

Only tokens whose bytes are printable ASCII or newline are kept, plus the control tokens the chat needs. For the Qwen3 vocabulary that is 92,581 of 151,936 tokens (92,579 for models without a thinking mode). Text typed on an ASCII keyboard can only produce kept tokens, and the output layer has only the kept rows, so the model cannot write anything else.
