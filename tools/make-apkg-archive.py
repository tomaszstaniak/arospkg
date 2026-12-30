#!/usr/bin/env python3
"""Builds the standalone archive of apkg and PkgManager for one AROS
system (--target): the two programs, an Install script started from Wanderer or
a Shell, the trust policy of AROS Packages for applications, a README and
the licences.

    make-apkg-archive.py --apkg apkg --pkgmanager PkgManager \
        --engine-source DIR --policy policy-apps.json --channels channels.json \
        --revision 1 --out dist/

--apkg and --pkgmanager are AROS builds (tools/build-pkgmanager-mainline.sh
of the engine); --engine-source is the engine's source tree they were built
from (its commit, the licences of its third-party parts); --policy and
--channels are the files of the same name on the `channel` branch of
arospkg-index, checked here against the ids AROS Packages is known by.

Writes OUT/<name>.zip (name after docs/platform/release-naming of the
project, for example apkg-<version>-r<revision>-aros-x86_64-abiv1-pc), OUT/SHA256SUMS
and OUT/BUILD.json. The ZIP is the same byte for byte for the same inputs:
entries in name order, all dated --date (default: the engine commit's
time).
"""
import argparse, hashlib, json, os, re, struct, subprocess, sys, time, zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
# AROS Packages, as aros-snapshots scripts/make-distribution.py knows it.
APPS_AUTHORITY = 'fe83988c3db200517210a82e2ff40055'
SYSTEM_AUTHORITY = '7321350c9d455e36f08f2ee464247a04'
# target: channel, name of the system, release suffix, what it is built for
TARGETS = {
    'x86_64-aros-v1-native': (
        '091dcba5ce29888f9f28970319dac1df', 'AROS x86_64 ABIv1', 'aros-x86_64-abiv1-pc',
        'Built for: AROS x86_64 ABIv1 (mainline AROS on a PC), nightly from\n'
        '2026-11-24 or later.\n'
        'Not for: ABIv11 distributions (AROS One and others), Raspberry Pi, i386.'),
    'x86_64-aros-v11-native': (
        '1ad43a220c710b67ae08b208565ee4c4', 'AROS x86_64 ABIv11', 'aros-x86_64-abiv11-pc',
        'Built for: ABIv11 distributions on a PC, such as AROS One.\n'
        'Not for: mainline AROS nightlies and snapshots, Raspberry Pi, i386.'),
    'aarch64-aros-v1-raspi': (
        '5d44a62bbfc63494fbf5b8bc488439f9', 'AROS Raspberry Pi AArch64 ABIv1', 'aros-aarch64-abiv1-raspi',
        'Built for: AROS on the Raspberry Pi (AArch64 ABIv1), nightly from\n'
        '2026-11-24 or later.\n'
        'Not for: AROS on a PC.'),
}
# Where AROS Packages is fetched from, without the target: the stable
# address, which the server redirects to the published channel branch of
# arospkg-index on GitHub.
PACKAGES_BASE = 'https://apkg.cc/packages'
TEMPORARY_HOSTS = ('on-forge.com',)


# Classic planar Workbench icons (every AROS icon.library reads them).
W, H, DEPTH = 40, 32, 2


def art(kind):
    a = [[0] * W for _ in range(H)]

    def rect(x0, y0, x1, y1, pen, fill=True):
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                if fill or y in (y0, y1) or x in (x0, x1):
                    a[y][x] = pen
    if kind == 'drawer':
        rect(3, 8, 36, 29, 3)
        rect(3, 8, 36, 29, 1, fill=False)
        rect(3, 4, 16, 8, 3)
        rect(3, 4, 16, 8, 1, fill=False)
        rect(12, 14, 27, 25, 2)       # a parcel on the drawer
        rect(12, 14, 27, 25, 1, fill=False)
        rect(18, 14, 21, 25, 1, fill=False)
    else:                             # a parcel with an arrow into it
        rect(6, 12, 33, 29, 3)
        rect(6, 12, 33, 29, 1, fill=False)
        rect(18, 12, 21, 29, 2)
        rect(18, 12, 21, 29, 1, fill=False)
        for i in range(5):
            for x in range(15 + i, 25 - i):
                a[6 + i][x] = 1
        rect(18, 1, 21, 6, 1)
    return a


def planes(a):
    out = b''
    words = (W + 15) // 16
    for p in range(DEPTH):
        for y in range(H):
            row = 0
            for x in range(words * 16):
                row = (row << 1) | (((a[y][x] >> p) & 1) if x < W else 0)
            out += row.to_bytes(words * 2, 'big')
    return out


