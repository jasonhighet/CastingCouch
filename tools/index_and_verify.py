import os
import re
import sys
import time
import math
import ctypes
import struct
import sqlite3
from pathlib import Path

SAMPLE_ROOT = Path(r"C:\Users\jason\OneDrive\Music\Samples")
DB_PATH = Path(os.environ.get("LOCALAPPDATA", ".")) / "CastingCouch" / "CastingCouchLibrary.db"

SUPPORTED_EXTS = {".wav", ".aif", ".aiff", ".flac", ".mp3", ".ogg"}
IGNORED_EXTS = {".asd", ".pk", ".xmp", ".txt", ".pdf", ".fst", ".fxb", ".ps1", ".db"}

# Windows Cloud Files / OneDrive attributes
FILE_ATTRIBUTE_OFFLINE = 0x00001000
FILE_ATTRIBUTE_RECALL_ON_OPEN = 0x00040000
FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS = 0x00400000
CLOUD_MASK = FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS

GetFileAttributesW = ctypes.windll.kernel32.GetFileAttributesW
GetFileAttributesW.argtypes = [ctypes.c_wchar_p]
GetFileAttributesW.restype = ctypes.c_uint32
INVALID_FILE_ATTRIBUTES = 0xFFFFFFFF

NOTE_MAP = {
    "C": 0, "C#": 1, "DB": 1,
    "D": 2, "D#": 3, "EB": 3,
    "E": 4,
    "F": 5, "F#": 6, "GB": 6,
    "G": 7, "G#": 8, "AB": 8,
    "A": 9, "A#": 10, "BB": 10,
    "B": 11
}
PITCH_NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]

BPM_EXPLICIT_RE = re.compile(r"(?:^|[_ \-\(\[]|bpm\s*)(\d{2,3})\s*bpm(?:[_ \-\)\]\.]|$)", re.IGNORECASE)
BPM_TOKEN_RE = re.compile(r"(?:^|[_ \-]|BPM)(\d{2,3})(?:[_ \-]|bpm|\.wav|\.aif|$)", re.IGNORECASE)
KEY_MODE_RE = re.compile(r"(?:^|[_ \-\(\[])([A-G][#b]?)\s*(major|maj|minor|min|m)(?:[_ \-\)\]\.]|\.wav|\.aif|$)", re.IGNORECASE)
ROOT_ONLY_RE = re.compile(r"(?:^|[_ \-])([A-G][#b]?)(?:[0-8])?(?:[_ \-]|\.wav|\.aif|$)", re.IGNORECASE)

GRANULARITY_SIG = bytes.fromhex("00 00 f0 41 00 00 82 42 00 00 c8 41")
OVERVIEW_SIG = b"\x00\x13SampleOverViewLevel"


def is_cloud_only(path_str: str) -> bool:
    attrs = GetFileAttributesW(path_str)
    if attrs == INVALID_FILE_ATTRIBUTES:
        return True
    return (attrs & CLOUD_MASK) != 0


def extract_tokens(text: str, bpm, root_pc, mode):
    if bpm is None:
        m = BPM_EXPLICIT_RE.search(text)
        if m:
            val = int(m.group(1))
            if 55 <= val <= 220:
                bpm = float(val)
        if bpm is None:
            for m in BPM_TOKEN_RE.finditer(text):
                raw = m.group(1)
                if len(raw) >= 2 and raw[0] == "0":
                    continue
                val = int(raw)
                if 65 <= val <= 205:
                    bpm = float(val)
                    break

    if root_pc is None or mode is None:
        m = KEY_MODE_RE.search(text)
        if m:
            note_str = m.group(1).upper()
            if note_str in NOTE_MAP:
                root_pc = NOTE_MAP[note_str]
                mode_str = m.group(2).lower()
                mode = "major" if mode_str.startswith("maj") else "minor"

    if root_pc is None:
        for m in ROOT_ONLY_RE.finditer(text):
            note_token = m.group(1)
            full_match = m.group(0)
            if note_token in ("A", "a"):
                if "_" not in full_match and not any(c in full_match for c in "012345678"):
                    continue
            pc = NOTE_MAP.get(note_token.upper())
            if pc is not None:
                root_pc = pc
                break

    return bpm, root_pc, mode


