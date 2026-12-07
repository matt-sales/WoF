; Human spin strength: independent of RNG, timed by the BIOS clock rather
; than the emulated CPU's instruction rate. Original BP frame is preserved.
; Human phase -14 adds fourteen fastest steps (86 total, about 20% more
; than 72). Phase 48 still gives the original minimum of 24 steps.
; The safe delay adapter uses delay[0] while the phase is negative.
strength_spin:
    push bx
    push cx
    push dx
    push si
    push di
    push bp
    push es
    mov ax, [0x7ce6]             ; active player; 4804 = last human index
    cmp ax, [0x4804]
    jg .computer
    mov byte [cs:meter_active], 1
    mov word [cs:strength_level], 1
    mov word [cs:strength_direction], 1
    mov byte [cs:strength_extended], 0
    ; The obsolete category scratch area is only borrowed for text drawing.
    ; Save it and the covered CGA pixels; leave the current CSV label intact.
    mov si, 0x6a18
    mov di, strength_text_save
    push ds
    pop es
    mov cx, 13
.save_text:
    mov al, [si]
    mov [cs:di], al
    inc si
    inc di
    loop .save_text
    xor ax, ax
    call strength_screen
    mov al, 0
    mov bx, 0                   ; opaque cover over the entire puzzle band
    mov dx, 0
    mov cx, 104
    mov si, 80
    call strength_fill
    mov al, 0xff
    mov bx, 37                  ; white frame x=148..171, y=24..77
    mov dx, 24
    mov cx, 54
    mov si, 6
    call strength_fill
    xor al, al
    mov bx, 38
    mov dx, 26
    mov cx, 50
    mov si, 4
    call strength_fill
    mov si, strength_title
    mov dx, 14
    mov bx, 128
    call strength_text
    mov si, strength_prompt
    mov dx, 94
    mov bx, 128
    call strength_text
    call strength_paint
    xor ah, ah
    int 0x1a
    mov [cs:strength_tick], dx
.poll:
    ; DOS extended F1 is two bytes (00,3B). Other keys never lock the meter.
    mov ah, 6
    mov dl, 0xff
    int 0x21
    jz .clock
    test al, al
    jnz .key
    mov byte [cs:strength_extended], 1
    jmp .clock
.key:
    cmp byte [cs:strength_extended], 1
    mov byte [cs:strength_extended], 0
    jne .clock
    cmp al, 0x3b
    je .locked
.clock:
    xor ah, ah
    int 0x1a
    cmp dx, [cs:strength_tick]
    je .poll
    mov [cs:strength_tick], dx
    call strength_advance
    call strength_paint
    jmp .poll
.locked:
    mov ax, [cs:strength_level]
    mov [cs:locked_strength], ax
    mov ax, 1
    call strength_screen        ; restore pixels covered by the meter
    mov si, strength_text_save
    mov di, 0x6a18
    mov cx, 13
.restore_text:
    mov al, [cs:si]
    mov [di], al
    inc si
    inc di
    loop .restore_text
    mov byte [cs:meter_active], 0
    mov ax, 24
    sub ax, [cs:locked_strength]
    mov bx, 62
    mul bx
    mov bx, 23
    div bx
    sub ax, 14                   ; phase 48 at level 1; -14 at level 24
    mov [cs:selected_phase], ax
    jmp .return
.computer:
    call far [cs:native_random]   ; unchanged original rand(0,24), no UI
.return:
    pop es
    pop bp
    pop di
    pop si
    pop dx
    pop cx
    pop bx
    retf

; One level per BIOS tick, including both endpoints. A full oscillation is
; 46 ticks. The Windows host supplies a meter-only double-rate clock,
; so a full cycle takes about 1.26 seconds. No shared timer reset or RNG.
strength_advance:
    mov ax, [cs:strength_level]
    add ax, [cs:strength_direction]
    cmp ax, 24
    jb .low
    mov ax, 24
    mov word [cs:strength_direction], -1
.low:
    cmp ax, 1
    ja .store
    mov ax, 1
    mov word [cs:strength_direction], 1
.store:
    mov [cs:strength_level], ax
    ret

; FAR replacement for MOV BX,[BP-0Eh]; SHL BX,1 in the wheel loop.
; Negative human phases add fast frames before the existing slowdown curve.
; Clamp only the lookup index, never the signed loop counter. Computer
; phases are nonnegative and use exactly the original delay indices.
strength_delay_index:
    mov bx, [bp-0x0e]
    test bx, bx
    jns .index
    xor bx, bx
.index:
    shl bx, 1
    retf

strength_paint:
    xor al, al
    mov bx, 38
    mov dx, 28
    mov cx, 48
    mov si, 4
    call strength_fill
    mov cx, [cs:strength_level]
    shl cx, 1
    mov dx, 76
    sub dx, cx
    mov al, 0x55                 ; cyan, 4 pixels per byte, 2 rows per level
    call strength_fill
    ret

; AL=2-bit repeated CGA pattern, BX=byte x, DX=y, CX=height, SI=width bytes.
; The opaque cover is x=0..319,y=0..103, hiding every puzzle tile. Preserve original registers.
strength_fill:
    pushad
    push es
    mov [cs:strength_pattern], al
    mov bp, cx
    mov ax, 0xb800
    mov es, ax
    cld
.row:
    mov ax, dx
    shr ax, 1
    imul ax, ax, 80
    mov di, ax
    test dl, 1
    jz .even
    add di, 8192
.even:
    add di, bx
    mov cx, si
    mov al, [cs:strength_pattern]
    rep stosb
    inc dx
    dec bp
    jnz .row
    pop es
    popad
    ret

; AL=0 save or 1 restore; CGA's alternating scanline banks are handled per row.
strength_screen:
    pushad
    push ds
    push es
    mov [cs:strength_restore], al
    mov ax, 0xb800
    mov ds, ax
    push cs
    pop es
    mov di, strength_pixels
    cmp byte [cs:strength_restore], 0
    je .setup
    push cs
    pop ds
    mov es, ax
    mov si, strength_pixels
.setup:
    mov bx, 0
    cld
.row:
    mov ax, bx
    shr ax, 1
    imul ax, ax, 80
    test bl, 1
    jz .even
    add ax, 8192
.even:
    cmp byte [cs:strength_restore], 0
    jne .restore_row
    mov si, ax
    jmp .copy
.restore_row:
    mov di, ax
.copy:
    mov cx, 80
    rep movsb
    inc bx
    cmp bx, 104
    jb .row
    pop es
    pop ds
    popad
    ret

; CS:SI text <=12 characters. Original near adapter takes a DGROUP string.
strength_text:
    mov di, 0x6a18
.copy:
    mov al, [cs:si]
    inc si
    mov [di], al
    inc di
    test al, al
    jnz .copy
    push dx
    push bx
    push word 3
    push word 0x6a18
    push word 1
    call far [cs:native_text]
    add sp, 10
    ret

native_text: dw 0x0dd8, 0        ; segment words relocated by build_patch.py
native_random: dw 0x0e00, 0
strength_title: db 'STRENGTH',0
strength_prompt: db 'F1: STOP',0
strength_level: dw 1
strength_direction: dw 1
strength_tick: dw 0
locked_strength: dw 0
selected_phase: dw 0
meter_active: db 0
strength_extended: db 0
strength_pattern: db 0
strength_restore: db 0
strength_text_save: times 13 db 0
strength_pixels: times 8320 db 0
