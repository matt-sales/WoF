; Test-only launcher: execute the exact MENU.EXE, inject BIOS keys, capture CGA
; video RAM, then terminate the child after a bounded smoke-test interval.
BITS 16
ORG 0x100
start:
    mov ax, cs
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0xfff0
    mov bx, 0x1000
    mov ah, 0x4a
    int 0x21
    mov ax, 0x3508
    int 0x21
    mov [old_timer], bx
    mov [old_timer+2], es
    mov ah, 0x34
    int 0x21
    mov [indos], bx
    mov [indos+2], es
    mov ax, 0x3521
    int 0x21
    mov [old_dos], bx
    mov [old_dos+2], es
    mov dx, dos_hook
    mov ax, 0x2521
    int 0x21
    mov dx, timer
    mov ax, 0x2508
    int 0x21
    mov ax, cs
    mov es, ax
    mov [exec_params+4], ax
    mov [exec_params+8], ax
    mov [exec_params+12], ax
    mov bx, exec_params
    mov dx, executable
    mov ax, 0x4b00
    int 0x21
    push cs
    pop ds
    mov [modes+12], ax
    pushf
    pop word [modes+14]
    mov ah, 0x4d
    int 0x21
    mov [modes+10], ax
    mov di, snap2
    mov bx, 2
    call capture
    mov ax, [old_dos+2]
    mov ds, ax
    mov dx, [cs:old_dos]
    mov ax, 0x2521
    int 0x21
    push cs
    pop ds
    mov ax, [old_timer+2]
    mov ds, ax
    mov dx, [cs:old_timer]
    mov ax, 0x2508
    int 0x21
    push cs
    pop ds
    mov dx, snap0name
    mov si, snap0
    call save
    mov dx, snap1name
    mov si, snap1
    call save
    mov dx, snap2name
    mov si, snap2
    call save
    mov dx, metaname
    xor cx, cx
    mov ah, 0x3c
    int 0x21
    mov bx, ax
    mov dx, modes
    mov cx, 160
    mov ah, 0x40
    int 0x21
    mov ah, 0x3e
    int 0x21
    mov dx, spin_name
    xor cx, cx
    mov ah, 0x3c
    int 0x21
    mov bx, ax
    mov dx, spin_meta
    mov cx, 256
    mov ah, 0x40
    int 0x21
    mov ah, 0x3e
    int 0x21
    mov ax, 0x4c00
    int 0x21
save:
    xor cx, cx
    mov ah, 0x3c
    int 0x21
    mov bx, ax
    mov dx, si
    mov cx, 16384
    mov ah, 0x40
    int 0x21
    mov ah, 0x3e
    int 0x21
    ret
timer:
    pusha
    push ds
    push es
    push cs
    pop ds
    inc word [ticks]
    cmp word [ticks], 3600
    jae .stop
    mov ax, [ticks]
    xor dx, dx
    mov cx, 64
    div cx
    test dx, dx
    jnz .done
    cmp ax, 1
    jne .not_first
    mov di, snap0
    mov bx, 0
    call capture
.not_first:
    cmp ax, 8
    jne .not_second
    mov di, snap1
    mov bx, 1
    call capture
.not_second:
    sub ax, 10
    cmp ax, key_count
    jae .done
    mov bx, ax
    shl bx, 1
    mov cx, [keys+bx]
    mov ax, 0x40
    mov es, ax
    mov bx, [es:0x1c]
    mov [es:bx], cx
    add bx, 2
    cmp bx, 0x3e
    jb .tail
    mov bx, 0x1e
.tail:
    mov [es:0x1c], bx
    jmp .done
.stop:
    ; DOSBox-only harness: terminate the child even while DOS console input
    ; is blocked. This launcher is never installed as part of the game.
    mov byte [quit], 1
.done:
    pop es
    pop ds
    popa
    jmp far [cs:old_timer]
dos_hook:
    cmp ah, 0x4c
    je .exit
    cmp ah, 0x3f
    jne .not_read
    mov [cs:last_read_dx], dx
    mov [cs:last_read_ds], ds
    mov [cs:last_read_bx], bx
.not_read:
    cmp ah, 6
    jne .pass
    cmp dl, 0xff
    jne .pass
    push bp
    mov bp, sp
    cmp byte [cs:quit], 1
    je .finish
    cmp byte [cs:modes+6], 0
    jne .not_board
    cmp word [cs:key_index], 8
    jne .not_board
    cmp word [ss:bp+2], 0x4d37
    jne .not_board
    pusha
    push ds
    push es
    push cs
    pop es
    mov di, modes+64
    mov si, 0x7b7a
    mov cx, 52
    cld
    rep movsb
    mov si, 0x7c98
    mov cx, 32
    rep movsb
    mov ax, [ss:bp+4]
    mov [cs:game_segment], ax
    mov byte [cs:modes+6], 1
    pop es
    pop ds
    popa
    jmp .ordinary
.not_board:
    mov ax, [ss:bp+4]
    sub ax, 0x3000
    cmp ax, [cs:game_segment]
    jne .check_after_spin
    call inspect_meter
    jmp .ordinary
.check_after_spin:
    cmp word [cs:key_index], key_count
    jne .ordinary
    cmp byte [cs:meter_seen], 1
    jne .ordinary
    cmp word [ss:bp+2], 0x4d37
    je .spin_done
    cmp word [ss:bp+2], 0x4d4a
    jne .ordinary
    cmp word [ss:bp+8], 0x08d6
    jne .ordinary
