"""Rebuild 1987 ShareData MENU.EXE with an expanded database and modern bonus.

Only reads the original; writes an unpacked MZ executable to an explicit output.
The expanded executable requires an 80386 or newer CPU and direct PUZZLES.CSV input.
"""
from pathlib import Path
import argparse
import struct
import re
import subprocess

EXTENSION_BASE = 0x30000
# Local elapsed-tick comparisons in the two tile-turn routines and the return
# walk. Keep the shared clock, wheel curve, and all sprite positions unchanged.
VANNA_WAITS = (
    (0x24d2, 8, 'walk right'),
    (0x2504, 16, 'right-facing turn pose'),
    (0x25c3, 64, 'right-facing tile turn'),
    (0x266e, 8, 'walk left'),
    (0x26a0, 32, 'left-facing turn pose'),
    (0x2743, 64, 'left-facing tile turn'),
    (0x2784, 8, 'return left'),
    (0x27b4, 8, 'left home pose'),
    (0x27ef, 8, 'return right'),
    (0x281e, 8, 'right home pose'),
)
WHEEL_CLOCK_CALLS = (0x0c51, 0x0ccd, 0x0d18, 0x0d21)
WHEEL_CLOCK = 0x0ed8
STRENGTH_ORIGINAL = 'b8020050b8be2850ff366a28e8688e83c406b8200050b8987c50ff366a28e8568e83c406e88535a302482bc050b80200995250ff'


def unpack(original):
    if original[:2] != b'MZ':
        raise ValueError('Not an MZ executable')
    header_bytes = struct.unpack_from('<H', original, 8)[0] * 16
    packed_cs = struct.unpack_from('<H', original, 22)[0]
    packed = original[header_bytes:header_bytes + packed_cs * 16]
    loader = original[header_bytes + packed_cs * 16:]
    if loader[14:16] != b'RB':
        raise ValueError('Unsupported executable: expected Microsoft EXEPACK')
    image = bytearray(struct.unpack_from('<H', loader, 12)[0] * 16)
    source, dest = len(packed) - 1, len(image) - 1
    while packed[source] == 255:
        source -= 1
    while True:
        command = packed[source]
        count = int.from_bytes(packed[source-2:source], 'little')
        source -= 3
        if not count or dest-count+1 < 0:
            raise ValueError('Invalid EXEPACK run')
        if command & 254 == 176:
            value = packed[source]
            source -= 1
            image[dest-count+1:dest+1] = bytes([value]) * count
        elif command & 254 == 178:
            image[dest-count+1:dest+1] = packed[source-count+1:source+1]
            source -= count
        else:
            raise ValueError('Invalid EXEPACK opcode')
        dest -= count
        if command & 1:
            break
    if source != -1 or dest != -1:
        raise ValueError('Incomplete EXEPACK decode')
    relocations = []
    position = 0x112
    for bank in range(16):
        count = struct.unpack_from('<H', loader, position)[0]
        position += 2
        for _ in range(count):
            offset = struct.unpack_from('<H', loader, position)[0]
            position += 2
            relocations.append((offset, bank * 0x1000))
    if position != struct.unpack_from('<H', loader, 6)[0]:
        raise ValueError('Unexpected EXEPACK relocation layout')
    return image, relocations, struct.unpack_from('<6H', loader)


def patch(image, address, expected, replacement):
    expected = bytes.fromhex(expected)
    if image[address:address+len(expected)] != expected:
        raise ValueError(f'Unsupported code at {address:04X}')
    if len(replacement) != len(expected):
        raise ValueError('Patch length mismatch')
    image[address:address+len(expected)] = replacement


