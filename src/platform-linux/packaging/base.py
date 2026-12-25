"""只采用 Ubuntu 26.04 基础仓库中的 amd64/all 版本与虚拟 ABI。"""
import re
import subprocess
import sys


def read(*args):
    return subprocess.check_output(args, text=True)


def versions(names):
    found = {}
    for line in read('apt-cache', 'madison', *sorted(names)).splitlines():
        name, version, source = (c.strip() for c in line.split('|', 2))
        if re.search(r'\sresolute/\S+ (?:amd64|all) Packages$', source):
            found[name] = version
    missing = set(names) - found.keys()
    if missing:
        raise ValueError(f'Missing Ubuntu resolute base packages: {sorted(missing)}')
    return found


def verify(depends):
    constraints = []
    providers = {'qt6-base-private-abi': 'libqt6core6t64', 'qt6-declarative-private-abi': 'libqt6qml6'}
    for item in depends.split(', '):
        match = re.fullmatch(r'([a-z0-9.+-]+) \((>=|=) (\S+)\)', item)
        if not match:
            raise ValueError(f'Unversioned or unknown dependency: {item}')
        constraints.append(match.groups())
    available = versions({providers.get(name, name) for name, _, _ in constraints})
    for name, op, required in constraints:
        if name in providers:
            pkg = providers[name]
            record = read('apt-cache', 'show', f'{pkg}={available[pkg]}')
            if not any(f'{name} (= {required})' in line for line in record.splitlines() if line.startswith('Provides: ')):
                raise ValueError(f'Incompatible base ABI: {name} {required}')
        else:
            subprocess.run(['dpkg', '--compare-versions', available[name], op, required], check=True)
    print(f'Ubuntu resolute base: all {len(constraints)} direct dependencies satisfied')


def known(optional):
    names = set(re.split(r', | \| ', optional))
    versions(names)
    print(f'Ubuntu resolute base: {len(names)} optional packages exist')


if __name__ == '__main__':
    verify(read('dpkg-deb', '-f', sys.argv[1], 'Depends').strip())
    known(', '.join(read('dpkg-deb', '-f', sys.argv[1], field).strip() for field in ('Recommends', 'Suggests')))
