; Near-code bridge in the retired original XOR decoder, no longer entered by
; puzzle loading. Keep original C near-call conventions for the reveal/picker.
BITS 16
ORG 0x0e84

    call 0x3000:6        ; set available table to only RSTLNE
    push word 0
    call 0x1cda         ; original normal reveal, argument 0 = no skip input
    add sp, 2
    call 0x3000:9        ; restore unused letters, with RSTLNE marked used
    call 0x41f6         ; original selector, now exactly three new consonants
    ret                 ; returns to 21C0, original additional-vowel selector
