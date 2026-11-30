# Demo build for photos and video

`kernel_demo.img` is 10KILOMIND for the owner's Raspberry Pi 4 without a keyboard: it types a script by itself. Everything else is the release program: same loader, same engine, same screen. Two things differ, both on purpose:

- The questions are typed by the program (`demo_getkey` in `src/chat.inc`), at the speed of a person.
- The bottom line shows `9972 bytes`, the size of the release program. The demo file itself is 10,314 bytes, because it carries the script.

A caption should say that the typing is scripted and that 9,972 bytes is the release file.

## Putting it on the card

The card with the model stays as it is. Copy two files from `release/pi4-demo/` to its first partition:

- `kernel_demo.img`
- `config.txt` (it names `kernel_demo.img`)

To go back to the normal program, copy `config.txt` from `release/pi4/` over it again. `kernel_pk.img` stays on the card the whole time.

## What it does, with times

Times are from the moment the prompt appears and are estimates from the measured speeds (43 MB/s from the card, 2.7 tokens per second once the experts are in memory).

| When | What happens on screen |
|---|---|
| Power-on to prompt | Firmware, logo, the map fills with colour column by column and the percentage counts up at the top right (13 s), then the prompt |
| 0:06 | Types `tell me a joke`. The experts for the answer come from the card: orange cells on the map, about 0.4 tokens per second. This is the slow case, on purpose |
| about 1:00 | The answer is there. The program now waits at the prompt until all 3,840 experts are loaded. The map's dark cells turn lighter, row by row from the top |
| about 3:30 | The map has no dark cell left. The loop starts |

The loop, about four and a half minutes, then it repeats for as long as the machine is on:

| Step | What happens | Good for |
|---|---|---|
| 1 | 16 s pause, then Esc: the screen clears, new chat | Video of Esc |
| 2 | Types `tell me a joke` again. Now at 2.7 tokens per second | The same question fast: compare with the first one |
| 3 | 16 s pause | Photo: finished answer, final rate in the big letters |
| 4 | Types `Write a haiku about a computer that is only 10 kilobytes.` | Short video of one question |
| 5 | 16 s pause | Hero photo |
| 6 | Types `You run on a Toshiba T1200 from 1987 with no operating system. How does it feel?` | Close-up of the map flickering during the answer |
| 7 | 16 s pause | |
| 8 | Types `Explain in two sentences why the sky is blue.` | |
| 9 | 16 s pause, then Esc: new chat | Second chance for the Esc video |
| 10 | Types `Write a Python function that checks if a number is prime.` The longest answer, about a minute | Code on the old screen |
| 11 | 32 s pause, then back to step 1 | |

During a pause the answer stays on screen and nothing moves except the colour wave in the logo.

## Photos

1. Hero shot: the whole machine at a three-quarter angle, lid open, in one of the 16 s pauses of the loop, so a finished answer and the big `2.7 t/s` are on screen and the map has no dark cells.
2. Loading, two kinds. The colourful fill with the percentage only lasts the first 13 seconds, so film it and take a frame. The quieter one is better for a still photo: after the first answer the dark cells turn lighter row by row for about two and a half minutes.
3. The map with orange cells: only during the first answer after power-on. Later answers show pink only, because nothing comes from the card any more. For orange, switch the machine off and on again.
4. Close-up of the screen in the middle of an answer in the loop: pink cells and the grey marker bar above the map that shows the layer being computed.
5. Close-up of the bottom left: `9972 bytes` and `Raspberry Pi 4, 8 GB RAM`.
6. The open case: the Pi 4, the Teensy, the flat cable to the keyboard, the panel's connectors.
7. The SD card on the keyboard: the whole machine, program and model.
8. Hands on the keyboard: the text appears by itself, so this one is staged. Rest the hands on the keys during step 4 or 6.

## Videos, one take each

