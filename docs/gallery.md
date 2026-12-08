# Gallery

One screenshot per artefact of the corpus, taken by
`tools/build_corpus.py --screenshots` (`docker compose run --rm -T screenshots`)
in VICE (C64, Open ROMs) and FS-UAE (Amiga 500, AROS ROM). Each picture is
the screen after a fixed time with no input (15 million cycles, about 15 s,
on the C64; 25 s on the Amiga, 75 s for the recompiled
Sensational Soccer, which draws nothing for its first 60 s): the first screen of the game, usually its
title or attract mode. A C64 entry marked *.crt* runs as an
EasyFlash cartridge. Where a target was not built, the checker's reason is
given instead ([Evaluation](evaluation.md) explains each cause).

The pictures show colour clash and the C64's coarser palette as they are.
They show that a program starts and draws; they are not a test of
gameplay.

## SDK games, C

| project | Commodore 64 | Amiga |
|---|---|---|
| `asteroids` | ![asteroids on the C64](figures/screens/asteroids-c64.png) | ![asteroids on the Amiga](figures/screens/asteroids-amiga.png) |
| `breakout` | ![breakout on the C64](figures/screens/breakout-c64.png) | ![breakout on the Amiga](figures/screens/breakout-amiga.png) |
| `frogger` | ![frogger on the C64](figures/screens/frogger-c64.png) | ![frogger on the Amiga](figures/screens/frogger-amiga.png) |
| `pacman` | ![pacman on the C64](figures/screens/pacman-c64.png) | ![pacman on the Amiga](figures/screens/pacman-amiga.png) |
| `platformer` | ![platformer on the C64](figures/screens/platformer-c64.png) (.crt) | ![platformer on the Amiga](figures/screens/platformer-amiga.png) |
| `pong` | ![pong on the C64](figures/screens/pong-c64.png) | ![pong on the Amiga](figures/screens/pong-amiga.png) |
| `prg32_bounce` | ![prg32_bounce on the C64](figures/screens/prg32_bounce-c64.png) | ![prg32_bounce on the Amiga](figures/screens/prg32_bounce-amiga.png) |
| `raycaster` | ![raycaster on the C64](figures/screens/raycaster-c64.png) | ![raycaster on the Amiga](figures/screens/raycaster-amiga.png) |
| `space_invaders` | ![space_invaders on the C64](figures/screens/space_invaders-c64.png) | ![space_invaders on the Amiga](figures/screens/space_invaders-amiga.png) |
| `tetris` | ![tetris on the C64](figures/screens/tetris-c64.png) | ![tetris on the Amiga](figures/screens/tetris-amiga.png) |
| `wing_commander` | ![wing_commander on the C64](figures/screens/wing_commander-c64.png) (.crt) | ![wing_commander on the Amiga](figures/screens/wing_commander-amiga.png) |

## SDK games, PRG32 Python

| project | Commodore 64 | Amiga |
|---|---|---|
| `pong_py` | ![pong_py on the C64](figures/screens/pong_py-c64.png) | ![pong_py on the Amiga](figures/screens/pong_py-amiga.png) |

## SDK games, RISC-V assembly

