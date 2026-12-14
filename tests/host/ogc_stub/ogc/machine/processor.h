/* Host stand-in for libogc's ogc/machine/processor.h: interrupts on and off do nothing on the host. */
#ifndef WS_HOST_OGC_PROCESSOR_H
#define WS_HOST_OGC_PROCESSOR_H
typedef unsigned int u32;
#define _CPU_ISR_Disable(level) ((level) = 0)
#define _CPU_ISR_Restore(level) ((void)(level))
#endif
