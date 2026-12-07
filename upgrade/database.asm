; Direct CSV engine for ShareData Wheel of Fortune (386+, real-mode DOS).
; A single streaming pass at each new game uses reservoir sampling to keep
; four distinct rows in constant memory. No binary database or disk index.
BITS 16
ORG 0
%define GAME_BOARD 0x7b7a
%define GAME_CATEGORY 0x7c98
%define MAX_PUZZLES 100000
jmp near initialize
jmp near load_puzzle
jmp near bonus_free_prepare
jmp near bonus_choices_prepare
jmp near bonus_consonant_valid
jmp near strength_spin
jmp near strength_delay_index

initialize:
    pushad
    push ds
    push es
    push cs
    pop ds
    push cs
    pop es
    cld
    mov dword [puzzle_count], 0
    mov word [puzzle_column], -1
    mov word [category_column], -1
    mov byte [header_done], 0
    mov word [buffer_pos], 0
    mov word [buffer_size], 0
    mov dx, filename
    mov ax, 0x3d00                 ; read only, CSV is never modified
    int 0x21
    jc failure
    mov [handle], ax
    mov ah, 0
    int 0x1a
    shl ecx, 16
    mov cx, dx
    xor ecx, 0x43535631
    mov [rng], ecx
    ; Prime the buffer and tolerate an Excel UTF-8 BOM.
    call get_byte
    jc failure
    dec word [buffer_pos]
    cmp word [buffer_size], 3
    jb .row
    cmp word [buffer], 0xbbef
    jne .row
    cmp byte [buffer+2], 0xbf
    jne .row
    mov word [buffer_pos], 3
.row:
    mov word [column], 0
    mov byte [row_bad], 0
    mov byte [row_any], 0
    mov byte [puzzle], 0
    mov byte [category], 0
.field:
    call read_field
    mov [delimiter], al
    cmp byte [field], 0
    je .empty_field
    mov byte [row_any], 1
.empty_field:
    cmp byte [header_done], 0
    jne .data
    cmp byte [field_bad], 0
    jne failure
    mov si, field
    mov di, puzzle_header
    call equal
    jne .cat_header
    cmp word [puzzle_column], -1
    jne failure
    mov ax, [column]
    mov [puzzle_column], ax
.cat_header:
    mov si, field
    mov di, category_header
    call equal
    jne .next_field
    cmp word [category_column], -1
    jne failure
    mov ax, [column]
    mov [category_column], ax
    jmp .next_field
.data:
    mov ax, [column]
    cmp ax, [puzzle_column]
    jne .cat_data
    mov di, puzzle
    jmp .copy_field
.cat_data:
    cmp ax, [category_column]
    jne .next_field               ; metadata may contain arbitrary UTF-8
    mov di, category
.copy_field:
    mov al, [field_bad]
    or [row_bad], al
    mov si, field
    mov cx, [field_length]
    inc cx
    rep movsb
.next_field:
    inc word [column]
    cmp word [column], 256
    ja failure
    cmp byte [delimiter], 1
    je .field
    cmp byte [header_done], 0
    jne .data_row
    cmp byte [row_any], 0
    je .next_row
    cmp word [puzzle_column], -1
    je failure
    cmp word [category_column], -1
    je failure
    mov byte [header_done], 1
    jmp .next_row
.data_row:
    cmp byte [row_bad], 0
    jne .next_row
    cmp byte [puzzle], 0
    je .next_row
    cmp byte [category], 0
    je .next_row
    cmp byte [puzzle], '('
    je .next_row
    mov si, category
    mov di, clue
    call equal
    je .next_row
    mov si, category
    xor cx, cx
.category_length:
    lodsb
    test al, al
    jz .category_ok
    inc cx
    cmp cx, 64
    ja .next_row
    jmp .category_length
.category_ok:
    call make_record
    jc .next_row
    inc dword [puzzle_count]
    mov eax, [puzzle_count]
    cmp eax, MAX_PUZZLES
    ja failure
    cmp eax, 4
    jbe .first_four
    mov eax, [rng]
    imul eax, eax, 1664525
    add eax, 1013904223
    mov [rng], eax
    xor edx, edx
    div dword [puzzle_count]
    cmp edx, 4
    jae .next_row
    mov eax, edx
    jmp .keep
.first_four:
    dec eax
.keep:
    imul ax, ax, 84
    mov di, records
    add di, ax
    mov si, current_record
    mov cx, 84
    rep movsb
.next_row:
    cmp byte [delimiter], 0
    jne .row
    mov bx, [handle]
    mov ah, 0x3e
    int 0x21
    jc failure
    cmp dword [puzzle_count], 0
    je failure
    pop es
    pop ds
    popad
    retf

