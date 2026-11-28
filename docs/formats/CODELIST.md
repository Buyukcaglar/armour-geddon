# CODELIST.ENC and the EDEN copy protection

Addresses are ARMOUR run-time segments (image at 0800): code 0800 and 1BAA, data
DS = 3615. Ghidra / `tools/disasm.py` / `tools/xref.py` show them 0x800 higher
(0800 -> 1000, 1BAA -> 23AA, 3615 -> 3E15).
Marks: **[V]** verified, **[C]** read from the code, **[I]** inferred.

## The file

`CODELIST.ENC` is a member of ARMOUR's SHADOW archive (2274 bytes LZSS-compressed,
3456 bytes decompressed; `build/data/armour/CODELIST.ENC` is correct). It is plain ASCII
digits, no separators, no header, no encryption: [V]

```
8 pages x 3 blocks x 6 rows x 4 columns x 6 digits = 3456 bytes

offset = page_i * 0x1B0 + block_i * 0x90 + row_i * 0x18 + column_i * 6
         page_i 0..7, block_i 0..2, row_i 0..5, column_i 0..3
printed as  Page page_i+3 (3..10), Block block_i+1, Row row_i+1, Column column_i+1
```

So the manual's code list is 8 pages (numbered 3 to 10), each with 3 blocks of a 6-row,
4-column grid of 6-digit codes. `tools/codelist.py` prints the table, or one code:

```
.venv/Scripts/python.exe tools/codelist.py            # all pages
.venv/Scripts/python.exe tools/codelist.py 5 2 4 3    # Page 5, Block 2, Row 4, Column 3 -> 345640
```

## Where the check happens

Order at start-up (0800:1328): command line, ..., the joystick question (0800:081B), ...,
then at 0800:142F:

```
if mailbox[4] == 0:           ; 0800:1430: byte 4 of the launcher's mailbox (PROGRAMS.md)
    0800:EDEA  EDEN logon
    if [DS:00C0] == 1: jmp 0800:00E2  ; failed: shut down
```

So EDEN is asked once per launcher session: after an ending film the launcher starts ARMOUR
again with mailbox[4] still set to the result, and the check is skipped. Started on its own
(no `#` and mailbox pointer on the command line) the far pointer at DS:195C is whatever
the image holds. [C]

`0800:EDEA` loads `codelist.enc` (name at DS:C8C4) into the general file buffer whose
segment is [DS:1952] (1BAA:6A33, the loader), then calls `1BAA:8050`. [V: the headless log
shows `open failed: codelist.enc` / `open armour` just before `[eden] typing code`]

### 1BAA:8050 logon (text mode)

1. Clear the screen (0800:07D5) and print (0800:02DC, the text printer; control codes
   10h = colour attribute byte, 11h = row, column) the header at DS:C84E:
   "EDEN Security System Logon", "Please type in the numbers on...".
2. `1BAA:811B` picks the question (below) and prints "Page n Block n Row n Column n"
   (labels at DS:C895, C8A1, C8AD, C8B7; numbers by 0800:0344). It stores the code's offset
   in CODELIST at [DS:C8E2].
3. Input loop: print the input line DS:C8D1 (`10 0E 11 row 00` then the 6-character buffer
   DS:C8D6); read a key with 0800:03AF (INT 21h/07h at 0800:03BA, the address
   `launcher_answer_eden` waits for; ASCII in [DS:0146]).
   - digits 0-9 go into the buffer while it has room; other keys, or a 7th digit, beep
     (lcall 17DF:082E);
   - Backspace removes the last digit (beep if empty);
   - Enter compares the 6 buffer bytes with `[1952]:[C8E2]` (REPE CMPSB, 1BAA:80BD).
4. Match: return. Mismatch: beep, decrement the attempts counter [DS:C8E4] (initially 3);
   if attempts remain, move the input line 4 rows down ([DS:C8D4] += 4), ask a new question
   (1BAA:811B) and continue; after the third failure set [DS:00C0] = 1 and return. [C]

Only digits can be typed and all 6 must match; there is no master code and no other
condition. [C]

### Failure

0800:00E2 (via 0800:1446) shuts the game down: sound off, drivers released, then at
0800:0170 [DS:00C0] = 1 skips the normal exit, sets text mode 3, prints (DS:00C1)

    Password failure, Access to EDEN DENIED!   Computer now closing down.....

waits 200 timer ticks (0800:074C) and exits with code 0 (INT 21h/4C00h). Mailbox byte 4
stays 0, so the launcher returns to DOS. [C]

## The random choice (1BAA:811B, 1BAA:80EF)

`1BAA:80EF` (BP = maximum) is the random generator:
```
repeat:
    DL = DOS time hundredths of a second (INT 21h/2Ch) & 7
    if DL > max: repeat
    if DL == the value it returned last time (CS:8119): wait one tick (0800:074C), repeat
remember DL in CS:8119, return it
```
`1BAA:811B` draws, in this order, each one also different from the same field of the
previous question (CS:820B, 820D, 820F, 8211; all 0 at start):

| field | range drawn | must differ from | displayed as | weight in the offset |
|---|---|---|---|---|
| page | 0..7 | previous page | +3 (3..10) | 1B0h |
| block | 0..2 | previous block | +1 (1..3) | 90h |
| row | 0..5 | previous row | +1 (1..6) | 18h |
| column | 0..3 | previous column | +1 (1..4) | 6 |

Consequences [C]:
- the first question after start never uses Page 3, Block 1, Row 1 or Column 1 (the
  "previous" values start at 0);
- because two consecutive draws of the generator are never equal, block != page_i,
  row != block_i and column != row_i (as 0-based values) within one question, and page_i
  differs from the previous question's column_i;
- a retry never repeats the page, block, row or column of the question before.

The source is the hundredths field of the DOS clock, sampled at the moment of the call,
so the choice depends on timing, not on a seeded generator. [C]

Example from a headless run (`ag_headless build/game build/game/ARMOUR 0 150 out 20:31`):
the code typed was `345640`, which occurs in CODELIST only at offset 1092 = Page 5, Block 2,
Row 4, Column 3 (0-based 2, 1, 3, 2: consecutive values differ, as the generator requires). [V]

## Notes

- `src/launcher.c` (`launcher_answer_eden`) and `tools/emu/run_game.py` answer the logon by
  reading the 6 digits at `[3615:1952]:[3615:C8E2]` when execution reaches 0800:03BA the
  20th time, which matches the comparison above. [V]
- DS:C8D4 is the row operand of the input line's 11h code; DS:C8D5 the column (0). [C]