def build(original_path, output_path, assembler):
    source_dir = Path(__file__).resolve().parent
    extension_path = output_path.with_suffix('.extension.bin')
    subprocess.run([str(assembler), '-f', 'bin', '-o', str(extension_path),
                    '-l', str(output_path.with_suffix('.extension.lst')),
                    '-I', str(source_dir) + '/', str(source_dir / 'database.asm')], check=True)
    extension = extension_path.read_bytes()
    bonus_path = output_path.with_suffix('.bonus.bin')
    subprocess.run([str(assembler), '-f', 'bin', '-o', str(bonus_path),
                    str(source_dir / 'bonus_hooks.asm')], check=True)
    bonus_bridge = bonus_path.read_bytes()
    strength_path = output_path.with_suffix('.strength.bin')
    subprocess.run([str(assembler), '-f', 'bin', '-o', str(strength_path),
                    str(source_dir / 'strength_hooks.asm')], check=True)
    strength_bridge = strength_path.read_bytes()
    solve_path = output_path.with_suffix('.solve.bin')
    subprocess.run([str(assembler), '-f', 'bin', '-o', str(solve_path),
                    str(source_dir / 'solve_hook.asm')], check=True)
    solve_bridge = solve_path.read_bytes()
    wheel_path = output_path.with_suffix('.wheel.bin')
    subprocess.run([str(assembler), '-f', 'bin', '-o', str(wheel_path),
                    str(source_dir / 'wheel_clock.asm')], check=True)
    wheel_clock = wheel_path.read_bytes()
    image, relocations, (ip, cs, _, _, sp, ss) = unpack(original_path.read_bytes())
    if len(image) != 137120 or len(relocations) != 17:
        raise ValueError('Unsupported MENU.EXE layout')
    # Bypass the original ANSWERS.DAT open entirely. The extension reads
    # PUZZLES.CSV read-only and keeps four sampled round boards in RAM.
    patch(image, 0x0dc4, 'B8 02 80 50 B8 A8 06 50',
          b'\x9a' + struct.pack('<HH', 0, EXTENSION_BASE // 16)
          + b'\xe9' + struct.pack('<h', 0x0e2d - 0x0dcc))
    relocations.append((0x0dc7, 0))
    # The CSV handle has already been closed; omit the old round-3 close.
    image[0x0f8a:0x0f9b] = b'\x90' * (0x0f9b-0x0f8a)
    # Every round: replace original group offset, XOR decode and category lookup.
    patch(image, 0x0e2d, 'B8 D0 00 99 52 50 A1 02',
          b'\x9a' + struct.pack('<HH', 3, EXTENSION_BASE // 16)
          + b'\xe9' + struct.pack('<h', 0x0ef0 - 0x0e35))
    relocations.append((0x0e30, 0))
    # Keep the original 13-character category area beside the A-Z letter row.
    # Category text is supplied in the retired 32-byte bitmap buffer.
    patch(image, 0x1374, 'B8 18 6A', b'\xb8\x98\x7c')
    # Reveal printable nonletters, including numbers, &, ?, !, at board setup.
    patch(image, 0x119a, '3D 2D 00 74 05 3D 27 00 75 75',
          bytes.fromhex('3D 41 00 72 05 3D 5A 00 76 75'))
    # The two normal-mode reveal paths must only index A-Z letter history.
    patch(image, 0x1d35, '3C 2D 74 3F 3C 27 74 3B',
          bytes.fromhex('3C 41 72 3F 3C 5A 77 3B'))
    patch(image, 0x1e47, '3C 2D 74 3F 3C 27 74 3B',
          bytes.fromhex('3C 41 72 3F 3C 5A 77 3B'))
    # Solve-entry animation must also skip every already visible nonletter.
    patch(image, 0x07b9,
          '83 FE 2D 75 03 E9 89 00 83 FE 27 75 03 E9 81 00 83 FE 20 74 7C',
          bytes.fromhex('83 FE 41 73 03 E9 89 00 83 FE 5A 76 08 E9 81 00 90 90 90 90 90'))
    # Double Vanna's walk and letter-turn speed by halving only her elapsed
    # thresholds. The final turn wait includes the preceding pose wait, so both
    # thresholds must be halved to retain the same animation proportions.
    for address, ticks, _description in VANNA_WAITS:
        expected = b'\x3d' + struct.pack('<H', ticks) + b'\x7c\xf8'
        replacement = b'\x3d' + struct.pack('<H', ticks // 2) + b'\x7c\xf8'
        patch(image, address, expected.hex(), replacement)
    # Reuse the free region immediately after the bonus bridge for a near
    # solve-input validator. Preserve all original cursor/edit/timer handling.
    patch(image, 0x0e9a,
          'c1d1e0d1e003c1057a7b8946f8c746ee00008b5ef88a46fe3007ff46f8ff46ee837eee0d7cecff46f0837ef0047cc0a0',
          solve_bridge)
    patch(image, 0x06d2, '83 7E EE 00 74 8A',
          b'\xe8' + struct.pack('<h', 0x0e9a - 0x06d5)
          + b'\x72' + struct.pack('<b', 0x0662 - 0x06d7) + b'\x90')
    # Speed only the wheel's elapsed-time coordinate by 5/4. Its four reads
    # must agree, including Vanna's pose animation within the spin routine.
    patch(image, WHEEL_CLOCK,
          'ffb75801b8186a50e8b88e83c404c606256a00c6067a7b20', wheel_clock)
    for address in WHEEL_CLOCK_CALLS:
        patch(image, address, (b'\xe8' + struct.pack('<h', 0x4d1c-address-3)).hex(),
              b'\xe8' + struct.pack('<h', WHEEL_CLOCK-address-3))
    # Modern bonus: free RSTLNE before picking three new consonants and one
    # new vowel. E is rejected by the original five-vowel discriminator.
    patch(image, 0x21bd, 'E8 36 20', b'\xe8'+struct.pack('<h',0x0e84-0x21c0))
    if len(bonus_bridge) != 22 or bonus_bridge[0] != 0x9a or bonus_bridge[13] != 0x9a:
        raise ValueError('Unexpected bonus bridge layout')
    patch(image, 0x0e84,
          'C7 46 F0 00 00 8B 5E F0 8A 87 6C 01 88 46 FE 8B C3 8B C8 D1 E0 03',
          bonus_bridge)
    relocations.extend([(0x0e87,0),(0x0e94,0)])
    # Carry from the new far validator rejects vowels, RSTLN and a fourth pick.
    patch(image, 0x4348,
          '83 7E FA 42 7C 0F 83 7E FA 5A 7F 09 83 7E F8 04 7F 03 E9 45 FF',
          b'\x9a'+struct.pack('<HH',12,EXTENSION_BASE//16)
          +b'\x72\x0e\xe9'+struct.pack('<h',0x42a2-0x4352)+b'\x90'*11)
    relocations.append((0x434b,0))
    patch(image, 0x41c2, '74 BB', b'\x74\x0f')
    for address in (0x4268,0x1d72,0x1e84):
        patch(image,address,'83 7E F8 05',bytes.fromhex('83 7E F8 03'))
    patch(image,0x435d,'83 7E F8 06',bytes.fromhex('83 7E F8 04'))
    patch(image,0x21f4,'83 7E CA 05',bytes.fromhex('83 7E CA 03'))
    for address in (0x1fc3d,0x1fc62):
        old=b'Enter 5 consonants, then hit RETURN.'
        new=b'3 consonants, RETURN (RSTLNE given)'
        patch(image,address,old.hex(),new+b' '*(len(old)-len(new)))
    for address in (0x1fbeb,0x1fc14):
        old=b'Please enter one vowel, then hit RETURN.'
        new=b'Pick 1 vowel (E given), then RETURN.'
        patch(image,address,old.hex(),new+b' '*(len(old)-len(new)))
    # The solve navigator increments before checking a tile. Begin just before
    # column zero so a hidden letter in the top-left tile is not skipped.
    patch(image, 0x0635, '2b c0 89 46 fa 89 46 fc b8 01 00 50',
          bytes.fromhex('c7 46 fa ff ff c7 46 fc 00 00 6a 01'))
    # Human phases may begin at -14. Clamp only the delay lookup index to zero
    # for those extra fast frames, retaining the original signed loop counter.
    patch(image, 0x0c54, '8b 5e f2 d1 e3',
          b'\x9a' + struct.pack('<HH', 18, EXTENSION_BASE // 16))
    relocations.append((0x0c57, 0))
    # Human spins use a timed strength meter; AI still calls the native RNG.
    patch(image,0x0c24,'B8 18 00 50 2B C0 50 E8 B7 03 83 C4 04 89 46 F8',
          b'\x9a'+struct.pack('<HH',15,EXTENSION_BASE//16)
          +bytes.fromhex('89 46 F8')+b'\x90'*8)
    relocations.append((0x0c27,0))
    if len(strength_bridge)!=52:
        raise ValueError('Unexpected strength adapter layout')
    patch(image,0x0dd8,STRENGTH_ORIGINAL,strength_bridge)
    listing=output_path.with_suffix('.extension.lst').read_text()
    for name in ('native_text','native_random'):
        match=re.search(r'^\s*\d+\s+([0-9A-F]{8})\s+\S+\s+(?:<\d+>\s+)?'+name+r':',listing,re.M)
        if not match: raise ValueError('Missing native FAR pointer '+name)
        relocations.append((int(match[1],16)+2,EXTENSION_BASE//16))
    # C startup caps the near heap at DS+64 KiB, below the extension. Do not
    # subsequently shrink the DOS allocation and release the appended code.
    patch(image, 0x97fc, 'CD 21', b'\x90\x90')
    image.extend(bytes(EXTENSION_BASE-len(image)))
    image.extend(extension)
    # Conventional MZ relocation table, including both new FAR CALL segments.
    header_size = ((28 + 4*len(relocations) + 15)//16)*16
    total_size = header_size + len(image)
    header = bytearray(header_size)
    struct.pack_into('<14H', header, 0, 0x5a4d, total_size % 512,
                     (total_size+511)//512, len(relocations), header_size//16,
                     0x100, 0xffff, ss, sp, 0, ip, cs, 28, 0)
    for n, (offset, segment) in enumerate(relocations):
        struct.pack_into('<HH', header, 28+4*n, offset, segment)
    output_path.write_bytes(header+image)
    print(f'Built {output_path}: {total_size:,} bytes; '
          f'{len(relocations)} relocations; 100,000-puzzle capacity')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('original', type=Path)
    p.add_argument('output', type=Path)
    p.add_argument('--nasm', type=Path, required=True)
    a = p.parse_args()
    build(a.original, a.output, a.nasm)
