#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0501
#include <windows.h>
#include <mmsystem.h>
#include <shlobj.h>
#include <sddl.h>
#include "cpu.h"
#include "game_image.h"
#include "font8x8_basic.h"
extern "C" void *__cdecl memcpy(void *, const void *, unsigned int);
extern "C" void *__cdecl memset(void *, int, unsigned int);
#pragma function(memcpy, memset)
// Uses Windows system DLLs; no separately installed VC++ redistributable is needed.
extern "C" int _fltused = 0;
static bool headless = false, hiddenWindow = false;
static U32 paintCount, presentCount;
static HWND window;
static U32 pixels[640 * 400];
static U8 cgaColorSelect = 0x30;
static HDC frameDC;
static HBITMAP frameBitmap;
static HGDIOBJ frameOriginal;
static int frameWidth, frameHeight;
static char gameRoot[MAX_PATH], capturePath[MAX_PATH], statePath[MAX_PATH], scriptPath[MAX_PATH],
    memoryPath[MAX_PATH];
static HANDLE logHandle = INVALID_HANDLE_VALUE, files[256];
static U16 keys[256];
static U32 keyHead, keyTail;
static int extendedKey = -1;
static U32 startTime, timeoutMs = 60000, frameTime, biosTime, lastUpdate, pitDivisor = 65536,
                      pitLatch[3], pitPhase[3], speakerPort = 0;
static double timerDebt;
static bool testMode = false, interpretCsv = false, csvInitialized = false,
            scenarioCompleted = false;
static int scenario = 0;
static bool scenarioStarted = false, freeCaptured = false, meterSeen = false;
static U32 meterTime;
static bool originalMeterClock;
static S64 integerFromDouble(double value);
static U16 startFrame, startSlot;
// Indexed by logical player: shuffle occupants, preserve displayed seat order.
static U8 nameRows[3] = {0, 1, 2};
static bool fixedNameSeed;
static U32 nameSeed;
static const U16 nameRowSites[] = {0x0a84, 0x0a9f, 0x0aee, 0x0b5b, 0x179b, 0x17c2, 0x17dd, 0x181f,
                                   0x184c, 0x1873, 0x1899, 0x18c0, 0x192c, 0x19a5, 0x19e2, 0x1a14,
                                   0x1bce, 0x1be9, 0x1c29, 0x3476, 0x3491, 0x34c1};
static void shuffleNameRows() {
    U32 random =
        (fixedNameSeed ? nameSeed : timeGetTime() ^ GetCurrentProcessId() ^ readm(0x46c, 4)) ^
        0x574f4653u;
    if (!random)
        random = 0x574f4631u;
    for (int i = 0; i < 3; i++)
        nameRows[i] = (U8)i;
    for (int i = 2; i > 0; i--) {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        U32 chosen = random % (i + 1);
        U8 row = nameRows[i];
        nameRows[i] = nameRows[chosen];
        nameRows[chosen] = row;
    }
}
static U8 playerAtRow(U32 row) {
    for (U8 player = 0; player < 3; player++)
        if (nameRows[player] == row)
            return player;
    return 0;
}
static void applyRoundSeat() {
    U32 round = readm(0x2ef30 + 0x4808, 2);
    if (round < 3)
        setreg(AX, playerAtRow(round), 2);
}
static void applyNextSeat() {
    // Preserve the requested displayed seat order after randomizing occupants.
    // Profile identities and human/computer roles remain with their names.
    U32 incremented = readm(0x2ef30 + 0x7ce6, 2);
    if (incremented >= 1 && incremented <= 3)
        writem(0x2ef30 + 0x7ce6, playerAtRow((nameRows[incremented - 1] + 1) % 3), 2);
}
static void applyNameRow() {
    // These verified sites follow ADD AX,base and precede PUSH AX. CX still
    // contains the logical player and is later reused for the name pointer.
    // Change only the completed drawing coordinate; preserve CX and flags.
    for (unsigned i = 0; i < sizeof(nameRowSites) / sizeof(nameRowSites[0]); i++) {
        if (c.ip != nameRowSites[i])
            continue;
        U32 base = readm(0x10000 + c.ip - 2, 2), y = reg(AX, 2);
        if (y >= base && y <= base + 20 && (y - base) % 10 == 0)
            setreg(AX, base + nameRows[(y - base) / 10] * 10, 2);
        return;
    }
}

