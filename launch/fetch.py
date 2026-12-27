#!/usr/bin/env python3
"""Downloads Windows from Microsoft and checks it.   fetch.py LANGUAGE FILE

Which files there are is in win11_x64_image*.json, next to this or in scripts/. Goes on where it stopped. While it works it
writes lines "total N" and "done N", as pntsetup does.
"""
import hashlib
import json
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent


def images():
    folder = HERE if (HERE / 'win11_x64_image.json').exists() else HERE.parent / 'scripts'
    return [json.loads(f.read_text(encoding='utf-8')) for f in sorted(folder.glob('win11_x64_image*.json'))]


def choose(language, known):
    """The image in the language, or in the same one of another country, or in English."""
    language = language.lower()
    for fits in (lambda i: i == language, lambda i: i[:2] == language[:2], lambda i: i == 'en-us'):
        for image in known:
            if fits(image['language']):
                return image
    raise ValueError('no image')


def digest_of(path):
    with open(path, 'rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def download(image, path, tries=20, pause=5):
    part = path.with_name(path.name + '.part')
    print(f'total {image["size"]}', flush=True)
    left, told = tries, 0.0
    while (have := part.stat().st_size if part.exists() else 0) < image['size']:
        try:
            request = urllib.request.Request(image['url'], headers={'Range': f'bytes={have}-'})
            with urllib.request.urlopen(request, timeout=60) as answer, open(part, 'ab') as out:
                if have and answer.status != 206:  # all of it again
                    out.truncate(0)
                    have = 0
                while block := answer.read(1 << 20):
                    out.write(block)
                    have += len(block)
                    left = tries
                    if time.monotonic() - told > 0.5:
                        told = time.monotonic()
                        print(f'done {have}', flush=True)
        except OSError as e:  # urllib's errors are among them
            if isinstance(e, urllib.error.HTTPError) and e.code in (403, 404, 410):
                raise ValueError(f'Microsoft does not have this file any more ({e.code}). Give an ISO or ESD file instead.') from e
            print(f'the connection broke: {e}', file=sys.stderr, flush=True)
        if have < image['size']:
            left -= 1
            if not left:
                raise ValueError('The download does not get on. What there is of it is kept.')
            time.sleep(pause)
    print(f'done {have}', flush=True)
    print('checking', flush=True)
    # The server's connection is not encrypted: the sum says whether this is Microsoft's file.
    if have != image['size'] or digest_of(part) != image['sha256']:
        part.unlink()
        raise ValueError('What was downloaded is not the file Microsoft published. It was deleted; try again.')
    part.rename(path)


if __name__ == '__main__':
    try:
        chosen = choose(sys.argv[1], images())
        print(f'{chosen["release"]} {chosen["build"]}, {chosen["architecture"]}, {chosen["language"]}, from Microsoft', flush=True)
        target = Path(sys.argv[2])
        if not target.exists():  # it was checked before it got its name
            download(chosen, target)
    except (ValueError, OSError) as e:
        print(f'error {e}')
        sys.exit(1)
