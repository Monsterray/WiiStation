/* PadTest DX is inside this program (padtest_exe). It wants the same memory, so a few instructions in high
   memory put it in place over us and start it. Nothing comes back: reset the console to leave it. */
#include "common.h"
#include <string.h>
#include <psxapi.h>
#include <psxetc.h>
#include <psxgpu.h>

extern const uint8_t padtest_exe[];

__asm__(
	".section .text\n.set push\n.set noreorder\n"
	"mover:\n"                          /* a0 to, a1 from, a2 end of to, a3 entry */
	"1: lw $8,0($5)\n addiu $5,$5,4\n sw $8,0($4)\n addiu $4,$4,4\n bne $4,$6,1b\n nop\n"
	"move $16,$7\n li $10,0xA0\n jalr $10\n li $9,0x44\n"      /* BIOS FlushCache */
	"li $29,0x801FFFF0\n move $4,$0\n move $5,$0\n jr $16\n nop\n"
	"mover_end:\n.set pop\n");
extern const uint8_t mover[], mover_end[];

void padtest_run(void)
{
	uint8_t *copy = (uint8_t *)0x80100000, *code = (uint8_t *)0x80180000;
	uint32_t head[8];
	memcpy(head, padtest_exe, sizeof head);     /* 4: entry, 6: address, 7: size */
	memcpy(copy, padtest_exe + 2048, head[7]);
	memcpy(code, mover, (uint32_t)(mover_end - mover));
	DrawSync(0);
	StopPAD();
	StopCallback();
	IRQ_MASK = 0;
	IRQ_STAT = 0;
	FlushCache();
	((void (*)(uint32_t, uint8_t *, uint32_t, uint32_t))code)(head[6], copy, head[6] + head[7], head[4]);
}
