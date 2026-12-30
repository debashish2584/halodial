#!/usr/bin/env python3
"""
HaloDial Cross-Platform Now-Playing + Master Volume Bridge
==========================================================
Works identically on Windows, macOS, and Linux.

Auto-detects the HaloDial CDC serial port (USB VID:PID 303A:4007, legacy
303A:4005, or serial HD0001) and pushes 1-line JSON updates immediately
whenever master volume, mute state, or active track changes:
  {"title":"...","artist":"...","playing":true,"vol":64,"muted":false}

On Windows:
  - Volume & mute use native Core Audio push callbacks
    (IAudioEndpointVolumeCallback + IMMNotificationClient) for <5 ms sync
    and ~0% idle CPU, automatically following headphone/speaker switches.
  - Now Playing runs in a single persistent hidden PowerShell WinRT worker
    (zero repeated process spawning, zero console window flashes).

Dependencies:
  pip install pyserial
  Optional (Windows exact volume): pip install pycaw comtypes
  Optional (Linux):   playerctl + pactl (or wpctl)
  Optional (macOS):   brew install nowplaying-cli
"""

from __future__ import annotations

import atexit
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import threading
import time
import unicodedata
from typing import Any

# Use Multi-Threaded Apartment (MTA) COM before importing comtypes/pycaw
# so Core Audio callback threads can invoke Python cleanly.
if platform.system() == "Windows":
    sys.coinit_flags = 0  # type: ignore[attr-defined]

import serial
import serial.tools.list_ports

HALODIAL_VID = 0x303A
HALODIAL_PIDS = {0x4007, 0x4005}  # 4007 = CDC+HID+MSC, 4005 = legacy CDC+HID
HALODIAL_SERIAL = "HD0001"
POLL_INTERVAL_S = 1.0

_SINGLETON_HANDLE: Any = None