def string(text):
    b = text.encode('latin-1') + b'\0'
    return struct.pack('>L', len(b)) + b


def icon(kind, default_tool=None, tooltypes=()):
    """kind: 'tool' (a program), 'project' (default_tool runs it) or 'drawer'."""
    wbtype = {'drawer': 2, 'tool': 3, 'project': 4}[kind]
    drawer = kind == 'drawer'
    gadget = struct.pack('>LhhhhHHHLLLLLHL', 0, 0, 0, W, H + 1, 4, 3, 1, 1, 0, 0, 0, 0, 0, 1)
    data = struct.pack('>HH', 0xE310, 1) + gadget + struct.pack(
        '>BBLLllLLl', wbtype, 0, 1 if default_tool else 0, 1 if tooltypes else 0,
        -0x80000000, -0x80000000, 1 if drawer else 0, 0, 0 if drawer else 65536)
    if drawer:
        # OldDrawerData: a NewWindow and the view's position.
        data += struct.pack('>hhhhBBLLLLLLLhhHHH', 50, 50, 400, 200, 255, 255, 0, 0, 0, 0, 0, 0, 0,
                            90, 40, 65535, 65535, 1) + struct.pack('>ll', 0, 0)
    data += struct.pack('>hhhhhLBBL', 0, 0, W, H, DEPTH, 1, 3, 0, 0) + planes(art('drawer' if drawer else 'install'))
    if default_tool:
        data += string(default_tool)
    if tooltypes:
        data += struct.pack('>L', (len(tooltypes) + 1) * 4) + b''.join(string(t) for t in tooltypes)
    if drawer:
        data += struct.pack('>LH', 0, 0)   # DrawerData2: flags and view mode, defaults
    return data


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def git(tree, *args):
    return subprocess.run(['git', '-C', str(tree), *args], capture_output=True, text=True, check=True).stdout.strip()


