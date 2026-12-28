"""Stands in for Docker Desktop's docker.exe on a runner: calls the docker in WSL, with the paths as they are there."""
import re
import subprocess
import sys


def there(text):
    return re.sub(r'(^|source=)([A-Za-z]):([\\/][^,]*)', lambda m: f'{m[1]}/mnt/{m[2].lower()}' + m[3].replace('\\', '/'), text)


sys.exit(subprocess.run(['wsl.exe', '-d', 'Ubuntu-24.04', '-u', 'root', '--cd', '/', '--exec', 'docker', *map(there, sys.argv[1:])]).returncode)
