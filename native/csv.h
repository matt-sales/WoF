// Buffered CSV parsing shared with the DOS engine's documented input contract.
// Keep this implementation checked against upgrade/check_puzzles.py and the
// assembled loader. Four reservoir records keep memory independent of CSV size.
#pragma once
struct CsvReader {
    HANDLE file;
    U8 data[8192];
    DWORD used, pos;
    int held;
    bool error;
    int get() {
        if (held != -2) {
            int v = held;
            held = -2;
            return v;
        }
        if (pos == used) {
            if (!ReadFile(file, data, sizeof(data), &used, 0)) {
                error = true;
                return -1;
            }
            pos = 0;
            if (!used)
                return -1;
        }
        return data[pos++];
    }
    void unget(int v) {
        held = v;
    }
};
static bool csvField(CsvReader *input, char *field, bool *bad, int *delimiter) {
    int state = 0, n = 0;
    bool space = false;
    *bad = false;
    for (;;) {
        int ch = input->get();
        if (ch < 0) {
            if (state == 2)
                return false;
            *delimiter = 0;
            break;
        }
        if (state == 2) {
            if (ch == '"') {
                state = 3;
                continue;
            }
        } else if (state == 3) {
            if (ch == '"') {
                state = 2;
            } else if (ch == ' ' || ch == '\t')
                continue;
            else if (ch == ',' || ch == '\n' || ch == '\r') {
                if (ch == '\r' && input->get() != '\n')
                    return false;
                *delimiter = ch == ',' ? 1 : 2;
                break;
            } else
                return false;
        } else {
            if (ch == '"') {
                if (state != 0)
                    return false;
                state = 2;
                continue;
            }
            if (ch == ',' || ch == '\n' || ch == '\r') {
                if (ch == '\r' && input->get() != '\n')
                    return false;
                *delimiter = ch == ',' ? 1 : 2;
                break;
            }
            state = 1;
        }
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            if (n)
                space = true;
            continue;
        }
        if (ch < 32 || ch > 126) {
            *bad = true;
            continue;
        }
        if (space) {
            if (n < 255)
                field[n++] = ' ';
            else
                *bad = true;
            space = false;
        }
        if (ch >= 'a' && ch <= 'z')
            ch -= 'a' - 'A';
        if (n < 255)
            field[n++] = (char)ch;
        else
            *bad = true;
    }
    field[n] = 0;
    return !input->error;
}
static bool csvRecord(const char *puzzle, const char *category, U8 *record) {
    char lines[4][14];
    int lengths[4] = {0, 0, 0, 0}, rows = 1;
    bool letter = false;
    for (int i = 0; puzzle[i];) {
        int start = i;
        while (puzzle[i] && puzzle[i] != ' ') {
            if (puzzle[i] >= 'A' && puzzle[i] <= 'Z')
                letter = true;
            i++;
        }
        int width = i - start;
        if (width > 13)
            return false;
        int row = rows - 1;
        if (lengths[row] + (lengths[row] ? 1 : 0) + width > 13) {
            if (++rows > 4)
                return false;
            row++;
        }
        if (lengths[row])
            lines[row][lengths[row]++] = ' ';
        for (int n = 0; n < width; n++)
            lines[row][lengths[row]++] = puzzle[start + n];
        if (puzzle[i] == ' ')
            i++;
    }
    if (!letter)
        return false;
    zero(record, 84);
    for (int i = 0; i < 52; i++)
        record[i] = ' ';
    for (int row = 0; row < rows; row++) {
        int target = ((4 - rows) / 2 + row) * 13 + (13 - lengths[row]) / 2;
        copy(record + target, lines[row], lengths[row]);
    }
    const char *label = category;
    static const char *aliases[][2] = {{"BEFORE & AFTER", "BEFORE/AFTER"},
                                       {"FILL IN THE BLANK", "FILL BLANK"},
                                       {"FICTIONAL CHARACTER", "FICT. CHAR."},
                                       {"FICTIONAL CHARACTERS", "FICT. PEOPLE"},
                                       {"FICTIONAL PLACE", "FICT. PLACE"},
                                       {"HUSBAND & WIFE", "HUSBAND/WIFE"},
                                       {"PERSON/FICTIONAL CHARACTER", "PERSON/FICT."},
                                       {"FOREIGN PHRASE", "FOREIGN PHR."},
                                       {"NEXT LINE PLEASE", "NEXT LINE"}};
    for (int i = 0; i < 9; i++)
        if (lstrcmpA(category, aliases[i][0]) == 0) {
            label = aliases[i][1];
            break;
        }
    int size = length(label);
    for (int i = 0; i < 12; i++)
        record[52 + i] = ' ';
    copy(record + 52, label, size > 12 ? 9 : size);
    if (size > 12)
        copy(record + 61, "...", 3);
    return true;
}
// Filtering happens after full input validation and capacity accounting. Pure
// probes retain the original four-row reservoir contract.
static bool loadCsvNative(const char *path, U32 seed, U32 *count, U8 records[336],
                          bool (*seen)(const char *) = 0, U32 *eligibleOut = 0,
                          char selected[4][256] = 0) {
    static CsvReader reader;
    zero(&reader, sizeof(reader));
    reader.held = -2;
    reader.file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, 0);
    *count = 0;
    zero(records, 336);
    if (reader.file == INVALID_HANDLE_VALUE)
        return false;
    bool header = false, ok = true;
    int puzzleColumn = -1, categoryColumn = -1;
    int delimiter = 2;
    U32 random = seed ^ 0x43535631, eligible = 0;
    int first = reader.get();
    if (first == 0xef) {
        if (reader.get() != 0xbb || reader.get() != 0xbf)
            ok = false;
    } else
        reader.unget(first);
    while (ok && delimiter != 0) {
        char puzzle[256] = {0}, category[256] = {0}, field[256];
        int column = 0;
        bool badRow = false, any = false;
        do {
            bool bad = false;
            if (!csvField(&reader, field, &bad, &delimiter)) {
                ok = false;
                break;
            }
            if (field[0])
                any = true;
            if (!header) {
                if (bad) {
                    ok = false;
                    break;
                }
                if (lstrcmpA(field, "PUZZLE") == 0) {
                    if (puzzleColumn != -1) {
                        ok = false;
                        break;
                    }
                    puzzleColumn = column;
                }
                if (lstrcmpA(field, "CATEGORY") == 0) {
                    if (categoryColumn != -1) {
                        ok = false;
                        break;
                    }
                    categoryColumn = column;
                }
            } else if (column == puzzleColumn) {
                lstrcpyA(puzzle, field);
                badRow |= bad;
            } else if (column == categoryColumn) {
                lstrcpyA(category, field);
                badRow |= bad;
            }
            if (++column > 256) {
                ok = false;
                break;
            }
        } while (delimiter == 1);
        if (!ok)
            break;
        if (!header) {
            if (!any)
                continue;
            header = puzzleColumn >= 0 && categoryColumn >= 0;
            if (!header) {
                ok = false;
                break;
            }
            continue;
        }
        if (badRow || !puzzle[0] || !category[0] || puzzle[0] == '(' ||
            lstrcmpA(category, "CLUE") == 0 || length(category) > 64)
            continue;
        U8 record[84];
        if (!csvRecord(puzzle, category, record))
            continue;
        if (++*count > 100000) {
            ok = false;
            break;
        }
        if (seen && seen(puzzle))
            continue;
        U32 slot = eligible++;
        if (eligible > 4) {
            random = random * 1664525u + 1013904223u;
            slot = random % eligible;
        }
        if (slot < 4) {
            copy(records + slot * 84, record, 84);
            if (selected)
                lstrcpyA(selected[slot], puzzle);
        }
    }
    CloseHandle(reader.file);
    if (eligibleOut)
        *eligibleOut = eligible;
    return ok && header && *count > 0;
}
