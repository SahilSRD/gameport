#!/usr/bin/env python3
"""
extract_sound.py - Prince of Persia: The Forgotten Sands (PSP) sound package extractor.

Extracts ATRAC3 audio from the SOUND package container used by
    PSP_GAME/USRDIR/sound/bin/PSP/Packages/*.{spk,pk,lspk,lpk,bao}
and decodes it to PCM WAV using ffmpeg.

Container format (reverse engineered, see analysis/sound_format.md):

  Package file (0x40 byte header + record table + record chain + link trailer)

    0x00  4  magic 01 22 00 1e
    0x04  4  u32   record table size in bytes (= 8 * record count)
    0x08  4  u32   absolute file offset where the record chain ends
    0x0c  4  u32   zero
    0x10 16  GUID A (per package)
    0x20 16  GUID B (per package)
    0x30 16  GUID C (constant in most packages, per package in some)
    0x40  ..  record table: record_count * (u32 id, u32 size)

  Record (0x28 byte header + payload), laid out contiguously

    +0x00  4  magic 02 22 00 1e
    +0x04  4  u32   header size (0x28)
    +0x08 16  GUID (per record)
    +0x18  4  u32   zero
    +0x1c  4  u32   zero
    +0x20  4  u32   flags; byte +0x23 is the record kind
    +0x24  4  u32   2
    +0x28  .. payload

  Record kinds
    0x10 / 0x20  small metadata records (reference other record ids)
    0x30        raw blob; may start with a RIFF/WAVE stream
    0x50        RIFF/WAVE stream, or a "09 00 10 00" interleaved container
    0x70        float blob

  "09 00 10 00" container: two ATRAC3 streams interleaved in fixed size blocks.
  See split_container() below.

  Trailer (cross package link table) after the record chain
    u32 entry_count, u32 name_blob_len, name blob (NUL separated file names),
    entry_count * 16 bytes (u32 record_id, u32 name_blob_offset,
                           u32 src_offset, u32 src_size), 8 zero bytes.

    `name_blob_offset` is a BYTE OFFSET into the name blob, not an index.
    Each entry points at a record that lives in a *different* package:
    reading the named sibling file at `src_offset` yields the record magic
    `02 22 00 1e` with a matching record id and record size.

There is NO encryption: the payloads are plain ATRAC3 inside RIFF/WAVE.

Usage
    extract_sound.py PACKAGES_DIR -o out/
    extract_sound.py one.spk one.pk -o out/ --dry-run
"""

from __future__ import annotations

import argparse
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor

# --------------------------------------------------------------------------
# constants
# --------------------------------------------------------------------------

FILE_MAGIC = bytes.fromhex("0122001e")     # package file header
REC_MAGIC = bytes.fromhex("0222001e")      # record header
CONTAINER_MAGIC = bytes.fromhex("09001000")  # interleaved 2 stream container

FILE_HEADER_SIZE = 0x40
REC_HEADER_SIZE = 0x28
CONTAINER_HEADER_SIZE = 0x64

WAVE_FORMAT_ATRAC3 = 0x0270

PACKAGE_EXTS = (".spk", ".pk", ".lspk", ".lpk", ".bao")

# record kind byte (record header +0x23)
KIND_METADATA_A = 0x10
KIND_METADATA_B = 0x20
KIND_RAW = 0x30
KIND_STREAM = 0x50
KIND_FLOAT = 0x70


class ExtractError(Exception):
    """Raised for a recoverable, per package failure."""


# --------------------------------------------------------------------------
# small binary helpers
# --------------------------------------------------------------------------

def u32(buf: bytes, off: int) -> int:
    return struct.unpack_from("<I", buf, off)[0]


def u16(buf: bytes, off: int) -> int:
    return struct.unpack_from("<H", buf, off)[0]


def riff_chunks(blob: bytes):
    """Yield (chunk_id, payload_offset, payload_size) for a RIFF/WAVE blob."""
    if len(blob) < 12 or blob[0:4] != b"RIFF" or blob[8:12] != b"WAVE":
        return
    pos = 12
    while pos + 8 <= len(blob):
        cid = blob[pos:pos + 4]
        size = u32(blob, pos + 4)
        body = pos + 8
        yield cid, body, size
        pos = body + size + (size & 1)


