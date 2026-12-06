; FAR adapters in retired original ANSWERS.DAT setup code. DS is DGROUP.
BITS 16
ORG 0x0dd8
; Original near draw-text ABI is (font, text, color, x, y). Re-push the
; arguments to omit this adapter's FAR return address from its near frame.
native_text_adapter:
    push bp
    mov bp, sp
    push word [bp+14]
    push word [bp+12]
    push word [bp+10]
    push word [bp+8]
    push word [bp+6]
    call 0x4ec2
    add sp, 10
    pop bp
    retf
times 0x0e00-($-$$+0x0dd8) db 0x90
native_random_adapter:
    push word 24
    push word 0
    call 0x0fe5
    add sp, 4
    retf
nop