load_puzzle:
    pushad
    push ds
    push es
    push ds
    pop es
    movzx eax, word [0x4808]       ; original round number, 0..3
    xor edx, edx
    div dword [cs:puzzle_count]   ; small CSVs recycle only as necessary
    imul dx, dx, 84
    mov si, records
    add si, dx
    push cs
    pop ds
    cld
    mov di, GAME_BOARD
    mov cx, 52
    rep movsb
    mov di, GAME_CATEGORY
    mov cx, 32
    rep movsb
    pop es
    pop ds
    popad
    retf

; DS=ES=CS within the CSV routines. Carry=EOF, otherwise AL is a byte.
get_byte:
    mov bx, [buffer_pos]
    cmp bx, [buffer_size]
    jb .available
    mov bx, [handle]
    mov dx, buffer
    mov cx, 8192
    mov ah, 0x3f
    int 0x21
    jc failure
    mov [buffer_size], ax
    mov word [buffer_pos], 0
    test ax, ax
    jz .eof
    xor bx, bx
.available:
    mov al, [buffer+bx]
    inc bx
    mov [buffer_pos], bx
    clc
    ret
.eof:
    stc
    ret

; CSV field parser: quoted commas, doubled quotes, CRLF/LF and multiline
; quoted fields. Normalization uppercases ASCII and collapses whitespace.
; Return AL=0 EOF, 1 comma, 2 line end. Bad syntax aborts rather than merging
; unrelated records. Oversized/nonprintable selected fields are skipped.
read_field:
    mov byte [field_bad], 0
    mov word [field_length], 0
    mov byte [csv_state], 0
.read:
    call get_byte
    jc .eof
.process:
    cmp byte [csv_state], 2
    je .quoted
    cmp al, 13
    je .read
    cmp al, ','
    je .comma
    cmp al, 10
    je .newline
    cmp byte [csv_state], 3
    jne .unquoted
    cmp al, ' '
    je .read
    cmp al, 9
    je .read
    jmp failure
.unquoted:
    cmp al, '"'
    jne .plain
    cmp byte [csv_state], 0
    jne failure
    mov byte [csv_state], 2
    jmp .read
.plain:
    mov byte [csv_state], 1
    call emit
    jmp .read
.quoted:
    cmp al, '"'
    jne .quoted_char
    call get_byte
    jc .end
    cmp al, '"'
    jne .closed
    call emit
    jmp .read
.closed:
    mov byte [csv_state], 3
    jmp .process
.quoted_char:
    call emit
    jmp .read
.eof:
    cmp byte [csv_state], 2
    je failure
.end:
    xor dx, dx
    jmp .finish
.comma:
    mov dx, 1
    jmp .finish
.newline:
    mov dx, 2
.finish:
    mov bx, [field_length]
    test bx, bx
    jz .terminate
    cmp byte [field+bx-1], ' '
    jne .terminate
    dec bx
.terminate:
    mov byte [field+bx], 0
    mov [field_length], bx
    mov ax, dx
    ret

emit:
    cmp al, 9
    je .space
    cmp al, 10
    je .space
    cmp al, 13
    je .space
    cmp al, 32
    jb .bad
    cmp al, 126
    ja .bad
    cmp al, 'a'
    jb .normalized
    cmp al, 'z'
    ja .normalized
    sub al, 32
.normalized:
    cmp al, ' '
    jne .store
.space:
    mov al, ' '
    mov bx, [field_length]
    test bx, bx
    jz .return
    cmp byte [field+bx-1], ' '
    je .return
.store:
    mov bx, [field_length]
    cmp bx, 255
    jae .bad
    mov [field+bx], al
    inc word [field_length]
.return:
    ret
.bad:
    mov byte [field_bad], 1
    ret

equal:                            ; zero-terminated DS:SI and DS:DI; ZF
    mov al, [si]
    cmp al, [di]
    jne .return
    inc si
    inc di
    test al, al
    jnz equal
.return:
    ret

; Greedy word wrapping minimizes the number of equal-width rows. Reject any
; unbroken word >13, a fifth row or a puzzle with no guessable A-Z letters.
make_record:
    mov di, lines
    mov cx, 52
    mov al, ' '
    rep stosb
    mov dword [line_lengths], 0
    mov byte [row_number], 0
    mov byte [has_letter], 0
    mov si, puzzle
.word:
    mov bp, si
    xor cx, cx
.word_length:
    lodsb
    test al, al
    jz .word_ready
    cmp al, ' '
    je .word_ready
    cmp al, 'A'
    jb .not_letter
    cmp al, 'Z'
    ja .not_letter
    mov byte [has_letter], 1
.not_letter:
    inc cx
    cmp cx, 13
    ja .invalid
    jmp .word_length
