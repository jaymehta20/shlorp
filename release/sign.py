"""Signs the list of versions: signature in hex on line 1 (P-256, 64 bytes), the list after it."""

import subprocess


def sign(body: bytes, key: str) -> bytes:
    der = subprocess.run(
        ['openssl', 'dgst', '-sha256', '-sign', key], input=body, stdout=subprocess.PIPE, check=True
    ).stdout
    out, at = b'', 2
    for _ in range(2):  # openssl wraps the two numbers; the apps want them bare
        n = der[at + 1]
        out += der[at + 2 : at + 2 + n].lstrip(b'\0').rjust(32, b'\0')
        at += 2 + n
    return out.hex().encode() + b'\n' + body


def public(key: str) -> str:
    return (
        subprocess.run(
            ['openssl', 'ec', '-in', key, '-pubout', '-outform', 'DER'],
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            check=True,
        )
        .stdout[-65:]
        .hex()
    )