def parse_ableton_asd(asd_path: Path):
    s_path = str(asd_path)
    if not asd_path.is_file() or is_cloud_only(s_path):
        return None
    try:
        data = asd_path.read_bytes()
    except OSError:
        return None
    if len(data) < 256:
        return None

    gran_pos = data.find(GRANULARITY_SIG)
    if gran_pos != -1:
        ov_pos = data.find(OVERVIEW_SIG, gran_pos + 28)
        if ov_pos != -1:
            search_start = max(gran_pos, ov_pos - 220)
            for k in range(search_start, ov_pos - 32):
                arr_len = struct.unpack_from("<I", data, k)[0]
                if 4 <= arr_len <= 16 and k + 4 + arr_len * 4 <= ov_pos:
                    first_bpm = struct.unpack_from("<f", data, k + 4)[0]
                    if math.isfinite(first_bpm) and 45.0 <= first_bpm <= 240.0:
                        consistent = True
                        for m in range(1, arr_len):
                            b = struct.unpack_from("<f", data, k + 4 + m * 4)[0]
                            if not math.isfinite(b) or abs(b - first_bpm) > 5.0:
                                consistent = False
                                break
                        if consistent:
                            return round(float(first_bpm), 2)
    return None


def parse_wav_chunks(wav_path: Path):
    try:
        with open(wav_path, "rb") as f:
            riff = f.read(12)
            if len(riff) < 12 or riff[:4] != b"RIFF" or riff[8:12] != b"WAVE":
                return None
            sr = 0
            ch = 0
            total_frames = 0
            block_align = 0
            bps = 16
            acid_bpm = None
            root_pc = None

            file_size = os.path.getsize(wav_path)
            while True:
                pos = f.tell()
                if pos + 8 > file_size:
                    break
                hdr = f.read(8)
                if len(hdr) < 8:
                    break
                cid = hdr[:4]
                csize = struct.unpack_from("<I", hdr, 4)[0]
                next_pos = pos + 8 + csize + (csize & 1)
                if csize == 0 or next_pos <= pos or next_pos > file_size + 16:
                    break

                if cid == b"fmt " and csize >= 16:
                    fmt_data = f.read(16)
                    _, ch, sr, _, block_align, bps = struct.unpack("<HHIIHH", fmt_data)
                elif cid == b"data":
                    if sr > 0 and block_align > 0:
                        total_frames = csize // block_align
                    elif sr > 0 and bps > 0 and ch > 0:
                        total_frames = csize // ((bps // 8) * ch)
                elif cid == b"acid" and csize >= 24:
                    abuf = f.read(24)
                    if len(abuf) == 24:
                        tflags, rnote = struct.unpack_from("<IH", abuf, 0)
                        tempo = struct.unpack_from("<f", abuf, 20)[0]
                        if math.isfinite(tempo) and 45.0 <= tempo <= 240.0 and (tflags & 1) == 0:
                            acid_bpm = round(float(tempo), 2)
                        if 12 <= rnote <= 127 and (tflags & 2) != 0:
                            root_pc = int(rnote % 12)
                elif cid == b"smpl" and csize >= 36:
                    sbuf = f.read(36)
                    if len(sbuf) == 36 and root_pc is None:
                        unity = struct.unpack_from("<I", sbuf, 12)[0]
                        if 12 <= unity <= 127:
                            root_pc = int(unity % 12)

                f.seek(next_pos)
            if sr > 0 and total_frames > 0:
                return sr, ch, total_frames, acid_bpm, root_pc
    except OSError:
        pass
    return None


def infer_bpm_from_duration(duration_sec: float):
    if duration_sec < 1.30 or duration_sec > 120.0:
        return None
    best_bpm = None
    best_err = 1.0
    for n_bars in (1, 2, 4, 8, 16, 32):
        bpm_calc = (240.0 * n_bars) / duration_sec
        if 70.0 <= bpm_calc <= 180.0:
            nearest = round(bpm_calc)
            rel_err = abs(bpm_calc - nearest) / nearest
            if rel_err <= 0.015 and rel_err < best_err:
                best_err = rel_err
                best_bpm = float(nearest)
    return best_bpm


def classify_sample_type(file_name: str, folder_context: str, duration_sec: float, has_explicit_bpm: bool) -> str:
    combined = (file_name + " " + folder_context).lower()
    if any(k in combined for k in ("loop", "stem", "breaks", "groove", "progression")):
        return "loop"
    if any(k in combined for k in ("oneshot", "one-shot", "one shot", "1shot", "shots", "single hit")):
        return "oneshot"
    if 0.0 < duration_sec < 1.25 and not has_explicit_bpm:
        return "oneshot"
    if not has_explicit_bpm and duration_sec < 2.2:
        if any(k in combined for k in ("kick", "snare", "clap", "hat", "cymbal", "crash", "tom", "rim", "stab", "hit")):
            return "oneshot"
    return "loop"