.word_ready:
    mov [word_end], si
    mov [word_delimiter], al
    movzx bx, byte [row_number]
    movzx dx, byte [line_lengths+bx]
    test dx, dx
    jz .fits
    inc dx
    mov ax, dx
    add ax, cx
    cmp ax, 13
    jbe .fits
    inc bx
    cmp bx, 4
    jae .invalid
    mov [row_number], bl
    xor dx, dx
.fits:
    mov ax, dx
    add ax, cx
    mov [line_lengths+bx], al
    imul di, bx, 13
    add di, lines
    add di, dx
    mov si, bp
    rep movsb
    mov si, [word_end]
    cmp byte [word_delimiter], 0
    jne .word
    cmp byte [has_letter], 0
    je .invalid
    mov di, current_record
    mov cx, 52
    mov al, ' '
    rep stosb
    mov cx, 32
    xor al, al
    rep stosb
    movzx ax, byte [row_number]
    inc ax
    mov dx, 4
    sub dx, ax
    shr dx, 1
    imul dx, dx, 13              ; top padding
    xor bx, bx
.center_row:
    movzx cx, byte [line_lengths+bx]
    mov ax, 13
    sub ax, cx
    shr ax, 1
    imul di, bx, 13
    mov si, di
    add si, lines
    add di, dx
    add di, ax
    add di, current_record
    rep movsb
    inc bx
    cmp bl, [row_number]
    jbe .center_row
    ; Unknown categories are valid: show up to 12 chars, using a trailing ...
    ; for long names. Known long names have readable, optional aliases.
    mov word [label_pointer], category
    mov bx, aliases
.alias:
    cmp byte [bx], 0
    je .label
    mov si, category
    mov di, bx
    call equal
    pushf
.skip_name:
    cmp byte [bx], 0
    lea bx, [bx+1]
    jne .skip_name
    popf
    jne .skip_alias
    mov [label_pointer], bx
    jmp .label
.skip_alias:
    cmp byte [bx], 0
    lea bx, [bx+1]
    jne .skip_alias
    jmp .alias
.label:
    mov si, [label_pointer]
    xor cx, cx
.label_length:
    cmp byte [si], 0
    je .label_ready
    inc cx
    inc si
    jmp .label_length
.label_ready:
    mov di, current_record+52
    push cx
    mov cx, 12
    mov al, ' '
    rep stosb
    pop cx
    mov si, [label_pointer]
    cmp cx, 12
    ja .shorten
    mov ax, 12
    sub ax, cx
    shr ax, 1
    mov di, current_record+52
    add di, ax
    rep movsb
    clc
    ret
.shorten:
    mov di, current_record+52
    mov cx, 9
    rep movsb
    mov al, '.'
    stosb
    stosb
    stosb
    clc
    ret
.invalid:
    stc
    ret

%include "bonus.inc"
%include "strength.inc"

failure:
    push cs
    pop ds
    mov dx, error_message
    mov ah, 9
    int 0x21
    mov ax, 0x4c01
    int 0x21

filename: db 'PUZZLES.CSV',0
puzzle_header: db 'PUZZLE',0
category_header: db 'CATEGORY',0
clue: db 'CLUE',0
aliases:
    db 'BEFORE & AFTER',0,'BEFORE/AFTER',0
    db 'FILL IN THE BLANK',0,'FILL BLANK',0
    db 'FICTIONAL CHARACTER',0,'FICT. CHAR.',0
    db 'FICTIONAL CHARACTERS',0,'FICT. PEOPLE',0
    db 'FICTIONAL PLACE',0,'FICT. PLACE',0
    db 'HUSBAND & WIFE',0,'HUSBAND/WIFE',0
    db 'PERSON/FICTIONAL CHARACTER',0,'PERSON/FICT.',0
    db 'FOREIGN PHRASE',0,'FOREIGN PHR.',0
    db 'NEXT LINE PLEASE',0,'NEXT LINE',0,0
error_message: db 13,10,'Cannot load PUZZLES.CSV. Check file/header/CSV quoting.',13,10
    db 'Need PUZZLE,CATEGORY columns and 1..100000 playable rows.',13,10
    db 'Use Check Puzzles.bat for details; no data compilation is needed.',13,10,'$'
align 4
handle: dw 0
buffer_pos: dw 0
buffer_size: dw 0
column: dw 0
puzzle_column: dw 0
category_column: dw 0
field_length: dw 0
label_pointer: dw 0
word_end: dw 0
puzzle_count: dd 0
rng: dd 0
header_done: db 0
row_bad: db 0
row_any: db 0
field_bad: db 0
delimiter: db 0
csv_state: db 0
row_number: db 0
has_letter: db 0
word_delimiter: db 0
line_lengths: times 4 db 0
lines: times 52 db 0
current_record: times 84 db 0
records: times 336 db 0
field: times 256 db 0
puzzle: times 256 db 0
category: times 256 db 0
buffer: times 8192 db 0
%if ($-$$) > 65535
%error CSV extension exceeds one segment
%endif