| project | Commodore 64 | Amiga |
|---|---|---|
| `asteroids_ascii` | ![asteroids_ascii on the C64](figures/screens/asteroids_ascii-c64.png) (.crt) | ![asteroids_ascii on the Amiga](figures/screens/asteroids_ascii-amiga.png) |
| `asteroids_graphics` | *not built: a function larger than an 8 KB flash bank* | ![asteroids_graphics on the Amiga](figures/screens/asteroids_graphics-amiga.png) |
| `breakout_ascii` | ![breakout_ascii on the C64](figures/screens/breakout_ascii-c64.png) (.crt) | ![breakout_ascii on the Amiga](figures/screens/breakout_ascii-amiga.png) |
| `breakout_graphics` | *not built: a function larger than an 8 KB flash bank* | ![breakout_graphics on the Amiga](figures/screens/breakout_graphics-amiga.png) |
| `frogger_ascii` | ![frogger_ascii on the C64](figures/screens/frogger_ascii-c64.png) (.crt) | ![frogger_ascii on the Amiga](figures/screens/frogger_ascii-amiga.png) |
| `frogger_graphics` | ![frogger_graphics on the C64](figures/screens/frogger_graphics-c64.png) (.crt) | ![frogger_graphics on the Amiga](figures/screens/frogger_graphics-amiga.png) |
| `pacman_ascii` | ![pacman_ascii on the C64](figures/screens/pacman_ascii-c64.png) (.crt) | ![pacman_ascii on the Amiga](figures/screens/pacman_ascii-amiga.png) |
| `pacman_graphics` | ![pacman_graphics on the C64](figures/screens/pacman_graphics-c64.png) (.crt) | ![pacman_graphics on the Amiga](figures/screens/pacman_graphics-amiga.png) |
| `platformer_ascii` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![platformer_ascii on the Amiga](figures/screens/platformer_ascii-amiga.png) |
| `platformer_graphics` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![platformer_graphics on the Amiga](figures/screens/platformer_graphics-amiga.png) |
| `pong_ascii` | ![pong_ascii on the C64](figures/screens/pong_ascii-c64.png) (.crt) | ![pong_ascii on the Amiga](figures/screens/pong_ascii-amiga.png) |
| `pong_graphics` | ![pong_graphics on the C64](figures/screens/pong_graphics-c64.png) (.crt) | ![pong_graphics on the Amiga](figures/screens/pong_graphics-amiga.png) |
| `prg32_bounce_ascii` | ![prg32_bounce_ascii on the C64](figures/screens/prg32_bounce_ascii-c64.png) (.crt) | ![prg32_bounce_ascii on the Amiga](figures/screens/prg32_bounce_ascii-amiga.png) |
| `prg32_bounce_graphics` | ![prg32_bounce_graphics on the C64](figures/screens/prg32_bounce_graphics-c64.png) (.crt) | ![prg32_bounce_graphics on the Amiga](figures/screens/prg32_bounce_graphics-amiga.png) |
| `raycaster_ascii` | ![raycaster_ascii on the C64](figures/screens/raycaster_ascii-c64.png) (.crt) | ![raycaster_ascii on the Amiga](figures/screens/raycaster_ascii-amiga.png) |
| `raycaster_graphics` | ![raycaster_graphics on the C64](figures/screens/raycaster_graphics-c64.png) (.crt) | ![raycaster_graphics on the Amiga](figures/screens/raycaster_graphics-amiga.png) |
| `space_invaders_ascii` | ![space_invaders_ascii on the C64](figures/screens/space_invaders_ascii-c64.png) (.crt) | ![space_invaders_ascii on the Amiga](figures/screens/space_invaders_ascii-amiga.png) |
| `space_invaders_graphics` | ![space_invaders_graphics on the C64](figures/screens/space_invaders_graphics-c64.png) (.crt) | ![space_invaders_graphics on the Amiga](figures/screens/space_invaders_graphics-amiga.png) |
| `tetris_ascii` | ![tetris_ascii on the C64](figures/screens/tetris_ascii-c64.png) (.crt) | ![tetris_ascii on the Amiga](figures/screens/tetris_ascii-amiga.png) |
| `tetris_graphics` | *not built: a function larger than an 8 KB flash bank* | ![tetris_graphics on the Amiga](figures/screens/tetris_graphics-amiga.png) |
| `wing_commander_ascii` | ![wing_commander_ascii on the C64](figures/screens/wing_commander_ascii-c64.png) (.crt) | ![wing_commander_ascii on the Amiga](figures/screens/wing_commander_ascii-amiga.png) |
| `wing_commander_graphics` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![wing_commander_graphics on the Amiga](figures/screens/wing_commander_graphics-amiga.png) |

## SDK feature demos, C

