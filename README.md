# WordPro 64

A distraction-free word processor for the Nintendo 64. No browser, no
notifications, no accounts — power on and write. Your document lives in
cartridge EEPROM and greets you when you turn the console back on.

This is the first app in a "quiet computer" suite for the N64 (word
processor now; a spreadsheet and a simple terminal are planned — they'll
reuse this app's cell renderer and on-screen keyboard). Built on
[libdragon](https://libdragon.dev), the open-source N64 SDK from
[n64.dev](https://n64.dev). Runs on original hardware, on N64-compatible
consoles such as the ModRetro M64, and in accurate emulators.

## What it does

- A 36-column paper page with greedy word wrap, a block cursor that
  blinks when you pause, and smooth scrolling through the document.
- Typing with a stock controller via a three-page on-screen keyboard
  (abc / ABC / 123-symbols) with press-and-hold key repeat.
- Save and load to cartridge EEPROM (16 kbit). The ROM header declares
  the save type, so compatible emulators and flashcart menus provision
  it automatically. Capacity is 2,032 characters — roughly a page of
  focused prose. An asterisk in the title bar marks unsaved changes.
- Two themes: **Paper** (warm page, dark ink) and **Ink** (the same page
  after dark). Your theme choice is saved with the document.
- Word/character count, a hide-the-keyboard reading mode, and a built-in
  help screen.

## Controls

| Input | In the editor |
|---|---|
| D-Pad / Stick | Move the key selector |
| A | Type the selected key |
| B | Rub out (backspace, hold to repeat) |
| Z | Space (hold to repeat) |
| L | Shift (abc ↔ ABC) |
| R | Cycle key pages (abc / ABC / 123) |
| C buttons | Move the text cursor |
| Start | Menu: save, load, new, word count, theme, keyboard, help |

With the keyboard hidden (menu → Keyboard), the D-Pad and stick move the
text cursor directly — a comfortable reading mode.

## Building

You need the libdragon toolchain. Two routes:

**Docker (easiest).** With Docker and Node installed:

```sh
npm install -g libdragon
cd wordpro64
libdragon init      # first time only: sets up the container + SDK
libdragon make      # produces wordpro64.z64
```

**Native toolchain.** Install libdragon and its MIPS toolchain per the
instructions at <https://github.com/DragonMinded/libdragon> (or the
guides on n64.dev), then:

```sh
export N64_INST=/opt/libdragon   # wherever you installed it
make
```

Either way the output is `wordpro64.z64`.

## Running

- **Emulator:** [ares](https://ares-emu.net) is recommended — it reads
  the homebrew ROM header and provides the 16 kbit EEPROM automatically.
- **Hardware:** copy the `.z64` to a SummerCart64 or EverDrive-64. If
  your cart menu is older and saves don't stick, manually set the save
  type to **EEPROM 16K** for this ROM in the menu.
- **ModRetro M64:** it's a standard N64-compatible console, so the same
  ROM runs there via flashcart the same way.

If no 16 kbit EEPROM is present, the app still runs as a scratchpad and
tells you saving is disabled.

## Honest status & troubleshooting

The code targets current **libdragon trunk** and compiles cleanly under
`-Wall -Wextra` against a mirror of the trunk API, but this repo was
authored in an offline environment without the MIPS cross-compiler, so
it hasn't been linked against the real SDK yet. If your libdragon
version disagrees, it will be one of these known drift points:

- `display_init(..., FILTERS_RESAMPLE)` — very old libdragon called this
  `ANTIALIAS_RESAMPLE`. Update libdragon rather than patching.
- `eepfs_read` / `eepfs_write` take a size argument on trunk; ancient
  versions took two arguments. Again: update libdragon.
- `joypad.h` (used here) requires a libdragon from mid-2023 or later.

## Design notes

- **Why 2,032 characters?** A 16 kbit EEPROM is 2,048 bytes; the eepfs
  filesystem keeps one 8-byte block for its signature, and the save
  record spends 8 bytes on a header (magic, length, theme). Everything
  left is yours.
- The screen is a strict 8×8 cell grid (36×28 with CRT-safe margins) —
  the same renderer the spreadsheet and terminal will use.
- Everything is drawn with libdragon's software `graphics_*` API and the
  built-in font: no assets, no DFS, one C file.

## Roadmap

- Controller Pak support: a shelf of multiple documents (32 KB).
- N64 Randnet keyboard support as libdragon's keyboard driver matures.
- Dirty-rectangle rendering for a locked 60 fps.
- Sibling apps on the same foundation: **SheetPro 64** and a simple
  terminal.

## License

MIT. Write something good.
