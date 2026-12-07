; Wheel-only elapsed clock: 5/4 the normal tick rate, so spins take
; about 4/5 as long. All four wheel reads use this same time coordinate;
; the original delay curve, frame count, RNG/strength and result stay intact.
; The shared clock and every other caller remain unchanged.
BITS 16
ORG 0x0ed8
    pushf
    push bx
    push dx
    call 0x4d1c
    mov bx, 5
    mul bx
    mov bx, 4
    div bx
    pop dx
    pop bx
    popf
    ret
; Last 24 bytes of the retired category decoder, before live code at 0EF0h.
times 24-($-$$) db 0x90
