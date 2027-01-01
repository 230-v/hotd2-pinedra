/* game.h: the addresses of another game that the runtime needs */
#ifndef GAME_H
#define GAME_H
#ifdef PORT_HOTD2A    /* arcade The House of the Dead 2, USA (NAOMI, hotd2; hotdarc/) */
#define GAME_START      0u
#define GAME_INITSCT    0u
#define GAME_INITLIBH   0u
#define GAME_MAIN       0u
#define GAME_ERRNO      0u
#define GAME_INTEVT_COPY       0x8C000618u   /* the BIOS's exception code's copy, as for the other NAOMI games (not checked with this game's own BIOS) */
#define GAME_NL_LIST_PTRS      0u
#define GAME_MAIN_MODE         0u
#define GAME_SUB_MODE          0u
/* its wait for the V-blank: steps of the background unpacking (0C0686D2), as in the Dreamcast version; a wait only while there is nothing to unpack */
#define GAME_WAIT_LO           0x0C0A3BE4u
#define GAME_WAIT_HI           0x0C0A3BECu
#define GAME_WAIT_CALLBACK     0x0C0686CEu
#define GAME_WAIT_CALLBACK_N   0xCu
#define GAME_WAIT_IF           (*(volatile unsigned char *)0x0C3CEF58u == 0)
/* ... and the entries of the two it calls each time round: the translator inside the program (sh4_jit.c) has its safe points at entries and loops' heads, not at every 256th
   instruction, and was never seen in the lines above: no sleep in the wait at all (2027-01-01: chapter 3's street 38 a second, 47 before) */
#define GAME_WAIT_ALSO(at)     ((at) == 0x0C0A3A3Cu || (at) == 0x0C0A3C46u || (at) == 0x0C0A3BCCu)
#define PORT_CIPHER_KEY        0x0FFFFFFFu   /* its ROM board has no 315-5881 */
#define GAME_HUD_TEX           0x900000u     /* 800000-927FFF stays empty in the attract mode and all six chapters (PND_VRAM_SCAN, 2026-12-31) */
#elif defined(PORT_HOTD2)     /* Dreamcast The House of the Dead 2, US 1.001 (hotd/) */
#define GAME_START      0u
#define GAME_INITSCT    0u
#define GAME_INITLIBH   0u
#define GAME_MAIN       0u
#define GAME_ERRNO      0u
#define GAME_INTEVT_COPY       0x8C001FF0u   /* not looked for: an unused word below the program */
#define GAME_NL_LIST_PTRS      0u
#define GAME_MAIN_MODE         0u
#define GAME_SUB_MODE          0u
/* the wait: 512 steps of its unpacking in the background, again and again until the V-blank. With nothing to unpack (the byte at 0C1E54FC is 0) each step returns at once: a
   wait. With something it is work, nearly all of a load's: until 2026-12-29 it napped there too, and the loads took 3 to 4 times as long */
#define GAME_WAIT_LO           0x0C01B88Cu
#define GAME_WAIT_HI           0x0C01B8A0u
#define GAME_WAIT_CALLBACK     0x0C01B78Eu
#define GAME_WAIT_CALLBACK_N   8u
#define GAME_WAIT_IF           (*(volatile unsigned char *)0x0C1E54FCu == 0)
#define GAME_WAIT2_LO          0x0C01F18Au   /* and for the next V-blank alone (0C27B82C) */
#define GAME_WAIT2_HI          0x0C01F194u
/* Sega's sound library waiting for the sound processor's answer (the words at 5C, 98 and B4 of sound RAM): it gives up after 4 million looks, seconds on the machine but a few
   milliseconds here, and then leaves the bank of sounds out (sh4.c) */
#define GAME_SOUND_WAIT(at)    ((at) - 0x0C0395F6u < 8u || (at) - 0x0C0396BAu < 0x14u || (at) - 0x0C039726u < 0x14u || (at) - 0x0C0390DCu < 0x14u || \
                                (at) - 0x0C0399F0u < 0x1Au || (at) - 0x0C039A3Au < 8u || (at) - 0x0C039A50u < 0x2Au)