def main():
    DB_PATH.parent.mkdir(parents=True, exist_ok=True)
    conn = sqlite3.connect(str(DB_PATH))
    conn.executescript("""
        PRAGMA journal_mode = WAL;
        PRAGMA synchronous = NORMAL;

        CREATE TABLE IF NOT EXISTS samples (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            file_path TEXT UNIQUE NOT NULL,
            file_name TEXT NOT NULL,
            parent_folder TEXT NOT NULL,
            genre_folder TEXT NOT NULL DEFAULT '',
            root_pitch_class INTEGER,
            mode TEXT,
            bpm REAL,
            sample_type TEXT NOT NULL DEFAULT 'loop',
            metadata_source TEXT NOT NULL DEFAULT 'UNKNOWN',
            duration_sec REAL NOT NULL,
            sample_rate INTEGER NOT NULL,
            channels INTEGER NOT NULL,
            mtime INTEGER NOT NULL,
            file_size INTEGER NOT NULL DEFAULT 0
        );

        CREATE VIRTUAL TABLE IF NOT EXISTS sample_fts USING fts5(
            file_name,
            parent_folder,
            genre_folder,
            content='samples',
            content_rowid='id',
            tokenize='unicode61 remove_diacritics 2'
        );

        CREATE TRIGGER IF NOT EXISTS samples_ai AFTER INSERT ON samples BEGIN
            INSERT INTO sample_fts(rowid, file_name, parent_folder, genre_folder)
            VALUES (new.id, new.file_name, new.parent_folder, new.genre_folder);
        END;

        CREATE TRIGGER IF NOT EXISTS samples_ad AFTER DELETE ON samples BEGIN
            INSERT INTO sample_fts(sample_fts, rowid, file_name, parent_folder, genre_folder)
            VALUES ('delete', old.id, old.file_name, old.parent_folder, old.genre_folder);
        END;

        CREATE TRIGGER IF NOT EXISTS samples_au AFTER UPDATE ON samples BEGIN
            INSERT INTO sample_fts(sample_fts, rowid, file_name, parent_folder, genre_folder)
            VALUES ('delete', old.id, old.file_name, old.parent_folder, old.genre_folder);
            INSERT INTO sample_fts(rowid, file_name, parent_folder, genre_folder)
            VALUES (new.id, new.file_name, new.parent_folder, new.genre_folder);
        END;

        CREATE INDEX IF NOT EXISTS idx_samples_harmonic ON samples(root_pitch_class, mode);
        CREATE INDEX IF NOT EXISTS idx_samples_bpm ON samples(bpm);
        CREATE INDEX IF NOT EXISTS idx_samples_genre ON samples(genre_folder);
        CREATE INDEX IF NOT EXISTS idx_samples_type ON samples(sample_type);
    """)

    t0 = time.perf_counter()
    existing_paths = {r[0] for r in conn.execute("SELECT file_path FROM samples").fetchall()}
    print(f"Loaded {len(existing_paths)} already-indexed paths from DB")
    discovered = 0
    cloud_skipped = 0
    indexed = len(existing_paths)
    source_counts = {"REGEX": 0, "ASD": 0, "HEADER": 0, "INFERRED": 0, "UNKNOWN": 0}
    batch = []

    for root, dirs, files in os.walk(SAMPLE_ROOT):
        dirs[:] = [d for d in dirs if not d.startswith(".") and d.lower() not in ("ableton folder info", "ableton project info")]
        root_path = Path(root)
        try:
            rel_parts = root_path.relative_to(SAMPLE_ROOT).parts
            genre_folder = rel_parts[0] if rel_parts else "Root"
        except ValueError:
            genre_folder = root_path.name

        parent_folder = root_path.name
        grand_parent = root_path.parent.name if root_path.parent != SAMPLE_ROOT else ""
        parent_context = f"{parent_folder} {grand_parent}".strip()

        for fname in files:
            ext = os.path.splitext(fname)[1].lower()
            if ext in IGNORED_EXTS or ext not in SUPPORTED_EXTS:
                continue
            discovered += 1
            fpath = root_path / fname
            fpath_str = str(fpath)
            if fpath_str in existing_paths:
                continue

            if is_cloud_only(fpath_str):
                cloud_skipped += 1
                continue

            try:
                st = fpath.stat()
            except OSError:
                continue

            sr, ch, total_frames, header_bpm, header_root = 44100, 2, 0, None, None
            if ext == ".wav":
                wav_info = parse_wav_chunks(fpath)
                if wav_info:
                    sr, ch, total_frames, header_bpm, header_root = wav_info

            if total_frames <= 0:
                # Approximate for non-wav if needed
                if st.st_size > 1024:
                    total_frames = max(4410, st.st_size // 4)
                else:
                    continue

            duration_sec = total_frames / float(sr)

            stem = os.path.splitext(fname)[0]
            bpm, root_pc, mode = extract_tokens(stem, None, None, None)
            if bpm is None or root_pc is None:
                bpm, root_pc, mode = extract_tokens(parent_context, bpm, root_pc, mode)

            source = "REGEX" if (bpm is not None or root_pc is not None) else "UNKNOWN"
            has_explicit_bpm = bpm is not None

            if bpm is None:
                asd_bpm = parse_ableton_asd(Path(fpath_str + ".asd"))
                if asd_bpm is not None:
                    bpm = asd_bpm
                    has_explicit_bpm = True
                    if source == "UNKNOWN":
                        source = "ASD"

            if bpm is None and header_bpm is not None:
                bpm = header_bpm
                has_explicit_bpm = True
                if source == "UNKNOWN":
                    source = "HEADER"

            if root_pc is None and header_root is not None:
                root_pc = header_root
                if source == "UNKNOWN":
                    source = "HEADER"

            stype = classify_sample_type(fname, parent_context, duration_sec, has_explicit_bpm)

            if bpm is None and stype == "loop":
                inf_bpm = infer_bpm_from_duration(duration_sec)
                if inf_bpm is not None:
                    bpm = inf_bpm
                    if source == "UNKNOWN":
                        source = "INFERRED"

            source_counts[source] += 1
            indexed += 1

            batch.append((
                fpath_str, fname, parent_folder, genre_folder,
                root_pc, mode, bpm, stype, source,
                duration_sec, sr, ch, int(st.st_mtime * 1000), st.st_size
            ))

            if len(batch) >= 500:
                conn.executemany("""
                    INSERT INTO samples (
                        file_path, file_name, parent_folder, genre_folder,
                        root_pitch_class, mode, bpm, sample_type, metadata_source,
                        duration_sec, sample_rate, channels, mtime, file_size
                    ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
                    ON CONFLICT(file_path) DO UPDATE SET
                        root_pitch_class=excluded.root_pitch_class,
                        mode=excluded.mode,
                        bpm=excluded.bpm,
                        sample_type=excluded.sample_type,
                        metadata_source=excluded.metadata_source,
                        duration_sec=excluded.duration_sec,
                        mtime=excluded.mtime,
                        file_size=excluded.file_size;
                """, batch)
                conn.commit()
                batch.clear()

    if batch:
        conn.executemany("""
            INSERT INTO samples (
                file_path, file_name, parent_folder, genre_folder,
                root_pitch_class, mode, bpm, sample_type, metadata_source,
                duration_sec, sample_rate, channels, mtime, file_size
            ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
            ON CONFLICT(file_path) DO UPDATE SET
                root_pitch_class=excluded.root_pitch_class,
                mode=excluded.mode,
                bpm=excluded.bpm,
                sample_type=excluded.sample_type,
                metadata_source=excluded.metadata_source,
                duration_sec=excluded.duration_sec,
                mtime=excluded.mtime,
                file_size=excluded.file_size;
        """, batch)
        conn.commit()

    elapsed = time.perf_counter() - t0
    print(f"Scan finished in {elapsed:.2f}s | Discovered: {discovered} | Local Indexed: {indexed} | Cloud-only skipped: {cloud_skipped}")
    print("Metadata sources:", source_counts)

    # Run a test query: Target = D minor (root=2, mode='minor'), Tolerance = +/- 2 st
    cur = conn.cursor()
    cur.execute("""
        SELECT file_name, genre_folder, root_pitch_class, mode, bpm, sample_type, metadata_source
        FROM samples
        WHERE root_pitch_class IS NOT NULL
        LIMIT 25
    """)
    rows = cur.fetchall()
    print("\nSample Tagged Records in SQLite DB:")
    for r in rows[:15]:
        fn, gf, rpc, md, b, st, src = r
        kstr = f"{PITCH_NAMES[rpc]} {md or ''}".strip()
        bstr = f"{b:.1f}" if b else "--"
        print(f"  [{gf}] {fn} -> Key: {kstr}, BPM: {bstr}, Type: {st}, Src: {src}")

    conn.close()


if __name__ == "__main__":
    main()
