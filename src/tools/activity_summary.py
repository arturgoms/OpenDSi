#!/usr/bin/env python3
"""Summarize OpenDSi activity.v1 (one little-endian 512-byte record per session)."""
import argparse
import csv
import datetime as dt
import struct
import sys
from collections import defaultdict
from pathlib import Path

RECORD = struct.Struct('<7I256s128s100s')
MAGIC = 0x31544341


def date(seconds):
    # OpenDSi stores local console time in the RTC.
    return dt.datetime.fromtimestamp(seconds, dt.timezone.utc).date().isoformat()


def duration(seconds):
    seconds = round(seconds)
    hours, remainder = divmod(seconds, 3600)
    minutes, seconds = divmod(remainder, 60)
    return f'{hours:02}:{minutes:02}:{seconds:02}'


def read_sessions(path):
    seen = set()
    with path.open('rb') as stream:
        while (block := stream.read(RECORD.size)):
            if len(block) != RECORD.size:
                print('Incomplete final record ignored.', file=sys.stderr)
                break
            magic, session, start, seconds, kind, state, check, raw_path, raw_title, reserved = RECORD.unpack(block)
            if magic != MAGIC or not 1 <= kind <= 4 or not 1 <= state <= 3 or check != seconds ^ 0xffffffff:
                print('Invalid record ignored.', file=sys.stderr)
                continue
            key = raw_path.split(b'\0', 1)[0].decode('utf-8', 'replace')
            title = raw_title.split(b'\0', 1)[0].decode('utf-8', 'replace')
            if kind == 3 and reserved[92:96] == b'CID1':
                code = reserved[96:100]
                if all(48 <= value <= 57 or 65 <= value <= 90 for value in code):
                    key = 'slot1:' + code.decode('ascii')
            if kind != 3 and reserved[:4] == b'RID1':
                key = 'sha256:' + reserved[4:36].hex()
            if kind != 3 and reserved[:4] == b'RID2':
                key = 'romq1:' + reserved[4:36].hex()
            lines = title.splitlines()
            if len(lines) > 1:
                title = ' '.join(lines[:-1])
            identity = (session, start, key)
            if not key or identity in seen:
                continue
            seen.add(identity)
            yield key, title, start, seconds


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    args = parser.parse_args()
    titles = defaultdict(list)
    for key, title, start, seconds in read_sessions(args.log):
        titles[key].append((title, start, seconds))
    writer = csv.writer(sys.stdout)
    writer.writerow(['title', 'first_played', 'last_played', 'times_played', 'time_used', 'average_time', 'path'])
    for key, sessions in sorted(titles.items(), key=lambda item: -sum(s[2] for s in item[1])):
        name = next((s[0] for s in reversed(sessions) if s[0]), Path(key).stem)
        count = len(sessions)
        total = sum(s[2] for s in sessions)
        writer.writerow([name, date(min(s[1] for s in sessions)), date(max(s[1] + s[2] for s in sessions)),
                         count, duration(total), duration(total / count), key])


if __name__ == '__main__':
    main()
