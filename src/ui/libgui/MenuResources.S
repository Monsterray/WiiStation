   .rodata

   .globl BackgroundTexture
   .balign 32
   BackgroundTexture:
   .incbin	"libgui/resources/bg.tx"
   .globl BackgroundTexture_length
   BackgroundTexture_length:
   .long (BackgroundTexture_length - BackgroundTexture)

   .globl LogoTexture
   .balign 32
   LogoTexture:
#ifdef HW_RVL
   .incbin	"libgui/resources/wiiSXRX.tx"
#else
   .incbin	"libgui/resources/cubeSXRX.tx"
#endif
   .globl LogoTexture_length
   LogoTexture_length:
   .long (LogoTexture_length - LogoTexture)

   .globl ControlEmptyTexture
   .balign 32
   ControlEmptyTexture:
   .incbin	"libgui/resources/cntrlEmpty.tx"
   .globl ControlEmptyTexture_length
   ControlEmptyTexture_length:
   .long (ControlEmptyTexture_length - ControlEmptyTexture)

   .globl ControlGamecubeTexture
   .balign 32
   ControlGamecubeTexture:
   .incbin	"libgui/resources/cntrlGC.tx"
   .globl ControlGamecubeTexture_length
   ControlGamecubeTexture_length:
   .long (ControlGamecubeTexture_length - ControlGamecubeTexture)

   .globl ControlHidGamecubeTexture
   .balign 32
   ControlHidGamecubeTexture:
   .incbin	"libgui/resources/cntrlHidGC.tx"
   .globl ControlHidGamecubeTexture_length
   ControlHidGamecubeTexture_length:
   .long (ControlHidGamecubeTexture_length - ControlHidGamecubeTexture)

   .globl ControlClassicTexture
   .balign 32
   ControlClassicTexture:
   .incbin	"libgui/resources/cntrlClassic.tx"
   .globl ControlClassicTexture_length
   ControlClassicTexture_length:
   .long (ControlClassicTexture_length - ControlClassicTexture)

   .globl ControlWiimoteNunchuckTexture
   .balign 32
   ControlWiimoteNunchuckTexture:
   .incbin	"libgui/resources/cntrlWNC.tx"
   .globl ControlWiimoteNunchuckTexture_length
   ControlWiimoteNunchuckTexture_length:
   .long (ControlWiimoteNunchuckTexture_length - ControlWiimoteNunchuckTexture)

   .globl ControlWiimoteTexture
   .balign 32
   ControlWiimoteTexture:
   .incbin	"libgui/resources/cntrlWM.tx"
   .globl ControlWiimoteTexture_length
   ControlWiimoteTexture_length:
   .long (ControlWiimoteTexture_length - ControlWiimoteTexture)

   .globl PsxControllerTexture
   .balign 32
   PsxControllerTexture:
   .incbin	"libgui/resources/psxCntrl.tx"
   .globl PsxControllerTexture_length
   PsxControllerTexture_length:
   .long (PsxControllerTexture_length - PsxControllerTexture)
   
   .globl GConTexture
   .balign 32
   GConTexture:
   .incbin	"libgui/resources/GCon.tx"
   .globl GConTexture_length
   GConTexture_length:
   .long (GConTexture_length - GConTexture)
   
   .globl JustTexture
   .balign 32
   JustTexture:
   .incbin	"libgui/resources/Just.tx"
   .globl JustTexture_length
   JustTexture_length:
   .long (JustTexture_length - JustTexture)
   
   .globl PSMouseTexture
   .balign 32
   PSMouseTexture:
   .incbin	"libgui/resources/PSMouse.tx"
   .globl PSMouseTexture_length
   PSMouseTexture_length:
   .long (PSMouseTexture_length - PSMouseTexture)