#define GAME_HUD_TEX           0x7E0000u     /* not looked for yet */
/* its two program modules (PRG.AFS): one slot; the loader starts reading one, LOADED is the module's own first address, called when it is there */
#define GAME_BLOCK_AT          0x0C42E000u   /* (where the translator's map begins; the modules at 0C42E180) */
#define GAME_BLOCK_LOADER      0x0C023D48u
#define GAME_BLOCK_LOADED      0x0C42E180u
#define GAME_SUB_AT            0x0C4AC0C0u   /* beside prg0: one of the disc's six programs for the bosses (the first AFS after PRG.AFS), read there from the disc */
#define GAME_SUB_END           0x0C4B4000u
#define GAME_SUB_NAME          "boss"        /* how their names begin (the built-in translator's list, von_blocks.c) */
#elif defined(PORT_DC)   /* the Dreamcast version, T13004N 1.000 */
#define GAME_START      0u
#define GAME_INITSCT    0u
#define GAME_INITLIBH   0u
#define GAME_MAIN       0u
#define GAME_ERRNO      0u
/* where its exception code keeps INTEVT */
#define GAME_INTEVT_COPY       0x8C055A50u
#define GAME_NL_LIST_PTRS      0u
#define GAME_MAIN_MODE         0u
#define GAME_SUB_MODE          0u
/* the wait for the V-blank (it reads a clock in a loop: 0C0274D0) */
#define GAME_WAIT_LO           0x0C028DB8u
#define GAME_WAIT_HI           0x0C028DE0u
#define GAME_WAIT_CALLBACK     0x0C0274D0u   /* reads the clock */
#define GAME_WAIT_CALLBACK_N   4u
/* its program modules (Z*54.BIN and ZCHRSEL.BIN, unpacked): one slot */
#define GAME_BLOCK_AT          0x8C270000u
#define GAME_BLOCK_LOADER      0x8C0D2B34u   /* unpacks a module there (called from the main loop only) */
#define GAME_BLOCK_LOADED      0x8C01F124u   /* what it calls when the module is in place (others do too) */
/* texture memory for the statistics overlay's font (pnd_hud.c); not looked for yet */
#define GAME_HUD_TEX           0x7E0000u
#else
#define GAME_START      0u
#define GAME_INITSCT    0u
#define GAME_INITLIBH   0u
#define GAME_MAIN       0u
#define GAME_ERRNO      0u
/* the BIOS's exception code's copy of INTEVT, as for every NAOMI game (Crazy Taxi's port) */
#define GAME_INTEVT_COPY       0x8C000618u
#define GAME_NL_LIST_PTRS      0u
#define GAME_MAIN_MODE         0u
#define GAME_SUB_MODE          0u
/* the wait for the flip: two loops, 0C056058 and 0C056098, that call the idle callbacks 0C0216C0 until it comes */
#define GAME_WAIT_LO           0x0C056058u
#define GAME_WAIT_HI           0x0C0560C0u
#define GAME_WAIT_CALLBACK     0x0C0216C0u
#define GAME_WAIT_CALLBACK_N   0x24u         /* (the whole of it: it goes over the list) */
/* the code blocks the game swaps in and out (five, one at a time) */
#define GAME_BLOCK_AT          0x0C220000u
#define GAME_BLOCK_LOADER      0x0C026DF4u   /* unpacks a block there (called from the main loop only) */
#define GAME_BLOCK_LOADED      0x0C047E64u   /* what it calls when the block is in place */
/* the game's own key in its ROM board's 315-5881 (as MAME and Flycast list it) */
#define PORT_CIPHER_KEY        0x28010715u
/* texture memory this game leaves free, for the statistics overlay's font (pnd_hud.c): 128 KB */
#define GAME_HUD_TEX           0xFE0000u
#endif
#endif
