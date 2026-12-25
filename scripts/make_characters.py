"""Writes the website's data: the name of every Unicode character, apart from Chinese characters and Hangul syllables.

Those have no names of their own, only numbers. Needs: pip install unicodedata2==18.0.0
"""
import pathlib
import unicodedata2 as unicode

lines, expected, count = [], None, 0
for code in range(0x110000):
    name = unicode.name(chr(code), "")
    if not name or name.startswith(("CJK UNIFIED IDEOGRAPH-", "HANGUL SYLLABLE ", "TANGUT IDEOGRAPH-", "NUSHU CHARACTER-", "KHITAN SMALL SCRIPT CHARACTER-", "CJK COMPATIBILITY IDEOGRAPH-", "EGYPTIAN HIEROGLYPH-")):
        continue
    if code != expected:
        lines.append(f"={code}")
    lines.append(name)
    expected, count = code + 1, count + 1
pathlib.Path(__file__).parent.parent.joinpath("site/characters.txt").write_text("\n".join(lines) + "\n", encoding="ascii")
print(f"{count} characters, Unicode {unicode.unidata_version}")
