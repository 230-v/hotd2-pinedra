/* naomi.h: a NAOMI board for the runtime (a build with MACHINE = naomi in port/port.conf): what naomi_rom.c and
   naomi_maple.c share with each other and with hw.c, runner.c and platform.c. */
#ifndef PORT_NAOMI_H
#define PORT_NAOMI_H
#include <stdint.h>
#include <stddef.h>

/* runner.c: the folder with the state at the game's entry and the ROMs (--data DIR); port/README-naomi.md lists its files */
extern const char *port_data_dir;
void naomi_load_state(void);
void naomi_save(void);                  /* the battery RAM to its file (at the program's end) */

/* hw.c: an access to a register of the ROM board, the G1 DMA or the Maple bus; 1 when it was one of theirs */
int naomi_mmio_read(uint32_t a, int size, uint32_t *v);
int naomi_mmio_write(uint32_t a, uint32_t v, int size);

/* naomi_maple.c: the Maple bus's registers, as above */
int naomi_maple_read(uint32_t a, uint32_t *v);
int naomi_maple_write(uint32_t a, uint32_t v);
void naomi_maple_init(void);

/* platform.c: the cabinet's controls, once a frame. steer -128 (left) to 127, accel and brake 0 to 255 */
#define NAOMI_IN_START 0x01u
#define NAOMI_IN_SERVICE 0x02u
#define NAOMI_IN_TEST 0x04u
#define NAOMI_IN_COIN 0x08u
#define NAOMI_IN_GEAR_DRIVE 0x10u
#define NAOMI_IN_GEAR_REVERSE 0x20u
/* here (Virtual-On) steer and accel carry players 1 and 2's JVS switches, 16 bits each, brake nothing: VO_* */
void naomi_inputs(int steer, int accel, int brake, unsigned buttons);
#define VO_UP 0x2000u
#define VO_DOWN 0x1000u
#define VO_LEFT 0x0800u
#define VO_RIGHT 0x0400u
#define VO_TRIGGER 0x0200u
#define VO_TURBO 0x0100u

/* hw.c */
void hw_raise(int bit);
void hw_raise_later(int bit, unsigned us);

#endif