| project | Commodore 64 | Amiga |
|---|---|---|
| `animated_sprites` | ![animated_sprites on the C64](figures/screens/animated_sprites-c64.png) | ![animated_sprites on the Amiga](figures/screens/animated_sprites-amiga.png) |
| `audio_synth` | ![audio_synth on the C64](figures/screens/audio_synth-c64.png) (.crt) | ![audio_synth on the Amiga](figures/screens/audio_synth-amiga.png) |
| `dual_playfield` | ![dual_playfield on the C64](figures/screens/dual_playfield-c64.png) (.crt) | ![dual_playfield on the Amiga](figures/screens/dual_playfield-amiga.png) |
| `keyboard_input` | ![keyboard_input on the C64](figures/screens/keyboard_input-c64.png) | ![keyboard_input on the Amiga](figures/screens/keyboard_input-amiga.png) |
| `random_number` | ![random_number on the C64](figures/screens/random_number-c64.png) | ![random_number on the Amiga](figures/screens/random_number-amiga.png) |
| `save_data` | ![save_data on the C64](figures/screens/save_data-c64.png) | ![save_data on the Amiga](figures/screens/save_data-amiga.png) |
| `scrolling_parallax` | ![scrolling_parallax on the C64](figures/screens/scrolling_parallax-c64.png) (.crt) | ![scrolling_parallax on the Amiga](figures/screens/scrolling_parallax-amiga.png) |
| `splash_screen` | ![splash_screen on the C64](figures/screens/splash_screen-c64.png) | ![splash_screen on the Amiga](figures/screens/splash_screen-amiga.png) |
| `wifi_setup` | ![wifi_setup on the C64](figures/screens/wifi_setup-c64.png) | ![wifi_setup on the Amiga](figures/screens/wifi_setup-amiga.png) |

## SDK feature demos, RISC-V assembly

| project | Commodore 64 | Amiga |
|---|---|---|
| `animated_sprites_demo` | ![animated_sprites_demo on the C64](figures/screens/animated_sprites_demo-c64.png) (.crt) | ![animated_sprites_demo on the Amiga](figures/screens/animated_sprites_demo-amiga.png) |
| `dual_playfield_demo` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![dual_playfield_demo on the Amiga](figures/screens/dual_playfield_demo-amiga.png) |
| `random_number_demo` | ![random_number_demo on the C64](figures/screens/random_number_demo-c64.png) (.crt) | ![random_number_demo on the Amiga](figures/screens/random_number_demo-amiga.png) |
| `scrolling_parallax_demo` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![scrolling_parallax_demo on the Amiga](figures/screens/scrolling_parallax_demo-amiga.png) |
| `splash_screen_demo` | ![splash_screen_demo on the C64](figures/screens/splash_screen_demo-c64.png) (.crt) | ![splash_screen_demo on the Amiga](figures/screens/splash_screen_demo-amiga.png) |

## SDK cartridges

| project | Commodore 64 | Amiga |
|---|---|---|
| `audiotest` | ![audiotest on the C64](figures/screens/audiotest-c64.png) (.crt) | ![audiotest on the Amiga](figures/screens/audiotest-amiga.png) |
| `bachdemo` | ![bachdemo on the C64](figures/screens/bachdemo-c64.png) (.crt) | ![bachdemo on the Amiga](figures/screens/bachdemo-amiga.png) |
| `blackjack` | ![blackjack on the C64](figures/screens/blackjack-c64.png) (.crt) | ![blackjack on the Amiga](figures/screens/blackjack-amiga.png) |
| `devicedemo` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![devicedemo on the Amiga](figures/screens/devicedemo-amiga.png) |
| `moddemo` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![moddemo on the Amiga](figures/screens/moddemo-amiga.png) |
| `performancetest` | *not built: 64-bit integers (cc65 has none)* | ![performancetest on the Amiga](figures/screens/performancetest-amiga.png) |
| `poing` | *not built: 64-bit integers (cc65 has none)* | ![poing on the Amiga](figures/screens/poing-amiga.png) |
| `poingwall` | ![poingwall on the C64](figures/screens/poingwall-c64.png) (.crt) | ![poingwall on the Amiga](figures/screens/poingwall-amiga.png) |

## Construction Kit samples (Blocks)

