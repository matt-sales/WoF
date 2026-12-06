; The original alphabet at DS:7BF0 is an AVAILABLE-letter table: an ASCII
; letter means available, zero means already used. Normal reveal (1CDA) shows
; letters still available. Temporarily expose only RSTLNE to reuse that reveal,
; then restore availability with those six letters marked used before picking.
bonus_free_prepare:
    pushad
    push es
    push ds
    pop es
    mov di, 0x7bf0
    mov cx, 26
    xor ax, ax
    cld
    rep stosb
    mov di, 0x7b72
    mov cx, 5
    rep stosb
    mov byte [0x9c42], 0
    mov word [0x480c], 0
    mov si, free_letters
    mov cx, 6
.free:
    mov al, [cs:si]
    inc si
    movzx bx, al
    mov [bx+0x7baf], al
    loop .free
    pop es
    popad
    retf

bonus_choices_prepare:
    pushad
    ; Normal-mode reveal does not decrement the bonus remaining-letter count.
    ; Recount actual hidden alphabet tiles after the free reveal, so subsequent
    ; selected-letter decrements and timed-solve win detection remain correct.
    xor bx, bx
    xor dx, dx
.remaining:
    mov al, [bx+0x7b7a]
    cmp al, 'A'
    jb .next_tile
    cmp al, 'Z'
    ja .next_tile
    cmp byte [bx+0x7bba], 'S'
    je .next_tile
    inc dx
.next_tile:
    inc bx
    cmp bx, 52
    jb .remaining
    mov [0x9cd4], dx
    xor bx, bx
    mov al, 'A'
.available:
    mov [bx+0x7bf0], al
    inc bx
    inc al
    cmp bx, 26
    jb .available
    mov si, free_letters
    mov cx, 6
.used:
    mov al, [cs:si]
    inc si
    movzx bx, al
    mov byte [bx+0x7baf], 0
    loop .used
    popad
    retf

; Called from the original consonant selector, retaining its BP frame.
; BP-6 is the uppercase input; BP-8 is the number accepted. CF=1 rejects.
; The original duplicate/backspace/RETURN logic is kept in the selector.
bonus_consonant_valid:
    push ax
    push cx
    push si
    cmp word [ss:bp-8], 3
    jae .reject
    mov ax, [ss:bp-6]
    cmp ax, 'A'
    jb .reject
    cmp ax, 'Z'
    ja .reject
    mov si, forbidden_consonants
    mov cx, 10
.check:
    cmp al, [cs:si]
    je .reject
    inc si
    loop .check
    clc
    jmp .return
.reject:
    stc
.return:
    pop si
    pop cx
    pop ax
    retf

free_letters: db 'RSTLNE'
forbidden_consonants: db 'AEIOURSTLN'
