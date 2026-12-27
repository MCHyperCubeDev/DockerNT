#!/usr/bin/env python3
"""Fetch the pinned, Microsoft-published Windows 11 x64 media and import
selected System32 files into a temporary test root. Test a few real ntdll exports and syscall stubs; no full Windows process startup.
Run only with an appropriate Windows license. Never commit or upload media.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import urllib.parse
import xml.etree.ElementTree as ET

MANIFEST = Path(__file__).with_name('win11_x64_image.json')
FILES = ['ntdll.dll', 'win32u.dll', 'kernel32.dll', 'kernelbase.dll', 'apisetschema.dll', 'cmd.exe']


def validate_spec(spec):
    url = urllib.parse.urlsplit(spec['url'])
    if (url.scheme not in ('http', 'https') or url.hostname != 'dl.delivery.mp.microsoft.com'
            or url.username or url.password or url.port or url.query or url.fragment
            or not url.path.startswith('/filestreamingservice/files/')
            or url.path.rsplit('/', 1)[-1] != spec['filename']
            or Path(spec['filename']).name != spec['filename']
            or not spec['filename'].lower().endswith('_x64fre_en-us.esd')):
        raise ValueError('not the pinned Microsoft x64 ESD download')
    if (spec['architecture'] != 'x64' or spec['edition'] != 'Professional'
            or spec['language'] != 'en-us' or not isinstance(spec['size'], int)
            or not 0 < spec['size'] < 12 * 1024**3
            or not re.fullmatch(r'[0-9a-f]{64}', spec['sha256'])):
        raise ValueError('invalid x64 media identity')
    return spec


def verify(path, spec):
    if path.stat().st_size != spec['size']:
        raise ValueError(f'media size mismatch: {path.stat().st_size} != {spec["size"]}')
    with path.open('rb') as f:
        digest = hashlib.file_digest(f, 'sha256').hexdigest()
    if digest != spec['sha256']:
        raise ValueError('Microsoft media SHA-256 mismatch')


def download(directory, spec):
    directory.mkdir(parents=True, exist_ok=True)
    final = directory / spec['filename']
    part = directory / (spec['filename'] + '.part')
    if final.exists():
        verify(final, spec)
        return final
    if not part.exists() or part.stat().st_size < spec['size']:
        print(f'Downloading Microsoft {spec["release"]} {spec["architecture"]}: {spec["size"]} bytes', flush=True)
        # The Microsoft HTTPS catalog explicitly publishes an HTTP ESD URL.
        # The pinned SHA-256 and size below authenticate the downloaded bytes;
        # never disable TLS verification for HTTPS redirects.
        subprocess.run(['curl', '--fail', '--show-error', '--no-progress-meter', '--location', '--proto', '=http,https', '--proto-redir', '=http,https',
                        '--retry', '3', '--retry-delay', '2', '--connect-timeout', '20', '--max-time', '1500',
                        '--continue-at', '-', '--output', str(part), spec['url']], check=True)
    verify(part, spec)
    part.rename(final)
    return final


def select_image(xml):
    root = ET.fromstring(xml)
    matches = []
    for image in root.findall('IMAGE'):
        if image.findtext('WINDOWS/ARCH') == '9' and (image.findtext('WINDOWS/EDITIONID') or image.findtext('FLAGS')) == 'Professional':
            index = image.get('INDEX', '')
            if index.isdecimal() and int(index) > 0:
                matches.append(index)
    if len(matches) != 1:
        raise ValueError(f'expected exactly one AMD64 Professional WIM image, found {matches}')
    return matches[0]


def casefold_child(directory, name):
    # Preserve the WIM's actual filenames on a case-sensitive Linux host.
    matches = [p for p in directory.iterdir() if p.name.casefold() == name.casefold()]
    if len(matches) != 1:
        raise ValueError(f'expected one case-insensitive match for {name}, found {len(matches)}')
    return matches[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--work', type=Path, default=Path('build/x64/media'))
    parser.add_argument('--probe', type=Path, default=Path('build/x64/native_probe'))
    parser.add_argument('--real-ntdll-probe', type=Path, default=Path('build/x64/real_ntdll'))
    parser.add_argument('--fetch-only', action='store_true', help='download and verify the image, then print where it is')
    parser.add_argument('--metadata-only', action='store_true', help='validate the pinned metadata without downloading')
    args = parser.parse_args()
    spec = validate_spec(json.loads(MANIFEST.read_text(encoding='utf-8')))
    print(f'{spec["release"]} build {spec["build"]}, {spec["architecture"]}, {spec["language"]}, {spec["sha256"]}')
    if args.metadata_only:
        return
    if args.fetch_only:
        print(download(args.work, spec))
        return
    if not args.probe.is_file() or not args.real_ntdll_probe.is_file():
        raise SystemExit('build the x64 probe with scripts/test_x64.sh first')
    media = download(args.work, spec)
    print('PASS: official ESD size and SHA-256 validated', flush=True)
    index = select_image(subprocess.check_output(['wimlib-imagex', 'info', str(media), '--xml']))
    print(f'AMD64 Professional image index: {index}', flush=True)
    root = args.work / 'rootfs'
    root.mkdir(exist_ok=True)
    subprocess.run(['wimlib-imagex','extract',str(media),index,
                    *('/Windows/System32/'+name for name in FILES),
                    '--dest-dir='+str(root),'--no-acls','--no-globs','--preserve-dir-structure'],
                   check=True, env=os.environ | {'WIMLIB_IMAGEX_IGNORE_CASE': '1'})
    sys32 = casefold_child(casefold_child(root, 'Windows'), 'System32')
    modules = {name: casefold_child(sys32, name) for name in FILES}
    for name, path in modules.items():
        if not path.is_file() or path.is_symlink():
            raise ValueError(f'missing imported module: {name}')
    subprocess.run([str(args.probe.resolve()),'--inspect-ntdll',str(modules['ntdll.dll'])],check=True)
    subprocess.run([str(args.probe.resolve()),'--inspect-win32u',str(modules['win32u.dll'])],check=True)
    print('PASS: genuine AMD64 NT DLLs imported and syscall stubs decoded', flush=True)
    subprocess.run([str(args.real_ntdll_probe.resolve()),str(modules['ntdll.dll'])],check=True)


if __name__ == '__main__':
    main()