def acquire_single_instance_lock() -> bool:
    """Ensure only one HaloDial Media Bridge instance runs per user session."""
    global _SINGLETON_HANDLE
    if platform.system() == "Windows":
        try:
            import ctypes

            kernel32 = ctypes.windll.kernel32
            handle = kernel32.CreateMutexW(
                None, False, "Local\\HaloDialMediaBridgeMutex"
            )
            err = kernel32.GetLastError()
            if not handle or err == 183:  # ERROR_ALREADY_EXISTS
                if handle:
                    kernel32.CloseHandle(handle)
                return False
            _SINGLETON_HANDLE = handle
            return True
        except Exception:
            return True
    else:
        try:
            import fcntl

            lock_path = os.path.join("/tmp", "halodial_media_bridge.lock")
            f = open(lock_path, "w")
            fcntl.flock(f.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
            f.write(str(os.getpid()))
            f.flush()
            _SINGLETON_HANDLE = f
            return True
        except OSError:
            return False
        except Exception:
            return True


def find_halodial_port() -> str | None:
    for p in serial.tools.list_ports.comports():
        if p.vid == HALODIAL_VID and (
            p.pid in HALODIAL_PIDS or p.serial_number == HALODIAL_SERIAL
        ):
            return p.device
        for field in (p.product, p.manufacturer, p.description):
            if field and "halodial" in field.lower():
                return p.device
    return None


def _run(cmd: list[str], timeout: float = 2.0) -> str:
    try:
        kwargs: dict[str, Any] = {
            "capture_output": True,
            "text": True,
            "encoding": "utf-8",
            "errors": "replace",
            "timeout": timeout,
        }
        if platform.system() == "Windows":
            kwargs["creationflags"] = subprocess.CREATE_NO_WINDOW
        r = subprocess.run(cmd, **kwargs)
        return r.stdout.strip() if r.returncode == 0 else ""
    except Exception:
        return ""


# ---------------- Multilingual Dial Sanitizer / Romanizer ----------------
# Optional fast-path for unmapped scripts (e.g. CJK Hanzi/Kanji, Thai, Hebrew)
try:
    from anyascii import anyascii as _ext_translit  # type: ignore[import-not-found]
except ImportError:
    try:
        from unidecode import unidecode as _ext_translit  # type: ignore[import-not-found]
    except ImportError:
        _ext_translit = None

_PUNCT_MAP: dict[str, str] = {
    "\u2018": "'",
    "\u2019": "'",
    "\u201a": "'",
    "\u201b": "'",
    "\u2032": "'",
    "\u02bc": "'",
    "\u201c": '"',
    "\u201d": '"',
    "\u201e": '"',
    "\u201f": '"',
    "\u2033": '"',
    "\u00ab": '"',
    "\u00bb": '"',
    "\u2010": "-",
    "\u2011": "-",
    "\u2012": "-",
    "\u2013": "-",
    "\u2014": "-",
    "\u2015": "-",
    "\u2212": "-",
    "\u2026": "...",
    "\u00a0": " ",
    "\u2000": " ",
    "\u2001": " ",
    "\u2002": " ",
    "\u2003": " ",
    "\u2004": " ",
    "\u2005": " ",
    "\u2006": " ",
    "\u2007": " ",
    "\u2008": " ",
    "\u2009": " ",
    "\u200a": " ",
    "\u202f": " ",
    "\u205f": " ",
    "\u3000": " ",
    "\u00b7": " - ",
    "\u2022": " - ",
    "\u2027": " - ",
    "\u30fb": " ",
    "\u3001": ", ",
    "\u3002": ". ",
    "\u300c": '"',
    "\u300d": '"',
    "\u300e": '"',
    "\u300f": '"',
    "\u3010": "[",
    "\u3011": "]",
    "\u301c": "~",
    "\u0964": ".",
    "\u0965": ".",
}

_ZERO_WIDTH_RE = re.compile(
    r"[\u00ad\u200b-\u200f\u202a-\u202e\u2060-\u206f\ufeff\ufe0e\ufe0f]"
)

_LATIN_SPECIAL: dict[str, str] = {
    "Æ": "Ae",
    "æ": "ae",
    "Œ": "Oe",
    "œ": "oe",
    "ß": "ss",
    "ẞ": "Ss",
    "Ø": "O",
    "ø": "o",
    "Ł": "L",
    "ł": "l",
    "Đ": "D",
    "đ": "d",
    "Ð": "D",
    "ð": "d",
    "Þ": "Th",
    "þ": "th",
    "Ħ": "H",
    "ħ": "h",
    "ı": "i",
    "İ": "I",
    "Ŋ": "Ng",
    "ŋ": "ng",
    "Ŧ": "T",
    "ŧ": "t",
    "ƒ": "f",
    "ſ": "s",
}

_CYRILLIC_MAP: dict[str, str] = {
    "А": "A", "а": "a", "Б": "B", "б": "b", "В": "V", "в": "v",
    "Г": "G", "г": "g", "Д": "D", "д": "d", "Е": "E", "е": "e",
    "Ё": "Yo", "ё": "yo", "Ж": "Zh", "ж": "zh", "З": "Z", "з": "z",
    "И": "I", "и": "i", "Й": "Y", "й": "y", "К": "K", "к": "k",
    "Л": "L", "л": "l", "М": "M", "м": "m", "Н": "N", "н": "n",
    "О": "O", "о": "o", "П": "P", "п": "p", "Р": "R", "р": "r",
    "С": "S", "с": "s", "Т": "T", "т": "t", "У": "U", "у": "u",
    "Ф": "F", "ф": "f", "Х": "Kh", "х": "kh", "Ц": "Ts", "ц": "ts",
    "Ч": "Ch", "ч": "ch", "Ш": "Sh", "ш": "sh", "Щ": "Shch", "щ": "shch",
    "Ъ": "", "ъ": "", "Ы": "Y", "ы": "y", "Ь": "", "ь": "",
    "Э": "E", "э": "e", "Ю": "Yu", "ю": "yu", "Я": "Ya", "я": "ya",
    "Є": "Ye", "є": "ye", "І": "I", "і": "i", "Ї": "Yi", "ї": "yi",
    "Ґ": "G", "ґ": "g", "Ў": "U", "ў": "u", "Ђ": "Dj", "ђ": "dj",
    "Ј": "J", "ј": "j", "Љ": "Lj", "љ": "lj", "Њ": "Nj", "њ": "nj",
    "Ћ": "C", "ћ": "c", "Џ": "Dz", "џ": "dz",
}

_GREEK_MAP: dict[str, str] = {
    "Α": "A", "α": "a", "Β": "V", "β": "v", "Γ": "G", "γ": "g",
    "Δ": "D", "δ": "d", "Ε": "E", "ε": "e", "Ζ": "Z", "ζ": "z",
    "Η": "I", "η": "i", "Θ": "Th", "θ": "th", "Ι": "I", "ι": "i",
    "Κ": "K", "κ": "k", "Λ": "L", "λ": "l", "Μ": "M", "μ": "m",
    "Ν": "N", "ν": "n", "Ξ": "X", "ξ": "x", "Ο": "O", "ο": "o",
    "Π": "P", "π": "p", "Ρ": "R", "ρ": "r", "Σ": "S", "σ": "s", "ς": "s",
    "Τ": "T", "τ": "t", "Υ": "Y", "υ": "y", "Φ": "F", "φ": "f",
    "Χ": "Ch", "χ": "ch", "Ψ": "Ps", "ψ": "ps", "Ω": "O", "ω": "o",
}

_ARABIC_MAP: dict[str, str] = {
    "ا": "a", "أ": "a", "إ": "i", "آ": "a", "ٱ": "a",
    "ب": "b", "پ": "p", "ت": "t", "ث": "th", "ج": "j", "چ": "ch",
    "ح": "h", "خ": "kh", "د": "d", "ذ": "dh", "ر": "r", "ز": "z",
    "ژ": "zh", "س": "s", "ش": "sh", "ص": "s", "ض": "d", "ط": "t",
    "ظ": "z", "ع": "a", "غ": "gh", "ف": "f", "ق": "q", "ك": "k",
    "ک": "k", "گ": "g", "ل": "l", "م": "m", "ن": "n", "ں": "n",
    "ه": "h", "ہ": "h", "ھ": "h", "ة": "a", "و": "w", "ي": "y",
    "ى": "a", "ی": "y", "ے": "e", "ٹ": "t", "ڈ": "d", "ڑ": "r",
    "ء": "'", "ئ": "'", "ؤ": "'", "َ": "a", "ِ": "i", "ُ": "u",
    "ً": "an", "ٍ": "in", "ٌ": "un", "ْ": "", "ّ": "", "ـ": "",
    "٠": "0", "١": "1", "٢": "2", "٣": "3", "٤": "4",
    "٥": "5", "٦": "6", "٧": "7", "٨": "8", "٩": "9",
    "۰": "0", "۱": "1", "۲": "2", "۳": "3", "۴": "4",
    "۵": "5", "۶": "6", "۷": "7", "۸": "8", "۹": "9",
    "،": ", ", "؛": "; ",
}

# Japanese Hepburn Kana (digraphs checked before single chars)
_KANA_DIGRAPHS: dict[str, str] = {
    "きゃ": "kya", "きゅ": "kyu", "きょ": "kyo",
    "しゃ": "sha", "しゅ": "shu", "しょ": "sho", "しぇ": "she",
    "ちゃ": "cha", "ちゅ": "chu", "ちょ": "cho", "ちぇ": "che",
    "にゃ": "nya", "にゅ": "nyu", "にょ": "nyo",
    "ひゃ": "hya", "ひゅ": "hyu", "ひょ": "hyo",
    "みゃ": "mya", "みゅ": "myu", "みょ": "myo",
    "りゃ": "rya", "りゅ": "ryu", "りょ": "ryo",
    "ぎゃ": "gya", "ぎゅ": "gyu", "ぎょ": "gyo",
    "じゃ": "ja", "じゅ": "ju", "じょ": "jo", "じぇ": "je",
    "ぢゃ": "ja", "ぢゅ": "ju", "ぢょ": "jo",
    "びゃ": "bya", "びゅ": "byu", "びょ": "byo",
    "ぴゃ": "pya", "ぴゅ": "pyu", "ぴょ": "pyo",
    "キャ": "kya", "キュ": "kyu", "キョ": "kyo",
    "シャ": "sha", "シュ": "shu", "ショ": "sho", "シェ": "she",
    "チャ": "cha", "チュ": "chu", "チョ": "cho", "チェ": "che",
    "ニャ": "nya", "ニュ": "nyu", "ニョ": "nyo",
    "ヒャ": "hya", "ヒュ": "hyu", "ヒョ": "hyo",
    "ミャ": "mya", "ミュ": "myu", "ミョ": "myo",
    "リャ": "rya", "リュ": "ryu", "リョ": "ryo",
    "ギャ": "gya", "ギュ": "gyu", "ギョ": "gyo",
    "ジャ": "ja", "ジュ": "ju", "ジョ": "jo", "ジェ": "je",
    "ヂャ": "ja", "ヂュ": "ju", "ヂョ": "jo",
    "ビャ": "bya", "ビュ": "byu", "ビョ": "byo",
    "ピャ": "pya", "ピュ": "pyu", "ピョ": "pyo",
    "ティ": "ti", "ディ": "di", "トゥ": "tu", "ドゥ": "du",
    "ファ": "fa", "フィ": "fi", "フェ": "fe", "フォ": "fo",
    "ヴァ": "va", "ヴィ": "vi", "ヴェ": "ve", "ヴォ": "vo",
    "ウィ": "wi", "ウェ": "we", "ウォ": "wo",
    "ツァ": "tsa", "ツィ": "tsi", "ツェ": "tse", "ツォ": "tso",
}

_KANA_SINGLE: dict[str, str] = {
    "あ": "a", "い": "i", "う": "u", "え": "e", "お": "o",
    "か": "ka", "き": "ki", "く": "ku", "け": "ke", "こ": "ko",
    "さ": "sa", "し": "shi", "す": "su", "せ": "se", "そ": "so",
    "た": "ta", "ち": "chi", "つ": "tsu", "て": "te", "と": "to",
    "な": "na", "に": "ni", "ぬ": "nu", "ね": "ne", "の": "no",
    "は": "ha", "ひ": "hi", "ふ": "fu", "へ": "he", "ほ": "ho",
    "ま": "ma", "み": "mi", "む": "mu", "め": "me", "も": "mo",
    "や": "ya", "ゆ": "yu", "よ": "yo",
    "ら": "ra", "り": "ri", "る": "ru", "れ": "re", "ろ": "ro",
    "わ": "wa", "ゐ": "i", "ゑ": "e", "を": "o", "ん": "n",
    "が": "ga", "ぎ": "gi", "ぐ": "gu", "げ": "ge", "ご": "go",
    "ざ": "za", "じ": "ji", "ず": "zu", "ぜ": "ze", "ぞ": "zo",
    "だ": "da", "ぢ": "ji", "づ": "zu", "で": "de", "ど": "do",
    "ば": "ba", "び": "bi", "ぶ": "bu", "べ": "be", "ぼ": "bo",
    "ぱ": "pa", "ぴ": "pi", "ぷ": "pu", "ぺ": "pe", "ぽ": "po",
    "ぁ": "a", "ぃ": "i", "ぅ": "u", "ぇ": "e", "ぉ": "o",
    "ゃ": "ya", "ゅ": "yu", "ょ": "yo", "ゎ": "wa", "ゔ": "vu",
    "ア": "a", "イ": "i", "ウ": "u", "エ": "e", "オ": "o",
    "カ": "ka", "キ": "ki", "ク": "ku", "ケ": "ke", "コ": "ko",
    "サ": "sa", "シ": "shi", "ス": "su", "セ": "se", "ソ": "so",
    "タ": "ta", "チ": "chi", "ツ": "tsu", "テ": "te", "ト": "to",
    "ナ": "na", "ニ": "ni", "ヌ": "nu", "ネ": "ne", "ノ": "no",
    "ハ": "ha", "ヒ": "hi", "フ": "fu", "ヘ": "he", "ホ": "ho",
    "マ": "ma", "ミ": "mi", "ム": "mu", "メ": "me", "モ": "mo",
    "ヤ": "ya", "ユ": "yu", "ヨ": "yo",
    "ラ": "ra", "リ": "ri", "ル": "ru", "レ": "re", "ロ": "ro",
    "ワ": "wa", "ヰ": "i", "ヱ": "e", "ヲ": "o", "ン": "n",
    "ガ": "ga", "ギ": "gi", "グ": "gu", "ゲ": "ge", "ゴ": "go",
    "ザ": "za", "ジ": "ji", "ズ": "zu", "ゼ": "ze", "ゾ": "zo",
    "ダ": "da", "ヂ": "ji", "ヅ": "zu", "デ": "de", "ド": "do",
    "バ": "ba", "ビ": "bi", "ブ": "bu", "ベ": "be", "ボ": "bo",
    "パ": "pa", "ピ": "pi", "プ": "pu", "ペ": "pe", "ポ": "po",
    "ァ": "a", "ィ": "i", "ゥ": "u", "ェ": "e", "ォ": "o",
    "ャ": "ya", "ュ": "yu", "ョ": "yo", "ヮ": "wa", "ヴ": "vu",
}

# Korean Revised Romanization jamo tables (Hangul syllables U+AC00..U+D7A3)
_HANGUL_INITIALS = (
    "g", "kk", "n", "d", "tt", "r", "m", "b", "pp", "s",
    "ss", "", "j", "jj", "ch", "k", "t", "p", "h",
)
_HANGUL_MEDIALS = (
    "a", "ae", "ya", "yae", "eo", "e", "yeo", "ye", "o", "wa", "wae",
    "oe", "yo", "u", "wo", "we", "wi", "yu", "eu", "ui", "i",
)
_HANGUL_FINALS = (
    "", "k", "k", "k", "n", "n", "n", "t", "l", "k", "m", "l", "l", "l",
    "l", "l", "m", "p", "p", "t", "t", "ng", "t", "t", "k", "t", "p", "t",
)

# Indic Brahmic script blocks sharing the standard ISCII-derived Unicode layout
_INDIC_BASES = (
    0x0900,  # Devanagari (Hindi, Marathi, Sanskrit, Nepali)
    0x0980,  # Bengali / Assamese
    0x0A00,  # Gurmukhi (Punjabi)
    0x0A80,  # Gujarati
    0x0B80,  # Tamil
    0x0C00,  # Telugu
    0x0C80,  # Kannada
    0x0D00,  # Malayalam
)
_NORTH_INDIC_BASES = {0x0900, 0x0980, 0x0A00, 0x0A80}

_INDIC_VOWELS: dict[int, str] = {
    0x05: "a", 0x06: "a", 0x07: "i", 0x08: "i", 0x09: "u", 0x0A: "u",
    0x0B: "ri", 0x0C: "li", 0x0D: "e", 0x0E: "e", 0x0F: "e", 0x10: "ai",
    0x11: "o", 0x12: "o", 0x13: "o", 0x14: "au",
}

_INDIC_CONSONANTS: dict[int, str] = {
    0x15: "k", 0x16: "kh", 0x17: "g", 0x18: "gh", 0x19: "ng",
    0x1A: "ch", 0x1B: "chh", 0x1C: "j", 0x1D: "jh", 0x1E: "ny",
    0x1F: "t", 0x20: "th", 0x21: "d", 0x22: "dh", 0x23: "n",
    0x24: "t", 0x25: "th", 0x26: "d", 0x27: "dh", 0x28: "n", 0x29: "n",
    0x2A: "p", 0x2B: "ph", 0x2C: "b", 0x2D: "bh", 0x2E: "m",
    0x2F: "y", 0x30: "r", 0x31: "r", 0x32: "l", 0x33: "l", 0x34: "zh",
    0x35: "v", 0x36: "sh", 0x37: "sh", 0x38: "s", 0x39: "h",
}

_INDIC_MATRAS: dict[int, str] = {
    0x3E: "a", 0x3F: "i", 0x40: "i", 0x41: "u", 0x42: "u",
    0x43: "ri", 0x44: "ri", 0x45: "e", 0x46: "e", 0x47: "e", 0x48: "ai",
    0x49: "o", 0x4A: "o", 0x4B: "o", 0x4C: "au", 0x57: "au",
}
_INDIC_SHORT_MATRAS = {0x3F, 0x41, 0x43}

_INDIC_NUKTA_OVERRIDES: dict[tuple[int, int], str] = {
    # Devanagari nukta (consonant + U+093C)
    (0x0900, 0x15): "q", (0x0900, 0x16): "kh", (0x0900, 0x17): "gh",
    (0x0900, 0x1C): "z", (0x0900, 0x21): "d", (0x0900, 0x22): "dh",
    (0x0900, 0x2B): "f", (0x0900, 0x2F): "y",
    # Bengali nukta (consonant + U+09BC)
    (0x0980, 0x21): "r", (0x0980, 0x22): "rh", (0x0980, 0x2F): "y",
    # Gurmukhi nukta (consonant + U+0A3C)
    (0x0A00, 0x16): "kh", (0x0A00, 0x17): "gh", (0x0A00, 0x1C): "z",
    (0x0A00, 0x2B): "f", (0x0A00, 0x32): "l", (0x0A00, 0x38): "sh",
}

_INDIC_EXTRA_CONSONANTS: dict[int, str] = {
    # Devanagari precomposed nukta
    0x0958: "q", 0x0959: "kh", 0x095A: "gh", 0x095B: "z",
    0x095C: "d", 0x095D: "dh", 0x095E: "f", 0x095F: "y",
    # Bengali precomposed nukta & Assamese
    0x09DC: "r", 0x09DD: "rh", 0x09DF: "y", 0x09F0: "r", 0x09F1: "w",
    # Gurmukhi precomposed nukta
    0x0A59: "kh", 0x0A5A: "gh", 0x0A5B: "z", 0x0A5C: "r", 0x0A5E: "f",
}

# Pure consonants without inherent vowel (Bengali Khanda Ta, Malayalam Chillus)
_INDIC_PURE_CONSONANTS: dict[int, str] = {
    0x09CE: "t",
    0x0D7A: "n", 0x0D7B: "n", 0x0D7C: "r", 0x0D7D: "l", 0x0D7E: "l", 0x0D7F: "k",
}


def _indic_base_of(cp: int) -> int | None:
    for base in _INDIC_BASES:
        if base <= cp < base + 0x80:
            return base
    return None


def _transliterate_indic_word(word: str, base: int) -> str:
    """Phonetic transliteration of a single Indic-script word with schwa handling."""
    tokens: list[dict[str, Any]] = []
    n = len(word)
    i = 0
    pending_addak = False

    while i < n:
        ch = word[i]
        cp = ord(ch)
        off = cp - base

        if cp == 0x0A71:  # Gurmukhi Addak (geminates following consonant)
            pending_addak = True
            i += 1
            continue
        if cp in (0x0A72, 0x0A73):  # Gurmukhi vowel carriers Iri / Ura
            tokens.append({"kind": "V", "rom": "", "nasal": ""})
            i += 1
            continue
        if cp == 0x0A74:
            tokens.append({"kind": "RAW", "rom": "Ek Onkar", "nasal": ""})
            i += 1
            continue
        if cp in (0x0950, 0x0AD0, 0x0BD0):
            tokens.append({"kind": "RAW", "rom": "Om", "nasal": ""})
            i += 1
            continue
        if 0x66 <= off <= 0x6F:
            tokens.append({"kind": "D", "rom": str(off - 0x66), "nasal": ""})
            i += 1
            continue
        if cp in _INDIC_PURE_CONSONANTS:
            tokens.append({
                "kind": "C",
                "rom": _INDIC_PURE_CONSONANTS[cp],
                "vowel": "",
                "after_virama": False,
                "short_matra": False,
                "nasal": "",
            })
            i += 1
            continue

        # Consonant (standard or precomposed extra)
        cons_rom: str | None = None
        if cp in _INDIC_EXTRA_CONSONANTS:
            cons_rom = _INDIC_EXTRA_CONSONANTS[cp]
        elif off in _INDIC_CONSONANTS:
            if base == 0x0980 and off == 0x2F:
                cons_rom = "j"  # Bengali য is 'j' (য় with nukta is 'y')
            else:
                cons_rom = _INDIC_CONSONANTS[off]

        if cons_rom is not None:
            i += 1
            if i < n and (ord(word[i]) - base) == 0x3C:  # Nukta
                cons_rom = _INDIC_NUKTA_OVERRIDES.get((base, off), cons_rom)
                i += 1
            if pending_addak and cons_rom:
                cons_rom = cons_rom[0] + cons_rom
                pending_addak = False

            after_virama = bool(
                tokens
                and tokens[-1]["kind"] == "C"
                and tokens[-1].get("explicit_virama")
            )
            vowel: str | None = None
            short_matra = False
            explicit_virama = False

            if i < n:
                nxt_off = ord(word[i]) - base
                if nxt_off == 0x4D:  # Virama / Halant
                    vowel = ""
                    explicit_virama = True
                    i += 1
                elif nxt_off in _INDIC_MATRAS:
                    vowel = _INDIC_MATRAS[nxt_off]
                    short_matra = nxt_off in _INDIC_SHORT_MATRAS
                    i += 1
                    # Handle two-part decomposed matras (e.g. e-matra + aa/length)
                    if i < n and (ord(word[i]) - base) == 0x57:
                        vowel = "au"
                        i += 1

            tokens.append({
                "kind": "C",
                "rom": cons_rom,
                "vowel": vowel,
                "after_virama": after_virama,
                "explicit_virama": explicit_virama,
                "short_matra": short_matra,
                "nasal": "",
            })
            continue

        # Independent vowel
        if off in _INDIC_VOWELS:
            tokens.append({"kind": "V", "rom": _INDIC_VOWELS[off], "nasal": ""})
            i += 1
            continue

        # Matra attached to a Gurmukhi vowel carrier
        if off in _INDIC_MATRAS and tokens and tokens[-1]["kind"] == "V":
            tokens[-1]["rom"] += _INDIC_MATRAS[off]
            i += 1
            continue

        # Nasalization / Visarga signs
        if off == 0x01:
            if tokens:
                tokens[-1]["nasal"] = "CHANDRABINDU"
            i += 1
            continue
        if off == 0x02 or cp == 0x0A70:  # Anusvara / Bindi / Gurmukhi Tippi
            if tokens:
                tokens[-1]["nasal"] = "ANUSVARA"
            i += 1
            continue
        if off == 0x03:  # Visarga / Tamil Aytham
            if tokens:
                tokens[-1]["nasal"] = "VISARGA"
            else:
                tokens.append({"kind": "RAW", "rom": "h", "nasal": ""})
            i += 1
            continue

        # Skip any unmapped marks inside the Indic block
        i += 1

    # Pass 1: Resolve inherent 'a' schwa
    north = base in _NORTH_INDIC_BASES
    syll_indices = [
        idx for idx, t in enumerate(tokens) if t["kind"] in ("C", "V")
    ]
    last_syll = syll_indices[-1] if syll_indices else -1

    for idx, tok in enumerate(tokens):
        if tok["kind"] != "C" or tok["vowel"] is not None:
            continue
        if not north:
            tok["vowel"] = "a"
            continue
        # Word-final schwa deletion (except 1-syllable words or final clusters)
        if idx == last_syll and not tok["nasal"]:
            if len(syll_indices) > 1 and not tok["after_virama"]:
                tok["vowel"] = ""
            else:
                tok["vowel"] = "a"
            continue
        # Medial schwa syncope: C(inherent a / short matra) + C(bare) + C(explicit matra)
        if (
            idx > 0
            and idx + 1 < len(tokens)
            and not tok["after_virama"]
            and not tok["nasal"]
        ):
            prev = tokens[idx - 1]
            nxt = tokens[idx + 1]
            prev_short = (
                prev["kind"] == "C"
                and not prev["nasal"]
                and (prev.get("inherent_a") or prev.get("short_matra"))
            )
            nxt_has_matra = (
                nxt["kind"] == "C" and nxt["vowel"] not in (None, "")
            )
            if prev_short and nxt_has_matra:
                tok["vowel"] = ""
                continue
        tok["vowel"] = "a"
        tok["inherent_a"] = True

    # Pass 2: Assemble output with context-aware nasalization
    parts: list[str] = []
    for idx, tok in enumerate(tokens):
        if tok["kind"] == "C":
            parts.append(tok["rom"] + (tok["vowel"] or ""))
        else:
            parts.append(tok["rom"])

        nasal = tok.get("nasal", "")
        if nasal == "VISARGA":
            parts.append("h")
        elif nasal == "CHANDRABINDU":
            parts.append("n")
        elif nasal == "ANUSVARA":
            if base == 0x0980:  # Bengali anusvara is always 'ng'
                parts.append("ng")
            elif idx + 1 < len(tokens) and tokens[idx + 1]["kind"] == "C":
                nxt_rom = tokens[idx + 1]["rom"]
                if nxt_rom.startswith(("p", "b", "m")):
                    parts.append("m")
                elif nxt_rom == "h" and idx + 1 == last_syll:
                    parts.append("ng")  # e.g. सिंह -> Singh
                else:
                    parts.append("n")
            else:
                if base in (0x0C00, 0x0C80, 0x0D00):
                    parts.append("m")  # e.g. മലയാളം -> Malayalam
                else:
                    parts.append("n")

    word_out = "".join(parts)
    if word_out and word_out[0].isalpha():
        word_out = word_out[0].upper() + word_out[1:]
    return word_out


def sanitize_for_dial(text: str, fallback: str = "") -> str:
    """
    Convert any multilingual track title or artist name into clean, legible
    printable ASCII (0x20..0x7E) for HaloDial's built-in LVGL Montserrat font.
    Never emits '?' replacement characters or missing-glyph boxes.
    """
    if not text:
        return ""
    raw_stripped = text.strip()
    if not raw_stripped:
        return ""

    # Canonical NFC composition first (keeps 2-part Indic matras & accents intact)
    s = unicodedata.normalize("NFC", raw_stripped)
    s = _ZERO_WIDTH_RE.sub("", s)

    out: list[str] = []
    n = len(s)
    i = 0

    while i < n:
        ch = s[i]
        cp = ord(ch)

        # 1. Plain printable ASCII
        if 0x20 <= cp <= 0x7E:
            out.append(ch)
            i += 1
            continue

        # 2. ASCII whitespace / control chars -> space
        if ch.isspace():
            out.append(" ")
            i += 1
            continue

        # 3. Typographic punctuation & symbols
        if ch in _PUNCT_MAP:
            out.append(_PUNCT_MAP[ch])
            i += 1
            continue

        # 4. Fullwidth ASCII variants (U+FF01..U+FF5E)
        if 0xFF01 <= cp <= 0xFF5E:
            out.append(chr(cp - 0xFEE0))
            i += 1
            continue

        # 5. Special non-decomposing Latin letters (Æ, ß, ø, ł, etc.)
        if ch in _LATIN_SPECIAL:
            out.append(_LATIN_SPECIAL[ch])
            i += 1
            continue

        # 6. Indic scripts (Devanagari, Bengali, Gurmukhi, Gujarati, Tamil, Telugu, Kannada, Malayalam)
        indic_base = _indic_base_of(cp)
        if indic_base is not None:
            j = i
            while j < n and _indic_base_of(ord(s[j])) == indic_base:
                j += 1
            out.append(_transliterate_indic_word(s[i:j], indic_base))
            i = j
            continue

        # 7. Cyrillic (checked before NFKD so Ё->Yo, Й->Y are preserved)
        if ch in _CYRILLIC_MAP:
            out.append(_CYRILLIC_MAP[ch])
            i += 1
            continue

        # 8. Greek (strip tonos/dialytika accents via NFKD, then map)
        if 0x0370 <= cp <= 0x03FF or 0x1F00 <= cp <= 0x1FFF:
            base_g = "".join(
                c for c in unicodedata.normalize("NFKD", ch)
                if not unicodedata.combining(c)
            )
            for gc in base_g:
                if gc in _GREEK_MAP:
                    out.append(_GREEK_MAP[gc])
            i += 1
            continue

        # 9. Japanese Kana (Hiragana & Katakana, Modified Hepburn)
        if ch in ("っ", "ッ"):
            if i + 1 < n:
                nxt = (
                    _KANA_DIGRAPHS.get(s[i + 1 : i + 3])
                    or _KANA_SINGLE.get(s[i + 1])
                )
                if nxt:
                    out.append("t" if nxt.startswith("ch") else nxt[0])
            i += 1
            continue
        if ch == "ー":  # Katakana prolonged sound mark
            if out:
                prev_chunk = out[-1]
                if prev_chunk and prev_chunk[-1] in "aeiou":
                    out.append(prev_chunk[-1])
            i += 1
            continue
        if i + 1 < n and s[i : i + 2] in _KANA_DIGRAPHS:
            out.append(_KANA_DIGRAPHS[s[i : i + 2]])
            i += 2
            continue
        if ch in _KANA_SINGLE:
            out.append(_KANA_SINGLE[ch])
            i += 1
            continue

        # 10. Korean Hangul syllables (algorithmic Jamo decomposition)
        if 0xAC00 <= cp <= 0xD7A3:
            syl = cp - 0xAC00
            ini = syl // 588
            med = (syl % 588) // 28
            fin = syl % 28
            out.append(
                _HANGUL_INITIALS[ini] + _HANGUL_MEDIALS[med] + _HANGUL_FINALS[fin]
            )
            i += 1
            continue

        # 11. Arabic / Persian / Urdu
        if ch in _ARABIC_MAP:
            out.append(_ARABIC_MAP[ch])
            i += 1
            continue

        # 12. Accented Latin via NFKD diacritic stripping (Café -> Cafe, Señorita -> Senorita)
        nfkd = unicodedata.normalize("NFKD", ch)
        ascii_parts = "".join(
            c for c in nfkd if 0x20 <= ord(c) <= 0x7E and not unicodedata.combining(c)
        )
        if ascii_parts:
            out.append(ascii_parts)
            i += 1
            continue

        # 13. Optional external transliterator for unmapped scripts (e.g. CJK Kanji/Hanzi)
        if _ext_translit is not None:
            try:
                ext = _ext_translit(ch)
                ext_clean = "".join(
                    c for c in ext if 0x20 <= ord(c) <= 0x7E and c != "?"
                )
                if ext_clean:
                    out.append(ext_clean)
            except Exception:
                pass

        # 14. Drop emojis / pictographs / unmapped symbols cleanly (never emit '?')
        i += 1

    # Guarantee strictly printable ASCII (0x20..0x7E) and clean whitespace
    cleaned = "".join(c for c in "".join(out) if 0x20 <= ord(c) <= 0x7E)
    cleaned = re.sub(r"\s+", " ", cleaned).strip()
    if not cleaned:
        return fallback
    return cleaned


def _has_native_non_ascii(text: str) -> bool:
    """True when text contains real non-ASCII script glyphs (Indic, CJK, Arabic, Cyrillic, etc.)."""
    if not text:
        return False
    # Ignore smart quotes / typographic dashes that normalize cleanly to ASCII
    s = text.translate(_PUNCT_MAP)
    return any(ord(c) > 0x7E for c in s)


class SharedMediaState:
    """Thread-safe merged media + volume snapshot with event-driven wakeup."""

    def __init__(self) -> None:
        self._lock = threading.Lock()
        self.changed = threading.Event()
        self._state: dict[str, Any] = {
            "title": "",
            "artist": "",
            "playing": False,
        }
        self._imgs: dict[int, dict[str, Any]] = {}

    def update(self, imgs: dict[int, dict[str, Any]] | None = None, **fields: Any) -> None:
        modified = False
        with self._lock:
            for k, v in fields.items():
                if self._state.get(k) != v:
                    self._state[k] = v
                    modified = True
            if imgs is not None and imgs != self._imgs:
                self._imgs = dict(imgs)
                modified = True
        if modified:
            self.changed.set()

    def snapshot(self) -> tuple[dict[str, Any], dict[int, dict[str, Any]]]:
        with self._lock:
            return dict(self._state), {k: dict(v) for k, v in self._imgs.items()}


# ---------------- Windows: Persistent GSMTC + DirectWrite native script worker ----------------
_WIN_MEDIA_LOOP_PS = r"""
$ErrorActionPreference = 'SilentlyContinue'
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
$OutputEncoding = [System.Text.Encoding]::UTF8
$parentPid = __PARENT_PID__
Add-Type -AssemblyName System.Runtime.WindowsRuntime
Add-Type -AssemblyName PresentationCore, PresentationFramework, WindowsBase
$null = [Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager, Windows.Media.Control, ContentType=WindowsRuntime]
$asTask = ([System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object {
    $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1'
})[0]
function Await($op, $t) {
    if (-not $op) { return $null }
    $task = $asTask.MakeGenericMethod($t).Invoke($null, @($op))
    if ($task.Wait(1500)) { return $task.Result }
    return $null
}
$dwFamily = New-Object System.Windows.Media.FontFamily("Segoe UI, Nirmala UI, Meiryo, Malgun Gothic, Microsoft YaHei")
$tfBold = New-Object System.Windows.Media.Typeface($dwFamily, [System.Windows.FontStyles]::Normal, [System.Windows.FontWeights]::SemiBold, [System.Windows.FontStretches]::Normal)
$tfNorm = New-Object System.Windows.Media.Typeface($dwFamily, [System.Windows.FontStyles]::Normal, [System.Windows.FontWeights]::Normal, [System.Windows.FontStretches]::Normal)

function Needs-Native([string]$s) {
    if ([string]::IsNullOrEmpty($s)) { return $false }
    $clean = $s -replace '[\u2018\u2019\u201C\u201D\u2013\u2014\u2026\u00A0]', ''
    return ($clean -match '[^\x00-\x7F]')
}

function Render-Alpha4Bpp([string]$text, [int]$maxW, [int]$h, [double]$fontSize, [bool]$bold) {
    try {
        $tf = $(if ($bold) { $tfBold } else { $tfNorm })
        $ft = New-Object System.Windows.Media.FormattedText(
            $text,
            [System.Globalization.CultureInfo]::CurrentUICulture,
            [System.Windows.FlowDirection]::LeftToRight,
            $tf,
            $fontSize,
            [System.Windows.Media.Brushes]::White,
            1.0
        )
        $ft.MaxLineCount = 1
        $ft.Trimming = [System.Windows.TextTrimming]::CharacterEllipsis
        $ft.MaxTextWidth = [double]($maxW - 4)

        $w = [Math]::Min($maxW, [Math]::Max(8, [int][Math]::Ceiling($ft.WidthIncludingTrailingWhitespace) + 4))
        if (($w % 2) -eq 1) { $w += 1 }
        if ($w -gt $maxW) { $w = $maxW - ($maxW % 2) }
        if ((($w / 2) * $h) -gt 4096) { return $null }

        $dv = New-Object System.Windows.Media.DrawingVisual
        $dc = $dv.RenderOpen()
        $y = [Math]::Max(0.0, ($h - $ft.Height) / 2.0)
        $dc.DrawText($ft, (New-Object System.Windows.Point(2.0, $y)))
        $dc.Close()

        $rtb = New-Object System.Windows.Media.Imaging.RenderTargetBitmap($w, $h, 96, 96, [System.Windows.Media.PixelFormats]::Pbgra32)
        $rtb.Render($dv)
        $stride = $w * 4
        $px = New-Object byte[] ($stride * $h)
        $rtb.CopyPixels($px, $stride, 0)

        $out = New-Object byte[] (($w / 2) * $h)
        $oi = 0
        for ($row = 0; $row -lt $h; $row++) {
            $base = $row * $stride
            for ($col = 0; $col -lt $w; $col += 2) {
                $a0 = [int]($px[$base + $col * 4 + 3] / 17)
                $a1 = [int]($px[$base + ($col + 1) * 4 + 3] / 17)
                $out[$oi++] = [byte](($a0 -shl 4) -bor $a1)
            }
        }
        return @{ w = $w; h = $h; b64 = [Convert]::ToBase64String($out) }
    } catch {
        return $null
    }
}

$mgr = Await ([Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager]::RequestAsync()) ([Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager])
$lastKey = ''
$lastT = ''
$lastA = ''
$cachedImgs = @{}
while ($true) {
    if ($parentPid -gt 0 -and -not (Get-Process -Id $parentPid -ErrorAction SilentlyContinue)) { break }
    $t = ''
    $a = ''
    $p = $false
    if ($mgr) {
        $sess = $mgr.GetCurrentSession()
        if ($sess) {
            $props = Await ($sess.TryGetMediaPropertiesAsync()) ([Windows.Media.Control.GlobalSystemMediaTransportControlsSessionMediaProperties])
            $info = $sess.GetPlaybackInfo()
            if ($props) {
                $t = [string]$props.Title
                $a = [string]$props.Artist
            }
            if ($info) {
                $p = ($info.PlaybackStatus.ToString() -eq 'Playing')
            }
        }
    }
    $key = "$t|$a|$p"
    if ($key -ne $lastKey) {
        if ($t -ne $lastT) {
            $cachedImgs.Remove('0')
            $cachedImgs.Remove('2')
            if (Needs-Native $t) {
                $r0 = Render-Alpha4Bpp $t 276 28 18.0 $true
                if ($r0) { $cachedImgs['0'] = $r0 }
                $r2 = Render-Alpha4Bpp $t 184 20 13.5 $true
                if ($r2) { $cachedImgs['2'] = $r2 }
            }
            $lastT = $t
        }
        if ($a -ne $lastA) {
            $cachedImgs.Remove('1')
            $cachedImgs.Remove('3')
            if (Needs-Native $a) {
                $r1 = Render-Alpha4Bpp $a 220 22 14.0 $false
                if ($r1) { $cachedImgs['1'] = $r1 }
                $r3 = Render-Alpha4Bpp $a 184 18 12.0 $false
                if ($r3) { $cachedImgs['3'] = $r3 }
            }
            $lastA = $a
        }
        $obj = @{ title = $t; artist = $a; playing = $p; imgs = $cachedImgs }
        $line = $obj | ConvertTo-Json -Depth 4 -Compress
        [Console]::Out.WriteLine($line)
        [Console]::Out.Flush()
        $lastKey = $key
    }
    Start-Sleep -Milliseconds 1000
}
"""


class WindowsMediaWorker(threading.Thread):
    """Single long-lived hidden STA PowerShell process watching Windows GSMTC + DirectWrite."""

    def __init__(self, state: SharedMediaState, stop_ev: threading.Event) -> None:
        super().__init__(name="win-media-worker", daemon=True)
        self._state = state
        self._stop_ev = stop_ev
        self._proc: subprocess.Popen[str] | None = None
        atexit.register(self.stop)

    def stop(self) -> None:
        proc = self._proc
        if proc and proc.poll() is None:
            try:
                proc.terminate()
            except Exception:
                pass

    def run(self) -> None:
        while not self._stop_ev.is_set():
            try:
                script = _WIN_MEDIA_LOOP_PS.replace("__PARENT_PID__", str(os.getpid()))
                self._proc = subprocess.Popen(
                    ["powershell", "-NoProfile", "-NonInteractive", "-STA", "-Command", script],
                    stdin=subprocess.PIPE,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.DEVNULL,
                    text=True,
                    encoding="utf-8",
                    errors="replace",
                    creationflags=subprocess.CREATE_NO_WINDOW,
                )
                assert self._proc.stdout is not None
                for raw in self._proc.stdout:
                    if self._stop_ev.is_set():
                        break
                    line = raw.lstrip("\ufeff").strip()
                    if not line:
                        continue
                    try:
                        d = json.loads(line)
                    except json.JSONDecodeError:
                        continue
                    raw_imgs = d.get("imgs")
                    imgs: dict[int, dict[str, Any]] = {}
                    if isinstance(raw_imgs, dict):
                        for sk, sv in raw_imgs.items():
                            if isinstance(sv, dict) and "b64" in sv:
                                try:
                                    imgs[int(sk)] = {
                                        "w": int(sv["w"]),
                                        "h": int(sv["h"]),
                                        "b64": str(sv["b64"]),
                                    }
                                except Exception:
                                    pass
                    self._state.update(
                        imgs=imgs,
                        title=str(d.get("title", "")),
                        artist=str(d.get("artist", "")),
                        playing=bool(d.get("playing", False)),
                    )
            except Exception:
                pass
            finally:
                self.stop()
                self._proc = None
            if not self._stop_ev.is_set():
                self._stop_ev.wait(2.0)


# ---------------- Windows: Event-driven Core Audio monitor ----------------
class WindowsAudioMonitor(threading.Thread):
    """
    Event-driven master volume & mute monitor using Windows Core Audio
    IAudioEndpointVolumeCallback + IMMNotificationClient (<5 ms push latency,
    ~0% idle CPU, automatically rebinds when default audio output changes).
    """

    def __init__(self, state: SharedMediaState, stop_ev: threading.Event) -> None:
        super().__init__(name="win-audio-monitor", daemon=True)
        self._state = state
        self._stop_ev = stop_ev
        self._rebind_ev = threading.Event()

    def _run_fallback_poller(self) -> None:
        from ctypes import POINTER, cast
        import comtypes
        from comtypes import CLSCTX_ALL
        from pycaw.pycaw import AudioUtilities, IAudioEndpointVolume

        comtypes.CoInitializeEx(comtypes.COINIT_MULTITHREADED)
        try:
            while not self._stop_ev.is_set():
                try:
                    dev = AudioUtilities.GetSpeakers()
                    try:
                        vol = dev.EndpointVolume
                    except AttributeError:
                        iface = dev.Activate(IAudioEndpointVolume._iid_, CLSCTX_ALL, None)
                        vol = cast(iface, POINTER(IAudioEndpointVolume))
                    self._state.update(
                        vol=int(round(vol.GetMasterVolumeLevelScalar() * 100)),
                        muted=bool(vol.GetMute()),
                    )
                except Exception:
                    pass
                self._stop_ev.wait(0.15)
        finally:
            comtypes.CoUninitialize()

    def run(self) -> None:
        try:
            import comtypes
            from pycaw.callbacks import AudioEndpointVolumeCallback, MMNotificationClient
            from pycaw.pycaw import AudioUtilities
        except Exception:
            try:
                self._run_fallback_poller()
            except Exception:
                pass
            return

        state = self._state
        rebind_ev = self._rebind_ev

        class _VolCallback(AudioEndpointVolumeCallback):
            def on_notify(
                self, new_volume, new_mute, event_context, channels, channel_volumes
            ):
                state.update(
                    vol=max(0, min(100, int(round(float(new_volume) * 100)))),
                    muted=bool(new_mute),
                )

        class _DevCallback(MMNotificationClient):
            def on_default_device_changed(
                self, flow, flow_id, role, role_id, default_device_id
            ):
                if flow == "eRender" and role in ("eConsole", "eMultimedia"):
                    rebind_ev.set()

        comtypes.CoInitializeEx(comtypes.COINIT_MULTITHREADED)
        enumerator = None
        dev_cb = None
        vol_iface = None
        vol_cb = None

        def _unbind_vol() -> None:
            nonlocal vol_iface, vol_cb
            if vol_iface is not None and vol_cb is not None:
                try:
                    vol_iface.UnregisterControlChangeNotify(vol_cb)
                except Exception:
                    pass
            vol_iface = None
            vol_cb = None

        def _bind_vol() -> bool:
            nonlocal vol_iface, vol_cb
            _unbind_vol()
            try:
                dev = AudioUtilities.GetSpeakers()
                if dev is None:
                    return False
                vol = dev.EndpointVolume
                cb = _VolCallback()
                vol.RegisterControlChangeNotify(cb)
                vol_iface = vol
                vol_cb = cb
                state.update(
                    vol=max(0, min(100, int(round(vol.GetMasterVolumeLevelScalar() * 100)))),
                    muted=bool(vol.GetMute()),
                )
                return True
            except Exception:
                return False

        try:
            try:
                enumerator = AudioUtilities.GetDeviceEnumerator()
                dev_cb = _DevCallback()
                enumerator.RegisterEndpointNotificationCallback(dev_cb)
            except Exception:
                enumerator = None
                dev_cb = None

            bound = _bind_vol()
            while not self._stop_ev.is_set():
                if not bound:
                    self._stop_ev.wait(2.0)
                    bound = _bind_vol()
                    continue
                if rebind_ev.wait(timeout=1.0):
                    rebind_ev.clear()
                    # Brief settle so Windows finishes switching default endpoint
                    self._stop_ev.wait(0.15)
                    bound = _bind_vol()
        finally:
            _unbind_vol()
            if enumerator is not None and dev_cb is not None:
                try:
                    enumerator.UnregisterEndpointNotificationCallback(dev_cb)
                except Exception:
                    pass
            comtypes.CoUninitialize()


# ---------------- macOS / Linux pollers ----------------
def get_media_macos() -> dict[str, Any]:
    data: dict[str, Any] = {"title": "", "artist": "", "playing": False}
    if shutil.which("nowplaying-cli"):
        title = _run(["nowplaying-cli", "get", "title"])
        artist = _run(["nowplaying-cli", "get", "artist"])
        rate = _run(["nowplaying-cli", "get", "playbackRate"])
        if title and title != "null":
            data["title"] = title
            data["artist"] = "" if artist == "null" else artist
            data["playing"] = rate not in ("", "0", "null")
    vol_out = _run(["osascript", "-e", "output volume of (get volume settings)"])
    mute_out = _run(["osascript", "-e", "output muted of (get volume settings)"])
    if vol_out.isdigit():
        data["vol"] = int(vol_out)
    if mute_out in ("true", "false"):
        data["muted"] = mute_out == "true"
    return data


def get_media_linux() -> dict[str, Any]:
    data: dict[str, Any] = {"title": "", "artist": "", "playing": False}
    if shutil.which("playerctl"):
        title = _run(["playerctl", "metadata", "title"])
        artist = _run(["playerctl", "metadata", "artist"])
        status = _run(["playerctl", "status"])
        if title:
            data["title"] = title
            data["artist"] = artist
            data["playing"] = status.lower() == "playing"
    if shutil.which("pactl"):
        v = _run(["pactl", "get-sink-volume", "@DEFAULT_SINK@"])
        m = _run(["pactl", "get-sink-mute", "@DEFAULT_SINK@"])
        for tok in v.split():
            if tok.endswith("%") and tok[:-1].isdigit():
                data["vol"] = int(tok[:-1])
                break
        if "yes" in m.lower():
            data["muted"] = True
        elif "no" in m.lower():
            data["muted"] = False
    return data


def _pack_rgba_alpha_4bpp(rgba_bytes: bytes, w: int, h: int) -> str:
    """Pack RGBA/BGRA alpha channel (byte 3 of each 4-byte pixel) into 4-bpp base64."""
    import base64

    out = bytearray((w // 2) * h)
    oi = 0
    stride = w * 4
    for row in range(h):
        base = row * stride
        for col in range(0, w, 2):
            a0 = rgba_bytes[base + col * 4 + 3] // 17
            a1 = rgba_bytes[base + (col + 1) * 4 + 3] // 17
            out[oi] = (a0 << 4) | a1
            oi += 1
    return base64.b64encode(out).decode("ascii")


def _render_strip_macos(text: str, max_w: int, h: int, font_size: float, bold: bool) -> dict[str, Any] | None:
    """Render native-shaped text on macOS using built-in AppKit/CoreText via JXA (zero installs)."""
    jxa = r"""
ObjC.import('AppKit'); ObjC.import('Foundation');
function run(argv) {
  var txt = argv[0], maxW = parseInt(argv[1]), h = parseInt(argv[2]), sz = parseFloat(argv[3]), bold = argv[4] === '1';
  var font = bold ? $.NSFont.boldSystemFontOfSize(sz) : $.NSFont.systemFontOfSize(sz);
  var style = $.NSMutableParagraphStyle.alloc.init;
  style.lineBreakMode = $.NSLineBreakByTruncatingTail;
  var attrs = $.NSDictionary.dictionaryWithObjectsForKeys(
    [font, $.NSColor.whiteColor, style],
    [$.NSFontAttributeName, $.NSForegroundColorAttributeName, $.NSParagraphStyleAttributeName]
  );
  var ns = $(txt);
  var szBox = ns.sizeWithAttributes(attrs);
  var w = Math.min(maxW, Math.max(8, Math.ceil(szBox.width) + 4));
  if (w % 2 === 1) w += 1;
  if (w > maxW) w = maxW - (maxW % 2);
  var rep = $.NSBitmapImageRep.alloc.initWithBitmapDataPlanesPixelsWidePixelsHighBitsPerSampleSamplesPerPixelHasAlphaIsPlanarColorSpaceNameBytesPerRowBitsPerPixel(
    null, w, h, 8, 4, true, false, $.NSCalibratedRGBColorSpace, w * 4, 32
  );
  var ctx = $.NSGraphicsContext.graphicsContextWithBitmapImageRep(rep);
  $.NSGraphicsContext.saveGraphicsState;
  $.NSGraphicsContext.setCurrentContext(ctx);
  var y = Math.max(0, (h - szBox.height) / 2.0);
  ns.drawInRectWithAttributes($.NSMakeRect(2, y, w - 4, h), attrs);
  ctx.flushGraphics;
  $.NSGraphicsContext.restoreGraphicsState;
  var png = rep.representationUsingTypeProperties($.NSBitmapImageFileTypePNG, $({}));
  return JSON.stringify({w: w, h: h, png: png.base64EncodedStringWithOptions(0).js});
}
"""
    out = _run(
        ["osascript", "-l", "JavaScript", "-e", jxa, text, str(max_w), str(h), str(font_size), "1" if bold else "0"],
        timeout=3.0,
    )
    if not out:
        return None
    try:
        import base64, io
        from PIL import Image  # optional; if Pillow present convert PNG -> 4bpp

        info = json.loads(out)
        im = Image.open(io.BytesIO(base64.b64decode(info["png"]))).convert("RGBA")
        w, hh = im.size
        if w % 2 == 1:
            im = im.crop((0, 0, w - 1, hh))
            w -= 1
        return {"w": w, "h": hh, "b64": _pack_rgba_alpha_4bpp(im.tobytes(), w, hh)}
    except Exception:
        return None


def _render_strip_linux(text: str, max_w: int, h: int, font_size: float, bold: bool) -> dict[str, Any] | None:
    """Render native-shaped text on Linux via PangoCairo (HarfBuzz), if installed."""
    try:
        import cairo  # type: ignore
        import gi  # type: ignore

        gi.require_version("Pango", "1.0")
        gi.require_version("PangoCairo", "1.0")
        from gi.repository import Pango, PangoCairo  # type: ignore

        tmp_surf = cairo.ImageSurface(cairo.FORMAT_ARGB32, max_w, h)
        ctx = cairo.Context(tmp_surf)
        layout = PangoCairo.create_layout(ctx)
        weight = "Bold" if bold else "Regular"
        layout.set_font_description(Pango.FontDescription(f"Sans {weight} {int(font_size * 0.78)}"))
        layout.set_width((max_w - 4) * Pango.SCALE)
        layout.set_ellipsize(Pango.EllipsizeMode.END)
        layout.set_single_paragraph_mode(True)
        layout.set_text(text, -1)
        pw, ph = layout.get_pixel_size()
        w = min(max_w, max(8, pw + 4))
        if w % 2 == 1:
            w += 1
        if w > max_w:
            w = max_w - (max_w % 2)
        if (w // 2) * h > 4096:
            return None

        surf = cairo.ImageSurface(cairo.FORMAT_ARGB32, w, h)
        c2 = cairo.Context(surf)
        c2.set_source_rgba(1.0, 1.0, 1.0, 1.0)
        c2.move_to(2.0, max(0.0, (h - ph) / 2.0))
        PangoCairo.show_layout(c2, layout)
        surf.flush()
        raw = bytes(surf.get_data())
        return {"w": w, "h": h, "b64": _pack_rgba_alpha_4bpp(raw, w, h)}
    except Exception:
        return None


def _render_native_strips_posix(title: str, artist: str, is_mac: bool) -> dict[int, dict[str, Any]]:
    fn = _render_strip_macos if is_mac else _render_strip_linux
    imgs: dict[int, dict[str, Any]] = {}
    if _has_native_non_ascii(title):
        r0 = fn(title, 276, 28, 18.0, True)
        if r0:
            imgs[0] = r0
        r2 = fn(title, 184, 20, 13.5, True)
        if r2:
            imgs[2] = r2
    if _has_native_non_ascii(artist):
        r1 = fn(artist, 220, 22, 14.0, False)
        if r1:
            imgs[1] = r1
        r3 = fn(artist, 184, 18, 12.0, False)
        if r3:
            imgs[3] = r3
    return imgs


class PosixPollWorker(threading.Thread):
    def __init__(self, state: SharedMediaState, stop_ev: threading.Event) -> None:
        super().__init__(name="posix-media-worker", daemon=True)
        self._state = state
        self._stop_ev = stop_ev

    def run(self) -> None:
        is_mac = platform.system() == "Darwin"
        last_ta = ("", "")
        cached_imgs: dict[int, dict[str, Any]] = {}
        while not self._stop_ev.is_set():
            data = get_media_macos() if is_mac else get_media_linux()
            ta = (str(data.get("title", "")), str(data.get("artist", "")))
            if ta != last_ta:
                cached_imgs = _render_native_strips_posix(ta[0], ta[1], is_mac)
                last_ta = ta
            self._state.update(imgs=cached_imgs, **data)
            self._stop_ev.wait(POLL_INTERVAL_S)


def _write_cdc_paced(ser: serial.Serial, line_bytes: bytes) -> None:
    """Write CDC JSON line cleanly; pace large native-script strips in 512 B chunks."""
    if len(line_bytes) <= 512:
        ser.write(line_bytes)
        ser.flush()
        return
    for i in range(0, len(line_bytes), 512):
        ser.write(line_bytes[i : i + 512])
        ser.flush()
        time.sleep(0.003)


def main() -> None:
    if not acquire_single_instance_lock():
        print("HaloDial Media Bridge is already running — exiting duplicate instance.")
        return

    print(f"HaloDial Media Bridge starting on {platform.system()}...")
    state = SharedMediaState()
    stop_ev = threading.Event()

    if platform.system() == "Windows":
        WindowsAudioMonitor(state, stop_ev).start()
        WindowsMediaWorker(state, stop_ev).start()
    else:
        PosixPollWorker(state, stop_ev).start()

    last_payload = ""
    last_img_sig = ""
    ser: serial.Serial | None = None

    try:
        while True:
            try:
                if ser is None or not ser.is_open:
                    port = sys.argv[1] if len(sys.argv) > 1 else find_halodial_port()
                    if not port:
                        time.sleep(2.0)
                        continue
                    ser = serial.Serial(port, 115200, timeout=1, write_timeout=2)
                    print(f"Connected to HaloDial on {port}")
                    last_payload = ""
                    last_img_sig = ""
                    state.changed.set()

                # Wake instantly on Core Audio / media push events; check port health periodically
                state.changed.wait(timeout=1.0)
                state.changed.clear()

                raw_data, imgs = state.snapshot()
                raw_title = str(raw_data.get("title", "")).strip()
                raw_artist = str(raw_data.get("artist", "")).strip()

                out_data = dict(raw_data)
                out_data["title"] = sanitize_for_dial(raw_title, fallback="Now Playing")
                out_data["artist"] = sanitize_for_dial(raw_artist)
                if raw_title and raw_title != out_data["title"]:
                    out_data["raw_title"] = raw_title
                if raw_artist and raw_artist != out_data["artist"]:
                    out_data["raw_artist"] = raw_artist

                # 1. Always send lightweight metadata/volume JSON FIRST (<1 ms)
                payload = json.dumps(out_data, ensure_ascii=False, separators=(",", ":"))
                if payload != last_payload:
                    _write_cdc_paced(ser, (payload + "\n").encode("utf-8"))
                    print(f"-> {payload}")
                    last_payload = payload

                # 2. Send native-script 4-bpp alpha strips (and explicit clears for empty slots)
                img_sig = json.dumps(imgs, sort_keys=True, separators=(",", ":"))
                if img_sig != last_img_sig:
                    for slot in (0, 1, 2, 3):
                        if slot in imgs:
                            im = imgs[slot]
                            ipkt = json.dumps(
                                {"img": slot, "w": im["w"], "h": im["h"], "b64": im["b64"]},
                                separators=(",", ":"),
                            )
                        else:
                            ipkt = json.dumps(
                                {"img": slot, "w": 0, "h": 0, "b64": ""},
                                separators=(",", ":"),
                            )
                        _write_cdc_paced(ser, (ipkt + "\n").encode("ascii"))
                    last_img_sig = img_sig
            except KeyboardInterrupt:
                break
            except Exception as e:
                print(f"Disconnected ({e}), retrying...")
                if ser:
                    try:
                        ser.close()
                    except Exception:
                        pass
                    ser = None
                time.sleep(2.0)
    finally:
        stop_ev.set()
        if ser:
            try:
                ser.close()
            except Exception:
                pass


if __name__ == "__main__":
    main()
