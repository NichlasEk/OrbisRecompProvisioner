"""Prepare a local recipe for one OpenOrbis Worms release, excluding all three disc payloads."""
import hashlib
import hmac
import mmap
from pathlib import Path
import struct
import tempfile
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

DISC_HASH = '29790c3926c8583eb38af993f60e2fe5db644250d4b9c244c903bbcb1d752132'

def digest(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').digest()

def prepare(package, app, target):
    if digest(app/'disc.bin').hex() != DISC_HASH:
        raise ValueError('Expected the supported SLES_023.32 raw disc')
    with package.open('rb') as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as pkg:
        pfs = struct.unpack_from('>Q', pkg, 0x410)[0]
        sha = lambda b: hashlib.sha256(b).digest()
        ek = sha(sha(struct.pack('>I', 1)) + sha(pkg[64:112]) + b'0'*32)
        keys = hmac.digest(ek, struct.pack('<I', 1) + pkg[pfs+0x370:pfs+0x380], 'sha256')
        key = keys[16:] + keys[:16]
        spans = []
        with tempfile.TemporaryFile(dir=target.parent) as tmp:
            for pos in range(pfs, len(pkg), 4096):
                sector = (pos-pfs)//4096
                ctx = Cipher(algorithms.AES(key), modes.XTS(sector.to_bytes(16,'little'))).decryptor()
                tmp.write(ctx.update(pkg[pos:pos+4096]))
            tmp.flush()
            with mmap.mmap(tmp.fileno(), 0, access=mmap.ACCESS_READ) as plain:
                for kind, name in enumerate(('boot.exe', 'disc.bin', 'menu.xa'), 1):
                    with (app/name).open('rb') as src:
                        size = (app/name).stat().st_size
                        start = plain.find(src.read(65536))
                        if start < 0 or start % 4096:
                            raise ValueError(f'Missing aligned {name}')
                        src.seek(0)
                        for i in range(0, size, 1<<20):
                            chunk = src.read(1<<20)
                            if plain[start+i:start+i+len(chunk)] != chunk:
                                raise ValueError(f'Unexpected layout in {name}')
                        end = (start + size + 4095) & ~4095
                        if any(plain[start+size:end]):
                            raise ValueError(f'Unexpected sector padding in {name}')
                        spans.append((pfs+start,pfs+end,kind,size))
        with target.open('wb') as out:
            out.write(b'EUTHWR01' + struct.pack('<QQ',len(pkg),pfs) + digest(package) + key)
            cursor = 0
            for start,end,kind,size in sorted(spans):
                out.write(struct.pack('<BQ',0,start-cursor))
                out.write(pkg[cursor:start])
                out.write(struct.pack('<BQ',kind,size))
                cursor = end
            out.write(struct.pack('<BQ',0,len(pkg)-cursor))
            out.write(pkg[cursor:])
