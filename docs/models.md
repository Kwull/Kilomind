# Models and images

## Files used

| File in `models/` | Source | Use |
|---|---|---|
| `Qwen3-30B-A3B-Instruct-2507-Q3_K_S-2.70bpw.gguf` (9.59 GiB) | huggingface.co/byteshape/Qwen3-30B-A3B-Instruct-2507-GGUF | The model of both images: complete on the Pi 5 image (16 GB board), with the 80 most used of 128 experts per layer on the Pi 4 image (8 GB board) |
| `Qwen3-0.6B-Q2_K.gguf` (283 MiB) | huggingface.co/unsloth/Qwen3-0.6B-GGUF | Development and tests: has 2-bit, 3-bit and 6-bit tensors |
| `Qwen3-0.6B-IQ4_XS.gguf` (351 MiB) | same | Tests of the 4-bit kernel |
| `Qwen3-0.6B-Q3_K_S.gguf` (308 MiB) | same | Reference checks |

`models/` is not under version control. Download with `curl -L -o models/NAME URL/resolve/main/NAME`.

## What is in the 30B file

| GGUF type | Tensors | Weights | Stored on the Pi as |
|---|---|---|---|
| Q2_K | 159 | 28.46 B (almost all experts) | type 2, same size |
| Q3_K | 107 | 1.97 B (attention, output layer) | type 3, 3.6% larger |
| IQ4_XS | 42 | 0.06 B (attention key, value) | type 4, 7% larger |
| Q5_K, Q6_K | 30 | 0.03 B | type 8 (one byte per weight) |
| F32 | 241 | 0.01 B (norms, router) | floats |

Converted with the English vocabulary (92,579 of 151,936 tokens): 9.55 GiB, of which 590 MiB is the shared part and 8.97 GiB are 6,144 experts of 1.49 MiB each.

Bytes read per generated token: attention 396 MiB, router 48 MiB, output layer 81 MiB, experts 573 MiB with 8 experts or 430 MiB with 6. Total 1,098 MiB (8 experts) or 954 MiB (6 experts). At an assumed 10 GB/s on the Pi 5 that is at most 8.7 or 10.0 tokens per second, before the cost of attention over the history; not measured. The Pi 4 reads 3.5 GB/s (measured), which allows about 3.2 with 8 experts; measured there: 2.7.

## Commands

Small model for tests:

```
.venv/bin/python tools/convert.py models/Qwen3-0.6B-Q2_K.gguf build/q06-q2k.p5m --ctx 512
make test-engine
```

SD card image for the Pi 5 with the full 30B model (about 12 minutes, 7 of them for the start state; needs 10 GB of disk):

```
.venv/bin/python tools/convert.py models/Qwen3-30B-A3B-Instruct-2507-Q3_K_S-2.70bpw.gguf \
    build/pi5llm-30b.img --ctx 2048 --offset 0x12000000 --stats models/expert-stats-30b.json
make build/term-pi5.img
gzip -9 -n -c build/term-pi5.img > build/term-pi5-gz.img
python3 tools/mkimage.py --update build/pi5llm-30b.img --kernel build/term-pi5.img --kernel-gz build/term-pi5-gz.img
```

`--offset 0x12000000` puts the model at block 0x90000 of the image. `mkimage.py --update` then writes the partition table and the boot partition around it. The result is flashed to a 16 GB or larger card. `--kernel-packed build/term-pi5-packed.img` adds the packed program as `kernel_pk.img`.

The Pi 4 image `build/kilomind-pi4.img` is made the same way with three differences: `convert.py` gets `--keep-experts 80` and `--experts-at` (the experts start 896 MiB into the model file, which is the first full GB of the board's memory behind the model's start at 128 MB); `mkimage.py` gets `--board pi4`, which puts `start4.elf`, `fixup4.dat`, the Pi 4 device tree file and `boot/config-pi4.txt` on the card; and the program files are `build/term-pi4.img` and `build/term-pi4-packed.img`. Its model file is 6.48 GiB with the gap, the image 6.8 GiB.

The same image in the emulator (the image file serves as the emulated RAM, nothing is copied):

```
make build/term-virt-big.img
.venv/bin/python test/run_term.py build/pi5llm-30b.img --ramfile 12 --kernel build/term-virt-big.img \
    --ask "What is the capital of France?" --shots demo
truncate -s <original size> build/pi5llm-30b.img      # run_term.py grows the file to 12 GiB for the run
```

Reference answer from the GGUF file itself (about 25 s per token for the 30B):

```
.venv/bin/python tools/ref.py chat models/<file>.gguf "What is the capital of France?" --exact
```

Other options of `convert.py`: `--experts 6` (experts used per token), `--system "text"` (system prompt), `--no-trim` (keep the whole vocabulary), `--layers N` (first N layers only, for tests), `--stats FILE` (store the most used experts first), `--keep-experts N` (leave out all but the N most used experts per layer; the Pi 4 image uses 80), `--experts-at BYTES` (leave a gap so that the experts start at this position of the model file; the Pi 4 image uses it to put them on a GB boundary of the board's memory, see `architecture.md`), `--no-start-state` (do not store the state after the system prompt; faster conversion for tests).

Expert usage statistics and quality numbers of reduced variants (text data sets in `models/text/`, see `tools/seqeval.py`):

```
.venv/bin/python tools/seqeval.py stats models/<file>.gguf --text models/text --tokens 16000 --out models/expert-stats-30b.json
.venv/bin/python tools/seqeval.py eval  models/<file>.gguf --text models/text --tokens 2600 \
    --stats models/expert-stats-30b.json --variants base,k6,p96,p80,p64,p48,kv8 --out build/expert-eval.json
```

The statistics run takes about 50 minutes on a 4-core PC, the evaluation about 1.5 hours.
