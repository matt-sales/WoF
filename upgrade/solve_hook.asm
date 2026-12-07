; Solve input has already uppercased and bounded AX to A..Z at 06C8.
; Preserve the existing no-empty-slots rejection, and also reject letters
; called before this solve (available table entry is zero). Solving itself
; does not change that table, so a missing letter can still occur repeatedly.
; CF=1 sends the caller back through its timer/key loop without advancing.
BITS 16
ORG 0x0e9a
    push bx
    cmp word [bp-0x12], 0
    je .reject
    mov bx, ax
    cmp byte [bx+0x7baf], 0
    je .reject
    pop bx
    clc
    ret
.reject:
    pop bx
    stc
    ret
; Reserved space after the bonus bridge, within the retired XOR decoder.
times 48-($-$$) db 0x90
