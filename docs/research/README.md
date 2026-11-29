# Research: demoscene size tricks

Written on 2026-11-28 to answer one question: which methods of 4k, 8k and 64k intros could make the program smaller on the card. At that time the program was the Raspberry Pi 5 build, was called KILOMIND and was 10,229 bytes packed. The texts are left as they were written, so they use that name and those numbers.

## Files

`demoscene-size-tricks.md` is the report: what the published packers do, where this program's bytes sat, and nine ranked proposals with estimates. Its sources are linked in the text. The four files of source notes it was written from were removed from the repository on 2026-11-29; they are in the git history (last present in commit `6a21b2d`).

## What came of the nine proposals

The report estimated about 1,000 bytes in total. The measured results:

| Rank | Proposal | Estimate | What happened |
|---|---|---|---|
| 1 | Search the order of routines and tables | 100 to 250 | Done (`tools/units.py`, `tools/order.py`). 60 bytes on the Pi 5 build; searched again for the Pi 4 build later, about 100 bytes |
| 2 | Font and strings as separate packer parts | 60 to 200 | Built and measured: 68 bytes less data, 108 bytes more unpacker. Not used |
| 3 | Delete driver generality | 150 to 400 | Done for the Pi 4 release, and it was the largest gain. Card start for one board and one mode, no checksums, no fallbacks, no reports: 11,161 to 10,430 bytes in the first step, more in later ones |
| 4 | A smaller unpacker | -200 to +400 | Not tried. The unpacker is still 1,016 bytes |
| 5 | Instruction-aware contexts in the packer | 50 to 250 | Not tried |
| 6 | Confidence input for the packer's models | 30 to 120 | Tried in several variants; none helped |
| 7 | Register-poke script for bring-up code | 50 to 200 | Not tried. The code it would replace (PCIe, USB chip, card start) cannot run in the emulator, so every change there needs a test on the board |
| 8 | Redraw expensive glyphs | 30 to 80 | Not tried. A related test: an 8 x 8 font saved only 55 to 59 bytes, because the 8 x 16 glyphs already pack to about a third |
| 9 | Small items | 10 to 90 | One done: the map's colour table is computed from five colours in place of 32 stored ones, 33 bytes |

Proposals 1, 2 and 6 together were estimated at 190 to 570 bytes and gave 60.

Where the program stands now: the Pi 4 release is 9,972 bytes packed with more features than the build the report looked at (expert map as load display, model line, new chat key, history trimming). The 8,000-byte goal is open; the one measured way there is a keyboard on a serial wire in place of USB (8,311 bytes). `docs/optimisation.md` has the full list of what was cut and measured.

## The report's conclusion, checked

The report said that a size under 8,000 would come from removing function and from no further packer stage. The measurements agree: the packer experiments gave almost nothing, and removing code that the owner's board does not need gave the most.
