#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Tomasz Staniak
"""Write names.tar: one application drawer whose file names are in UTF-8, in
ISO 8859-1 and in ISO 8859-2, as bytes. The tar keeps the names exactly; many
host file systems cannot (APFS refuses names that are not UTF-8), so tests
read the archive and never a checkout of the drawer.

    names/utf-8/...     names stored as UTF-8
    names/latin-1/...   français, català and Español as ISO 8859-1
    names/latin-2/...   Żółw as ISO 8859-2

Each drawer has the shape of an AROS program: language drawers below
Catalogs with a message catalog, a guide, and icons. Run it only to change
the samples; the result is the same for the same source."""
import io
from pathlib import Path
import struct
import tarfile

LANGUAGES = ('français', 'català', 'Español')

def chunk(name, data):
    return name + struct.pack('>I', len(data)) + data + b'\0' * (len(data) % 2)

def catalog(language, text):
    """An IFF message catalog with string 1, as locale.library reads it."""
    encoded = text.encode('latin-1') + b'\0'
    strings = struct.pack('>II', 1, len(encoded)) + encoded + b'\0' * (-len(encoded) % 4)
    body = b'CTLG' + chunk(b'FVER', b'$VER: names.catalog 1.0 (23.12.2026)\0') \
        + chunk(b'LANG', language.encode('latin-1') + b'\0') \
        + chunk(b'CSET', bytes(32)) + chunk(b'STRS', strings)
    return b'FORM' + struct.pack('>I', len(body)) + body

def guide(title):
    return (f'@database {title}\n@node Main "{title}"\nThis is the guide {title}.\n@endnode\n')

def members():
    greetings = {'français': 'Bonjour à tous', 'català': 'Bon dia, català', 'Español': 'Buenos días, señor'}
    for root, encoding, languages, turtle in (('utf-8', 'utf-8', LANGUAGES, True),
                                              ('latin-1', 'latin-1', LANGUAGES, False),
                                              ('latin-2', 'iso8859-2', (), True)):
        def put(path, data):
            return f'names/{root}/'.encode() + path.encode(encoding), data
        yield put('Read me', b'plain name beside the others\n')
        for language in languages:
            yield put(f'Catalogs/{language}/names.catalog', catalog(language, greetings[language]))
            yield put(f'{language}.guide', guide(language).encode('latin-1'))
        if turtle:
            yield put('Żółw', 'żółw\n'.encode(encoding))
            yield put('Żółw.guide', guide('Żółw').encode('iso8859-2'))
            yield put('Żółw.info', b'\xe3\x10\0\1' + b'icon sample')

def main():
    out = io.BytesIO()
    with tarfile.open(fileobj=out, mode='w', format=tarfile.USTAR_FORMAT, encoding='utf-8', errors='surrogateescape') as tar:
        for name, data in sorted(members()):
            info = tarfile.TarInfo(name.decode('utf-8', 'surrogateescape'))
            info.size, info.mode, info.mtime = len(data), 0o644, 0
            tar.addfile(info, io.BytesIO(data))
    Path(__file__).with_name('names.tar').write_bytes(out.getvalue())

if __name__ == '__main__':
    main()
