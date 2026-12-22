#!/usr/bin/env python3
"""Builds the archive the "Check for a newer version" of PkgManager and
`apkg self-update` download: arospkg-<version>.<target>.zip, in the layout
arospkg 0.8 reads, so that an installed 0.8 updates itself to this release.

    make-update-archive.py --target x86_64-aros-v11 --apkg apkg \
        --pkgmanager PkgManager --out dist/

The archive is also a complete installation: one drawer with the two
programs, to be unpacked anywhere. Its line belongs in the SHA256SUMS of the
GitHub release, which the updating client reads first. The ZIP is the same
byte for byte for the same inputs.
"""
import argparse, hashlib, json, re, subprocess, sys, time, zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
LIBRARIES = ['muimaster.library', 'cybergraphics.library', 'diskfont.library']
SYSTEMS = {'x86_64-aros-v11': 'x86_64 ABIv11 distributions', 'x86_64-aros-v1': 'mainline AROS (x86_64 ABIv1)',
           'aarch64-aros-raspi': 'AROS on the Raspberry Pi (AArch64 ABIv1)'}
# With the ARexx examples, as arospkg 0.8.8 had them: an update of an
# installed package takes away what the new archive does not bring.
AREXX = {'x86_64-aros-v11'}
# target: ELF machine, ABI tag in the programs, os/arch/abi of application.json
TARGETS = {
    'x86_64-aros-v11': (62, 'v11', 'x86_64', ['crt.library', 'stdlib.library']),
    'x86_64-aros-v1': (62, 'v1', 'x86_64', []),
    'aarch64-aros-raspi': (183, 'v1', 'aarch64', []),
}


def git(*args):
    return subprocess.run(['git', '-C', str(HERE), *args], capture_output=True, text=True, check=True).stdout.strip()


def version_of(data, name, abi, machine):
    """What an updating client checks before it trusts a program (selfup_io.c)."""
    if data[:4] != b'\x7fELF' or data[18] | data[19] << 8 != machine:
        sys.exit(f'{name}: not a program for this CPU')
    if b'arospkg-abi=' + abi.encode() + b'\0' not in data:
        sys.exit(f'{name}: not built for ABI {abi}')
    found = re.search(rb'\$VER: ' + name.encode() + rb' (\S+)', data)
    if not found:
        sys.exit(f'{name}: carries no $VER string')
    return found.group(1).decode()


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--target', choices=sorted(TARGETS), required=True)
    ap.add_argument('--apkg', type=Path, required=True)
    ap.add_argument('--pkgmanager', type=Path, required=True)
    ap.add_argument('--out', type=Path, required=True)
    a = ap.parse_args()
    machine, abi, arch, libraries = TARGETS[a.target]
    programs = {'apkg': a.apkg.read_bytes(), 'PkgManager': a.pkgmanager.read_bytes()}
    versions = {version_of(data, name, abi, machine) for name, data in programs.items()}
    if len(versions) != 1:
        sys.exit(f'the programs are of different releases: {sorted(versions)}')
    version = versions.pop()
    top = f'arospkg-{version}.{a.target}'
    commit = git('rev-parse', 'HEAD')
    stamp = time.strptime(git('log', '-1', '--format=%cd', '--date=format-local:%Y-%m-%dT%H:%M:%S'), '%Y-%m-%dT%H:%M:%S')[:6]
    engine = HERE / 'engine'
    files = dict(programs)
    files['PkgManager.info'] = (HERE / 'release/icons/PkgManager.info').read_bytes()
    files['BUILD.txt'] = (f'arospkg {version}, target {a.target}\ncommit {commit}\n\n' + ''.join(
        f'{hashlib.sha256(data).hexdigest()}  {name}\n' for name, data in programs.items())).encode()
    files['application.json'] = (json.dumps({
        'schema': 1, 'id': 'arospkg', 'version': version,
        'targets': [{'os': 'aros', 'arch': arch, 'abi': abi}],
        'requires_system': [{'type': 'library', 'id': i} for i in libraries + LIBRARIES],
        'launch': {'executable': 'PkgManager', 'mode': 'workbench', 'working_directory': '.'},
    }, indent=2) + '\n').encode()
    heading = f'apkg {version}'
    readme = (HERE / 'release/README-update.txt').read_text()
    for key, value in {'@VERSION@\n@RULE@': f'{version}\n{"=" * len(heading)}', '@SYSTEM@': SYSTEMS[a.target],
                       '@EXAMPLES@': '  Examples/ARexx/   scripts that drive PkgManager\n' if a.target in AREXX else ''}.items():
        if key not in readme:
            sys.exit(f'README-update.txt has no {key}')
        readme = readme.replace(key, value)
    files['README.txt'] = readme.encode()
    if a.target in AREXX:
        examples = sorted((HERE / 'examples/arexx').glob('*.rexx'))
        if not examples:
            sys.exit('examples/arexx has no scripts')
        for script in examples:
            files[f'Examples/ARexx/{script.name}'] = script.read_bytes()
    files['LICENSE'] = (HERE / 'release/LICENSE').read_bytes()
    third = engine / 'components/arospkg/third_party'
    licences = {'apkg-LICENSE': engine / 'LICENSE', 'MbedTLS-LICENSE': third / 'mbedtls/LICENSE',
                'zunekit-LICENSE': third / 'zunekit/LICENSE', 'aros-xterm-client-LICENSE': third / 'aros-xterm/LICENSE',
                'zlib-LICENSE': HERE / 'release/licenses/zlib-LICENSE', 'cacert-MPL-2.0.txt': HERE / 'release/licenses/MPL-2.0.txt'}
    if abi == 'v11':
        licences['jitterentropy-LICENSE'] = third / 'jitterentropy/LICENSE'
        licences['jitterentropy-LICENSE.bsd'] = third / 'jitterentropy/LICENSE.bsd'
    for name, path in licences.items():
        files[f'licenses/{name}'] = path.read_bytes()
    for name, data in files.items():
        for bad in (b'/Users/', b'/Volumes/', b'/private/', b'/home/runner'):
            if bad in data:
                sys.exit(f'{name} names a build machine path ({bad.decode()})')
    a.out.mkdir(parents=True, exist_ok=True)
    out = a.out / f'{top}.zip'
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        folders = {'/'.join(name.split('/')[:k]) + '/' for name in files for k in range(1, name.count('/') + 1)}
        for name in [''] + sorted(folders | set(files)):
            data = files.get(name, b'')
            folder = name.endswith('/') or not name
            info = zipfile.ZipInfo(f'{top}/{name}', stamp)
            info.create_system = 3
            mode = 0o040755 if folder else 0o100755 if name in programs else 0o100644
            info.external_attr = mode << 16 | (0x10 if folder else 0)
            info.compress_type = zipfile.ZIP_STORED if folder else zipfile.ZIP_DEFLATED
            z.writestr(info, data)
    print(f'{hashlib.sha256(out.read_bytes()).hexdigest()}  {out.name}')


if __name__ == '__main__':
    main()