def wave_info(blob: bytes):
    """Parse a RIFF/WAVE blob.  Returns a dict or None when it is not WAVE."""
    if len(blob) < 12 or blob[0:4] != b"RIFF" or blob[8:12] != b"WAVE":
        return None
    info = {
        "riff_size": u32(blob, 4) + 8,
        "codec": None,
        "sample_rate": None,
        "channels": None,
        "bits_per_sample": None,
        "block_align": None,
        "avg_bytes_per_sec": None,
        "fact_samples": None,
        "data_size": None,
        "chunks": [],
    }
    for cid, off, size in riff_chunks(blob):
        info["chunks"].append(cid.decode("latin1"))
        if cid == b"fmt " and size >= 16 and off + 16 <= len(blob):
            tag, ch, rate, byterate, align, bits = struct.unpack_from(
                "<HHIIHH", blob, off)
            info["codec"] = "atrac3" if tag == WAVE_FORMAT_ATRAC3 else "0x%04x" % tag
            info["format_tag"] = tag
            info["channels"] = ch
            info["sample_rate"] = rate
            info["avg_bytes_per_sec"] = byterate
            info["block_align"] = align
            info["bits_per_sample"] = bits
        elif cid == b"fact" and size >= 4 and off + 4 <= len(blob):
            info["fact_samples"] = u32(blob, off)
        elif cid == b"data":
            info["data_size"] = size
    if info["codec"] is None:
        return None
    return info


