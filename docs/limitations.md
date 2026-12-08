# Limitations

What does not carry over from PRG32 to the two machines, and why. Each item
says whether it is inherent to the hardware or a limit of this
implementation that further work could lift.

## Both machines

* **Networking and multiplayer** (inherent). The `prg32_wifi_*`,
  `prg32_net_*` and multiplayer functions return the firmware's own "not
  available" results. A game written for PRG32 already handles them,
  because the console can run without a network.
* **Speed** (inherent, partly). PRG32 runs at 160 MHz; the C64 runs at about
  1 MHz and a stock A500 at 7 MHz. Games that redraw the whole screen
  every frame, or that do per-pixel work (the raycaster), run at a fraction
  of a frame per second on the C64 and at a few frames per second on the A500.
  [Evaluation](evaluation.md) lists the measured frame rates.
* **Playfields in software** (implementation). `prg32_playfield_*` is
  emulated by redrawing every tile of both layers each frame, which holds
  Platformer and Wing Commander to about 1 fps on the A500 and 0.1 fps on
  the C64. The C64's character mode with fine scrolling and the Amiga's dual
  playfield hardware could do it in a fraction of the time.
* **Status bands** (inherent). Both machines show exactly the 320×200 game
  area. PRG32's 20-pixel status bands above and below it have no room, so
  the band functions keep and report their state but draw nothing; band
  log lines go to the debug output.
* **Self-modifying RISC-V code** (inherent to static recompilation). Code that
  writes its own text section or executes `fence.i` is refused. None of the
  corpus does this.
* **Unknown indirect jumps** (implementation). A computed jump to an address
  the recompiler did not discover stops the cartridge with a message. The
  traversal finds every target in the corpus, but a cartridge that builds
  code addresses arithmetically could still escape it.

## Commodore 64

* **Colour clash** (inherent). One foreground and one background colour per
  8×8 cell ([C64 runtime](runtime-c64.md)). Games with many overlapping
  colours look blocky where sprites cross the background.
* **16 colours** (inherent). The PRG32 palette is mapped to the nearest VIC-II
  colour. Gradients collapse.
* **Sound** (inherent). Three SID voices. PCM samples become approximations
  (a tone at the loop's pitch, or a noise burst), and MOD songs with more than
  three channels lose voices.
* **64-bit integers and floating point** (implementation). cc65 has neither,
  so the checker refuses them with their line numbers. They could be added
  as a software library, at a large cost in RAM and speed.
* **RAM** (inherent, mitigated). 28,671 bytes for code and data. The
  EasyFlash build moves code to flash, but data and the drawing core must
  stay in RAM. A game whose data alone exceeds the space (moddemo's 13.5 KB
  song) cannot be built. Placing read-only data in flash would need the
  runtime to copy it through a bank window on every access.
* **One function per bank** (implementation). A single function larger than
  8 KB cannot be banked. Recompiled `.prg32` cartridges have this problem,
  because each RISC-V function becomes one large C function. Splitting
  generated functions at basic-block boundaries would lift it.
* **EasyFlash hardware** (inherent). A `.crt` needs an EasyFlash or a
  compatible cartridge on a real C64.
* **llvm-mos** (implementation). It is about 3× faster than cc65, but the
  runtime's assembly follows cc65's calling convention. `--c64-compiler
  llvm-mos` reports that the port is missing.

## Amiga

* **32 colour registers** (inherent on OCS/ECS). After 32 distinct palette
  indices, new ones share the nearest register. AGA's 256 registers are not
  used yet (implementation).
* **Saves last one session** (implementation). The runtime takes over the
  machine and does not call the OS, so saves stay in RAM. Writing them to
  disk would require restoring the OS around the transfer.
* **512 KB chip-only machines** (tested by computation). The free AROS ROM
  used for the emulator tests needs more than 512 KB to boot, so the
  512 KB verdict printed by `build` is computed from the image size and has
  not been run in CI. It can be checked with an original Kickstart 1.3 in
  `roms-user/`.
* **Kickstart 1.x and fast RAM** (inherent). The 1.x trackdisk.device cannot
  read into fast RAM, so the bootblock loads the program into chip RAM on
  1.x. The AmigaDOS executable has no such limit.

## Validity of the evaluation

The threats to the validity of the measurements, such as emulators instead
of hardware, free ROMs instead of the originals, and the size of the corpus,
are discussed in [Evaluation](evaluation.md#threats-to-validity).
