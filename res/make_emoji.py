import json
import sys


def units(ch):
    cp = ord(ch)
    if cp > 0xFFFF:
        cp -= 0x10000
        return "\\x%04X\\x%04X" % (0xD800 + (cp >> 10), 0xDC00 + (cp & 0x3FF))
    return "\\x%04X" % cp


def main():
    src, dst = sys.argv[1], sys.argv[2]
    with open(src, encoding="utf-8") as f:
        data = json.load(f)
    allowed = set("abcdefghijklmnopqrstuvwxyz0123456789_+-")
    seen = {}
    for item in data:
        emoji = item.get("emoji") or ""
        if not emoji or emoji[0] == "\u200d":
            continue
        for alias in item.get("aliases") or []:
            if not alias or len(alias) > 40 or not set(alias) <= allowed:
                continue
            seen.setdefault(alias, emoji)
    rows = sorted(seen.items(), key=lambda kv: kv[0].encode())
    with open(dst, "w", encoding="ascii", newline="\n") as f:
        f.write('#include "common.h"\n#include <stdlib.h>\n')
        f.write("typedef struct { const char* name; const wchar_t* emoji; } MdEmoji;\n")
        f.write("static const MdEmoji kEmoji[] = {\n")
        for name, emoji in rows:
            f.write('    { "%s", L"%s" },\n'
                    % (name, "".join(units(c) for c in emoji)))
        f.write("};\n")
        f.write("const wchar_t* MdEmoji_Lookup(const char* name, int len) {\n")
        f.write("    int lo = 0, hi = (int)(sizeof(kEmoji) / sizeof(kEmoji[0]));\n")
        f.write("    while (lo < hi) {\n")
        f.write("        int mid = lo + (hi - lo) / 2;\n")
        f.write("        const char* s = kEmoji[mid].name;\n")
        f.write("        int c = strncmp(s, name, (size_t)len);\n")
        f.write("        if (c == 0) c = s[len] != 0;\n")
        f.write("        if (c < 0) lo = mid + 1;\n")
        f.write("        else if (c > 0) hi = mid;\n")
        f.write("        else return kEmoji[mid].emoji;\n")
        f.write("    }\n")
        f.write("    return NULL;\n")
        f.write("}\n")
    print(len(rows), "aliases written to", dst)


main()