.spin_done:
    call capture_spin
    jmp .finish
.ordinary:
    push bx
    cmp word [cs:key_index], 0
    je .check_key
    ; Feed the game's blocking getch, never its key-flushing/kbhit polls.
    cmp word [ss:bp+2], 0x4d37
    je .check_key
    mov ax, [ss:bp+4]
    sub ax, 0x3000
    cmp ax, [cs:game_segment]
    je .check_key
    cmp word [ss:bp+2], 0x4d4a
    jne .empty
    cmp word [ss:bp+8], 0x01b1
    jne .empty
.check_key:
    mov bx, [cs:key_index]
    cmp bx, key_count
    jae .empty
    mov ax, [cs:ticks]
    cmp ax, [cs:next_key]
    jb .empty
    shl bx, 1
    mov ax, [cs:keys+bx]
    cmp byte [cs:extended], 0
    jne .extended
    test al, al
    jnz .consume
    mov byte [cs:extended], 1
    jmp .ready
.extended:
    mov al, ah
    mov byte [cs:extended], 0
.consume:
    inc word [cs:key_index]
    mov bx, [cs:ticks]
    add bx, 16
    mov [cs:next_key], bx
.ready:
    and word [ss:bp+6], ~0x40
    pop bx
    pop bp
    iret
.empty:
    xor al, al
    or word [ss:bp+6], 0x40
    pop bx
    pop bp
    iret
.finish:
    push ds
    push cs
    pop ds
    mov di, snap2
    mov bx, 2
    call capture
    mov ax, [key_index]
    mov [modes+4], ax
    pop ds
    pop bp
    mov ax, 0x4c00
.pass:
    jmp far [cs:old_dos]
.exit:
    pusha
    push ds
    push es
    mov [cs:modes+8], ax
    mov [cs:modes+10], ds
    mov di, snap2
    mov bx, 2
    call capture
    mov ds, [cs:last_read_ds]
    mov si, [cs:last_read_dx]
    push cs
    pop es
    mov di, modes+16
    mov cx, 16
    cld
    rep movsw
    pop es
    pop ds
    popa
    jmp far [cs:old_dos]
inspect_meter:
    pusha
    push es
    mov ax, [ss:bp+4]
    mov es, ax
    cmp byte [cs:meter_seen], 1
    je .trace
    mov byte [cs:meter_seen], 1
    mov ax, [cs:ticks]
    add ax, STOP_TICKS
    mov [cs:next_key], ax
    mov ax, [0x68e]
    mov [cs:spin_meta+6], ax
    mov ax, [0x690]
    mov [cs:spin_meta+8], ax
.trace:
    mov ax, [es:STRENGTH_LEVEL]
    mov bx, [cs:spin_meta]
    cmp bx, 80
    jae .done
    test bx, bx
    jz .keep
    cmp al, [cs:spin_meta+16+bx-1]
    je .done
.keep:
    mov [cs:spin_meta+16+bx], al
    inc word [cs:spin_meta]
    cmp al, 24
    jne .done
    mov di, snap1
    mov bx, 1
    call capture
.done:
    pop es
    popa
    ret
capture_spin:
    pusha
    push es
    mov ax, [cs:game_segment]
    add ax, 0x3000
    mov es, ax
    mov ax, [es:LOCKED_STRENGTH]
    mov [cs:spin_meta+2], ax
    mov ax, [es:SELECTED_PHASE]
    mov [cs:spin_meta+4], ax
    mov ax, [0x68e]
    mov [cs:spin_meta+10], ax
    mov ax, [0x690]
    mov [cs:spin_meta+12], ax
    mov byte [cs:spin_meta+14], 1
    push cs
    pop es
    mov si, 0x9c44
    mov di, spin_meta+96
    mov cx, 72
    cld
    rep movsw
    pop es
    popa
    ret
capture:
    pusha
    push ds
    push es
    mov ax, 0x40
    mov es, ax
    mov dl, [es:0x49]
    mov [cs:modes+bx], dl
    mov ax, 0xb800
    mov ds, ax
    push cs
    pop es
    xor si, si
    mov cx, 8192
    cld
    rep movsw
    pop es
    pop ds
    popa
    ret
game_segment: dw 0
meter_seen: db 0
spin_name: db "SPIN.BIN",0
spin_meta: times 256 db 0
old_timer: dd 0
old_dos: dd 0
indos: dd 0
ticks: dw 0
next_key: dw 32
key_index: dw 0
extended: db 0
quit: db 0
modes: times 160 db 0
last_read_dx: dw 0
last_read_ds: dw 0
last_read_bx: dw 0
exec_params: dw 0, command_tail, 0, 0x5c, 0, 0x6c, 0
command_tail: db 0,13
executable: db 'MENU.EXE',0
snap0name: db 'SNAP0.BIN',0
snap1name: db 'SNAP1.BIN',0
snap2name: db 'SNAP2.BIN',0
metaname: db 'MODES.BIN',0
keys:
    dw 0x3920,0x3b00,0x3d00
    dw 0x1454,0x1245,0x1f53,0x1454,0x1c0d
    dw 0x3920,0x3b00,0x3b00
key_count equ ($-keys)/2
align 16
snap0: times 16384 db 0
snap1: times 16384 db 0
snap2: times 16384 db 0
