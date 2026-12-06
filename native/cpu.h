// Real-mode execution core for the Wheel of Fortune Windows host.
// Includes the 8086 instruction set and the 386 integer operations used by
// the CSV/bonus/strength extension. All host services are supplied separately.
#pragma once
typedef unsigned char U8;
typedef unsigned short U16;
typedef unsigned int U32;
typedef signed char S8;
typedef signed short S16;
typedef signed int S32;
typedef unsigned __int64 U64;
typedef signed __int64 S64;
enum { AX, CX, DX, BX, SP, BP, SI, DI };
enum { ES, CS, SS, DS, FS, GS };
enum { CF = 1, PF = 4, AF = 16, ZF = 64, SF = 128, TF = 256, IFL = 512, DF = 1024, OF = 2048 };
struct Cpu {
    U32 r[8];
    U16 s[6];
    U32 flags;
    U16 ip;
};
static Cpu c;
static U8 mem[0x200000];
static bool stopped, faulted;
static U16 instruction_ip, instruction_cs;
static void host_fault(const char *text);
static void host_interrupt(U8 n);
static U32 host_in(U16 port, int width);
static void host_out(U16 port, U32 value, int width);
static void host_fpu(U8 opcode, int segment);
static U32 mask(int w) {
    return w == 4 ? 0xffffffffu : w == 2 ? 65535u : 255u;
}
static U32 signbit(int w) {
    return w == 4 ? 0x80000000u : w == 2 ? 0x8000u : 0x80u;
}
static U32 linear(U16 s, U32 o) {
    return (((U32)s << 4) + o) & 0xfffff;
}
static U32 readm(U32 a, int w) {
    U32 v = mem[a & 0xfffff];
    if (w > 1)
        v |= (U32)mem[(a + 1) & 0xfffff] << 8;
    if (w == 4)
        v |= (U32)mem[(a + 2) & 0xfffff] << 16 | (U32)mem[(a + 3) & 0xfffff] << 24;
    return v;
}
static void writem(U32 a, U32 v, int w) {
    int i;
    for (i = 0; i < w; i++)
        mem[(a + i) & 0xfffff] = (U8)(v >> (i * 8));
}
static U32 reg(int n, int w) {
    return w == 1 ? (n < 4 ? c.r[n] & 255 : (c.r[n - 4] >> 8) & 255) : c.r[n] & mask(w);
}
static void setreg(int n, U32 v, int w) {
    if (w == 1) {
        if (n < 4)
            c.r[n] = (c.r[n] & 0xffffff00) | (v & 255);
        else
            c.r[n - 4] = (c.r[n - 4] & 0xffff00ff) | ((v & 255) << 8);
    } else if (w == 2)
        c.r[n] = (c.r[n] & 0xffff0000) | (v & 65535);
    else
        c.r[n] = v;
}
static U8 fetch8() {
    U8 v = (U8)readm(linear(c.s[CS], c.ip), 1);
    ++c.ip;
    return v;
}
static U32 fetch(int w) {
    U32 v = 0;
    int i;
    for (i = 0; i < w; i++)
        v |= (U32)fetch8() << (i * 8);
    return v;
}
static void push(U32 v, int w) {
    setreg(SP, reg(SP, 2) - w, 2);
    writem(linear(c.s[SS], reg(SP, 2)), v, w);
}
static U32 pop(int w) {
    U32 v = readm(linear(c.s[SS], reg(SP, 2)), w);
    setreg(SP, reg(SP, 2) + w, 2);
    return v;
}
static void flag(U32 f, bool yes) {
    if (yes)
        c.flags |= f;
    else
        c.flags &= ~f;
}
static void szp(U32 v, int w) {
    U32 p = v & 255;
    p ^= p >> 4;
    p ^= p >> 2;
    p ^= p >> 1;
    flag(PF, !(p & 1));
    flag(ZF, !(v & mask(w)));
    flag(SF, (v & signbit(w)) != 0);
}
static U32 alu(int op, U32 a, U32 b, int w) {
    U32 result, carry = (c.flags & CF) ? 1 : 0, m = mask(w), s = signbit(w);
    a &= m;
    b &= m;
    switch (op) {
    case 0:
    case 2:
        result = (a + b + (op == 2 ? carry : 0)) & m;
        flag(CF, result < a || (op == 2 && carry && result == a));
        flag(OF, ((~(a ^ b) & (a ^ result)) & s) != 0);
        flag(AF, ((a ^ b ^ result) & 16) != 0);
        break;
    case 3:
    case 5:
    case 7:
        result = (a - b - (op == 3 ? carry : 0)) & m;
        flag(CF, a < b || (op == 3 && carry && a == b));
        flag(OF, (((a ^ b) & (a ^ result)) & s) != 0);
        flag(AF, ((a ^ b ^ result) & 16) != 0);
        break;
    case 1:
        result = a | b;
        c.flags &= ~(CF | OF | AF);
        break;
    case 4:
        result = a & b;
        c.flags &= ~(CF | OF | AF);
        break;
    default:
        result = a ^ b;
        c.flags &= ~(CF | OF | AF);
        break;
    }
    szp(result, w);
    return result;
}
static bool condition(int n) {
    bool o = (c.flags & OF) != 0, s = (c.flags & SF) != 0, z = (c.flags & ZF) != 0,
         p = (c.flags & PF) != 0, b = (c.flags & CF) != 0;
    switch (n) {
    case 0:
        return o;
    case 1:
        return !o;
    case 2:
        return b;
    case 3:
        return !b;
    case 4:
        return z;
    case 5:
        return !z;
    case 6:
        return b || z;
    case 7:
        return !b && !z;
    case 8:
        return s;
    case 9:
        return !s;
    case 10:
        return p;
    case 11:
        return !p;
    case 12:
        return s != o;
    case 13:
        return s == o;
    case 14:
        return z || s != o;
    default:
        return !z && s == o;
    }
}
struct Operand {
    bool isreg;
    int index;
    U32 address;
    U32 offset;
    int segment;
};
static int groupreg;
static Operand decode(int segment, bool addr32) {
    Operand a;
    U8 b = fetch8();
    int mod = b >> 6, rm = b & 7;
    U32 v = 0;
    int defaultseg = DS;
    groupreg = (b >> 3) & 7;
    a.isreg = mod == 3;
    a.index = rm;
    a.address = 0;
    a.offset = 0;
    a.segment = DS;
    if (a.isreg)
        return a;
    if (addr32) {
        if (rm == 4) {
            U8 sib = fetch8();
            int base = sib & 7, index = (sib >> 3) & 7;
            v = index == 4 ? 0 : c.r[index] << (sib >> 6);
            if (base == 5 && mod == 0)
                v += fetch(4);
            else {
                v += c.r[base];
                if (base == BP || base == SP)
                    defaultseg = SS;
            }
        } else if (rm == 5 && mod == 0)
            v = fetch(4);
        else {
            v = c.r[rm];
            if (rm == BP)
                defaultseg = SS;
        }
        if (mod == 1)
            v += (S8)fetch8();
        else if (mod == 2)
            v += fetch(4);
    } else {
        switch (rm) {
        case 0:
            v = c.r[BX] + c.r[SI];
            break;
        case 1:
            v = c.r[BX] + c.r[DI];
            break;
        case 2:
            v = c.r[BP] + c.r[SI];
            defaultseg = SS;
            break;
        case 3:
            v = c.r[BP] + c.r[DI];
            defaultseg = SS;
            break;
        case 4:
            v = c.r[SI];
            break;
        case 5:
            v = c.r[DI];
            break;
        case 6:
            if (mod == 0)
                v = fetch(2);
            else {
                v = c.r[BP];
                defaultseg = SS;
            }
            break;
        case 7:
            v = c.r[BX];
            break;
        }
        if (mod == 1)
            v += (S8)fetch8();
        else if (mod == 2)
            v += fetch(2);
        v &= 65535;
    }
    a.offset = v;
    a.segment = segment < 0 ? defaultseg : segment;
    a.address = linear(c.s[a.segment], v);
    return a;
}
static U32 getop(Operand a, int w) {
    return a.isreg ? reg(a.index, w) : readm(a.address, w);
}
static void putop(Operand a, U32 v, int w) {
    if (a.isreg)
        setreg(a.index, v, w);
    else
        writem(a.address, v, w);
}
static S64 signedv(U32 v, int w) {
    return w == 1 ? (S8)v : w == 2 ? (S16)v : (S32)v;
}
static U32 divwide(U32 hi, U32 lo, U32 divisor, U32 *remainder) {
    U32 result, rem;
    if (!divisor || hi >= divisor) {
        host_fault("Unsigned division overflow");
        *remainder = 0;
        return 0;
    }
    __asm {
 mov edx,hi
 mov eax,lo
 div divisor
 mov result,eax
 mov rem,edx
    }
    *remainder = rem;
    return result;
}
static U32 idivwide(U32 hi, U32 lo, U32 divisor, U32 *remainder) {
    U32 result, rem;
    S64 numerator = ((S64)(S32)hi << 32) | lo;
    S32 d = (S32)divisor;
    if (!d || (d == -1 && hi == 0x80000000u && lo == 0) ||
        (double)numerator / (double)d > 2147483647.0 ||
        (double)numerator / (double)d < -2147483648.0) {
        host_fault("Signed division overflow");
        *remainder = 0;
        return 0;
    }
    __asm {
 mov edx,hi
 mov eax,lo
 idiv divisor
 mov result,eax
 mov rem,edx
    }
    *remainder = rem;
    return result;
}
static U32 shiftop(int op, U32 v, int count, int w) {
    int i, bits = w * 8;
    U32 old = v, m = mask(w), s = signbit(w);
    bool bit, oldcarry;
    count &= 31;
    if (!count)
        return v;
    for (i = 0; i < count; i++) {
        oldcarry = (c.flags & CF) != 0;
        switch (op) {
        case 0:
            bit = (v & s) != 0;
            v = ((v << 1) | (bit ? 1 : 0)) & m;
            break;
        case 1:
            bit = (v & 1) != 0;
            v = (v >> 1) | (bit ? s : 0);
            break;
        case 2:
            bit = (v & s) != 0;
            v = ((v << 1) | (oldcarry ? 1 : 0)) & m;
            break;
        case 3:
            bit = (v & 1) != 0;
            v = (v >> 1) | (oldcarry ? s : 0);
            break;
        case 4:
        case 6:
            bit = (v & s) != 0;
            v = (v << 1) & m;
            break;
        case 5:
            bit = (v & 1) != 0;
            v >>= 1;
            break;
        default:
            bit = (v & 1) != 0;
            v = (v >> 1) | (v & s);
            break;
        }
        flag(CF, bit);
    }
    if (op >= 4)
        szp(v, w);
    if (count == 1) {
        if (op == 0 || op == 2 || op == 4 || op == 6)
            flag(OF, ((v & s) != 0) != ((c.flags & CF) != 0));
        else if (op == 1 || op == 3)
            flag(OF, ((v >> (bits - 1)) ^ (v >> (bits - 2))) & 1);
        else if (op == 5)
            flag(OF, (old & s) != 0);
        else
            flag(OF, false);
    }
    return v;
}
static void cpu_step() {
    U8 op;
    int segment = -1, w = 2, rep = 0, n, d;
    bool addr32 = false;
    Operand a;
    U32 x, y, z, saved, rem, off;
    S64 wide;
    U64 uwide;
    instruction_ip = c.ip;
    instruction_cs = c.s[CS];
    for (n = 0; n < 15; n++) {
        op = fetch8();
        if (op == 0x26)
            segment = ES;
        else if (op == 0x2e)
            segment = CS;
        else if (op == 0x36)
            segment = SS;
        else if (op == 0x3e)
            segment = DS;
        else if (op == 0x64)
            segment = FS;
        else if (op == 0x65)
            segment = GS;
        else if (op == 0x66)
            w = 4;
        else if (op == 0x67)
            addr32 = true;
        else if (op == 0xf2 || op == 0xf3)
            rep = op;
        else if (op != 0xf0)
            break;
    }
    if (op <= 0x3d && (op & 7) <= 5) {
        n = op >> 3;
        d = op & 7;
        if (!(d & 1))
            w = 1;
        if (d < 4) {
            a = decode(segment, addr32);
            if (d & 2) {
                x = reg(groupreg, w);
                y = getop(a, w);
                z = alu(n, x, y, w);
                if (n != 7)
                    setreg(groupreg, z, w);
            } else {
                x = getop(a, w);
                y = reg(groupreg, w);
                z = alu(n, x, y, w);
                if (n != 7)
                    putop(a, z, w);
            }
        } else {
            x = reg(AX, w);
            y = fetch(w);
            z = alu(n, x, y, w);
            if (n != 7)
                setreg(AX, z, w);
        }
        return;
    }
    if (op >= 0x40 && op <= 0x4f) {
        saved = c.flags & CF;
        n = op & 7;
        z = alu(op < 0x48 ? 0 : 5, reg(n, w), 1, w);
        setreg(n, z, w);
        c.flags = (c.flags & ~CF) | saved;
        return;
    }
    if (op >= 0x50 && op <= 0x57) {
        push(reg(op & 7, w), w);
        return;
    }
    if (op >= 0x58 && op <= 0x5f) {
        setreg(op & 7, pop(w), w);
        return;
    }
    if (op >= 0x70 && op <= 0x7f) {
        d = (S8)fetch8();
        if (condition(op & 15))
            c.ip = (U16)(c.ip + d);
        return;
    }
    if (op >= 0x90 && op <= 0x97) {
        x = reg(AX, w);
        setreg(AX, reg(op & 7, w), w);
        setreg(op & 7, x, w);
        return;
    }
    if (op >= 0xb0 && op <= 0xbf) {
        w = op < 0xb8 ? 1 : w;
        setreg(op & 7, fetch(w), w);
        return;
    }
    switch (op) {
    case 0x06:
        push(c.s[ES], w);
        break;
    case 0x07:
        c.s[ES] = (U16)pop(w);
        break;
    case 0x0e:
        push(c.s[CS], w);
        break;
    case 0x16:
        push(c.s[SS], w);
        break;
    case 0x17:
        c.s[SS] = (U16)pop(w);
        break;
    case 0x1e:
        push(c.s[DS], w);
        break;
    case 0x1f:
        c.s[DS] = (U16)pop(w);
        break;
    case 0x0f:
        op = fetch8();
        if (op >= 0x80 && op <= 0x8f) {
            d = w == 2 ? (S16)fetch(2) : (S32)fetch(4);
            if (condition(op & 15))
                c.ip = (U16)(c.ip + d);
        } else if (op == 0xb6 || op == 0xb7 || op == 0xbe || op == 0xbf) {
            a = decode(segment, addr32);
            n = (op & 1) ? 2 : 1;
            x = getop(a, n);
            if (op & 8)
                x = (U32)signedv(x, n);
            setreg(groupreg, x, w);
        } else if (op == 0xaf) {
            a = decode(segment, addr32);
            wide = signedv(reg(groupreg, w), w) * signedv(getop(a, w), w);
            setreg(groupreg, (U32)wide, w);
            flag(CF, wide != signedv((U32)wide, w));
            flag(OF, (c.flags & CF) != 0);
        } else if (op >= 0x90 && op <= 0x9f) {
            a = decode(segment, addr32);
            putop(a, condition(op & 15) ? 1 : 0, 1);
        } else {
            host_fault("Unsupported extended instruction");
        }
        break;
    case 0x27:
    case 0x2f: {
        U32 al = reg(AX, 1), old = al;
        bool carry = (c.flags & CF) != 0;
        if ((al & 15) > 9 || (c.flags & AF)) {
            al = op == 0x27 ? al + 6 : al - 6;
            flag(AF, true);
        } else
            flag(AF, false);
        if (old > 0x99 || carry) {
            al = op == 0x27 ? al + 0x60 : al - 0x60;
            flag(CF, true);
        } else
            flag(CF, false);
        setreg(AX, al, 1);
        szp(al, 1);
        break;
    }
    case 0x37:
    case 0x3f:
        x = reg(AX, 2);
        if ((x & 15) > 9 || (c.flags & AF)) {
            x = op == 0x37 ? x + 0x106 : x - 0x106;
            c.flags |= AF | CF;
        } else
            c.flags &= ~(AF | CF);
        setreg(AX, x & 0xff0f, 2);
        break;
    case 0x60:
        saved = reg(SP, w);
        for (n = 0; n < 8; n++)
            push(n == SP ? saved : reg(n, w), w);
        break;
    case 0x61:
        for (n = 7; n >= 0; n--) {
            x = pop(w);
            if (n != SP)
                setreg(n, x, w);
        }
        break;
    case 0x68:
        push(fetch(w), w);
        break;
    case 0x6a:
        push((U32)(S32)(S8)fetch8(), w);
        break;
    case 0x69:
    case 0x6b:
        a = decode(segment, addr32);
        x = getop(a, w);
        y = op == 0x6b ? (U32)(S32)(S8)fetch8() : fetch(w);
        wide = signedv(x, w) * signedv(y, w);
        setreg(groupreg, (U32)wide, w);
        flag(CF, wide != signedv((U32)wide, w));
        flag(OF, (c.flags & CF) != 0);
        break;
    case 0x80:
    case 0x81:
    case 0x82:
    case 0x83:
        if (op == 0x80 || op == 0x82)
            w = 1;
        a = decode(segment, addr32);
        n = groupreg;
        x = getop(a, w);
        y = op == 0x83 ? (U32)(S32)(S8)fetch8() : fetch(w);
        z = alu(n, x, y, w);
        if (n != 7)
            putop(a, z, w);
        break;
    case 0x84:
    case 0x85:
        if (op == 0x84)
            w = 1;
        a = decode(segment, addr32);
        alu(4, getop(a, w), reg(groupreg, w), w);
        break;
    case 0x86:
    case 0x87:
        if (op == 0x86)
            w = 1;
        a = decode(segment, addr32);
        x = getop(a, w);
        putop(a, reg(groupreg, w), w);
        setreg(groupreg, x, w);
        break;
    case 0x88:
    case 0x89:
    case 0x8a:
    case 0x8b:
        if (!(op & 1))
            w = 1;
        a = decode(segment, addr32);
        if (op & 2)
            setreg(groupreg, getop(a, w), w);
        else
            putop(a, reg(groupreg, w), w);
        break;
    case 0x8c:
        a = decode(segment, addr32);
        if (groupreg > 5) {
            host_fault("Invalid segment register");
            break;
        }
        putop(a, c.s[groupreg], 2);
        break;
    case 0x8d:
        a = decode(segment, addr32);
        setreg(groupreg, a.offset, w);
        break;
    case 0x8e:
        a = decode(segment, addr32);
        if (groupreg > 5) {
            host_fault("Invalid segment register");
            break;
        }
        c.s[groupreg] = (U16)getop(a, 2);
        break;
    case 0x8f:
        a = decode(segment, addr32);
        putop(a, pop(w), w);
        break;
    case 0x98:
        setreg(AX, w == 2 ? (U32)(S32)(S8)reg(AX, 1) : (U32)(S32)(S16)reg(AX, 2), w);
        break;
    case 0x99:
        setreg(DX, (reg(AX, w) & signbit(w)) ? mask(w) : 0, w);
        break;
    case 0x9a:
        off = fetch(w);
        saved = fetch(2);
        push(c.s[CS], w);
        push(c.ip, w);
        c.s[CS] = (U16)saved;
        c.ip = (U16)off;
        break;
    case 0x9b:
        break;
    case 0x9c:
        push(c.flags | 2, w);
        break;
    case 0x9d:
        c.flags = (pop(w) & 0xfd7) | 2;
        break;
    case 0x9e:
        c.flags = (c.flags & ~0xd5) | (reg(4, 1) & 0xd5) | 2;
        break;
    case 0x9f:
        setreg(4, c.flags | 2, 1);
        break;
    case 0xa0:
    case 0xa1:
    case 0xa2:
    case 0xa3:
        if (!(op & 1))
            w = 1;
        off = fetch(addr32 ? 4 : 2);
        off = linear(c.s[segment < 0 ? DS : segment], off);
        if (op & 2)
            writem(off, reg(AX, w), w);
        else
            setreg(AX, readm(off, w), w);
        break;
    case 0xa8:
    case 0xa9:
        if (op == 0xa8)
            w = 1;
        alu(4, reg(AX, w), fetch(w), w);
        break;
    case 0xa4:
    case 0xa5:
    case 0xa6:
    case 0xa7:
    case 0xaa:
    case 0xab:
    case 0xac:
    case 0xad:
    case 0xae:
    case 0xaf:
        if (!(op & 1))
            w = 1;
        n = addr32 ? 4 : 2;
        saved = rep ? reg(CX, n) : 1;
        d = (c.flags & DF) ? -w : w;
        while (saved && !stopped) {
            x = linear(c.s[segment < 0 ? DS : segment], reg(SI, n));
            y = linear(c.s[ES], reg(DI, n));
            switch (op & 0xfe) {
            case 0xa4:
                writem(y, readm(x, w), w);
                break;
            case 0xa6:
                alu(5, readm(x, w), readm(y, w), w);
                break;
            case 0xaa:
                writem(y, reg(AX, w), w);
                break;
            case 0xac:
                setreg(AX, readm(x, w), w);
                break;
            case 0xae:
                alu(5, reg(AX, w), readm(y, w), w);
                break;
            }
            if (op <= 0xa7 || op == 0xac || op == 0xad)
                setreg(SI, reg(SI, n) + d, n);
            if (op <= 0xab || op >= 0xae)
                setreg(DI, reg(DI, n) + d, n);
            --saved;
            if (rep)
                setreg(CX, saved, n);
            if (rep && (op == 0xa6 || op == 0xa7 || op == 0xae || op == 0xaf) &&
                (((c.flags & ZF) != 0) != (rep == 0xf3)))
                break;
        }
        break;
    case 0xc0:
    case 0xc1:
    case 0xd0:
    case 0xd1:
    case 0xd2:
    case 0xd3:
        if (!(op & 1))
            w = 1;
        a = decode(segment, addr32);
        n = groupreg;
        d = op < 0xd0 ? fetch8() : op < 0xd2 ? 1 : reg(CX, 1);
        putop(a, shiftop(n, getop(a, w), d, w), w);
        break;
    case 0xc2:
        saved = fetch(2);
        c.ip = (U16)pop(w);
        setreg(SP, reg(SP, 2) + saved, 2);
        break;
    case 0xc3:
        c.ip = (U16)pop(w);
        break;
    case 0xc4:
    case 0xc5:
        a = decode(segment, addr32);
        setreg(groupreg, getop(a, w), w);
        c.s[op == 0xc4 ? ES : DS] = (U16)readm(a.address + w, 2);
        break;
    case 0xc6:
    case 0xc7:
        if (op == 0xc6)
            w = 1;
        a = decode(segment, addr32);
        putop(a, fetch(w), w);
        break;
    case 0xc8:
        saved = fetch(2);
        n = fetch8() & 31;
        push(reg(BP, w), w);
        x = reg(SP, w);
        if (n) {
            for (d = 1; d < n; d++) {
                setreg(BP, reg(BP, w) - w, w);
                push(readm(linear(c.s[SS], reg(BP, w)), w), w);
            }
            push(x, w);
        }
        setreg(BP, x, w);
        setreg(SP, reg(SP, 2) - saved, 2);
        break;
    case 0xc9:
        setreg(SP, reg(BP, 2), 2);
        setreg(BP, pop(w), w);
        break;
    case 0xca:
        saved = fetch(2);
        c.ip = (U16)pop(w);
        c.s[CS] = (U16)pop(w);
        setreg(SP, reg(SP, 2) + saved, 2);
        break;
    case 0xcb:
        c.ip = (U16)pop(w);
        c.s[CS] = (U16)pop(w);
        break;
    case 0xcc:
        host_interrupt(3);
        break;
    case 0xcd:
        host_interrupt(fetch8());
        break;
    case 0xce:
        if (c.flags & OF)
            host_interrupt(4);
        break;
    case 0xcf:
        c.ip = (U16)pop(w);
        c.s[CS] = (U16)pop(w);
        c.flags = pop(w) | 2;
        break;
    case 0xd4:
        y = fetch8();
        if (!y) {
            host_fault("AAM division by zero");
            break;
        }
        x = reg(AX, 1);
        setreg(AX, (x / y) * 256 + x % y, 2);
        szp(reg(AX, 1), 1);
        break;
    case 0xd5:
        y = fetch8();
        x = (reg(AX, 1) + reg(4, 1) * y) & 255;
        setreg(AX, x, 2);
        szp(x, 1);
        break;
    case 0xd6:
        setreg(AX, c.flags & CF ? 255 : 0, 1);
        break;
    case 0xd7:
        setreg(AX,
               readm(linear(c.s[segment < 0 ? DS : segment], (reg(BX, 2) + reg(AX, 1)) & 65535), 1),
               1);
        break;
    case 0xd8:
    case 0xd9:
    case 0xda:
    case 0xdb:
    case 0xdc:
    case 0xdd:
    case 0xde:
    case 0xdf:
        host_fpu(op, segment);
        break;
    case 0xe0:
    case 0xe1:
    case 0xe2:
        d = (S8)fetch8();
        n = addr32 ? 4 : 2;
        setreg(CX, reg(CX, n) - 1, n);
        if (reg(CX, n) && (op == 0xe2 || ((c.flags & ZF) != 0) == (op == 0xe1)))
            c.ip = (U16)(c.ip + d);
        break;
    case 0xe3:
        d = (S8)fetch8();
        if (!reg(CX, addr32 ? 4 : 2))
            c.ip = (U16)(c.ip + d);
        break;
    case 0xe4:
    case 0xe5:
    case 0xec:
    case 0xed:
        if (!(op & 1))
            w = 1;
        x = op < 0xec ? fetch8() : reg(DX, 2);
        setreg(AX, host_in((U16)x, w), w);
        break;
    case 0xe6:
    case 0xe7:
    case 0xee:
    case 0xef:
        if (!(op & 1))
            w = 1;
        x = op < 0xee ? fetch8() : reg(DX, 2);
        host_out((U16)x, reg(AX, w), w);
        break;
    case 0xe8:
        d = w == 2 ? (S16)fetch(2) : (S32)fetch(4);
        push(c.ip, w);
        c.ip = (U16)(c.ip + d);
        break;
    case 0xe9:
        d = w == 2 ? (S16)fetch(2) : (S32)fetch(4);
        c.ip = (U16)(c.ip + d);
        break;
    case 0xea:
        off = fetch(w);
        saved = fetch(2);
        c.ip = (U16)off;
        c.s[CS] = (U16)saved;
        break;
    case 0xeb:
        d = (S8)fetch8();
        c.ip = (U16)(c.ip + d);
        break;
    case 0xf4:
        stopped = true;
        break;
    case 0xf5:
        c.flags ^= CF;
        break;
    case 0xf6:
    case 0xf7:
        if (op == 0xf6)
            w = 1;
        a = decode(segment, addr32);
        n = groupreg;
        x = getop(a, w);
        if (n < 2)
            alu(4, x, fetch(w), w);
        else if (n == 2)
            putop(a, ~x, w);
        else if (n == 3)
            putop(a, alu(5, 0, x, w), w);
        else if (n == 4 || n == 5) {
            if (n == 4)
                uwide = (U64)reg(AX, w) * x;
            else
                uwide = (U64)(signedv(reg(AX, w), w) * signedv(x, w));
            if (w == 1)
                setreg(AX, (U32)uwide, 2);
            else {
                setreg(AX, (U32)uwide, w);
                setreg(DX, (U32)(uwide >> (w * 8)), w);
            }
            flag(CF, n == 4 ? (uwide >> (w * 8)) != 0 : (S64)uwide != signedv((U32)uwide, w));
            flag(OF, (c.flags & CF) != 0);
        } else if (!x) {
            host_fault("Division by zero");
        } else if (w == 4) {
            z = n == 6 ? divwide(c.r[DX], c.r[AX], x, &rem) : idivwide(c.r[DX], c.r[AX], x, &rem);
            c.r[AX] = z;
            c.r[DX] = rem;
        } else if (n == 6) {
            y = w == 1 ? reg(AX, 2) : (reg(DX, 2) << 16) | reg(AX, 2);
            z = y / x;
            rem = y % x;
            if (z > mask(w)) {
                host_fault("Division overflow");
                break;
            }
            if (w == 1)
                setreg(AX, z | (rem << 8), 2);
            else {
                setreg(AX, z, 2);
                setreg(DX, rem, 2);
            }
        } else {
            S32 numerator = w == 1 ? (S16)reg(AX, 2) : (S32)((reg(DX, 2) << 16) | reg(AX, 2));
            S32 divisor = (S32)signedv(x, w);
            if (numerator == (S32)0x80000000u && divisor == -1) {
                host_fault("Signed division overflow");
                break;
            }
            S32 q = numerator / divisor, r = numerator % divisor;
            if (q < (w == 1 ? -128 : -32768) || q > (w == 1 ? 127 : 32767)) {
                host_fault("Signed division overflow");
                break;
            }
            if (w == 1)
                setreg(AX, (q & 255) | ((r & 255) << 8), 2);
            else {
                setreg(AX, q, 2);
                setreg(DX, r, 2);
            }
        }
        break;
    case 0xf8:
        c.flags &= ~CF;
        break;
    case 0xf9:
        c.flags |= CF;
        break;
    case 0xfa:
        c.flags &= ~IFL;
        break;
    case 0xfb:
        c.flags |= IFL;
        break;
    case 0xfc:
        c.flags &= ~DF;
        break;
    case 0xfd:
        c.flags |= DF;
        break;
    case 0xfe:
    case 0xff:
        if (op == 0xfe)
            w = 1;
        a = decode(segment, addr32);
        n = groupreg;
        x = getop(a, w);
        if (n < 2) {
            saved = c.flags & CF;
            putop(a, alu(n ? 5 : 0, x, 1, w), w);
            c.flags = (c.flags & ~CF) | saved;
        } else if (n == 2) {
            push(c.ip, w);
            c.ip = (U16)x;
        } else if (n == 3) {
            saved = readm(a.address + w, 2);
            push(c.s[CS], w);
            push(c.ip, w);
            c.s[CS] = (U16)saved;
            c.ip = (U16)x;
        } else if (n == 4)
            c.ip = (U16)x;
        else if (n == 5) {
            c.s[CS] = (U16)readm(a.address + w, 2);
            c.ip = (U16)x;
        } else if (n == 6)
            push(x, w);
        else
            host_fault("Invalid instruction group");
        break;
    default:
        host_fault("Unsupported instruction");
        break;
    }
}