1. Cold boot, about 40 s: power switch, firmware, the map filling, the prompt, the first question typing itself. This is the 13 seconds to the prompt.
2. Slow and fast, the same question: the first `tell me a joke` right after boot (about a minute, orange cells) and the one in step 2 of the loop (a few seconds). Cut them next to each other. It shows what the loading in the background is for.
3. Time-lapse of the map filling after the first answer, about two and a half minutes of real time.
4. One question with a short answer: step 4, the haiku, about 20 s from the first letter to the end.
5. Esc: step 1 or step 9. Start filming when an answer has finished; the screen clears 16 s later.
6. The code answer, step 10, if a longer clip is wanted.

## If something looks wrong

- Nothing is typed after the prompt: the first key comes about 6 s after the prompt. Between the first answer and the loop the program waits for the full map; that takes minutes and is intended.
- The first answer is very slow: intended, see above.
- `E03` or `E05` with a number: the card could not be read. Power off and on.

# Demo 2: the model talks with itself

`release/pi4-selftalk/kernel_selftalk.img`. No keyboard, no script: the model writes the question itself, answers it, writes the next question, and so on. Nothing in the program names a subject.

How a question comes about: after an answer the chat format says "now the user speaks". The program lets the model go on writing from there, so the model writes what a user would say. The words of a question are drawn at random:

- the first three tokens evenly among all plausible ones, the first of them beginning with a capital letter, so the openings spread ("Write", "Can", "What", "Given", "How" and so on) and with them the subjects;
- the first token may not be one that opened an earlier question of the same dialog, which keeps the model from repeating its last question;
- later tokens by their probability.

The random numbers are mixed with the timer at every draw, so two starts of the machine do not take the same path. Answers take the most likely word, as in the release.

The flow:

| When | What happens |
|---|---|
| Power-on to prompt | As the release: the map fills, the percentage counts up, 13 s |
| 4 s after the prompt | The first question writes itself, then the answer. Experts still come from the card: slow, orange cells |
| After the first answer | It waits until every expert is in RAM (the map has no dark cell), about two and a half minutes |
| From then on | 16 s pause, question, answer, 16 s pause, question, answer. The dialog stays on its subject and goes on while the context has room for one more exchange |
| Context nearly full | The screen clears and a new dialog starts with a new subject. With 2,048 tokens of context that is after about 8 to 12 exchanges |

Limits on length: a question ends at the model's own end of turn, or at a sentence end after 40 tokens, at the latest after 70. An answer ends at the model's own end, or at the next line end after 110 tokens, or at the next sentence end after 180, at the latest after 260. That is two to three paragraphs.

This build has no USB code at all, no line editing and no typing-ahead. The bottom line shows its real size, 7,652 bytes. Not tested on the board with this build: whether the panel stays powered when the USB chip is never started. It did so with the probe, which also leaves the chip alone.

To put it on the card: copy `kernel_selftalk.img` and the `config.txt` next to it. To go back: the `config.txt` from `release/pi4/`.

# Demo 3: the smallest build

`release/pi4-min/kernel_min.img`. The same self-talk as demo 2 and the same screen while it talks, with everything removed that a machine without a keyboard does not need:

- The whole model is read before the chat starts, in one go: the shared part and then all 3,840 experts, about two and a half minutes at 43 MB/s. The map fills with colour and the percentage counts to 100 the whole time, so it is plain that it loads and how far it is.
- Because every expert is in RAM from the first question, nothing is fetched later: no record of what is loaded, no reading in the background, no orange cells and no dark cells. Every answer runs at full speed, the first one included. The line under the map reads `pink = expert in use`.
- No history trimming: the dialog ends before the context is full.
- No texts for errors. If the card cannot be read the program stops.
- No `loaded in ... s` line.

What stays as in the release: the logo with its colour wave, the model line, the big tokens per second, the expert map with the layer marker, the line after each answer, the two bottom lines.

The bottom line shows its real size, 7,328 bytes.