def release_version():
    text = (HERE / 'engine/include/apkg_release.h').read_text()
    return re.search(r'#define APKG_RELEASE "([^"]+)"', text).group(1)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--apkg', required=True, type=Path)
    ap.add_argument('--pkgmanager', required=True, type=Path)
    ap.add_argument('--engine-source', type=Path, default=HERE / 'engine')
    ap.add_argument('--engine-repository', default='https://github.com/tomaszstaniak/arospkg')
    ap.add_argument('--target', choices=sorted(TARGETS), default='x86_64-aros-v1-native')
    ap.add_argument('--policy', required=True, type=Path)
    ap.add_argument('--channels', required=True, type=Path)
    ap.add_argument('--catalogue-commit', default='', help='the commit of arospkg-index `channel` the policy came from')
    ap.add_argument('--version', default=release_version(), help='default: APKG_RELEASE of engine/include/apkg_release.h')
    ap.add_argument('--revision', type=int, default=1)
    ap.add_argument('--build-url', default='')
    ap.add_argument('--date', help='YYYY-MM-DDTHH:MM:SS of every entry (default: the engine commit time, UTC)')
    ap.add_argument('--sfx', type=Path, help='the AROS self-extracting program (tools/build-apkg-sfx.sh): '
                    'also write <name>.run, it with the ZIP appended, and its icon')
    ap.add_argument('--packages-base', default=PACKAGES_BASE, help='address of AROS Packages without the target (default: %(default)s)')
    ap.add_argument('--out', required=True, type=Path)
    a = ap.parse_args()
    TARGET = a.target
    CHANNEL, system, suffix, built_for = TARGETS[TARGET]

    policy_bytes = a.policy.read_bytes()
    policy = json.loads(policy_bytes)
    channels = json.loads(a.channels.read_text())
    authorities = {x['id'] for x in policy['body']['authorities']}
    if APPS_AUTHORITY not in authorities or SYSTEM_AUTHORITY in authorities:
        sys.exit(f'{a.policy}: not the applications policy of AROS Packages (authorities {sorted(authorities)})')
    if CHANNEL not in {c['id'] for c in policy['body']['channels']}:
        sys.exit(f'{a.policy}: does not trust the channel {CHANNEL}')
    if channels.get('channels', {}).get(TARGET) != CHANNEL or channels.get('authorities', {}).get('apps') != APPS_AUTHORITY:
        sys.exit(f'{a.channels}: AROS Packages names other ids than this script knows')

    engine_commit = git(a.engine_source, 'rev-parse', 'HEAD')
    arospkg_commit = git(HERE, 'rev-parse', 'HEAD')
    if git(HERE, 'status', '--porcelain', '--', 'engine', 'release', 'tools', 'docs', 'examples'):
        sys.exit('engine/, release/, tools/, docs/ or examples/ has uncommitted changes: the archive would not match its commit')
    # The programs must come from this commit and say this release: the
    # build passes the short commit as PKG_BUILD_ID (tools/build-apkg.sh).
    short = git(HERE, 'rev-parse', '--short', 'HEAD').encode()
    for prog in (a.apkg, a.pkgmanager):
        data = prog.read_bytes()
        if a.version.encode() not in data or short not in data:
            sys.exit(f'{prog}: not built from {short.decode()} as {a.version}; build it again with tools/build-apkg.sh')
    when = a.date or git(a.engine_source, 'log', '-1', '--format=%cd', '--date=format-local:%Y-%m-%dT%H:%M:%S')
    stamp = time.strptime(when, '%Y-%m-%dT%H:%M:%S')[:6]
    name = f'apkg-{a.version}-r{a.revision}-{suffix}'
    top = f'apkg-{a.version}'
    engine = f'{a.engine_repository} {engine_commit[:12]}'

    src = HERE / 'release/apkg'
    ENDPOINT = a.packages_base.rstrip('/') + '/' + TARGET
    if not ENDPOINT.startswith('https://'):
        sys.exit('--packages-base must be an https address')
    marks = {'@VERSION@': a.version, '@REVISION@': str(a.revision), '@PACKAGES@': ENDPOINT, '@ENGINE@': engine,
             '@TARGET@': TARGET, '@CHANNEL@': CHANNEL, '@SYSTEM@': system, '@SUFFIX@': suffix, '@FOR@': built_for,
             '@RULE@': '=' * len(f'apkg {a.version} for {system}')}

    def filled(leaf):
        text = (src / leaf).read_text()
        for mark, value in marks.items():
            text = text.replace(mark, value)
        if any(h in text for h in TEMPORARY_HOSTS):
            sys.exit(f'{leaf} names a temporary address')
        return text
    install, back, readme = filled('Install'), filled('Back-to-0.8'), filled('README.txt')
    if ENDPOINT not in install:
        sys.exit('the Install script names not AROS Packages')
    if CHANNEL not in install:
        sys.exit('the Install script names another channel')

    # The guide for reading on AROS: links to files that are not in Docs lead
    # to the repository.
    docs = {}
    for leaf in ('guide/using.md', 'arexx.md', 'self-update.md'):
        def link(m, leaf=leaf):
            path, _, anchor = m.group(1).partition('#')
            anchor = '#' + anchor if anchor else ''
            if not path or '://' in path:
                return m.group(0)
            full = os.path.normpath(os.path.join('docs', os.path.dirname(leaf), path))
            if full in ('docs/guide/using.md', 'docs/arexx.md', 'docs/self-update.md'):
                return f']({os.path.basename(full)}{anchor})'
            return f'](https://github.com/tomaszstaniak/arospkg/blob/main/{full}{anchor})'
        text = re.sub(r'\]\(([^)]*)\)', link, (HERE / 'docs' / leaf).read_text())
        docs['Docs/' + os.path.basename(leaf)] = text.encode()
    for example in sorted((HERE / 'examples/arexx').glob('*.rexx')):
        docs['ARexx/' + example.name] = example.read_bytes()

    lic = a.engine_source
    files = {
        **docs,
        'Install': install.encode(),
        'Install.info': icon('project', 'C:IconX', ['WINDOW=CON:20/40/600/320/Install apkg/AUTO/WAIT/CLOSE',
                                                   'STACK=65536']),
        'Back-to-0.8': back.encode(),
        'Back-to-0.8.info': icon('project', 'C:IconX', ['WINDOW=CON:20/40/600/320/Back to arospkg 0.8/AUTO/WAIT/CLOSE',
                                                       'STACK=65536']),
        'README.txt': readme.encode(),
        'apkg': a.apkg.read_bytes(),
        'PkgManager': a.pkgmanager.read_bytes(),
        'PkgManager.info': (HERE / 'release/icons/PkgManager.info').read_bytes(),
        'Icons/PackageManager.info': icon('drawer'),
        'Config/policy-apps.json': policy_bytes,
        # Not Licenses/apkg: apkg 1.1.0 of a system takes the first file named
        # apkg in the package for the program to start.
        'Licenses/apkg.txt': (lic / 'LICENSE').read_bytes(),
        'Licenses/arospkg': (HERE / 'release/LICENSE').read_bytes(),
        'Licenses/mbedtls': (lic / 'third_party/mbedtls/LICENSE').read_bytes(),
        'Licenses/cacert': (lic / 'third_party/cacert/README.md').read_bytes()
                           + b'\n\n' + (HERE / 'release/licenses/MPL-2.0.txt').read_bytes(),
        'Licenses/zlib': (HERE / 'release/licenses/zlib-LICENSE').read_bytes(),
        'Licenses/zunekit': (lic / 'components/arospkg/third_party/zunekit/LICENSE').read_bytes(),
    }
    build = {
        'name': name, 'version': a.version, 'revision': a.revision, 'target': TARGET,
        'engine': {'repository': a.engine_repository, 'commit': engine_commit},
        'arospkg': {'repository': 'https://github.com/tomaszstaniak/arospkg', 'commit': arospkg_commit},
        'aros_packages': {'channel': CHANNEL, 'endpoint': ENDPOINT, 'catalogue_commit': a.catalogue_commit,
                          'policy_sha256': sha256(policy_bytes)},
        'files': {n: sha256(b) for n, b in sorted(files.items())},
        'build': a.build_url,
    }
    files['BUILD.json'] = (json.dumps(build, indent=1, sort_keys=True) + '\n').encode()
    files['SHA256SUMS'] = ''.join(f'{sha256(b)}  {n}\n' for n, b in sorted(files.items())).encode()
    for n, b in files.items():
        for bad in (b'/Users/', b'/private/', b'/Volumes/', b'/home/runner'):
            if bad in b and n not in ('apkg', 'PkgManager'):
                sys.exit(f'{n} names a build machine path ({bad.decode()})')

    executable = {'Install', 'Back-to-0.8', 'apkg', 'PkgManager'}
    a.out.mkdir(parents=True, exist_ok=True)
    zpath = a.out / f'{name}.zip'
    with zipfile.ZipFile(zpath, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        def add(entry, data, mode):
            info = zipfile.ZipInfo(entry, stamp)
            info.create_system = 3
            info.external_attr = (mode & 0xFFFF) << 16
            if entry.endswith('/'):
                info.external_attr |= 0x10
                z.writestr(info, b'')
            else:
                info.compress_type = zipfile.ZIP_DEFLATED
                z.writestr(info, data)
        add(f'{top}.info', icon('drawer'), 0o100644)
        dirs = sorted({f'{top}/'} | {f'{top}/{n.rsplit("/", 1)[0]}/' for n in files if '/' in n})
        for d in dirs:
            add(d, b'', 0o040755)
        for n in sorted(files):
            add(f'{top}/{n}', files[n], 0o100755 if n in executable else 0o100644)
    zbytes = zpath.read_bytes()
    digest = sha256(zbytes)
    sums = {zpath.name: digest}
    outer = dict(build)
    if a.sfx:
        # The program, the ZIP, then the trailer apkg-sfx.c reads: offset and
        # length of the ZIP, its SHA-256 and the drawer it holds.
        stub = a.sfx.read_bytes()
        if any(bad in stub for bad in (b'/Users/', b'/private/', b'/Volumes/', b'/home/runner')):
            sys.exit(f'{a.sfx} names a build machine path')
        top_b = top.encode()
        if len(top_b) > 32:
            sys.exit('drawer name too long for the trailer')
        trailer = (b'APKGSFX1' + struct.pack('<QQ', len(stub), len(zbytes)) + bytes.fromhex(digest)
                   + top_b.ljust(32, b'\0') + b'APKGSFXE')
        run = a.out / f'{name}.run'
        run.write_bytes(stub + zbytes + trailer)
        os.chmod(run, 0o755)
        (a.out / f'{name}.run.info').write_bytes(icon('tool'))
        for p in (run, a.out / f'{name}.run.info'):
            sums[p.name] = sha256(p.read_bytes())
        outer['self_extracting'] = {'file': run.name, 'sha256': sums[run.name], 'program_sha256': sha256(stub),
                                    'zip_sha256': digest}
    (a.out / 'BUILD.json').write_text(json.dumps(outer, indent=1, sort_keys=True) + '\n')
    (a.out / 'SHA256SUMS').write_text(''.join(f'{d}  {n}\n' for n, d in sorted(sums.items())))
    print(json.dumps({'archive': str(zpath), 'sha256': digest, 'files': sums, 'bytes': zpath.stat().st_size,
                      'engine': engine_commit, 'arospkg': arospkg_commit,
                      'apkg_sha256': build['files']['apkg'], 'pkgmanager_sha256': build['files']['PkgManager']}))


if __name__ == '__main__':
    main()
