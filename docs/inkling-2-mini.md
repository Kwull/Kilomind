# Note: an experiment with Inkling 2 Mini

Inkling 2 Mini (Thinking Machines, 26.4B parameters, Apache 2.0) was tried as a second model for the self-talk demo on the Raspberry Pi 4. The work was stopped before any engine code was written. Nothing of it is in the repository except this note. 10KILOMIND runs Qwen3-30B-A3B only.

## What was done

All of it on a PC, none on the Pi:

- Read the model's structure from the llama.cpp source (architecture `inkling2_loop`).
- Made an own low-bit file from the full-precision weights with llama.cpp's quantiser and the published importance matrix: 10.2 GiB, 3.37 bits per weight.
- Wrote a reference implementation in NumPy, one token at a time. It gave the same nine tokens as llama.cpp on a test question.
- Ran five demo questions through llama.cpp with that file.
- Counted which experts the model uses on 24,152 tokens of English chat text.

## What came out

**The model is built very differently from Qwen3.** It has 24 layers of weights, and the middle 12 run three times, so a token passes 48 layers, each pass with its own key/value cache. Positions are a learned bias per head and distance, there is no rotation. Keys, values, the attention output and the expert output each pass a small convolution over the last four tokens. The input of every sub-layer is a learned mix of the outputs of earlier blocks. In the second and third pass a layer also gets a message from the pass before, through gates. For the engine this means a large new part, which I estimated at 1,500 to 3,000 bytes packed.

**The quality at low bits is good.** With the experts' first matrix at 2 bits, the second at 4 and attention at 4, all five demo answers were sensible and the Python function was correct. On 30 held-out chats the perplexity of the answers was 3.58. The Qwen model on the card scored 6.75 on its own test set; the sets differ, so this is a rough comparison only.

**It reads more per token.** The experts are 1.7 times larger than Qwen's and the vocabulary has 200,058 tokens. The file above reads 2.27 GB of weights per token, against 1.15 GB for Qwen. On the Pi 4, where memory speed sets the pace, that points to roughly 1.5 to 1.9 tokens per second against the 2.7 measured with Qwen. This is an estimate; nothing ran on the board.

**The ready-made low-bit files do not fit this engine.** One set uses weight formats the engine has no routine for. In the other, one of the two expert matrices stays at 4 bits: its rows are 1,152 weights long, and the 2-bit and 3-bit formats work in blocks of 256, which does not divide 1,152. Storing that matrix lower would need rows padded to 1,280 in an own format.

**The experts are used almost evenly.** This is what ended the experiment for the 8 GB board. The 80 most used of 128 experts in a layer take 63.5% of the calls, hardly more than their share of 62.5%. With Qwen3-30B the top 64 take 80%. With all experts at 2 bits the model needs about 8.4 GiB, and the board can hold about 6.5 GiB of model, so a third of the experts would have to go, and with them about a third of the calls. How much quality that costs was not measured: the test was stopped before it gave a number.

## What it would take to continue

- A measurement of the cut (112, 96 and 80 experts per layer), which llama.cpp can emulate exactly by blocking experts in the router.
- If the cut costs too much: weight formats below 2 bits, which need a new kind of routine in the engine, or a board with more memory.
- A converter for the padded expert matrix, the new engine part, and a reference to test it against.

The image input of the model is a separate file that the text model never loads. Leaving it out saves nothing per token.
