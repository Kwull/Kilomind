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