static U8 meterTrace[256];
static U32 meterCount;
static U32 meterTraceTimes[256];
// Bonus presentation follows confirmed selector counts, not stale buffer bytes.
static const U8 BONUS_FREE_REVEAL = 5;
static U8 bonusUiPhase, bonusConsonantCount, bonusVowelValid;
static bool freeUiMidCaptured;
static U32 bonusUiCaptureIndex = 0xffffffffu;
static U8 bonusUiTrace[512];
static U32 bonusUiTraceSize;
static bool bonusChoiceClockStarted;
static U32 bonusChoiceStart, bonusChoiceRandom, bonusChoiceTimeouts;
static U32 bonusAutoConsonants, bonusAutoVowels, bonusConsonantMs, bonusVowelMs;
static U32 bonusChoiceLimit() {
    return bonusUiPhase == 1 ? 30000u : 10000u;
}
static U32 bonusSecondsLeft(U32 now) {
    if (bonusUiPhase != 1 && bonusUiPhase != 2)
        return 0;
    U32 elapsed = bonusChoiceClockStarted ? now - bonusChoiceStart : 0;
    return elapsed >= bonusChoiceLimit() ? 0 : (bonusChoiceLimit() - elapsed + 999) / 1000;
}
static void resetBonusChoiceTiming() {
    bonusChoiceClockStarted = false;
    bonusChoiceStart = bonusChoiceTimeouts = 0;
    bonusAutoConsonants = bonusAutoVowels = bonusConsonantMs = bonusVowelMs = 0;
}
static void pollBonusChoice(U32 now);
static void captureBonusUi(bool force = false);
static void scenarioPoll();
static U32 steps = 0, exitCode = 0, dta = 0;
static U16 cursorX, cursorY;
static U32 scriptTimes[512];
static U16 scriptKeys[512];
static U32 scriptCount, scriptIndex;
static double fpuStack[8];
static int fpuTop;
static U16 fpuStatus, fpuControl = 0x37f;
static HMODULE mathLibrary;
static double(__cdecl *mathPow)(double, double);
static double(__cdecl *mathSin)(double);
static double(__cdecl *mathCos)(double);
static double(__cdecl *mathSqrt)(double);
static double(__cdecl *mathLog)(double);
static void zero(void *p, U32 n) {
    U8 *b = (U8 *)p;
    while (n--)
        *b++ = 0;
}
static void copy(void *d, const void *s, U32 n) {
    U8 *a = (U8 *)d;
    const U8 *b = (const U8 *)s;
    while (n--)
        *a++ = *b++;
}
static int length(const char *s) {
    int n = 0;
    while (s[n])
        n++;
    return n;
}
static void writeLog(const char *s) {
    DWORD done;
    if (logHandle != INVALID_HANDLE_VALUE) {
        WriteFile(logHandle, s, length(s), &done, 0);
        WriteFile(logHandle, "\r\n", 2, &done, 0);
    }
}
static void host_fault(const char *text) {
    char b[512];
    wsprintfA(
        b, "%s at %04X:%04X (opcode %02X), AX=%08X BX=%08X CX=%08X DX=%08X DS=%04X SS=%04X SP=%04X",
        text, instruction_cs, instruction_ip, readm(linear(instruction_cs, instruction_ip), 1),
        c.r[AX], c.r[BX], c.r[CX], c.r[DX], c.s[DS], c.s[SS], reg(SP, 2));
    writeLog(b);
    faulted = stopped = true;
    exitCode = 1;
    if (!headless && !hiddenWindow)
        MessageBoxA(window, b, "Wheel of Fortune runtime error", MB_OK | MB_ICONERROR);
}
#include "csv.h"
#include "history.h"
static bool loadFile(const char *path, U8 *buffer, U32 capacity, U32 *size) {
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, 0);
    DWORD done;
    if (f == INVALID_HANDLE_VALUE)
        return false;
    bool ok = ReadFile(f, buffer, capacity, &done, 0) != 0;
    CloseHandle(f);
    if (size)
        *size = done;
    return ok;
}
static void saveFile(const char *path, const void *buffer, U32 size) {
    if (!path[0])
        return;
    HANDLE f = CreateFileA(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    DWORD done;
    if (f == INVALID_HANDLE_VALUE) {
        host_fault("Cannot write diagnostic file");
        return;
    }
    if (!WriteFile(f, buffer, size, &done, 0) || done != size)
        host_fault("Cannot write diagnostic data");
    CloseHandle(f);
}
static void enqueue(U16 key) {
    if (keyTail - keyHead < 255)
        keys[(keyTail++) & 255] = key;
}
static U16 nextKey(bool consume) {
    if (keyHead == keyTail)
        return 0;
    U16 k = keys[keyHead & 255];
    if (consume)
        keyHead++;
    return k;
}
static bool keyAvailable() {
    return extendedKey >= 0 || keyTail != keyHead;
}
static U8 dosKey() {
    if (extendedKey >= 0) {
        U8 v = (U8)extendedKey;
        extendedKey = -1;
        return v;
    }
    U16 k = nextKey(true);
    if (!(k & 255))
        extendedKey = k >> 8;
    return (U8)k;
}
static void drawGlyph(U8 ch, U8 color, U32 column, U32 row) {
    for (U32 y = 0; y < 8; y++)
        for (U32 x = 0; x < 8; x++) {
            U32 px = column * 8 + x, py = row * 8 + y;
            if (px >= 320 || py >= 200)
                continue;
            bool on = ch < 128 && (font8x8_basic[ch][y] & (1 << x)) != 0;
            U32 a = 0xb8000 + (py & 1) * 8192 + (py >> 1) * 80 + (px >> 2),
                shift = 6 - (px & 3) * 2;
            U8 bits = (U8)((on ? color & 3 : 0) << shift);
            if (color & 128) {
                if (on)
                    mem[a] ^= bits;
            } else
                mem[a] = (mem[a] & ~(3 << shift)) | bits;
        }
}
static void cursor() {
    writem(0x450, cursorY * 256 + cursorX, 2);
}
static void teletype(U8 ch, U8 attribute) {
    U32 columns = readm(0x44a, 2);
    if (ch == 13)
        cursorX = 0;
    else if (ch == 10) {
        if (cursorY < 24)
            cursorY++;
    } else if (ch == 8) {
        if (cursorX)
            cursorX--;
    } else {
        if (readm(0x449, 1) == 3)
            writem(0xb8000 + (cursorY * columns + cursorX) * 2, ch | ((U32)attribute << 8), 2);
        else
            drawGlyph(ch, attribute, cursorX, cursorY);
        if (++cursorX >= columns) {
            cursorX = 0;
            if (cursorY < 24)
                cursorY++;
        }
    }
    cursor();
}
static void biosInterrupt(U8 number) {
    U32 ax = reg(AX, 2), ah = ax >> 8, al = ax & 255, x, n, address;
    SYSTEMTIME st;
    switch (number) {
    case 0x10:
        switch (ah) {
        case 0:
            mem[0x449] = (U8)al;
            cgaColorSelect = 0x30;
            mem[0x466] = cgaColorSelect;
            writem(0x44a, al == 4 || al == 5 ? 40 : 80, 2);
            cursorX = cursorY = 0;
            cursor();
            zero(mem + 0xb8000, 0x8000);
            if (al == 3)
                for (n = 0; n < 2000; n++)
                    writem(0xb8000 + n * 2, 0x0720, 2);
            break;
        case 1:
            break;
        case 2:
            cursorX = (U16)(reg(DX, 2) & 255);
            cursorY = (U16)(reg(DX, 2) >> 8);
            cursor();
            break;
        case 3:
            setreg(DX, cursorX + cursorY * 256, 2);
            setreg(CX, 0x0607, 2);
            break;
        case 5:
            mem[0x462] = (U8)al;
            break;
        case 6:
        case 7:
            if (!al) {
                for (n = 0; n < 2000; n++)
                    writem(0xb8000 + n * 2, 0x0720, 2);
            }
            break;
        case 8:
            setreg(AX, readm(0xb8000 + (cursorY * readm(0x44a, 2) + cursorX) * 2, 2), 2);
            break;
        case 9:
        case 10:
            for (n = 0; n < reg(CX, 2); n++) {
                address = 0xb8000 + (cursorY * readm(0x44a, 2) + cursorX + n) * 2;
                if (mem[0x449] == 3)
                    writem(address, al | ((ah == 9 ? reg(BX, 1) : 7) << 8), 2);
                else
                    drawGlyph((U8)al, (U8)reg(BX, 1), (cursorX + n) % 40,
                              cursorY + (cursorX + n) / 40);
            }
            break;
        case 0x0b: {
            U32 bx = reg(BX, 2);
            if (!(bx >> 8))
                cgaColorSelect = (cgaColorSelect & 0xe0) | (bx & 0x1f);
            else
                cgaColorSelect = (cgaColorSelect & 0xdf) | ((bx & 1) << 5);
            mem[0x466] = cgaColorSelect;
            break;
        }
        case 0x0e:
            teletype((U8)al, (U8)reg(BX, 1));
            break;
        case 0x0f:
            setreg(AX, readm(0x449, 1) | (readm(0x44a, 2) << 8), 2);
            setreg(7, readm(0x462, 1), 1);
            break;
        default:
            host_fault("Unsupported BIOS video service");
            break;
        }
        break;
    case 0x11:
        setreg(AX, 0x21, 2);
        break;
    case 0x12:
        setreg(AX, 640, 2);
        break;
    case 0x16:
        if (ah == 0 || ah == 0x10) {
            if (keyHead == keyTail) {
                c.ip = instruction_ip;
            } else
                setreg(AX, nextKey(true), 2);
        } else if (ah == 1 || ah == 0x11) {
            flag(ZF, keyHead == keyTail);
            if (keyHead != keyTail)
                setreg(AX, nextKey(false), 2);
        } else if (ah == 2)
            setreg(AX, 0, 1);
        else if (ah == 5) {
            enqueue((U16)reg(CX, 2));
            setreg(AX, 0, 1);
        } else
            host_fault("Unsupported BIOS keyboard service");
        break;
    case 0x1a:
        if (ah == 0) {
            x = readm(0x46c, 4);
            if (!originalMeterClock && c.s[CS] == 0x4000 && readm(0x40000 + GAME_METER_ACTIVE, 1)) {
                // The game programs PIT channel 0 to 48D3h, about 64 Hz.
                // Double its actual rate, rather than assuming the BIOS default.
                U32 elapsed = timeGetTime() - startTime;
                x = (U32)integerFromDouble((double)elapsed * 2386.364 / pitDivisor);
            }
            setreg(CX, x >> 16, 2);
            setreg(DX, x & 65535, 2);
            setreg(AX, 0, 1);
        } else if (ah == 2) {
            GetLocalTime(&st);
            setreg(CX,
                   ((st.wHour / 10 * 16 + st.wHour % 10) << 8) |
                       (st.wMinute / 10 * 16 + st.wMinute % 10),
                   2);
            setreg(DX, (st.wSecond / 10 * 16 + st.wSecond % 10) << 8, 2);
            c.flags &= ~CF;
        } else
            host_fault("Unsupported BIOS clock service");
        break;
    case 0x08:
        writem(0x46c, (readm(0x46c, 4) + 1) % 0x1800b0, 4);
        break;
    case 0x1c:
        break;
    default:
        host_fault("Unsupported BIOS interrupt");
        break;
    }
}
static U32 memString(U32 address, char *out, U32 capacity, U8 end) {
    U32 n = 0;
    while (n + 1 < capacity && readm(address + n, 1) != end) {
        out[n] = (char)readm(address + n, 1);
        n++;
    }
    out[n] = 0;
    return n;
}
static bool gameFilePath(U32 address, char *path) {
    char name[128];
    memString(address, name, sizeof(name), 0);
    for (int i = 0; name[i]; i++)
        if (name[i] == '/' || name[i] == '\\' || name[i] == ':') {
            host_fault("Game requested a path outside its data directory");
            return false;
        }
    wsprintfA(path, "%s\\%s", gameRoot, name);
    return true;
}
// DOS far-heap ownership is tracked explicitly so returning to the menus and
// starting another game can reuse released graphics/font allocations.
static U8 heapUsed[0x5800];
static U16 heapSizes[0x5800];
static void heapService(U32 service, U32 paragraphs) {
    if (service == 0x48) {
        U32 run = 0, largest = 0;
        for (U32 i = 0; i < 0x5800; i++) {
            run = heapUsed[i] ? 0 : run + 1;
            if (run > largest)
                largest = run;
            if (paragraphs && run >= paragraphs) {
                U32 start = i + 1 - paragraphs;
                for (U32 n = 0; n < paragraphs; n++)
                    heapUsed[start + n] = 1;
                heapSizes[start] = (U16)paragraphs;
                setreg(AX, 0x4700 + start, 2);
                return;
            }
        }
        flag(CF, true);
        setreg(AX, 8, 2);
        setreg(BX, largest, 2);
        return;
    }
    if (service == 0x4a && c.s[ES] == 0x0ff0)
        return; // Private main image remains reserved.
    U32 start = (U32)c.s[ES] - 0x4700;
    if (start >= 0x5800 || !heapSizes[start]) {
        flag(CF, true);
        setreg(AX, 9, 2);
        return;
    }
    U32 previous = heapSizes[start];
    if (service == 0x49) {
        zero(heapUsed + start, previous);
        heapSizes[start] = 0;
        return;
    }
    U32 available = previous;
    while (start + available < 0x5800 && !heapUsed[start + available])
        available++;
    if (paragraphs > available) {
        flag(CF, true);
        setreg(AX, 8, 2);
        setreg(BX, available, 2);
        return;
    }
    if (paragraphs < previous)
        zero(heapUsed + start + paragraphs, previous - paragraphs);
    else
        for (U32 n = previous; n < paragraphs; n++)
            heapUsed[start + n] = 1;
    heapSizes[start] = (U16)paragraphs;
}
static U8 randomBonusLetter(const char *pool, U32 count) {
    if (!bonusChoiceRandom)
        bonusChoiceRandom = 0x574f4631u;
    bonusChoiceRandom ^= bonusChoiceRandom << 13;
    bonusChoiceRandom ^= bonusChoiceRandom >> 17;
    bonusChoiceRandom ^= bonusChoiceRandom << 5;
    return (U8)pool[bonusChoiceRandom % count];
}
static void pollBonusChoice(U32 now) {
    if (c.s[CS] != 0x1000 ||
        !(bonusUiPhase == 1 && c.ip == 0x422c || bonusUiPhase == 2 && c.ip == 0x4136))
        return;
    U32 local = linear(c.s[SS], reg(BP, 2) - (bonusUiPhase == 1 ? 8 : 6));
    U32 count = readm(local, 2);
    if (bonusUiPhase == 1)
        bonusConsonantCount = (U8)(count > 3 ? 3 : count);
    else
        bonusVowelValid = count != 0;
    if (!bonusChoiceClockStarted) {
        bonusChoiceStart = now;
        bonusChoiceClockStarted = true;
        if (bonusUiPhase == 1 && !bonusChoiceRandom)
            bonusChoiceRandom = now ^ GetCurrentProcessId() ^ readm(0x46c, 4) ^ 0x42574f46u;
    }
    if (now - bonusChoiceStart < bonusChoiceLimit())
        return;
    // Run only at the selector's polling boundary, with its own BP/stack frame
    // intact. Finish through its normal cleanup, as Enter would do.
    if (bonusUiPhase == 1) {
        while (bonusConsonantCount < 3) {
            char pool[16];
            U32 size = 0;
            const char *allowed = "BCDFGHJKMPQVWXYZ";
            for (int i = 0; allowed[i]; i++) {
                bool used = false;
                for (int n = 0; n < bonusConsonantCount; n++)
                    if (mem[0x2ef30 + 0x7b72 + n] == allowed[i])
                        used = true;
                if (!used)
                    pool[size++] = allowed[i];
            }
            mem[0x2ef30 + 0x7b72 + bonusConsonantCount++] = randomBonusLetter(pool, size);
            bonusAutoConsonants++;
        }
        writem(local, 4, 2); // Three choices plus Enter.
        c.ip = 0x4366;
        bonusChoiceTimeouts |= 1;
        writeLog("Bonus consonant deadline reached; missing choices filled at random.");
    } else {
        if (!bonusVowelValid) {
            mem[0x2ef30 + 0x9c42] = randomBonusLetter("AIOU", 4);
            bonusAutoVowels++;
        }
        bonusVowelValid = 1;
        writem(local, 2, 2); // One choice plus Enter.
        c.ip = 0x41dc;
        bonusChoiceTimeouts |= 2;
        writeLog("Bonus vowel deadline reached; choices confirmed.");
    }
    // Discard stale input from the expired phase, including DOS's cached key.
    keyHead = keyTail;
    extendedKey = -1;
    writem(0x2ef30 + 0x2756, 0, 2);
    writem(0x2ef30 + 0x2758, 0, 2);
}
static void dosInterrupt() {
    U32 ax = reg(AX, 2), ah = ax >> 8, al = ax & 255, bx = reg(BX, 2), cx = reg(CX, 2),
        dx = reg(DX, 2), address = linear(c.s[DS], dx), n;
    DWORD count;
    char path[MAX_PATH], text[1024];
    HANDLE f;
    SYSTEMTIME st;
    c.flags &= ~CF;
    if (ah == 6 && (dx & 255) == 255) {
        scenarioPoll();
        if (stopped || (scenario == 1 || scenario == 4) && scenarioStarted && c.ip == 0xec0)
            return;
        bool blocking = instruction_ip == 0x4d35 && c.s[CS] == 0x1000;
        U32 caller = readm(linear(c.s[SS], reg(SP, 2)), 2);
        if (instruction_ip == 0x4d48 && c.s[CS] == 0x1000) {
            if (bonusUiPhase == 1 && caller == 0x422f) {
                U32 count = readm(linear(c.s[SS], reg(BP, 2) - 8), 2);
                bonusConsonantCount = (U8)(count > 3 ? 3 : count);
                captureBonusUi();
            } else if (bonusUiPhase == 2 && caller == 0x4139) {
                bonusVowelValid = readm(linear(c.s[SS], reg(BP, 2) - 6), 2) != 0;
                captureBonusUi();
            }
        }
        bool selector = instruction_ip == 0x4d48 &&
                            (caller == 0x422f || caller == 0x4139 || caller == 0x01b1) ||
                        c.s[CS] == 0x4000 && readm(0x40000 + GAME_METER_ACTIVE, 1);
        bool ready =
            scriptIndex < scriptCount && scriptTimes[scriptIndex] <= timeGetTime() - startTime;
        if (scenario == 2 && meterSeen && scriptIndex == scriptCount - 1 &&
            timeGetTime() - meterTime < 1600)
            ready = false;
        if (ready && !keyAvailable() && (scriptIndex == 0 || blocking || selector))
            enqueue(scriptKeys[scriptIndex++]);
    }
    switch (ah) {
    case 0:
    case 0x4c:
        exitCode = al;
        stopped = true;
        break;
    case 1:
    case 7:
    case 8:
        if (!keyAvailable())
            c.ip = instruction_ip;
        else {
            U8 ch = dosKey();
            setreg(AX, ch, 1);
            if (ah == 1)
                teletype(ch, 7);
        }
        break;
    case 2:
        teletype((U8)dx, 7);
        setreg(AX, dx, 1);
        break;
    case 6:
        if ((dx & 255) == 255) {
            flag(ZF, !keyAvailable());
            setreg(AX, keyAvailable() ? dosKey() : 0, 1);
        } else
            teletype((U8)dx, 7);
        break;
    case 9:
        memString(address, text, sizeof(text), '$');
        for (n = 0; text[n]; n++)
            teletype((U8)text[n], 7);
        writeLog(text);
        break;
    case 0x0b:
        setreg(AX, keyAvailable() ? 255 : 0, 1);
        break;
    case 0x0c:
        extendedKey = -1;
        keyHead = keyTail;
        break;
    case 0x0e:
        setreg(AX, 3, 1);
        break;
    case 0x19:
        setreg(AX, 2, 1);
        break;
    case 0x1a:
        dta = address;
        break;
    case 0x25:
        writem(al * 4, dx, 2);
        writem(al * 4 + 2, c.s[DS], 2);
        break;
    case 0x2a:
        GetLocalTime(&st);
        setreg(CX, st.wYear, 2);
        setreg(DX, (st.wMonth << 8) | st.wDay, 2);
        setreg(AX, st.wDayOfWeek, 1);
        break;
    case 0x2c:
        GetLocalTime(&st);
        setreg(CX, (st.wHour << 8) | st.wMinute, 2);
        setreg(DX, (st.wSecond << 8) | st.wMilliseconds / 10, 2);
        break;
    case 0x2d:
        break; // DOS clock adjustment is virtual; never change the host clock.
    case 0x2f:
        c.s[ES] = (U16)(dta >> 4);
        setreg(BX, dta & 15, 2);
        break;
    case 0x30:
        setreg(AX, 5, 2);
        setreg(BX, 0, 2);
        setreg(CX, 0, 2);
        break;
    case 0x33:
        setreg(DX, 0, 1);
        break;
    case 0x35:
        setreg(BX, readm(al * 4, 2), 2);
        c.s[ES] = (U16)readm(al * 4 + 2, 2);
        break;
    case 0x36:
        setreg(AX, 8, 2);
        setreg(BX, 32700, 2);
        setreg(CX, 512, 2);
        setreg(DX, 32760, 2);
        break;
    case 0x3c:
    case 0x3d:
        if (!gameFilePath(address, path))
            break;
        writeLog(path);
        f = CreateFileA(path,
                        ah == 0x3c ? GENERIC_READ | GENERIC_WRITE
                        : al == 0  ? GENERIC_READ
                        : al == 1  ? GENERIC_WRITE
                                   : GENERIC_READ | GENERIC_WRITE,
                        FILE_SHARE_READ, 0, ah == 0x3c ? CREATE_ALWAYS : OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL, 0);
        if (f == INVALID_HANDLE_VALUE) {
            flag(CF, true);
            setreg(AX, GetLastError() == ERROR_FILE_NOT_FOUND ? 2 : 5, 2);
            break;
        }
        for (n = 5; n < 256 && files[n] != INVALID_HANDLE_VALUE; n++)
            ;
        if (n == 256) {
            CloseHandle(f);
            flag(CF, true);
            setreg(AX, 4, 2);
        } else {
            files[n] = f;
            setreg(AX, n, 2);
        }
        break;
    case 0x3e:
        if (bx >= 5 && bx < 256 && files[bx] != INVALID_HANDLE_VALUE) {
            CloseHandle(files[bx]);
            files[bx] = INVALID_HANDLE_VALUE;
        }
        setreg(AX, 0, 2);
        break;
    case 0x3f:
        if (bx == 0) {
            if (!keyAvailable()) {
                c.ip = instruction_ip;
                break;
            }
            n = 0;
            while (n < cx && keyAvailable()) {
                U8 ch = dosKey();
                mem[address + n++] = ch;
                if (ch == 13)
                    break;
            }
            setreg(AX, n, 2);
        } else if (bx < 256 && files[bx] != INVALID_HANDLE_VALUE &&
                   ReadFile(files[bx], mem + address, cx, &count, 0))
            setreg(AX, count, 2);
        else {
            flag(CF, true);
            setreg(AX, 6, 2);
        }
        break;
    case 0x40:
        if (bx < 3) {
            for (n = 0; n < cx; n++)
                teletype(mem[address + n], 7);
            setreg(AX, cx, 2);
        } else if (bx < 256 && files[bx] != INVALID_HANDLE_VALUE &&
                   WriteFile(files[bx], mem + address, cx, &count, 0))
            setreg(AX, count, 2);
        else {
            flag(CF, true);
            setreg(AX, 5, 2);
        }
        break;
    case 0x42:
        if (bx < 256 && files[bx] != INVALID_HANDLE_VALUE) {
            LONG offset = (LONG)((cx << 16) | dx);
            DWORD result = SetFilePointer(files[bx], offset, 0, al);
            if (result == INVALID_SET_FILE_POINTER && GetLastError() != NO_ERROR) {
                flag(CF, true);
                setreg(AX, 1, 2);
            } else {
                setreg(AX, result & 65535, 2);
                setreg(DX, result >> 16, 2);
            }
        } else {
            flag(CF, true);
            setreg(AX, 6, 2);
        }
        break;
    case 0x43:
        setreg(CX, 0, 2);
        break;
    case 0x44:
        if (al == 0) {
            setreg(DX, bx < 5 ? 0x80d3 : 0, 2);
        } else if (al == 1) {
        } else if (al == 6 || al == 7)
            setreg(AX, 255, 1);
        else {
            flag(CF, true);
            setreg(AX, 1, 2);
        }
        break;
    case 0x47:
        mem[linear(c.s[DS], reg(SI, 2))] = 0;
        break;
    case 0x48:
    case 0x49:
    case 0x4a:
        heapService(ah, bx);
        break;
    case 0x4d:
        setreg(AX, 0, 2);
        break;
    case 0x4e: {
        WIN32_FILE_ATTRIBUTE_DATA info;
        if (!gameFilePath(address, path))
            break;
        if (!GetFileAttributesExA(path, GetFileExInfoStandard, &info)) {
            flag(CF, true);
            setreg(AX, 18, 2);
        } else {
            zero(mem + dta, 43);
            mem[dta + 21] = (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 16 : 32;
            writem(dta + 26, info.nFileSizeLow, 4);
            char name[13];
            memString(address, name, sizeof(name), 0);
            copy(mem + dta + 30, name, length(name) + 1);
        }
        break;
    }
    case 0x4f:
        flag(CF, true);
        setreg(AX, 18, 2);
        break;
    case 0x54:
        setreg(AX, 0, 1);
        break;
    case 0x57:
        setreg(CX, 0, 2);
        setreg(DX, 0, 2);
        break;
    case 0x58:
    case 0x59:
        setreg(AX, 0, 2);
        break;
    default:
        host_fault("Unsupported DOS service");
        break;
    }
}
static double fget(int n) {
    return fpuStack[(fpuTop + n) & 7];
}
static void fset(int n, double v) {
    fpuStack[(fpuTop + n) & 7] = v;
}
static void fpush(double v) {
    fpuTop = (fpuTop - 1) & 7;
    fset(0, v);
}
static double fpop() {
    double v = fget(0);
    fpuTop = (fpuTop + 1) & 7;
    return v;
}
static void fcompare(double a, double b) {
    fpuStatus &= ~0x4500;
    if (a < b)
        fpuStatus |= 0x100;
    else if (a == b)
        fpuStatus |= 0x4000;
}
static S64 integerFromDouble(double v) {
    S64 converted;
    U16 oldcw, newcw;
    __asm {
  fnstcw oldcw
  mov ax,oldcw
  or ax,0xc00
  mov newcw,ax
  fldcw newcw
  fld v
  fistp converted
  fldcw oldcw
    }
    return converted;
}
static void host_fpu(U8 opcode, int segment) {
    U16 oldip = c.ip;
    U8 modrm = (U8)readm(linear(c.s[CS], oldip), 1);
    int sub = (modrm >> 3) & 7, index = modrm & 7;
    Operand a = decode(segment, false);
    double value = 0, result = 0;
    union {
        U32 u;
        float f;
    } single;
    union {
        U64 u;
        double f;
    } real;
    bool integer = opcode == 0xda || opcode == 0xdb || opcode == 0xde || opcode == 0xdf;
    if (a.isreg) {
        if (opcode == 0xd9) {
            switch (modrm) {
            case 0xd0:
                return;
            case 0xe0:
                fset(0, -fget(0));
                return;
            case 0xe1:
                if (fget(0) < 0)
                    fset(0, -fget(0));
                return;
            case 0xe4:
                fcompare(fget(0), 0);
                return;
            case 0xe5: {
                double v = fget(0);
                fpuStatus &= ~0x4700;
                fpuStatus |= v == 0 ? 0x4000 : 0x400;
                if (v < 0)
                    fpuStatus |= 0x200;
                return;
            }
            case 0xe8:
                fpush(1);
                return;
            case 0xe9:
                fpush(3.321928094887362);
                return;
            case 0xea:
                fpush(1.4426950408889634);
                return;
            case 0xeb:
                fpush(3.141592653589793);
                return;
            case 0xec:
                fpush(0.3010299956639812);
                return;
            case 0xed:
                fpush(0.6931471805599453);
                return;
            case 0xee:
                fpush(0);
                return;
            case 0xf0:
                fset(0, mathPow(2, fget(0)) - 1);
                return;
            case 0xf1: {
                double v = fpop();
                fset(0, fget(0) * mathLog(v) / 0.6931471805599453);
                return;
            }
            case 0xf9: {
                double v = fpop();
                fset(0, fget(0) * mathLog(v + 1) / 0.6931471805599453);
                return;
            }
            case 0xf6:
                fpuTop = (fpuTop - 1) & 7;
                return;
            case 0xf7:
                fpuTop = (fpuTop + 1) & 7;
                return;
            case 0xfa:
                fset(0, mathSqrt(fget(0)));
                return;
            case 0xfc:
                fset(0, (double)integerFromDouble(fget(0)));
                return;
            case 0xfd:
                fset(0, fget(0) * mathPow(2, (double)integerFromDouble(fget(1))));
                return;
            case 0xfe:
                fset(0, mathSin(fget(0)));
                return;
            case 0xff:
                fset(0, mathCos(fget(0)));
                return;
            }
            if (sub == 0) {
                fpush(fget(index));
                return;
            }
            if (sub == 1) {
                value = fget(index);
                fset(index, fget(0));
                fset(0, value);
                return;
            }
        }
        if (opcode == 0xdb && (modrm == 0xe2 || modrm == 0xe3)) {
            if (modrm == 0xe3) {
                fpuTop = 0;
                fpuStatus = 0;
                fpuControl = 0x37f;
            } else
                fpuStatus &= ~255;
            return;
        }
        if (opcode == 0xdf && modrm == 0xe0) {
            setreg(AX, (fpuStatus & ~0x3800) | (fpuTop << 11), 2);
            return;
        }
        if (opcode == 0xdd) {
            if (sub == 0)
                return;
            if (sub == 2 || sub == 3) {
                fset(index, fget(0));
                if (sub == 3)
                    fpop();
                return;
            }
        }
        if (opcode == 0xde && modrm == 0xd9) {
            fcompare(fget(0), fget(1));
            fpop();
            fpop();
            return;
        }
        if (opcode == 0xd8 || opcode == 0xdc || opcode == 0xde) {
            double left = opcode == 0xd8 ? fget(0) : fget(index),
                   right = opcode == 0xd8 ? fget(index) : fget(0);
            int operation = sub;
            if (opcode != 0xd8 && operation >= 4)
                operation ^= 1;
            switch (operation) {
            case 0:
                result = left + right;
                break;
            case 1:
                result = left * right;
                break;
            case 2:
            case 3:
                fcompare(left, right);
                if (sub == 3)
                    fpop();
                return;
            case 4:
                result = left - right;
                break;
            case 5:
                result = right - left;
                break;
            case 6:
                result = left / right;
                break;
            case 7:
                result = right / left;
                break;
            }
            fset(opcode == 0xd8 ? 0 : index, result);
            if (opcode == 0xde)
                fpop();
            return;
        }
        host_fault("Unsupported FPU register operation");
        return;
    }
    if (opcode == 0xd9 && sub == 5) {
        fpuControl = (U16)readm(a.address, 2);
        return;
    }
    if (opcode == 0xd9 && sub == 7) {
        writem(a.address, fpuControl, 2);
        return;
    }
    if (opcode == 0xdd && sub == 7) {
        writem(a.address, (fpuStatus & ~0x3800) | (fpuTop << 11), 2);
        return;
    }
    if (opcode == 0xd9 || opcode == 0xdb || opcode == 0xdd || opcode == 0xdf) {
        if (sub == 0 || ((opcode == 0xdf || opcode == 0xdb) && sub == 5)) {
            if (opcode == 0xd9) {
                single.u = readm(a.address, 4);
                value = single.f;
            } else if (opcode == 0xdd) {
                real.u = (U64)readm(a.address, 4) | ((U64)readm(a.address + 4, 4) << 32);
                value = real.f;
            } else if (opcode == 0xdb && sub == 5) {
                U32 low = readm(a.address, 4), high = readm(a.address + 4, 4),
                    exponent = readm(a.address + 8, 2);
                value = ((double)high / 2147483648.0 + (double)low / 9223372036854775808.0) *
                        mathPow(2, (double)((int)(exponent & 0x7fff) - 16383));
                if (exponent & 0x8000)
                    value = -value;
            } else if (opcode == 0xdb)
                value = (double)(S32)readm(a.address, 4);
            else if (sub == 5)
                value = (double)((S64)(S32)readm(a.address + 4, 4) << 32 | readm(a.address, 4));
            else
                value = (S16)readm(a.address, 2);
            fpush(value);
            return;
        }
        if (sub == 2 || sub == 3 || (opcode == 0xdf && sub == 7)) {
            value = fget(0);
            if (opcode == 0xd9) {
                single.f = (float)value;
                writem(a.address, single.u, 4);
            } else if (opcode == 0xdd) {
                real.f = value;
                writem(a.address, (U32)real.u, 4);
                writem(a.address + 4, (U32)(real.u >> 32), 4);
            } else {
                S64 v = integerFromDouble(value);
                writem(a.address, (U32)v, opcode == 0xdf && sub != 7 ? 2 : 4);
                if (opcode == 0xdf && sub == 7)
                    writem(a.address + 4, (U32)(v >> 32), 4);
            }
            if (sub == 3 || sub == 7)
                fpop();
            return;
        }
    }
    if (opcode == 0xd8 || opcode == 0xda || opcode == 0xdc || opcode == 0xde) {
        if (integer)
            value = opcode == 0xde ? (S16)readm(a.address, 2) : (S32)readm(a.address, 4);
        else if (opcode == 0xd8) {
            single.u = readm(a.address, 4);
            value = single.f;
        } else {
            real.u = (U64)readm(a.address, 4) | ((U64)readm(a.address + 4, 4) << 32);
            value = real.f;
        }
        double left = fget(0);
        switch (sub) {
        case 0:
            result = left + value;
            break;
        case 1:
            result = left * value;
            break;
        case 2:
        case 3:
            fcompare(left, value);
            if (sub == 3)
                fpop();
            return;
        case 4:
            result = left - value;
            break;
        case 5:
            result = value - left;
            break;
        case 6:
            result = left / value;
            break;
        case 7:
            result = value / left;
            break;
        }
        fset(0, result);
        return;
    }
    host_fault("Unsupported FPU memory operation");
}
static void host_interrupt(U8 n) {
    // Microsoft C's inline floating-point interrupt encoding: INT 34..3B
    // replaces D8..DF, followed by the same ModR/M and displacement bytes.
    if (n >= 0x34 && n <= 0x3b) {
        host_fpu((U8)(0xd8 + n - 0x34), -1);
        return;
    }
    if (n == 0x3d)
        return;
    if (n == 0x3c) {
        U8 prefix = fetch8();
        int s = prefix == 0x26 ? ES : prefix == 0x2e ? CS : prefix == 0x36 ? SS : DS;
        U8 next = fetch8();
        if (next == 0xcd) {
            U8 number = fetch8();
            if (number >= 0x34 && number <= 0x3b) {
                host_fpu((U8)(0xd8 + number - 0x34), s);
                return;
            }
        }
        host_fault("Unsupported floating-point prefix");
        return;
    }
    U16 offset = (U16)readm(n * 4, 2), seg = (U16)readm(n * 4 + 2, 2);
    if (seg != 0xf000) {
        push(c.flags, 2);
        push(c.s[CS], 2);
        push(c.ip, 2);
        c.flags &= ~(IFL | TF);
        c.s[CS] = seg;
        c.ip = offset;
        return;
    }
    if (n == 0x21)
        dosInterrupt();
    else if (n == 0x20) {
        stopped = true;
    } else {
        biosInterrupt(n);
        if (n == 8)
            host_interrupt(0x1c);
    }
}
static U32 host_in(U16 port, int width) {
    if (port == 0x61)
        return speakerPort;
    if (port == 0x3da)
        return (timeGetTime() & 1) ? 9 : 0;
    return 0;
}
static void host_out(U16 port, U32 value, int width) {
    if (port == 0x3d9) {
        cgaColorSelect = (U8)value;
        mem[0x466] = cgaColorSelect;
    } else if (port == 0x61)
        speakerPort = value;
    else if (port >= 0x40 && port <= 0x42) {
        int channel = port - 0x40;
        if (pitPhase[channel] == 0) {
            pitLatch[channel] = value & 255;
            pitPhase[channel] = 1;
        } else {
            pitLatch[channel] |= (value & 255) << 8;
            pitPhase[channel] = 0;
            if (channel == 0)
                pitDivisor = pitLatch[0] ? pitLatch[0] : 65536;
        }
    } else if (port == 0x43) {
        int channel = (value >> 6) & 3;
        if (channel < 3)
            pitPhase[channel] = 0;
    }
}
static HWAVEOUT audio;
static WAVEHDR audioHeaders[4];
static short audioBuffers[4][1024];
static U32 audioPhase;
static void updateAudio() {
    if (!audio)
        return;
    for (int b = 0; b < 4; b++)
        if (audioHeaders[b].dwFlags & WHDR_DONE) {
            U32 divisor = pitLatch[2] ? pitLatch[2] : 65536;
            U32 increment = 1193182u * 256u / divisor;
            for (int i = 0; i < 1024; i++) {
                audioPhase += increment;
                audioBuffers[b][i] =
                    (speakerPort & 3) == 3 ? ((audioPhase / 2822400u) & 1 ? 3000 : -3000) : 0;
            }
            audioHeaders[b].dwFlags &= ~WHDR_DONE;
            waveOutWrite(audio, &audioHeaders[b], sizeof(WAVEHDR));
        }
}
static void initAudio() {
    WAVEFORMATEX format;
    zero(&format, sizeof(format));
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = 1;
    format.nSamplesPerSec = 22050;
    format.wBitsPerSample = 16;
    format.nBlockAlign = 2;
    format.nAvgBytesPerSec = 44100;
    if (waveOutOpen(&audio, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
        audio = 0;
        return;
    }
    for (int i = 0; i < 4; i++) {
        zero(&audioHeaders[i], sizeof(WAVEHDR));
        audioHeaders[i].lpData = (LPSTR)audioBuffers[i];
        audioHeaders[i].dwBufferLength = sizeof(audioBuffers[i]);
        waveOutPrepareHeader(audio, &audioHeaders[i], sizeof(WAVEHDR));
        audioHeaders[i].dwFlags |= WHDR_DONE;
    }
}
static void pixelRect(int x, int y, int width, int height, U32 color) {
    for (int row = y; row < y + height && row < 400; row++)
        for (int col = x; col < x + width && col < 640; col++)
            if (row >= 0 && col >= 0)
                pixels[row * 640 + col] = color;
}
static void pixelText(const char *text, int x, int y, int scale, U32 color) {
    for (int n = 0; text[n]; n++) {
        U8 ch = (U8)text[n];
        if (ch >= 128)
            continue;
        for (int row = 0; row < 8; row++)
            for (int col = 0; col < 8; col++)
                if (font8x8_basic[ch][row] & (1 << col))
                    pixelRect(x + n * 8 * scale + col * scale, y + row * scale, scale, scale,
                              color);
    }
}
static bool bonusLetterUsed(U8 letter) {
    const char *given = "RSTLNE";
    for (int i = 0; i < 6; i++)
        if (letter == given[i])
            return true;
    for (int i = 0; i < bonusConsonantCount; i++)
        if (letter == mem[0x2ef30 + 0x7b72 + i])
            return true;
    return bonusVowelValid && letter == mem[0x2ef30 + 0x9c42];
}
// The assembled board copy also copies the 32-byte category area. Its final
// four reserved bytes carry native metadata; text still terminates at byte 12.
static const U32 GAME_PUZZLE_YEAR = 0x2ef30 + 0x7c98 + CSV_YEAR_OFFSET - 52;
static void puzzleDecade(char text[8]) {
    text[0] = 0;
    U32 year = csvInitialized ? readm(GAME_PUZZLE_YEAR, 2) : 0;
    if (year < 1000 || year > 9999)
        return;
    U32 decade = year / 10 * 10;
    if (decade >= 1900 && decade < 2000)
        wsprintfA(text, "%02u's", decade % 100);
    else
        wsprintfA(text, "%u's", decade);
}
static void renderPuzzleDecade(const U32 palette[4]) {
    char text[8];
    puzzleDecade(text);
    if (!text[0])
        return;
    int width = length(text) * 16, x = 632 - width;
    pixelRect(x - 4, 0, width + 8, 24, palette[0]);
    pixelText(text, x, 4, 2, palette[3]);
}
static void renderBonusUi(const U32 palette[4]) {
    if (!bonusUiPhase)
        return;
    // Original font-0 alphabet: x=1+8*index, baseline y=110, seven pixels high.
    for (int i = 0; i < 26; i++)
        if (bonusLetterUsed((U8)('A' + i)))
            pixelRect(2 + i * 16, 208, 16, 16, palette[0]);
    if (bonusUiPhase == 4)
        return; // Preserve original timed answer entry and countdown.
    pixelRect(0, 236, 640, 164, palette[0]);
    for (int x = 16; x <= 336; x += 320) {
        pixelRect(x, 236, 288, 2, palette[1]);
        pixelRect(x, 342, 288, 2, palette[1]);
        pixelRect(x, 236, 2, 108, palette[1]);
        pixelRect(x + 286, 236, 2, 108, palette[1]);
    }
    pixelText("GIVEN LETTERS", 32, 248, 2, palette[2]);
    pixelText("YOUR LETTERS", 352, 248, 2, palette[2]);
    const char *given = "RSTLNE";
    for (int i = 0; i < 6; i++) {
        char text[2] = {given[i], 0};
        pixelText(text, 36 + i * 44, 282, 3, palette[3]);
    }
    pixelText("CONSONANTS", 352, 324, 1, palette[3]);
    pixelText("VOWEL", 552, 324, 1, palette[3]);
    pixelRect(530, 278, 2, 34, palette[1]);
    for (int i = 0; i < 4; i++) {
        U8 letter = i < 3 ? mem[0x2ef30 + 0x7b72 + i] : mem[0x2ef30 + 0x9c42];
        bool chosen = i < 3 ? i < bonusConsonantCount : bonusVowelValid != 0;
        char text[2] = {(char)(chosen && letter >= 'A' && letter <= 'Z' ? letter : '_'), 0};
        pixelText(text, i < 3 ? 356 + i * 48 : 560, 282, 3, palette[chosen ? 1 : 2]);
    }
    const char *prompt = bonusUiPhase == BONUS_FREE_REVEAL ? "REVEALING GIVEN LETTERS"
                         : bonusUiPhase == 1               ? "CHOOSE 3 CONSONANTS, THEN ENTER"
                         : bonusUiPhase == 2               ? "CHOOSE 1 VOWEL, THEN ENTER"
                                                           : "REVEALING YOUR LETTERS";
    pixelText(prompt, (640 - length(prompt) * 16) / 2, 360, 2, palette[3]);
    if (bonusUiPhase == 1 || bonusUiPhase == 2) {
        char timer[64];
        U32 seconds = bonusSecondsLeft(timeGetTime());
        wsprintfA(timer, "%02u", seconds);
        pixelText(timer, 580, 248, 2, palette[seconds <= 5 ? 2 : 3]);
        wsprintfA(timer, "%u SECONDS LEFT - BACKSPACE TO CHANGE", seconds);
        pixelText(timer, (640 - length(timer) * 8) / 2, 390, 1, palette[1]);
    } else if (bonusUiPhase == BONUS_FREE_REVEAL) {
        const char *message = "RSTLNE GIVEN - CHOOSE YOUR LETTERS NEXT";
        pixelText(message, (640 - length(message) * 8) / 2, 390, 1, palette[1]);
    } else if (bonusChoiceTimeouts) {
        const char *message = "TIME LIMIT REACHED - CHOICES CONFIRMED";
        pixelText(message, (640 - length(message) * 8) / 2, 390, 1, palette[1]);
    }
}
static void convertPixels() {
    // CGA color-select bits: RGBI background, intensity (bit 4), palette (bit 5).
    // Honor the game's BIOS/port requests instead of forcing cyan/magenta/white.
    static const U32 rgbi[16] = {0x000000, 0x0000aa, 0x00aa00, 0x00aaaa, 0xaa0000, 0xaa00aa,
                                 0xaa5500, 0xaaaaaa, 0x555555, 0x5555ff, 0x55ff55, 0x55ffff,
                                 0xff5555, 0xff55ff, 0xffff55, 0xffffff};
    U32 intensity = (cgaColorSelect & 0x10) ? 8 : 0;
    U32 select = (cgaColorSelect & 0x20) ? 1 : 0;
    U32 palette[4] = {rgbi[cgaColorSelect & 15], rgbi[2 + select + intensity],
                      rgbi[4 + select + intensity], rgbi[6 + select + intensity]};
    if (mem[0x449] == 5) {
        palette[1] = rgbi[3 + intensity];
        palette[2] = rgbi[4 + intensity];
        palette[3] = rgbi[7 + intensity];
    }
    int mode = mem[0x449];
    if (mode == 4 || mode == 5) {
        for (int y = 0; y < 200; y++)
            for (int x = 0; x < 320; x++) {
                U32 col = palette[(mem[0xb8000 + (y & 1) * 8192 + (y >> 1) * 80 + (x >> 2)] >>
                                   (6 - (x & 3) * 2)) &
                                  3];
                int p = y * 1280 + x * 2;
                pixels[p] = pixels[p + 1] = pixels[p + 640] = pixels[p + 641] = col;
            }
        renderBonusUi(palette);
        renderPuzzleDecade(palette);
    } else
        zero(pixels, sizeof(pixels));
}
static void releaseFrame() {
    if (frameDC) {
        SelectObject(frameDC, frameOriginal);
        DeleteObject(frameBitmap);
        DeleteDC(frameDC);
    }
    frameDC = 0;
    frameBitmap = 0;
    frameWidth = frameHeight = 0;
}
static bool prepareFrame(HDC target, int width, int height) {
    if (width <= 0 || height <= 0)
        return false;
    if (frameDC && frameWidth == width && frameHeight == height)
        return true;
    releaseFrame();
    frameDC = CreateCompatibleDC(target);
    if (!frameDC)
        return false;
    frameBitmap = CreateCompatibleBitmap(target, width, height);
    if (!frameBitmap) {
        DeleteDC(frameDC);
        frameDC = 0;
        return false;
    }
    frameOriginal = SelectObject(frameDC, frameBitmap);
    frameWidth = width;
    frameHeight = height;
    return true;
}
static LRESULT CALLBACK windowProc(HWND w, UINT message, WPARAM wp, LPARAM lp) {
    switch (message) {
    case WM_CLOSE:
        stopped = true;
        DestroyWindow(w);
        return 0;
    case WM_DESTROY:
        releaseFrame();
        PostQuitMessage(0);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_CHAR:
        if (wp >= 32 && wp <= 126 || wp == 13 || wp == 8 || wp == 27 || wp == 9)
            enqueue((U16)(((lp >> 16) & 255) << 8) | (U8)wp);
        return 0;
    case WM_KEYDOWN:
        if (wp >= VK_F1 && wp <= VK_F10)
            enqueue((U16)((0x3b + wp - VK_F1) << 8));
        else if (wp == VK_LEFT || wp == VK_RIGHT || wp == VK_UP || wp == VK_DOWN || wp == VK_HOME ||
                 wp == VK_END || wp == VK_DELETE)
            enqueue((U16)(((lp >> 16) & 255) << 8));
        return 0;
    case WM_PAINT: {
        paintCount++;
        PAINTSTRUCT paint;
        HDC target = BeginPaint(w, &paint);
        RECT client;
        GetClientRect(w, &client);
        if (!prepareFrame(target, client.right, client.bottom)) {
            EndPaint(w, &paint);
            return 0;
        }
        // Build the entire client image off-screen, including letterboxing and
        // text. Expose one completed copy; never clear the visible window first.
        HDC dc = frameDC;
        FillRect(dc, &client, (HBRUSH)GetStockObject(BLACK_BRUSH));
        convertPixels();
        BITMAPINFO info;
        zero(&info, sizeof(info));
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = 640;
        info.bmiHeader.biHeight = -400;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        int width = client.right, height = client.bottom;
        if (width * 400 > height * 640)
            width = height * 640 / 400;
        else
            height = width * 400 / 640;
        int left = (client.right - width) / 2, top = (client.bottom - height) / 2;
        SetStretchBltMode(dc, COLORONCOLOR);
        StretchDIBits(dc, left, top, width, height, 0, 0, 640, 400, pixels, &info, DIB_RGB_COLORS,
                      SRCCOPY);
        if (mem[0x449] == 3) {
            HFONT font = CreateFontA(-height / 25, width / 80, 0, 0, FW_NORMAL, 0, 0, 0,
                                     OEM_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                     NONANTIALIASED_QUALITY, FIXED_PITCH, "Terminal");
            HGDIOBJ old = SelectObject(dc, font);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(192, 192, 192));
            for (int y = 0; y < 25; y++) {
                char line[81];
                for (int x = 0; x < 80; x++)
                    line[x] = mem[0xb8000 + (y * 80 + x) * 2];
                line[80] = 0;
                TextOutA(dc, left, top + y * height / 25, line, 80);
            }
            SelectObject(dc, old);
            DeleteObject(font);
        }
        if (BitBlt(target, 0, 0, client.right, client.bottom, frameDC, 0, 0, SRCCOPY))
            presentCount++;
        EndPaint(w, &paint);
        return 0;
    }
    }
    return DefWindowProcA(w, message, wp, lp);
}
static void makeWindow() {
    WNDCLASSA cls;
    zero(&cls, sizeof(cls));
    cls.lpfnWndProc = windowProc;
    cls.hInstance = GetModuleHandleA(0);
    cls.hCursor = LoadCursorA(0, IDC_ARROW);
    cls.lpszClassName = "WoFNativeWindow";
    RegisterClassA(&cls);
    RECT r = {0, 0, 960, 600};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    window =
        CreateWindowA(cls.lpszClassName, "Wheel of Fortune", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                      CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, 0, 0, cls.hInstance, 0);
    if (!window) {
        host_fault("Cannot create game window");
        return;
    }
    ShowWindow(window, hiddenWindow ? SW_HIDE : SW_SHOW);
    UpdateWindow(window);
    initAudio();
}
static char *argument(char *p, char *out) {
    while (*p == ' ' || *p == '\t')
        p++;
    bool quoted = false;
    int n = 0;
    while (*p && (quoted || *p != ' ' && *p != '\t')) {
        if (*p == '"')
            quoted = !quoted;
        else if (n < MAX_PATH - 1)
            out[n++] = *p;
        p++;
    }
    out[n] = 0;
    return p;
}
static U32 decimal(const char *p) {
    U32 v = 0;
    while (*p >= '0' && *p <= '9')
        v = v * 10 + *p++ - '0';
    return v;
}
static void loadScript() {
    static U8 data[16384];
    U32 size;
    if (!scriptPath[0])
        return;
    if (!loadFile(scriptPath, data, sizeof(data) - 1, &size)) {
        host_fault("Cannot read input script");
        return;
    }
    data[size] = 0;
    char *p = (char *)data;
    while (*p && scriptCount < 512) {
        while (*p == ' ' || *p == '\r' || *p == '\n')
            p++;
        if (!*p)
            break;
        scriptTimes[scriptCount] = decimal(p);
        while (*p >= '0' && *p <= '9')
            p++;
        while (*p == ' ')
            p++;
        scriptKeys[scriptCount] = (U16)decimal(p);
        scriptCount++;
        while (*p && *p != '\n')
            p++;
    }
}
static void nativeInitializeCsv() {
    bonusUiPhase = bonusConsonantCount = bonusVowelValid = 0;
    resetBonusChoiceTiming();
    char path[MAX_PATH];
    U32 count = 0;
    U8 records[336];
    wsprintfA(path, "%s\\PUZZLES.CSV", gameRoot);
    U32 begun = timeGetTime();
    if (!loadCsvNative(path, readm(0x46c, 4), &count, records)) {
        host_fault("CSV must be valid and contain 1..100,000 playable puzzles");
        return;
    }
    csvInitialized = true;
    writem(GAME_PUZZLE_YEAR, 0, 2); // No previous round's label during new-game setup.
    writem(0x40000 + GAME_PUZZLE_COUNT, count, 4);
    copy(mem + 0x40000 + GAME_RECORDS, records, 336);
    c.flags &= ~(CF | DF);
    c.ip = (U16)pop(2);
    c.s[CS] = (U16)pop(2);
    char message[128];
    wsprintfA(message, "Loaded %u playable CSV puzzles in %u ms", count, timeGetTime() - begun);
    writeLog(message);
}
// Entry 3 precedes the assembled board-copy routine. Choose and persist only
// the round that is actually starting; unused initial reservoir rows stay unseen.
static void nativeClaimRound() {
    char path[MAX_PATH];
    U8 record[84];
    U32 total = 0;
    wsprintfA(path, "%s\\PUZZLES.CSV", gameRoot);
    U32 round = readm(linear(c.s[DS], 0x4808), 2);
    int kind = round == 3 ? CSV_BONUS : CSV_REGULAR;
    int result;
    if (noHistory) {
        U8 choices[336];
        U32 eligible = 0;
        bool ok = loadCsvNative(path, timeGetTime() ^ GetCurrentProcessId(), &total, choices, 0,
                                &eligible, 0, kind);
        result = ok && eligible ? 0 : 1;
        historyError = "CSV must contain playable regular puzzles; BR puzzles are bonus-only.";
        if (!result)
            copy(record, choices, 84);
    } else
        result = historySelect(path, record, &total, kind);
    if (result) {
        if (result == 1)
            host_fault(historyError);
        else {
            writeLog("Puzzle history exhausted; no new cycle was requested.");
            stopped = true;
            exitCode = 2;
        }
        return;
    }
    bonusUiPhase = bonusConsonantCount = bonusVowelValid = 0;
    resetBonusChoiceTiming();
    // The assembly wraps the record index for CSVs with fewer than four rows.
    U32 slot = round % (total < 4 ? total : 4);
    copy(mem + 0x40000 + GAME_RECORDS + slot * 84, record, 84);
    writem(0x40000 + GAME_PUZZLE_COUNT, total, 4);
    writeLog(noHistory ? "Selected a puzzle for the current round type."
                       : "Claimed a puzzle in shared history for the current round type.");
    // Execute the jump at entry 3 once, avoiding a repeated interception.
    cpu_step();
}
static void loadGame() {
    zero(&c, sizeof(c));
    zero(mem, sizeof(mem));
    U32 h = game_image[8] * 16 + (game_image[9] << 12), size = sizeof(game_image) - h;
    copy(mem + 0x10000, game_image + h,
         size); // Relocations are read from the MZ header, not its loaded image.
    U32 count = game_image[6] | (game_image[7] << 8),
        table = game_image[24] | (game_image[25] << 8);
    for (U32 n = 0; n < count; n++) {
        U32 p = table + n * 4, off = game_image[p] | (game_image[p + 1] << 8),
            seg = game_image[p + 2] | (game_image[p + 3] << 8), a = 0x10000 + seg * 16 + off;
        writem(a, readm(a, 2) + 0x1000, 2);
    }
    c.s[CS] = (U16)(0x1000 + game_image[22] + (game_image[23] << 8));
    c.ip = (U16)(game_image[20] | (game_image[21] << 8));
    c.s[SS] = (U16)(0x1000 + game_image[14] + (game_image[15] << 8));
    c.r[SP] = game_image[16] | (game_image[17] << 8);
    c.s[DS] = c.s[ES] = 0x0ff0;
    c.flags = IFL | 2;
    writem(0x0ff00, 0x20cd, 2);
    writem(0x0ff02, 0xa000, 2);
    writem(0x0ff2c, 0x0800, 2);
    mem[0x0ff80] = 0;
    mem[0x0ff81] = 13;
    const char environment[] = "PATH=C:\\;\0COMSPEC=C:\\COMMAND.COM\0\0\1\0WOF.EXE\0";
    copy(mem + 0x8000, environment, sizeof(environment));
    for (U32 n = 0; n < 256; n++) {
        writem(n * 4, n * 16, 2);
        writem(n * 4 + 2, 0xf000, 2);
        files[n] = INVALID_HANDLE_VALUE;
    }
    for (U32 ch = 0; ch < 128; ch++)
        for (U32 row = 0; row < 8; row++) {
            U8 bits = (U8)font8x8_basic[ch][row], reverse = 0;
            for (int b = 0; b < 8; b++)
                reverse |= ((bits >> b) & 1) << (7 - b);
            mem[0xf8000 + ch * 8 + row] = reverse;
            mem[0xffa6e + ch * 8 + row] = reverse;
        }
    writem(0x10c, 0x8000, 2);
    writem(0x10e, 0xf000, 2);
    writem(0x7c, 0x8400, 2);
    writem(0x7e, 0xf000, 2);
    writem(0x410, 0x21, 2);
    writem(0x413, 640, 2);
    mem[0x449] = 3;
    writem(0x44a, 80, 2);
    writem(0x480, 0x1e, 2);
    writem(0x482, 0x3e, 2);
    dta = 0xff80;
    SYSTEMTIME now;
    GetLocalTime(&now);
    writem(0x46c, ((now.wHour * 3600 + now.wMinute * 60 + now.wSecond) * 182u) / 10, 4);
    mathLibrary = LoadLibraryA("msvcrt.dll");
    mathPow = (double(__cdecl *)(double, double))GetProcAddress(mathLibrary, "pow");
    mathSin = (double(__cdecl *)(double))GetProcAddress(mathLibrary, "sin");
    mathCos = (double(__cdecl *)(double))GetProcAddress(mathLibrary, "cos");
    mathSqrt = (double(__cdecl *)(double))GetProcAddress(mathLibrary, "sqrt");
    mathLog = (double(__cdecl *)(double))GetProcAddress(mathLibrary, "log");
}
static void artifact(const char *name, const void *data, U32 size) {
    if (!statePath[0])
        return;
    char path[MAX_PATH];
    wsprintfA(path, "%s.%s", statePath, name);
    saveFile(path, data, size);
}
static void captureBonusUi(bool force) {
    U32 event = (bonusUiPhase << 16) | scriptIndex;
    if (scenario != 1 || !force && bonusUiCaptureIndex == event ||
        bonusUiTraceSize + 8 > sizeof(bonusUiTrace))
        return;
    bonusUiCaptureIndex = event;
    U32 index = bonusUiTraceSize / 8;
    U8 entry[8] = {
        bonusUiPhase,          bonusConsonantCount,   bonusVowelValid,       mem[0x2ef30 + 0x7b72],
        mem[0x2ef30 + 0x7b73], mem[0x2ef30 + 0x7b74], mem[0x2ef30 + 0x9c42], (U8)index};
    copy(bonusUiTrace + bonusUiTraceSize, entry, 8);
    bonusUiTraceSize += 8;
    artifact("bonus-ui-trace.bin", bonusUiTrace, bonusUiTraceSize);
    convertPixels();
    char name[48];
    wsprintfA(name, "bonus-ui-%02u.bin", index);
    artifact(name, pixels, sizeof(pixels));
    wsprintfA(name, "bonus-ui-%02u.flags.bin", index);
    artifact(name, mem + 0x2ef30 + 0x7bba, 52);
    if (bonusUiPhase == BONUS_FREE_REVEAL) {
        U32 timing[2] = {bonusChoiceClockStarted ? 1u : 0u, bonusSecondsLeft(timeGetTime())};
        artifact("bonus-free-clock.bin", timing, sizeof(timing));
    }
}
static void scenarioPoll() {
    U32 ds = 0x2ef30;
    if (scenario == 5 && c.s[CS] == 0x1000 && c.ip == 0x0103 && readm(ds + 0x4808, 2) == 0) {
        writeLog("Opening contestant scenario completed");
        scenarioCompleted = stopped = true;
        return;
    }
    if (scenario == 3 && csvInitialized && keyHead >= 8 && instruction_ip == 0x4d35) {
        writeLog("Round scenario completed");
        scenarioCompleted = stopped = true;
        return;
    }
    if ((scenario == 1 || scenario == 4) && csvInitialized && keyHead >= 8 && !scenarioStarted &&
        instruction_ip == 0x4d35) {
        const U8 stub[] = {0xc7, 0x06, 0x08, 0x48, 0x03, 0x00, 0xc7, 0x06, 0x04, 0x48, 0x00, 0x00,
                           0xc7, 0x06, 0xb0, 0x28, 0xe8, 0x03, 0xe8, 0xa4, 0x11, 0xeb, 0xfe};
        copy(mem + 0x10ec0, stub, sizeof(stub));
        c.ip = 0xec0;
        scenarioStarted = true;
        return;
    }
    if ((scenario == 1 || scenario == 4) && scenarioStarted) {
        U32 caller = readm(linear(c.s[SS], reg(SP, 2)), 2);
        if (!freeCaptured && instruction_ip == 0x4d48 && caller == 0x422f) {
            U8 data[80];
            copy(data, mem + ds + 0x7bba, 52);
            copy(data + 52, mem + ds + 0x7bf0, 26);
            writem(0x7f000, readm(ds + 0x9cd4, 2), 2);
            copy(data + 78, mem + 0x7f000, 2);
            artifact("bonus-free.bin", data, 80);
            freeCaptured = true;
        }
        if (scenario == 1 && freeCaptured && scriptIndex == scriptCount &&
            readm(ds + 0x480c, 2) == 1 && !mem[ds + 0x7baf + 'C'] && !mem[ds + 0x7baf + 'D'] &&
            !mem[ds + 0x7baf + 'M'] && !mem[ds + 0x7baf + 'A']) {
            writeLog("Bonus scenario completed");
            scenarioCompleted = stopped = true;
        }
    }
    if (scenario == 4 && scenarioStarted && bonusUiPhase == 4) {
        writeLog("Bonus timeout scenario completed");
        scenarioCompleted = stopped = true;
    }
    // Capture at the original wheel routine's RET, before cash/lose-turn/
    // bankrupt handling diverges. A keyboard checkpoint misses non-cash spins.
    if (scenario == 2 && meterSeen && !readm(0x40000 + GAME_METER_ACTIVE, 1) && c.s[CS] == 0x1000 &&
        c.ip == 0x0d76) {
        U16 summary[6] = {startFrame,
                          startSlot,
                          (U16)readm(ds + 0x68e, 2),
                          (U16)readm(ds + 0x690, 2),
                          (U16)readm(0x40000 + GAME_LOCKED_STRENGTH, 2),
                          (U16)readm(0x40000 + GAME_SELECTED_PHASE, 2)};
        artifact("spin.bin", summary, sizeof(summary));
        artifact("trace.bin", meterTrace, meterCount);
        artifact("meter-times.bin", meterTraceTimes, meterCount * sizeof(U32));
        writeLog("Strength scenario completed");
        scenarioCompleted = stopped = true;
    }
}
static void updateHost() {
    U32 now = timeGetTime(), elapsed = now - startTime;
    MSG message;
    while (PeekMessageA(&message, 0, 0, 0, PM_REMOVE)) {
        if (message.message == WM_QUIT)
            stopped = true;
        TranslateMessage(&message);
        DispatchMessageA(&message);
    }
    timerDebt += (double)(now - lastUpdate) * 1193.182;
    lastUpdate = now;
    if (timerDebt >= pitDivisor && (c.flags & IFL)) {
        timerDebt -= pitDivisor;
        host_interrupt(8);
    }
    if (scenario == 2 && readm(0x40000 + GAME_METER_ACTIVE, 1)) {
        if (!meterSeen) {
            meterSeen = true;
            meterTime = now;
            artifact("meter-pit.bin", &pitDivisor, sizeof(pitDivisor));
            startFrame = (U16)readm(0x2ef30 + 0x68e, 2);
            startSlot = (U16)readm(0x2ef30 + 0x690, 2);
        }
        U8 level = (U8)readm(0x40000 + GAME_STRENGTH_LEVEL, 2);
        if (meterCount < 256 && (!meterCount || meterTrace[meterCount - 1] != level)) {
            meterTraceTimes[meterCount] = now - meterTime;
            meterTrace[meterCount++] = level;
        }
        if (level == 24)
            artifact("meter.bin", mem + 0xb8000, 16384);
    }
    if (scenario == 1 && bonusUiPhase == BONUS_FREE_REVEAL && !freeUiMidCaptured) {
        // Capture a real frame during the walk, after the first free tile turns.
        for (int i = 0; i < 52; i++)
            if (mem[0x2ef30 + 0x7bba + i] == 'S' && mem[0x2ef30 + 0x7b7a + i] >= 'A' &&
                mem[0x2ef30 + 0x7b7a + i] <= 'Z') {
                captureBonusUi(true);
                freeUiMidCaptured = true;
                break;
            }
    }
    if (now - frameTime >= 16) {
        frameTime = now;
        if (window) {
            InvalidateRect(window, 0, FALSE);
            if (hiddenWindow)
                SendMessageA(window, WM_PAINT, 0, 0);
        }
        updateAudio();
    }
    if (testMode && elapsed >= timeoutMs) {
        stopped = true;
        if (scenario && !scenarioCompleted) {
            exitCode = 2;
            writeLog("Scenario timed out");
        }
    }
}
static void captureWindowFrame() {
    if (!statePath[0] || !frameDC)
        return;
    U32 bytes = frameWidth * frameHeight * 4;
    U8 *image = (U8 *)HeapAlloc(GetProcessHeap(), 0, bytes + 8);
    if (!image)
        return;
    *(U32 *)image = frameWidth;
    *(U32 *)(image + 4) = frameHeight;
    BITMAPINFO info;
    zero(&info, sizeof(info));
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = frameWidth;
    info.bmiHeader.biHeight = -frameHeight;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    SelectObject(frameDC, frameOriginal);
    int rows = GetDIBits(frameDC, frameBitmap, 0, frameHeight, image + 8, &info, DIB_RGB_COLORS);
    SelectObject(frameDC, frameBitmap);
    if (rows == frameHeight)
        artifact("window-rgb.bin", image, bytes + 8);
    HeapFree(GetProcessHeap(), 0, image);
}
static void saveState() {
    char text[1024];
    U32 ds = 0x2ef30;
    char board[53], category[13], decade[8];
    puzzleDecade(decade);
    memString(ds + 0x7b7a, board, 53, 0);
    memString(ds + 0x7c98, category, 13, 0);
    wsprintfA(
        text,
        "exit=%u\r\nfault=%u\r\nmode=%u\r\nround=%u\r\nplayer=%u\r\nkeys=%u\r\nsteps=%u\r\npaint_"
        "frames=%u\r\npresent_frames=%u\r\naudio=%u\r\npalette=%u\r\ncs=%04X\r\nip=%04X\r\nboard=%"
        "s\r\ncategory=%s\r\nbonus_phase=%u\r\nchoice_timeouts=%u\r\n"
        "auto_consonants=%u\r\nauto_vowels=%u\r\nconsonant_ms=%u\r\nvowel_ms=%u\r\ndecade=%s\r\n"
        "name_rows=%u,%u,%u\r\n",
        exitCode, faulted ? 1 : 0, readm(0x449, 1), readm(ds + 0x4808, 2), readm(ds + 0x7ce6, 2),
        keyHead, steps, paintCount, presentCount, audio ? 1 : 0, cgaColorSelect, c.s[CS], c.ip,
        board, category, bonusUiPhase, bonusChoiceTimeouts, bonusAutoConsonants, bonusAutoVowels,
        bonusConsonantMs, bonusVowelMs, decade, nameRows[0], nameRows[1], nameRows[2]);
    saveFile(statePath, text, length(text));
    saveFile(capturePath, mem + 0xb8000, 16384);
    saveFile(memoryPath, mem, sizeof(mem));
    convertPixels();
    artifact("rgb.bin", pixels, sizeof(pixels));
    captureWindowFrame();
}
static void cpuProbe(const char *input, const char *output) {
    U8 *source = (U8 *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 0x400000);
    U32 size = 0;
    if (!source || !loadFile(input, source, 0x400000, &size) || size < 8 || source[0] != 'W' ||
        source[1] != 'C' || source[2] != 'P' || source[3] != 'U')
        ExitProcess(2);
    U32 count = *(U32 *)(source + 4);
    if (count > 2048 || size != 8 + count * (4 + sizeof(Cpu) + 64 + 1024))
        ExitProcess(3);
    U32 outputSize = 8 + count * (4 + sizeof(Cpu) + 1024);
    U8 *result = (U8 *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, outputSize);
    if (!result)
        ExitProcess(4);
    copy(result, "WOUT", 4);
    *(U32 *)(result + 4) = count;
    U8 *in = source + 8;
    U8 *out = result + 8;
    for (U32 n = 0; n < count; n++) {
        U32 instructions = *(U32 *)in;
        in += 4;
        copy(&c, in, sizeof(Cpu));
        in += sizeof(Cpu);
        zero(mem, 0x100000);
        zero(heapUsed, sizeof(heapUsed));
        zero(heapSizes, sizeof(heapSizes));
        copy(mem + linear(c.s[CS], c.ip), in, 64);
        in += 64;
        copy(mem + 0x20000, in, 1024);
        in += 1024;
        stopped = faulted = false;
        for (U32 i = 0; i < instructions && !stopped; i++)
            cpu_step();
        *(U32 *)out = faulted ? 1 : 0;
        out += 4;
        copy(out, &c, sizeof(Cpu));
        out += sizeof(Cpu);
        copy(out, mem + 0x20000, 1024);
        out += 1024;
    }
    stopped = faulted = false;
    saveFile(output, result, outputSize);
    HeapFree(GetProcessHeap(), 0, source);
    HeapFree(GetProcessHeap(), 0, result);
}
static void bonusClockProbe(const char *input, const char *output) {
    U8 *source = (U8 *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 0x40000);
    U32 size = 0;
    if (!source || !loadFile(input, source, 0x40000, &size) || size < 8 ||
        *(U32 *)source != 0x4b434342u)
        ExitProcess(2); // BCCK
    U32 count = *(U32 *)(source + 4);
    if (count > 2048 || size != 8 + count * 28)
        ExitProcess(3);
    U8 *result = (U8 *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 8 + count * 40);
    if (!result)
        ExitProcess(4);
    copy(result, "BCOU", 4);
    *(U32 *)(result + 4) = count;
    for (U32 n = 0; n < count; n++) {
        U32 *f = (U32 *)(source + 8 + n * 28), *out = (U32 *)(result + 8 + n * 40);
        zero(&c, sizeof(c));
        c.s[CS] = 0x1000;
        c.s[SS] = 0x6000;
        c.r[BP] = 0x100;
        c.ip = f[0] == 1 ? 0x422c : f[0] == 2 ? 0x4136 : 0x1234;
        bonusUiPhase = (U8)f[0];
        bonusConsonantCount = (U8)f[1];
        bonusVowelValid = (U8)f[2];
        resetBonusChoiceTiming();
        bonusChoiceRandom = f[6];
        copy(mem + 0x2ef30 + 0x7b72, &f[3], 3);
        mem[0x2ef30 + 0x9c42] = (U8)(f[3] >> 24);
        U32 local = linear(c.s[SS], reg(BP, 2) - (bonusUiPhase == 1 ? 8 : 6));
        writem(local, bonusUiPhase == 1 ? f[1] : f[2], 2);
        keyHead = 0;
        keyTail = 2;
        extendedKey = 'X';
        writem(0x2ef30 + 0x2756, 1, 2);
        pollBonusChoice(f[4]);
        pollBonusChoice(f[5]);
        out[0] = c.ip;
        out[1] = readm(local, 2);
        copy(out + 2, mem + 0x2ef30 + 0x7b72, 3);
        ((U8 *)(out + 2))[3] = mem[0x2ef30 + 0x9c42];
        out[3] = bonusConsonantCount;
        out[4] = bonusVowelValid;
        out[5] = bonusChoiceTimeouts;
        out[6] = bonusSecondsLeft(f[5]);
        out[7] = keyTail - keyHead;
        out[8] = bonusAutoConsonants;
        out[9] = bonusAutoVowels;
    }
    saveFile(output, result, 8 + count * 40);
    ExitProcess(0);
}
static void nameOrderProbe(const char *input, const char *output) {
    U8 *source = (U8 *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 0x80000);
    U32 size = 0;
    if (!source || !loadFile(input, source, 0x80000, &size) || size < 8 ||
        *(U32 *)source != 0x49525453u)
        ExitProcess(2); // STRI
    U32 count = *(U32 *)(source + 4);
    if (count > 32768 || size != 8 + count * 12)
        ExitProcess(3);
    U8 *result = (U8 *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 8 + count * 24);
    if (!result)
        ExitProcess(4);
    copy(result, "STRO", 4);
    *(U32 *)(result + 4) = count;
    loadGame();
    fixedNameSeed = true;
    const U32 ds = 0x2ef30;
    for (U32 n = 0; n < count; n++) {
        U32 *f = (U32 *)(source + 8 + n * 12), *out = (U32 *)(result + 8 + n * 24);
        if (f[1] > 1 || f[2] > 2)
            ExitProcess(5);
        zero(&c, sizeof(c));
        c.s[CS] = 0x1000;
        c.s[DS] = c.s[ES] = 0x2ef3;
        c.s[SS] = 0x6000;
        c.r[SP] = 0xff00;
        c.ip = 0x0043;
        c.flags = IFL | 2;
        nameSeed = f[0];
        writem(ds + 0x6a16, f[1], 2);
        writem(ds + 0x4804, f[2], 2);
        writem(ds + 0x4808, 2, 2);
        U8 identities[45];
        for (int i = 0; i < 45; i++)
            identities[i] = (U8)(i + 20);
        copy(mem + ds + 0x7cc4, identities, 33);
        copy(mem + ds + 0x28b0, identities + 33, 12);
        // Execute the actual new/returning game branches and common round
        // prefix. Skip only setup/graphics services and the compiler alloca.
        U32 setupCalls = 0, steps = 0;
        while (c.ip != 0x00fa && steps++ < 256) {
            if (c.ip == 0x00ab)
                shuffleNameRows();
            if (c.ip == 0x976e) {
                U16 target = (U16)pop(2);
                setreg(SP, reg(SP, 2) - reg(AX, 2), 2);
                c.ip = target;
            } else if (c.ip == 0x1b11 || c.ip == 0x4e42 || c.ip == 0x4ec2 || c.ip == 0x0b77) {
                if (c.ip == 0x1b11) {
                    setupCalls++;
                    setreg(AX, f[2], 2);
                }
                c.ip = (U16)pop(2);
            } else
                cpu_step();
        }
        if (c.ip != 0x00fa || faulted)
            ExitProcess(6);
        bool preserved = true;
        for (U32 round = 0; round < 3; round++) {
            writem(ds + 0x4808, round, 2);
            c.ip = 0x00f7;
            cpu_step(); // Keep the original opening row, looking up its shuffled occupant.
            Cpu before = c;
            applyRoundSeat();
            for (int r = 1; r < 8; r++)
                preserved &= c.r[r] == before.r[r];
            preserved &= c.flags == before.flags && c.ip == before.ip;
            cpu_step(); // The original MOV [active player],AX.
            preserved &= nameRows[readm(ds + 0x7ce6, 2)] == round;
            out[0] |= nameRows[round] << (round * 8);
        }
        for (U32 player = 0; player < 3; player++) {
            writem(ds + 0x7ce6, player, 2);
            c.ip = 0x0137;
            cpu_step(); // Original INC [active player].
            Cpu before = c;
            applyNextSeat();
            preserved &= nameRows[readm(ds + 0x7ce6, 2)] == (nameRows[player] + 1) % 3;
            for (int r = 0; r < 8; r++)
                preserved &= c.r[r] == before.r[r];
            preserved &= c.flags == before.flags && c.ip == before.ip;
            cpu_step();
            cpu_step();
            preserved &= c.ip == 0x0148;
        }
        for (unsigned site = 0; site < sizeof(nameRowSites) / sizeof(nameRowSites[0]); site++) {
            c.ip = nameRowSites[site];
            U32 base = readm(0x10000 + c.ip - 2, 2);
            for (U32 player = 0; player < 3; player++) {
                setreg(AX, base + player * 10, 2);
                setreg(CX, player, 2);
                Cpu before = c;
                applyNameRow();
                preserved &= reg(AX, 2) == base + nameRows[player] * 10;
                for (int r = 1; r < 8; r++)
                    preserved &= c.r[r] == before.r[r];
                preserved &= c.flags == before.flags && c.ip == before.ip;
            }
        }
        for (int i = 0; i < 33; i++)
            preserved &= mem[ds + 0x7cc4 + i] == identities[i];
        for (int i = 0; i < 12; i++)
            preserved &= mem[ds + 0x28b0 + i] == identities[33 + i];
        out[1] = setupCalls;
        out[2] = readm(ds + 0x4804, 2);
        out[3] = readm(ds + 0x6a16, 2);
        out[4] = preserved ? 1 : 0;
        out[5] = faulted ? 1 : 0;
    }
    saveFile(output, result, 8 + count * 24);
    ExitProcess(0);
}
extern "C" void WINAPI WinMainCRTStartup() {
    char arg[MAX_PATH], value[MAX_PATH], probePath[MAX_PATH], csvProbe[MAX_PATH],
        historyProbe[MAX_PATH], clockProbe[MAX_PATH], nameProbePath[MAX_PATH];
    probePath[0] = csvProbe[0] = historyProbe[0] = clockProbe[0] = nameProbePath[0] = 0;
    int probeRoundKind = CSV_ANY;
    char *p = GetCommandLineA();
    p = argument(p, arg);
    GetModuleFileNameA(0, gameRoot, MAX_PATH);
    for (int i = length(gameRoot) - 1; i >= 0; i--)
        if (gameRoot[i] == '\\') {
            gameRoot[i] = 0;
            break;
        }
    while (*p) {
        p = argument(p, arg);
        if (!arg[0])
            break;
        if (lstrcmpA(arg, "--hidden-window") == 0) {
            hiddenWindow = true;
            testMode = true;
        } else if (lstrcmpA(arg, "--scenario") == 0) {
            p = argument(p, value);
            scenario = lstrcmpA(value, "bonus") == 0           ? 1
                       : lstrcmpA(value, "strength") == 0      ? 2
                       : lstrcmpA(value, "round") == 0         ? 3
                       : lstrcmpA(value, "bonus-timeout") == 0 ? 4
                       : lstrcmpA(value, "starter") == 0       ? 5
                                                               : 0;
            testMode = true;
        } else if (lstrcmpA(arg, "--interpret-csv") == 0)
            interpretCsv = true;
        else if (lstrcmpA(arg, "--history") == 0)
            p = argument(p, historyPath);
        else if (lstrcmpA(arg, "--no-history") == 0)
            noHistory = true;
        else if (lstrcmpA(arg, "--new-cycle") == 0)
            allowNewCycle = true;
        else if (lstrcmpA(arg, "--stop-on-exhaustion") == 0)
            allowNewCycle = false;
        else if (lstrcmpA(arg, "--round-kind") == 0) {
            p = argument(p, value);
            probeRoundKind = lstrcmpA(value, "bonus") == 0     ? CSV_BONUS
                             : lstrcmpA(value, "regular") == 0 ? CSV_REGULAR
                                                               : CSV_ANY;
        } else if (lstrcmpA(arg, "--original-meter-clock") == 0) {
            originalMeterClock = true; // Diagnostic baseline: unmodified BIOS tick source.
        } else if (lstrcmpA(arg, "--name-order-seed") == 0) {
            p = argument(p, value);
            nameSeed = decimal(value);
            fixedNameSeed = true;
        } else if (lstrcmpA(arg, "--name-order-probe") == 0) {
            p = argument(p, nameProbePath);
            headless = true;
        } else if (lstrcmpA(arg, "--bonus-clock-probe") == 0) {
            p = argument(p, clockProbe);
            headless = true;
        } else if (lstrcmpA(arg, "--history-probe") == 0) {
            p = argument(p, historyProbe);
            headless = true;
        } else if (lstrcmpA(arg, "--csv-probe") == 0) {
            p = argument(p, csvProbe);
            headless = true;
        } else if (lstrcmpA(arg, "--cpu-probe") == 0) {
            p = argument(p, probePath);
            headless = true;
        } else if (lstrcmpA(arg, "--headless") == 0) {
            headless = true;
            testMode = true;
        } else if (lstrcmpA(arg, "--game") == 0)
            p = argument(p, gameRoot);
        else if (lstrcmpA(arg, "--capture") == 0)
            p = argument(p, capturePath);
        else if (lstrcmpA(arg, "--memory") == 0)
            p = argument(p, memoryPath);
        else if (lstrcmpA(arg, "--state") == 0)
            p = argument(p, statePath);
        else if (lstrcmpA(arg, "--script") == 0) {
            p = argument(p, scriptPath);
            testMode = true;
        } else if (lstrcmpA(arg, "--timeout") == 0) {
            p = argument(p, value);
            timeoutMs = decimal(value);
            testMode = true;
        }
    }
    if (nameProbePath[0])
        nameOrderProbe(nameProbePath, statePath);
    if (clockProbe[0])
        bonusClockProbe(clockProbe, statePath);
    if (csvProbe[0]) {
        U8 result[340];
        U32 count;
        bool ok = loadCsvNative(csvProbe, 1987, &count, result + 4, 0, 0, 0, probeRoundKind);
        *(U32 *)result = count;
        saveFile(statePath, result, sizeof(result));
        ExitProcess(ok ? 0 : 1);
    }
    if (probePath[0]) {
        cpuProbe(probePath, statePath);
        ExitProcess(0);
    }
    if (!noHistory && !historyPath[0] && !historyDefaultPath()) {
        if (!headless)
            MessageBoxA(0, "Cannot create the shared WoF history directory in Common AppData.",
                        "Wheel of Fortune", MB_OK | MB_ICONERROR);
        ExitProcess(1);
    }
    if (historyProbe[0]) {
        U8 result[88] = {0};
        int status = historySelect(historyProbe, result + 4, (U32 *)result,
                                   probeRoundKind == CSV_ANY ? CSV_REGULAR : probeRoundKind);
        saveFile(statePath, result, sizeof(result));
        ExitProcess(status);
    }
    char logPath[MAX_PATH];
    wsprintfA(logPath, "%s\\wof-native.log", gameRoot);
    logHandle = CreateFileA(logPath, GENERIC_WRITE, FILE_SHARE_READ, 0, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, 0);
    writeLog("Wheel of Fortune native Win32 compatibility engine");
    timeBeginPeriod(1);
    loadGame();
    loadScript();
    if (!headless)
        makeWindow();
    startTime = frameTime = lastUpdate = timeGetTime();
    while (!stopped) {
        for (int i = 0; i < 20000 && !stopped; i++) {
            if (c.s[CS] == 0x1000) {
                if (c.ip == 0x00ab)
                    shuffleNameRows(); // Common new-game/champion entry, before drawing.
                else if (c.ip == 0x00fa)
                    applyRoundSeat(); // Top starts round 1, middle round 2, bottom round 3.
                else if (c.ip == 0x013b)
                    applyNextSeat(); // Keep the original displayed seat order.
                else if (c.ip >= 0x0a84 && c.ip <= 0x34c1)
                    applyNameRow();
            }
            if (scenario == 5 && c.s[CS] == 0x1000 && c.ip == 0x0103) {
                scenarioPoll();
                if (stopped)
                    break;
            }
            if (c.s[CS] == 0x4000 && c.ip == 6) {
                // Present the given letters from the start of their reveal,
                // independently of the temporary availability table it uses.
                bonusUiPhase = BONUS_FREE_REVEAL;
                bonusConsonantCount = bonusVowelValid = 0;
                resetBonusChoiceTiming();
                freeUiMidCaptured = false;
                captureBonusUi(true);
            } else if (c.s[CS] == 0x4000 && c.ip == 9) {
                bonusUiPhase = 1;
                bonusConsonantCount = bonusVowelValid = 0;
                resetBonusChoiceTiming();
            } else if (bonusUiPhase && c.s[CS] == 0x1000) {
                if (c.ip == 0x4101) {
                    bonusConsonantMs =
                        bonusChoiceClockStarted ? timeGetTime() - bonusChoiceStart : 0;
                    bonusChoiceClockStarted = false;
                    bonusUiPhase = 2;
                    bonusConsonantCount = 3;
                    bonusVowelValid = 0;
                } else if (c.ip == 0x21c3) {
                    bonusVowelMs = bonusChoiceClockStarted ? timeGetTime() - bonusChoiceStart : 0;
                    bonusChoiceClockStarted = false;
                    bonusUiPhase = 3;
                    bonusVowelValid = 1;
                } else if (c.ip == 0x0589)
                    bonusUiPhase = 4;
                else if (c.ip == 0x21fd)
                    bonusUiPhase = 0;
            }
            if ((bonusUiPhase == 1 || bonusUiPhase == 2) && c.s[CS] == 0x1000 &&
                (c.ip == 0x422c || c.ip == 0x4136))
                pollBonusChoice(timeGetTime());
            if (scenario == 4 && bonusUiPhase == 4) {
                scenarioPoll();
                if (stopped)
                    break;
            }
            if (scenario == 2 && c.s[CS] == 0x1000 && c.ip == 0x0d76) {
                scenarioPoll();
                if (stopped)
                    break;
            }
            if (!interpretCsv && c.s[CS] == 0x4000 && c.ip == 0) {
                nativeInitializeCsv();
            } else if ((!interpretCsv || !noHistory) && c.s[CS] == 0x4000 && c.ip == 3) {
                nativeClaimRound();
            } else if (c.s[CS] == 0xf000) {
                U8 n = (U8)(c.ip / 16);
                biosInterrupt(n);
                c.ip = (U16)pop(2);
                c.s[CS] = (U16)pop(2);
                c.flags = pop(2) | 2;
                if (n == 8)
                    host_interrupt(0x1c);
            } else
                cpu_step();
            steps++;
        }
        updateHost();
        Sleep(1);
    }
    saveState();
    if (audio) {
        waveOutReset(audio);
        for (int i = 0; i < 4; i++)
            waveOutUnprepareHeader(audio, &audioHeaders[i], sizeof(WAVEHDR));
        waveOutClose(audio);
    }
    for (int i = 5; i < 256; i++)
        if (files[i] != INVALID_HANDLE_VALUE)
            CloseHandle(files[i]);
    if (logHandle != INVALID_HANDLE_VALUE)
        CloseHandle(logHandle);
    releaseFrame();
    timeEndPeriod(1);
    ExitProcess(exitCode);
}
// Compiler support routines used by the x86 optimizer; no C runtime is needed.
extern "C" __declspec(naked) void _allmul() {
    __asm {
  push ebx
  mov eax,[esp+8]
  mov ecx,[esp+16]
  mul ecx
  mov ebx,edx
  mov ecx,eax
  mov eax,[esp+12]
  imul eax,[esp+16]
  add ebx,eax
  mov eax,[esp+20]
  imul eax,[esp+8]
  add ebx,eax
  mov eax,ecx
  mov edx,ebx
  pop ebx
  ret 16
    }
}
extern "C" __declspec(naked) void _aullshr() {
    __asm {
  cmp cl,64
  jae clearResult
  cmp cl,32
  jae highOnly
  shrd eax,edx,cl
  shr edx,cl
  ret
 highOnly:
  mov eax,edx
  xor edx,edx
  and cl,31
  shr eax,cl
  ret
 clearResult:
  xor eax,eax
  xor edx,edx
  ret
    }
}
#pragma optimize("", off)
extern "C" void *__cdecl memcpy(void *destination, const void *source, unsigned int size) {
    volatile U8 *d = (volatile U8 *)destination;
    const volatile U8 *s = (const volatile U8 *)source;
    while (size--)
        *d++ = *s++;
    return destination;
}
extern "C" void *__cdecl memset(void *destination, int value, unsigned int size) {
    volatile U8 *d = (volatile U8 *)destination;
    while (size--)
        *d++ = (U8)value;
    return destination;
}
#pragma optimize("", on)
