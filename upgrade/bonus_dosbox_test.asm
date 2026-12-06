; Bonus integration test: a test-only RAM trampoline skips the played rounds
; after normal startup, then enters the original bonus routine 2079h.
; The installed executable is never modified by this test.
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
    mov cx, 64
    mov ah, 0x40
    int 0x21
    mov ah, 0x3e
    int 0x21
    mov dx, bonus_name
    xor cx, cx
    mov ah, 0x3c
    int 0x21
    mov bx, ax
    mov dx, bonus_meta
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
    cmp word [ticks], 3000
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
    cmp ax, 0xffff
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
    ; At the first Round-1 blocking read the database is already open. Redirect
    ; this test execution to a small near stub in retired code, which calls
    ; the original bonus entry with a human winner and round index three.
    cmp byte [cs:bonus_started], 0
    jne .bonus_active
    cmp word [cs:key_index], 8
    jne .bonus_active
    cmp word [ss:bp+2], 0x4d37
    jne .bonus_active
    pusha
    push ds
    push es
    mov ax, [ss:bp+4]
    mov es, ax
    push cs
    pop ds
    mov si, bonus_stub
    mov di, 0x0ec0
    mov cx, bonus_stub_end-bonus_stub
    cld
    rep movsb
    mov word [ss:bp+2], 0x0ec0
    mov byte [bonus_started], 1
    pop es
    pop ds
    popa
    pop bp
    iret
.bonus_active:
    cmp byte [cs:bonus_started], 1
    jne .ordinary_input
    ; Capture the free-only board as the consonant selector begins polling.
    cmp byte [cs:free_captured], 0
    jne .check_finished
    cmp word [ss:bp+2], 0x4d4a
    jne .check_finished
    cmp word [ss:bp+8], 0x422f
    jne .check_finished
    call capture_free
.check_finished:
    cmp word [cs:key_index], key_count
    jne .ordinary_input
    cmp word [0x480c], 1
    jne .ordinary_input
    ; Cleanup immediately before the timed solve marks all chosen letters used.
    cmp byte [0x7baf+'C'], 0
    jne .ordinary_input
    cmp byte [0x7baf+'D'], 0
    jne .ordinary_input
    cmp byte [0x7baf+'M'], 0
    jne .ordinary_input
    cmp byte [0x7baf+'A'], 0
    je .finish
.ordinary_input:
    push bx
    cmp word [cs:key_index], 0
    je .check_key
    ; Feed the game's blocking getch, never its key-flushing/kbhit polls.
    cmp word [ss:bp+2], 0x4d37
    je .check_key
    cmp byte [cs:bonus_started], 1
    jne .empty
    cmp word [ss:bp+2], 0x4d4a
    jne .empty
    cmp word [ss:bp+8], 0x422f
    je .check_key
    cmp word [ss:bp+8], 0x4139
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
    add bx, 64
    cmp byte [cs:bonus_started], 0
    je .store_time
    sub bx, 48
.store_time:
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
    call capture_final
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
capture_free:
    pusha
    push ds
    push es
    mov di, snap1
    mov bx, 1
    call capture
    push cs
    pop es
    mov si, 0x7b7a
    mov di, bonus_meta
    mov cx, 52
    cld
    rep movsb
    mov si, 0x7bba
    mov cx, 52
    rep movsb
    mov si, 0x7bf0
    mov cx, 26
    rep movsb
    mov ax, [0x9cd4]
    mov [es:bonus_meta+215], ax
    mov byte [cs:free_captured], 1
    pop es
    pop ds
    popa
    ret
capture_final:
    pusha
    push ds
    push es
    push cs
    pop es
    mov si, 0x7bba
    mov di, bonus_meta+130
    mov cx, 52
    cld
    rep movsb
    mov si, 0x7bf0
    mov cx, 26
    rep movsb
    mov si, 0x7b72
    mov cx, 3
    rep movsb
    mov al, [0x9c42]
    stosb
    mov ax, [0x480c]
    stosw
    mov al, [cs:free_captured]
    stosb
    mov ax, [0x9cd4]
    mov [es:bonus_meta+217], ax
    pop es
    pop ds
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
old_timer: dd 0
old_dos: dd 0
indos: dd 0
ticks: dw 0
next_key: dw 128
key_index: dw 0
extended: db 0
quit: db 0
modes: times 64 db 0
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
    dw 0x3920,0x3b00,0x3d00,0x1454,0x1245,0x1f53,0x1454,0x1c0d
    dw 0x3920,0x1c0d
    dw 0x1352,0x1f53,0x1245,0x2e43,0x2e43,0x2044,0x324d,0x1c0d
    dw 0x1245,0x1e41,0x1c0d
key_count equ ($-keys)/2
bonus_started: db 0
free_captured: db 0
bonus_name: db 'BONUS.BIN',0
bonus_meta: times 256 db 0
; This byte sequence is copied only into the DOSBox test process at 0EC0h.
bonus_stub:
    mov word [0x4808], 3
    mov word [0x4804], 0
    mov word [0x28b0], 1000
    ; E8 displacement is relative to the destination 0EC0h, not this COM file.
    db 0xe8
    dw 0x2079-(0x0ec0+18+3)
    jmp $
bonus_stub_end:
align 16
snap0: times 16384 db 0
snap1: times 16384 db 0
snap2: times 16384 db 0
