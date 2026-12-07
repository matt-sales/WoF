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
// Optional DATE metadata never determines whether a puzzle is playable.
// Kept in the reserved record tail, beyond the category's NUL terminator.
static const U32 CSV_YEAR_OFFSET = 80, CSV_BONUS_OFFSET = 82;
enum CsvRoundKind { CSV_ANY, CSV_REGULAR, CSV_BONUS };
static U16 csvDateYear(const char *text) {
    U32 part[3] = {0, 0, 0}, digits[3] = {0, 0, 0};
    int count = 0;
    char separator = 0;
    const char *p = text;
    for (;;) {
        while (*p == ' ')
            p++;
        while (*p >= '0' && *p <= '9') {
            if (++digits[count] > 4)
                return 0;
            part[count] = part[count] * 10 + *p++ - '0';
        }
        if (!digits[count])
            return 0;
        count++;
        while (*p == ' ')
            p++;
        if (*p != '/' && *p != '-')
            break;
        if (count == 3 || separator && separator != *p)
            return 0;
        separator = *p++;
    }
    // The supplied compendium marks some approximate dates with an asterisk.
    if (*p == '*')
        p++;
    while (*p == ' ')
        p++;
    if (*p)
        return 0;
    U32 year, month = 1, day = 1;
    if (count == 1 && digits[0] == 4)
        year = part[0];
    else if (count == 3 && digits[0] == 4) {
        year = part[0];
        month = part[1];
        day = part[2];
    } else if (count == 3 && (digits[2] == 2 || digits[2] == 4)) {
        month = part[0];
        day = part[1];
        year = digits[2] == 2 ? part[2] + (part[2] >= 70 ? 1900 : 2000) : part[2];
    } else
        return 0;
    if (year < 1000 || year > 9999 || month < 1 || month > 12 || !day)
        return 0;
    static const U8 days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    U32 limit = days[month - 1];
    if (month == 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0))
        limit++;
    return day <= limit ? (U16)year : 0;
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
                          char selected[4][256] = 0, int roundKind = CSV_ANY, U32 *unseenOut = 0,
                          U32 *regularOut = 0) {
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
    int puzzleColumn = -1, categoryColumn = -1, dateColumn = -1, typeColumn = -1;
    bool explicitType = false, preferredBonus = false;
    int delimiter = 2;
    U32 random = seed ^ 0x43535631, eligible = 0, unseen = 0, regular = 0;
    U32 sampleSize = roundKind == CSV_ANY ? 4 : 1;
    int first = reader.get();
    if (first == 0xef) {
        if (reader.get() != 0xbb || reader.get() != 0xbf)
            ok = false;
    } else
        reader.unget(first);
    while (ok && delimiter != 0) {
        char puzzle[256] = {0}, category[256] = {0}, date[256] = {0}, type[256] = {0}, field[256];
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
                if (lstrcmpA(field, "DATE") == 0)
                    dateColumn = dateColumn == -1 ? column : -2; // Ambiguous dates are ignored.
                if (lstrcmpA(field, "TYPE") == 0) {
                    typeColumn = explicitType ? -2 : column;
                    explicitType = true;
                } else if (lstrcmpA(field, "ROUND") == 0 && !explicitType)
                    typeColumn = typeColumn == -1 ? column : -2;
            } else if (column == puzzleColumn) {
                lstrcpyA(puzzle, field);
                badRow |= bad;
            } else if (column == categoryColumn) {
                lstrcpyA(category, field);
                badRow |= bad;
            } else if (column == dateColumn && !bad)
                lstrcpyA(date, field);
            else if (column == typeColumn && !bad)
                lstrcpyA(type, field);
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
        U16 year = csvDateYear(date);
        record[CSV_YEAR_OFFSET] = (U8)year;
        record[CSV_YEAR_OFFSET + 1] = (U8)(year >> 8);
        bool bonus = lstrcmpA(type, "BR") == 0;
        record[CSV_BONUS_OFFSET] = bonus ? 1 : 0;
        if (!bonus)
            regular++;
        if (++*count > 100000) {
            ok = false;
            break;
        }
        if (seen && seen(puzzle))
            continue;
        unseen++;
        if (roundKind == CSV_REGULAR && bonus)
            continue; // Keep BR answers reserved, even when regular answers repeat.
        if (roundKind == CSV_BONUS) {
            if (bonus && !preferredBonus) {
                // Discard the provisional regular fallback when the first
                // unseen BR appears; sample uniformly from BR from here on.
                preferredBonus = true;
                eligible = 0;
                zero(records, 336);
                if (selected)
                    zero(selected, 4 * 256);
            }
            if (!bonus && preferredBonus)
                continue;
        }
        U32 slot = eligible++;
        if (eligible > sampleSize) {
            random = random * 1664525u + 1013904223u;
            slot = random % eligible;
        }
        if (slot < sampleSize) {
            copy(records + slot * 84, record, 84);
            if (selected)
                lstrcpyA(selected[slot], puzzle);
        }
    }
    CloseHandle(reader.file);
    if (eligibleOut)
        *eligibleOut = eligible;
    if (unseenOut)
        *unseenOut = unseen;
    if (regularOut)
        *regularOut = regular;
    return ok && header && *count > 0;
}
