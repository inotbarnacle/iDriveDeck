"""Package an Evo USB bridge built from the upstream QNX source with the iDrive launcher."""
import argparse
from hashlib import sha256
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('bridge', type=Path, help='ARM nbt_carplay.stripped from nbt-carplay-evo/build.sh')
    args = parser.parse_args()
    repo = Path(__file__).resolve().parents[2]
    native = repo / 'source/native'
    program = args.bridge.read_bytes()
    if program[:6] != b'\x7fELF\x01\x01' or program[18:20] != b'\x28\x00':
        parser.error('expected a little-endian ARM ELF executable')
    name = 'WiredCarPlay'
    xml = (native/'manifests/WiredCarPlay.xml').read_bytes()
    manifest = (native/'manifests/WiredCarPlay.manifest').read_bytes()
    files = {name+'.xml':xml, name+'.manifest':manifest,
             'libWiredCarPlay.so':(native/'out/libWiredCarPlay.so').read_bytes(), 'nbt_carplay':program}
    with ZipFile(repo/'packages/wired-carplay.zip','w',ZIP_DEFLATED) as archive:
        for filename, data in files.items():
            archive.writestr(name+'/'+filename,data)
        archive.writestr('SHA256SUMS',''.join(f'{sha256(data).hexdigest()}  {name}/{filename}\n' for filename,data in files.items()))

if __name__ == '__main__':
    main()
