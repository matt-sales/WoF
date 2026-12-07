// Machine-wide answer history, independent of the editable CSV and player names.
// An exclusive Windows file handle covers read/filter/claim/flush as one transaction.
// File: 8-byte WOFHST1\n header, then zero-padded 64-byte normalized ASCII answers.
// A record starting FF and otherwise zero begins another cycle; old cycles remain.
#pragma once
static char historyPath[MAX_PATH];
static bool noHistory = false, allowNewCycle = true;
static const char *historyError;
struct HistoryEntry {
    HistoryEntry *next;
    char text[56];
};
static HistoryEntry *historyBuckets[65536];
static U32 historyHash(const char *text) {
    U32 h = 2166136261u;
    while (*text)
        h = (h ^ (U8)*text++) * 16777619u;
    return h & 65535;
}
static void historyClear() {
    for (U32 i = 0; i < 65536; i++) {
        HistoryEntry *entry = historyBuckets[i];
        while (entry) {
            HistoryEntry *next = entry->next;
            HeapFree(GetProcessHeap(), 0, entry);
            entry = next;
        }
        historyBuckets[i] = 0;
    }
}
static bool historySeen(const char *text) {
    for (HistoryEntry *entry = historyBuckets[historyHash(text)]; entry; entry = entry->next)
        if (!lstrcmpA(entry->text, text))
            return true;
    return false;
}
static bool historyAdd(const char *text) {
    if (length(text) > 55)
        return false;
    if (historySeen(text))
        return true;
    HistoryEntry *entry = (HistoryEntry *)HeapAlloc(GetProcessHeap(), 0, sizeof(HistoryEntry));
    if (!entry)
        return false;
    U32 hash = historyHash(text);
    lstrcpyA(entry->text, text);
    entry->next = historyBuckets[hash];
    historyBuckets[hash] = entry;
    return true;
}
static bool historyDefaultPath() {
    char folder[MAX_PATH];
    if (FAILED(SHGetFolderPathA(0, CSIDL_COMMON_APPDATA | CSIDL_FLAG_CREATE, 0, 0, folder)) ||
        length(folder) > MAX_PATH - 24)
        return false;
    wsprintfA(historyPath, "%s\\WoF", folder);
    // Inherit read/write access for authenticated Windows accounts. Only this new
    // application directory is created with this DACL; existing ACLs are untouched.
    PSECURITY_DESCRIPTOR descriptor = 0;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(
            "D:(A;OICI;GA;;;SY)(A;OICI;GA;;;BA)(A;OICI;GRGWGX;;;AU)", SDDL_REVISION_1, &descriptor,
            0))
        return false;
    SECURITY_ATTRIBUTES attributes = {sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    bool ok =
        CreateDirectoryA(historyPath, &attributes) != 0 || GetLastError() == ERROR_ALREADY_EXISTS;
    LocalFree(descriptor);
    if (ok)
        wsprintfA(historyPath, "%s\\WoF\\PUZZLES.HST", folder);
    return ok;
}
static bool historyWrite(HANDLE file, const void *data, U32 size) {
    DWORD done;
    return WriteFile(file, data, size, &done, 0) && done == size;
}
static HANDLE historyOpen() {
    HANDLE file;
    U32 begun = timeGetTime();
    do {
        file = CreateFileA(historyPath, GENERIC_READ | GENERIC_WRITE, 0, 0, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, 0);
        if (file != INVALID_HANDLE_VALUE)
            return file;
        if (GetLastError() != ERROR_SHARING_VIOLATION && GetLastError() != ERROR_LOCK_VIOLATION)
            break;
        Sleep(10);
    } while (timeGetTime() - begun < 10000);
    historyError =
        "Cannot open shared puzzle history. Check its permissions or another running game.";
    return INVALID_HANDLE_VALUE;
}
static bool historyLoad(HANDLE file) {
    historyClear();
    DWORD sizeHigh = 0, done;
    DWORD size = GetFileSize(file, &sizeHigh);
    if (sizeHigh || size == INVALID_FILE_SIZE || (size && (size < 8 || (size - 8) % 64)))
        return false;
    if (!size)
        return historyWrite(file, "WOFHST1\n", 8) && FlushFileBuffers(file);
    char header[8];
    if (!ReadFile(file, header, 8, &done, 0) || done != 8)
        return false;
    const char *magic = "WOFHST1\n";
    for (int i = 0; i < 8; i++)
        if (header[i] != magic[i])
            return false;
    static U8 buffer[8192];
    while (size > 8) {
        DWORD amount = size - 8 > sizeof(buffer) ? sizeof(buffer) : size - 8;
        if (!ReadFile(file, buffer, amount, &done, 0) || done != amount)
            return false;
        for (DWORD i = 0; i < amount; i += 64) {
            U8 *record = buffer + i;
            if (record[0] == 255) {
                for (int j = 1; j < 64; j++)
                    if (record[j])
                        return false;
                historyClear();
            } else {
                bool ended = false, letter = false;
                for (int j = 0; j < 64; j++) {
                    U8 ch = record[j];
                    if (!ch)
                        ended = true;
                    else if (ended || j >= 55 || ch < 32 || ch > 126 || ch >= 'a' && ch <= 'z')
                        return false;
                    if (ch >= 'A' && ch <= 'Z')
                        letter = true;
                }
                if (!ended || !letter || !historyAdd((char *)record))
                    return false;
            }
        }
        size -= amount;
    }
    return true;
}
static bool historyAppend(HANDLE file, const U8 record[64]) {
    DWORD oldEnd = SetFilePointer(file, 0, 0, FILE_END);
    if (oldEnd == INVALID_SET_FILE_POINTER)
        return false;
    if (historyWrite(file, record, 64) && FlushFileBuffers(file))
        return true;
    // Avoid leaving a partial record on ordinary write failure. Abrupt power loss
    // can still require restoring the separate history file from a backup.
    SetFilePointer(file, oldEnd, 0, FILE_BEGIN);
    SetEndOfFile(file);
    FlushFileBuffers(file);
    return false;
}
// 0 = claimed, 2 = diagnostic stop on exhaustion, 1 = I/O/invalid input. No future rounds
// are reserved: another process sees a claim before this round is displayed.
static int historySelect(const char *csvPath, U8 chosen[84], U32 *total,
                         int roundKind = CSV_REGULAR) {
    bool reset = allowNewCycle;
    for (;;) {
        HANDLE file = historyOpen();
        if (file == INVALID_HANDLE_VALUE)
            return 1;
        bool ok = historyLoad(file);
        U8 records[336];
        char answers[4][256];
        U32 eligible = 0, unseen = 0, regular = 0;
        if (!ok)
            historyError = "Shared puzzle history is invalid or unreadable. Restore its backup "
                           "before playing.";
        else {
            ok = loadCsvNative(csvPath, timeGetTime() ^ GetCurrentProcessId() ^ readm(0x46c, 4),
                               total, records, historySeen, &eligible, answers, roundKind, &unseen,
                               &regular);
            if (!ok)
                historyError = "CSV must contain 1..100,000 valid playable rows.";
        }
        if (ok && roundKind == CSV_REGULAR && !regular) {
            ok = false;
            historyError = "CSV needs at least one playable non-BR puzzle for regular rounds.";
        }
        if (ok && !eligible && unseen && roundKind == CSV_REGULAR) {
            // Only reserved BR answers remain unseen. Repeat within the regular
            // pool without clearing those reservations or starting a new cycle.
            ok = loadCsvNative(csvPath, timeGetTime() ^ GetCurrentProcessId(), total, records, 0,
                               &eligible, answers, CSV_REGULAR);
            if (!ok)
                historyError = "Could not select a repeat from the regular puzzle pool.";
            else
                writeLog("Regular answers exhausted; repeating regular puzzles while BR remain "
                         "reserved.");
        }
        if (ok && !unseen && reset) {
            U8 marker[64] = {255};
            ok = historyAppend(file, marker);
            if (ok) {
                historyClear();
                writeLog(
                    "All playable answers have been seen; starting a new shared history cycle.");
                ok = loadCsvNative(csvPath, timeGetTime() ^ GetCurrentProcessId(), total, records,
                                   historySeen, &eligible, answers, roundKind);
            }
            if (!ok)
                historyError = "Could not start a new puzzle-history cycle.";
        }
        if (ok && eligible) {
            U8 record[64] = {0};
            lstrcpyA((char *)record, answers[0]);
            ok = historyAppend(file, record);
            if (!ok)
                historyError =
                    "Could not save shared puzzle history. Check free space and permissions.";
            else
                copy(chosen, records, 84);
        }
        CloseHandle(file);
        historyClear();
        if (!ok)
            return 1;
        if (eligible)
            return 0;
        return 2; // Only the explicit --stop-on-exhaustion diagnostic declines rollover.
    }
}