| project | Commodore 64 | Amiga |
|---|---|---|
| `blk_asteroids` | ![blk_asteroids on the C64](figures/screens/blk_asteroids-c64.png) | ![blk_asteroids on the Amiga](figures/screens/blk_asteroids-amiga.png) |
| `blk_breakout` | ![blk_breakout on the C64](figures/screens/blk_breakout-c64.png) | ![blk_breakout on the Amiga](figures/screens/blk_breakout-amiga.png) |
| `blk_feature_tour` | ![blk_feature_tour on the C64](figures/screens/blk_feature_tour-c64.png) | ![blk_feature_tour on the Amiga](figures/screens/blk_feature_tour-amiga.png) |
| `blk_hello_blocks` | ![blk_hello_blocks on the C64](figures/screens/blk_hello_blocks-c64.png) | ![blk_hello_blocks on the Amiga](figures/screens/blk_hello_blocks-amiga.png) |
| `blk_lemon_catcher` | ![blk_lemon_catcher on the C64](figures/screens/blk_lemon_catcher-c64.png) | ![blk_lemon_catcher on the Amiga](figures/screens/blk_lemon_catcher-amiga.png) |
| `blk_pong` | ![blk_pong on the C64](figures/screens/blk_pong-c64.png) | ![blk_pong on the Amiga](figures/screens/blk_pong-amiga.png) |
| `blk_snake` | ![blk_snake on the C64](figures/screens/blk_snake-c64.png) | ![blk_snake on the Amiga](figures/screens/blk_snake-amiga.png) |
| `blk_space_invaders` | ![blk_space_invaders on the C64](figures/screens/blk_space_invaders-c64.png) | ![blk_space_invaders on the Amiga](figures/screens/blk_space_invaders-amiga.png) |

## featured repositories, C

| project | Commodore 64 | Amiga |
|---|---|---|
| `azzurra-s-pro-tennis-challenge` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![azzurra-s-pro-tennis-challenge on the Amiga](figures/screens/azzurra-s-pro-tennis-challenge-amiga.png) |
| `drumfight-napoli97` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![drumfight-napoli97 on the Amiga](figures/screens/drumfight-napoli97-amiga.png) |
| `entomotheparallelogramforce-napoli2010` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![entomotheparallelogramforce-napoli2010 on the Amiga](figures/screens/entomotheparallelogramforce-napoli2010-amiga.png) |
| `galleria2007` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![galleria2007 on the Amiga](figures/screens/galleria2007-amiga.png) |
| `outbun-napoli97` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![outbun-napoli97 on the Amiga](figures/screens/outbun-napoli97-amiga.png) |
| `sensationalsoccer` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![sensationalsoccer on the Amiga](figures/screens/sensationalsoccer-amiga.png) |
| `spiriti-napoli97` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![spiriti-napoli97 on the Amiga](figures/screens/spiriti-napoli97-amiga.png) |
| `thetrerroteconnection` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![thetrerroteconnection on the Amiga](figures/screens/thetrerroteconnection-amiga.png) |
| `youhavegotpizza-deluxeedition` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![youhavegotpizza-deluxeedition on the Amiga](figures/screens/youhavegotpizza-deluxeedition-amiga.png) |

## featured repositories, .prg32 binaries

| project | Commodore 64 | Amiga |
|---|---|---|
| `azzurra-s-pro-tennis-challenge_prg32` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![azzurra-s-pro-tennis-challenge_prg32 on the Amiga](figures/screens/azzurra-s-pro-tennis-challenge_prg32-amiga.png) |
| `drumfight-napoli97_prg32` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![drumfight-napoli97_prg32 on the Amiga](figures/screens/drumfight-napoli97_prg32-amiga.png) |
| `entomotheparallelogramforce-napoli2010_prg32` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![entomotheparallelogramforce-napoli2010_prg32 on the Amiga](figures/screens/entomotheparallelogramforce-napoli2010_prg32-amiga.png) |
| `galleria2007_prg32` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![galleria2007_prg32 on the Amiga](figures/screens/galleria2007_prg32-amiga.png) |
| `outbun-napoli97_prg32` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![outbun-napoli97_prg32 on the Amiga](figures/screens/outbun-napoli97_prg32-amiga.png) |
| `sensationalsoccer_prg32` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![sensationalsoccer_prg32 on the Amiga](figures/screens/sensationalsoccer_prg32-amiga.png) |
| `spiriti-napoli97_prg32` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![spiriti-napoli97_prg32 on the Amiga](figures/screens/spiriti-napoli97_prg32-amiga.png) |
| `thetrerroteconnection_prg32` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![thetrerroteconnection_prg32 on the Amiga](figures/screens/thetrerroteconnection_prg32-amiga.png) |
| `youhavegotpizza-deluxeedition_prg32` | *not built: RAM: data and drawing core exceed the C64 even with code in flash* | ![youhavegotpizza-deluxeedition_prg32 on the Amiga](figures/screens/youhavegotpizza-deluxeedition_prg32-amiga.png) |