def pcm_wav_info(path: str):
    """Parse a decoded PCM WAV file written by ffmpeg.  Returns a dict."""
    with open(path, "rb") as fh:
        blob = fh.read(1 << 20)
    if len(blob) < 12 or blob[0:4] != b"RIFF":
        return None
    info = {"sample_rate": None, "channels": None, "bits_per_sample": None,
            "samples": None, "duration": None, "data_size": None}
    for cid, off, size in riff_chunks(blob):
        if cid == b"fmt " and size >= 16 and off + 16 <= len(blob):
            _, ch, rate, _, _, bits = struct.unpack_from("<HHIIHH", blob, off)
            info["channels"] = ch
            info["sample_rate"] = rate
            info["bits_per_sample"] = bits
        elif cid == b"data":
            info["data_size"] = size
    if info["channels"] and info["bits_per_sample"]:
        info["samples"] = info["data_size"] // (info["channels"] *
                                                (info["bits_per_sample"] // 8))
    if info["samples"] and info["sample_rate"]:
        info["duration"] = info["samples"] / float(info["sample_rate"])
    return info


# --------------------------------------------------------------------------
# container parsing
# --------------------------------------------------------------------------

class Package:
    """A parsed .spk/.pk/.lspk/.lpk package."""

    def __init__(self, path: str, data: bytes):
        self.path = path
        self.data = data
        self.size = len(data)
        self.records = []          # list of dicts
        self.trailer = None
        self._parse()

    def _parse(self):
        d = self.data
        if len(d) < FILE_HEADER_SIZE:
            raise ExtractError("file too small (%d bytes)" % len(d))
        if d[0:4] != FILE_MAGIC:
            raise ExtractError("bad file magic %s (expected %s)" %
                               (d[0:4].hex(), FILE_MAGIC.hex()))
        self.table_size = u32(d, 4)
        self.chain_end = u32(d, 8)
        self.guid_a = d[0x10:0x20].hex()
        self.guid_b = d[0x20:0x30].hex()
        self.guid_c = d[0x30:0x40].hex()
        self.zero_0c = u32(d, 0x0c)

        if self.table_size % 8:
            raise ExtractError("record table size %d is not a multiple of 8" %
                               self.table_size)
        count = self.table_size // 8
        table_off = FILE_HEADER_SIZE
        if table_off + self.table_size > len(d):
            raise ExtractError("record table runs past end of file")

        entries = []
        for i in range(count):
            rid = u32(d, table_off + i * 8)
            rsz = u32(d, table_off + i * 8 + 4)
            entries.append((rid, rsz))

        off = table_off + self.table_size
        for i, (rid, rsz) in enumerate(entries):
            if off + REC_HEADER_SIZE > len(d):
                raise ExtractError("record %d header runs past end of file" % i)
            if d[off:off + 4] != REC_MAGIC:
                raise ExtractError("record %d has bad magic %s" %
                                   (i, d[off:off + 4].hex()))
            hdr_size = u32(d, off + 4)
            if hdr_size != REC_HEADER_SIZE:
                raise ExtractError("record %d has unexpected header size %d" %
                                   (i, hdr_size))
            if rsz < REC_HEADER_SIZE:
                raise ExtractError("record %d has size %d < header size" % (i, rsz))
            if off + rsz > len(d):
                raise ExtractError("record %d runs past end of file" % i)
            kind = d[off + 0x23]
            payload = d[off + REC_HEADER_SIZE:off + rsz]
            self.records.append({
                "index": i,
                "id": rid,
                "size": rsz,
                "offset": off,
                "kind": kind,
                "guid": d[off + 8:off + 0x18].hex(),
                "payload": payload,
            })
            off += rsz

        if off != self.chain_end:
            raise ExtractError("record chain ends at 0x%x but header says 0x%x" %
                               (off, self.chain_end))
        self.trailer = parse_trailer(d, off)

    # -- convenience ------------------------------------------------------
    def audio_records(self):
        """Records that carry decodable audio."""
        out = []
        for rec in self.records:
            payload = rec["payload"]
            if payload[:4] == b"RIFF":
                out.append((rec, "riff"))
            elif payload[:4] == CONTAINER_MAGIC:
                out.append((rec, "container"))
        return out


def parse_trailer(d: bytes, off: int):
    """
    Parse the cross package link table that follows the record chain.

    Layout:

        u32  entry_count
        u32  name_blob_len
        char name_blob[name_blob_len]   NUL separated source package filenames
        { u32 record_id, u32 name_blob_offset,
          u32 src_offset, u32 src_size } entry_count
        8 zero bytes

    `name_blob_offset` is a BYTE OFFSET into the name blob, not an index
    into a list of names.  A name is read from that byte offset up to the
    next NUL.  (Verified over the whole corpus: with byte-offset semantics
    every one of the 3288 trailer entries resolves to an existing sibling
    package whose bytes at `src_offset` are exactly the record magic
    `02 22 00 1e`, with a matching record id and record size.)
    """
    t = d[off:]
    if len(t) < 8:
        return None
    n = u32(t, 0)
    blob_len = u32(t, 4)
    if len(t) < 8 + blob_len + 16 * n + 8:
        return None
    blob = t[8:8 + blob_len]
    base = 8 + blob_len
    entries = []
    for i in range(n):
        rec_id, name_off, src_off, src_size = struct.unpack_from(
            "<4I", t, base + i * 16)
        source = None
        if name_off < blob_len:
            end = blob.find(b"\x00", name_off)
            if end < 0:
                end = blob_len
            if end > name_off:
                source = blob[name_off:end].decode("latin1")
        entries.append({
            "record_id": rec_id,
            "name_offset": name_off,
            "source_file": source,
            "source_offset": src_off,
            "source_size": src_size,
        })
    names = []
    for e in entries:
        if e["source_file"] and e["source_file"] not in names:
            names.append(e["source_file"])
    return {"entry_count": n, "name_blob_len": blob_len, "names": names,
            "entries": entries}


def parse_bao(data: bytes):
    """
    Parse a .bao package index file.

    A .bao is a single record (record magic at offset 0) whose payload is a
    'PACKAGE' index describing the other packages of a bank.  It carries no
    audio, so nothing is extracted from it.
    """
    if len(data) < REC_HEADER_SIZE or data[0:4] != REC_MAGIC:
        raise ExtractError("bad .bao magic %s" % data[0:4].hex())
    hdr_size = u32(data, 4)
    if hdr_size != REC_HEADER_SIZE:
        raise ExtractError("unexpected .bao header size %d" % hdr_size)
    payload = data[REC_HEADER_SIZE:]
    marker = payload.find(b"PACKAGE")
    index = {
        "kind": data[0x23],
        "guid": data[8:0x18].hex(),
        "size": len(data),
        "has_package_marker": marker >= 0,
        "payload_size": len(payload),
    }
    # 24 byte index entries: u32 index, u32 zero, u32 zero,
    #                       u32 0x1000, u32 0x1000, u32 value
    entries = []
    pos = 0
    while pos + 24 <= len(payload):
        a, b, c, d, e, f = struct.unpack_from("<6I", payload, pos)
        if a == 0 and b == 0 and c == 0 and d == 0 and e == 0 and f == 0:
            pos += 4
            continue
        entries.append({"index": a, "flags": d, "value": f})
        pos += 24
    index["entry_count"] = len(entries)
    return index


def split_container(payload: bytes):
    """
    Split a '09 00 10 00' container into its two interleaved streams.

    Header (0x64 bytes):
        +0x00 u32 magic 0x00100009
        +0x04 u32 zero
        +0x08 u32 stream count (2)
        +0x0c u32 block count
        +0x10 u32 descriptor size (16)
        +0x14 u32 8
        +0x18 u32 block size (0xb6)
        +0x1c u32 size of stream 0
        +0x20 u32 size of stream 1
        +0x24 .. zero padding up to +0x64

    Then block_count blocks of block_size bytes.  Every block starts with a
    16 byte descriptor:
        u32 kind (3)
        u32 size of the *next* block (0 on the final block)
        u32 bytes of stream 0 carried by this block
        u32 bytes of stream 1 carried by this block
    followed by (stream0_bytes + stream1_bytes) bytes of payload; the first
    stream0_bytes belong to stream 0, the rest to stream 1.

    Each reconstructed stream is a complete RIFF/WAVE/ATRAC3 file.
    """
    if len(payload) < CONTAINER_HEADER_SIZE:
        raise ExtractError("container shorter than its header")
    magic = u32(payload, 0)
    if magic != 0x00100009:
        raise ExtractError("bad container magic 0x%08x" % magic)
    nstreams = u32(payload, 0x08)
    nblocks = u32(payload, 0x0c)
    desc_size = u32(payload, 0x10)
    block_size = u32(payload, 0x18)
    sizes = [u32(payload, 0x1c), u32(payload, 0x20)]
    if nstreams != 2:
        raise ExtractError("unsupported container stream count %d" % nstreams)
    if desc_size != 16:
        raise ExtractError("unsupported container descriptor size %d" % desc_size)

    streams = [bytearray(), bytearray()]
    off = CONTAINER_HEADER_SIZE
    seen = 0
    while off + desc_size <= len(payload):
        kind, next_size, len0, len1 = struct.unpack_from("<4I", payload, off)
        if kind != 3:
            raise ExtractError("unexpected container block kind %d" % kind)
        body = off + desc_size
        nbody = len0 + len1
        if body + nbody > len(payload):
            raise ExtractError("container block %d runs past end of payload" % seen)
        streams[0] += payload[body:body + len0]
        streams[1] += payload[body + len0:body + nbody]
        seen += 1
        off = body + nbody
        if next_size == 0:
            break
    if seen != nblocks:
        raise ExtractError("container declares %d blocks but %d were found" %
                           (nblocks, seen))
    for i, s in enumerate(streams):
        if len(s) != sizes[i]:
            raise ExtractError("container stream %d is %d bytes, header says %d" %
                               (i, len(s), sizes[i]))
    return bytes(streams[0]), bytes(streams[1])


# --------------------------------------------------------------------------
# decoding
# --------------------------------------------------------------------------

def ffmpeg_binary() -> str:
    exe = shutil.which("ffmpeg")
    if not exe:
        raise ExtractError("ffmpeg not found in PATH")
    return exe


def decode_atrac3(ffmpeg: str, riff_blob: bytes, out_path: str):
    """Decode a RIFF/WAVE ATRAC3 blob to a 16 bit PCM WAV file."""
    tmpdir = tempfile.mkdtemp(prefix="spk_")
    try:
        src = os.path.join(tmpdir, "in.wav")
        with open(src, "wb") as fh:
            fh.write(riff_blob)
        cmd = [ffmpeg, "-y", "-v", "error", "-i", src,
               "-c:a", "pcm_s16le", "-f", "wav", out_path]
        proc = subprocess.run(cmd, capture_output=True, text=True)
        if proc.returncode != 0:
            msg = (proc.stderr or "").strip().splitlines()
            raise ExtractError("ffmpeg failed: %s" %
                               (msg[-1] if msg else "exit %d" % proc.returncode))
        err = (proc.stderr or "").strip()
        if err:
            return err
        return None
    finally:
        shutil.rmtree(tmpdir, ignore_errors=True)


# --------------------------------------------------------------------------
# extraction driver
# --------------------------------------------------------------------------

def safe_name(rel_path: str) -> str:
    base = os.path.splitext(rel_path)[0]
    return base.replace(os.sep, "__").replace("/", "__")


def find_packages(root: str):
    """Return (abs_path, rel_path) for every package file under root."""
    if os.path.isfile(root):
        return [(os.path.abspath(root), os.path.basename(root))]
    found = []
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames.sort()
        for name in sorted(filenames):
            if name.lower().endswith(PACKAGE_EXTS):
                full = os.path.join(dirpath, name)
                rel = os.path.relpath(full, root)
                found.append((os.path.abspath(full), rel))
    return found


def process_package(path: str, rel: str, out_dir: str, args, ffmpeg):
    """Parse one package and extract its audio.  Returns (pkg_entry, streams)."""
    ext = os.path.splitext(rel)[1].lower()
    entry = {
        "path": rel,
        "name": os.path.basename(rel),
        "extension": ext,
        "streams": [],
        "record_count": 0,
        "errors": [],
    }

    with open(path, "rb") as fh:
        data = fh.read()
    entry["size"] = len(data)

    if ext == ".bao":
        try:
            entry["bao_index"] = parse_bao(data)
            entry["record_count"] = 1
            entry["kind"] = "index"
        except ExtractError as exc:
            entry["errors"].append(str(exc))
        return entry, []

    try:
        pkg = Package(path, data)
    except ExtractError as exc:
        entry["errors"].append("package parse failed: %s" % exc)
        return entry, []

    entry["record_count"] = len(pkg.records)
    entry["kind"] = "package"
    entry["record_table_size"] = pkg.table_size
    entry["chain_end"] = pkg.chain_end
    entry["guid_a"] = pkg.guid_a
    entry["guid_b"] = pkg.guid_b
    entry["guid_c"] = pkg.guid_c
    if pkg.trailer:
        entry["trailer_entry_count"] = pkg.trailer["entry_count"]
        entry["trailer_names"] = pkg.trailer["names"]
        entry["trailer_links"] = pkg.trailer["entries"]

    jobs = []
    for rec, source in pkg.audio_records():
        if source == "riff":
            jobs.append((rec, [rec["payload"]]))
        else:
            try:
                s0, s1 = split_container(rec["payload"])
            except ExtractError as exc:
                entry["errors"].append("record %d (id 0x%x): container split failed: %s"
                                       % (rec["index"], rec["id"], exc))
                continue
            jobs.append((rec, [s0, s1]))

    for rec, blobs in jobs:
        for si, blob in enumerate(blobs):
            wav_info = wave_info(blob)
            if wav_info is None:
                entry["errors"].append(
                    "record %d (id 0x%x) stream %d: not a valid RIFF/WAVE stream"
                    % (rec["index"], rec["id"], si))
                continue
            name = "%s__r%d__id%04x__s%d.wav" % (
                safe_name(rel), rec["index"], rec["id"], si)
            out_path = os.path.join(out_dir, "wav", name)
            item = {
                "package": rel,
                "record_index": rec["index"],
                "record_id": rec["id"],
                "record_kind": rec["kind"],
                "record_size": rec["size"],
                "stream_index": si,
                "source": "riff" if len(blobs) == 1 else "container",
                "file": os.path.relpath(out_path, out_dir),
                "codec": wav_info["codec"],
                "format_tag": wav_info.get("format_tag"),
                "sample_rate": wav_info["sample_rate"],
                "channels": wav_info["channels"],
                "bits_per_sample": wav_info["bits_per_sample"],
                "block_align": wav_info["block_align"],
                "fact_samples": wav_info["fact_samples"],
                "atrac3_bytes": wav_info["data_size"],
                "duration": None,
            }
            # `duration` is the duration of the *decoded* stream; `fact_duration`
            # is the duration the container itself declares via the WAVE `fact`
            # chunk.  ffmpeg's ATRAC3 decoder emits slightly more samples than
            # the fact chunk advertises (decoder padding), so the two differ by
            # ~25-48 ms on every stream.  Both are reported.
            if wav_info["fact_samples"] and wav_info["sample_rate"]:
                item["fact_duration"] = (wav_info["fact_samples"] /
                                         float(wav_info["sample_rate"]))
            if args.dry_run:
                item["pcm_bytes"] = None
                item["duration"] = item.get("fact_duration")
                entry["streams"].append(item)
                continue
            os.makedirs(os.path.dirname(out_path), exist_ok=True)
            try:
                warn = decode_atrac3(ffmpeg, blob, out_path)
            except ExtractError as exc:
                entry["errors"].append("record %d (id 0x%x) stream %d: %s"
                                       % (rec["index"], rec["id"], si, exc))
                continue
            pcm = pcm_wav_info(out_path)
            if pcm:
                item["pcm_bytes"] = os.path.getsize(out_path)
                item["duration"] = pcm["duration"]
                item["pcm_sample_rate"] = pcm["sample_rate"]
                item["pcm_channels"] = pcm["channels"]
                item["pcm_bits_per_sample"] = pcm["bits_per_sample"]
                item["samples"] = pcm["samples"]
            else:
                item["pcm_bytes"] = os.path.getsize(out_path)
            if warn:
                item["decoder_warning"] = warn[:400]
            entry["streams"].append(item)
    return entry, entry["streams"]


def main(argv=None):
    ap = argparse.ArgumentParser(
        description="Extract ATRAC3 audio from PSP sound packages "
                    "(Prince of Persia: The Forgotten Sands).",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=__doc__)
    ap.add_argument("paths", nargs="+", metavar="PATH",
                    help="package file(s) and/or directories to scan")
    ap.add_argument("-o", "--out", default="sound_out",
                    help="output directory (default: sound_out)")
    ap.add_argument("--manifest", default=None,
                    help="manifest path (default: <out>/manifest.json)")
    ap.add_argument("--limit", type=int, default=0,
                    help="process at most N package files (0 = no limit)")
    ap.add_argument("--dry-run", action="store_true",
                    help="parse and report only; do not write WAV files "
                         "(the manifest is still written)")
    ap.add_argument("--jobs", type=int, default=0,
                    help="parallel ffmpeg decodes (default: CPU count)")
    ap.add_argument("--quiet", action="store_true",
                    help="only print the final summary")
    args = ap.parse_args(argv)

    out_dir = os.path.abspath(args.out)
    manifest_path = args.manifest or os.path.join(out_dir, "manifest.json")
    jobs = args.jobs if args.jobs > 0 else (os.cpu_count() or 1)

    packages = []
    seen = set()
    for p in args.paths:
        if not os.path.exists(p):
            print("error: path does not exist: %s" % p, file=sys.stderr)
            return 2
        for abs_p, rel in find_packages(p):
            key = abs_p
            if key in seen:
                continue
            seen.add(key)
            packages.append((abs_p, rel))
    if args.limit > 0:
        packages = packages[:args.limit]
    if not packages:
        print("error: no package files found", file=sys.stderr)
        return 2

    try:
        ffmpeg = ffmpeg_binary()
    except ExtractError as exc:
        if not args.dry_run:
            print("error: %s" % exc, file=sys.stderr)
            return 2
        ffmpeg = None

    if not args.dry_run:
        os.makedirs(os.path.join(out_dir, "wav"), exist_ok=True)

    t0 = time.time()
    pkg_entries = []
    all_streams = []
    failures = []

    def work(item):
        path, rel = item
        try:
            return process_package(path, rel, out_dir, args, ffmpeg)
        except Exception as exc:  # pragma: no cover - defensive
            return ({"path": rel, "name": os.path.basename(rel),
                     "extension": os.path.splitext(rel)[1].lower(),
                     "streams": [], "record_count": 0,
                     "errors": ["unhandled exception: %r" % exc]}, [])

    if jobs > 1 and not args.dry_run:
        with ThreadPoolExecutor(max_workers=jobs) as pool:
            results = list(pool.map(work, packages))
    else:
        results = [work(item) for item in packages]

    for entry, streams in results:
        pkg_entries.append(entry)
        all_streams.extend(streams)
        for err in entry.get("errors", []):
            failures.append({"package": entry["path"], "error": err})

    pkg_entries.sort(key=lambda e: e["path"])
    all_streams.sort(key=lambda s: (s["package"], s["record_index"], s["stream_index"]))

    total_duration = sum(s["duration"] for s in all_streams if s.get("duration"))
    total_fact_duration = sum(s["fact_duration"] for s in all_streams
                              if s.get("fact_duration"))
    total_atrac3 = sum(s["atrac3_bytes"] or 0 for s in all_streams)
    total_pcm = sum(s.get("pcm_bytes") or 0 for s in all_streams)
    by_ext = {}
    for e in pkg_entries:
        by_ext.setdefault(e["extension"], {"packages": 0, "streams": 0})
        by_ext[e["extension"]]["packages"] += 1
        by_ext[e["extension"]]["streams"] += len(e["streams"])
    by_kind = {}
    for s in all_streams:
        by_kind[str(s["record_kind"])] = by_kind.get(str(s["record_kind"]), 0) + 1

    manifest = {
        "tool": "extract_sound.py",
        "generated_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "source_paths": [os.path.abspath(p) for p in args.paths],
        "output_dir": out_dir,
        "dry_run": bool(args.dry_run),
        "totals": {
            "packages_scanned": len(pkg_entries),
            "packages_failed": len({f["package"] for f in failures}),
            "streams_extracted": len(all_streams),
            "records_total": sum(e.get("record_count", 0) for e in pkg_entries),
            "total_duration_seconds": round(total_duration, 3),
            "total_fact_duration_seconds": round(total_fact_duration, 3),
            "atrac3_bytes": total_atrac3,
            "pcm_bytes": total_pcm,
            "failures": len(failures),
        },
        "by_extension": by_ext,
        "streams_by_record_kind": by_kind,
        "packages": pkg_entries,
        "streams": all_streams,
        "failures": failures,
    }

    os.makedirs(os.path.dirname(os.path.abspath(manifest_path)), exist_ok=True)
    with open(manifest_path, "w") as fh:
        json.dump(manifest, fh, indent=1, sort_keys=False)

    if not args.quiet:
        for entry in pkg_entries:
            for err in entry.get("errors", []):
                print("FAIL %s: %s" % (entry["path"], err))

    print("packages scanned      : %d" % len(pkg_entries))
    print("packages failed       : %d" % len({f["package"] for f in failures}))
    print("records seen          : %d" % manifest["totals"]["records_total"])
    print("streams extracted     : %d" % len(all_streams))
    print("total duration        : %.3f s (%.2f h)" %
          (total_duration, total_duration / 3600.0))
    print("container duration    : %.3f s (%.2f h)  [WAVE fact chunk]" %
          (total_fact_duration, total_fact_duration / 3600.0))
    print("ATRAC3 bytes          : %d" % total_atrac3)
    if not args.dry_run:
        print("PCM WAV bytes         : %d" % total_pcm)
    print("manifest              : %s" % manifest_path)
    print("failures              : %d" % len(failures))
    print("elapsed               : %.1f s" % (time.time() - t0))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
