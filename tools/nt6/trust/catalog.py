#!/usr/bin/env python3
"""catalog.py <image> <directory>: a test authority, a signer and a catalog that lists the image

Writes root.cer, miembro.exe (the image), prueba.cat (its SHA-1 digest) and
prueba256.cat (a SHA-256 catalog, version 2). For trust.c. The keys are not kept.
"""
import datetime, hashlib, struct, sys
from pathlib import Path
from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding, rsa
from cryptography.x509.oid import ExtendedKeyUsageOID, NameOID


def der(tag, *parts):
    data = b''.join(parts)
    size = len(data)
    if size < 128:
        return bytes([tag, size]) + data
    length = size.to_bytes((size.bit_length() + 7) // 8, 'big')
    return bytes([tag, 0x80 | len(length)]) + length + data


def oid(text):
    first, second, *rest = map(int, text.split('.'))
    out = [first * 40 + second]
    for value in rest:
        part = [value & 127]
        while value > 127:
            value >>= 7
            part.insert(0, 128 | value & 127)
        out += part
    return der(6, bytes(out))


def seq(*parts): return der(0x30, *parts)
def set_of(*parts): return der(0x31, *sorted(parts))


NULL = b'\x05\x00'
SHA = {'sha1': '1.3.14.3.2.26', 'sha256': '2.16.840.1.101.3.4.2.1'}


def image_digest(data, algorithm):
    nt = struct.unpack_from('<I', data, 60)[0]
    plus = struct.unpack_from('<H', data, nt + 24)[0] == 0x20b
    entry = nt + 24 + (112 if plus else 96) + 32
    start, size = struct.unpack_from('<II', data, entry)
    end = start if size else len(data)
    digest = hashlib.new(algorithm, data[:nt + 88] + data[nt + 92:entry] + data[entry + 8:end])
    return digest.digest()


def catalog(digest, algorithm, signer, certificate, authority):
    version2 = algorithm == 'sha256'
    page = seq(der(3, b'\0'), der(0xa0, der(0xa2, der(0x80, '<<<Obsolete>>>'.encode('utf-16-be')))))
    indirect = seq(seq(oid('1.3.6.1.4.1.311.2.1.15'), page), seq(seq(oid(SHA[algorithm]), NULL), der(4, digest)))
    attributes = [seq(oid('1.3.6.1.4.1.311.2.1.4'), set_of(indirect))]
    if version2:
        tag = digest
        attributes.append(seq(oid('1.3.6.1.4.1.311.12.2.3'), set_of(der(0x82, b''))))
    else:
        tag = digest.hex().upper().encode('utf-16-le') + b'\0\0'
        guid = '{C689AAB8-8E78-11D0-8C47-00C04FC295EE}'.encode('utf-16-be')
        attributes.append(seq(oid('1.3.6.1.4.1.311.12.2.2'), set_of(seq(der(0x1e, guid), der(2, b'\x02\0')))))
    now = datetime.datetime.now(datetime.timezone.utc).strftime('%y%m%d%H%M%SZ').encode()
    trust = [seq(oid('1.3.6.1.4.1.311.12.1.1')), der(4, digest[:16]), der(0x17, now),
             seq(oid('1.3.6.1.4.1.311.12.1.3' if version2 else '1.3.6.1.4.1.311.12.1.2'), NULL),
             seq(seq(der(4, tag), set_of(*attributes)))]
    content = b''.join(trust)
    kind = oid('1.3.6.1.4.1.311.10.1')
    signed = [seq(oid('1.2.840.113549.1.9.3'), set_of(kind)),
              seq(oid('1.2.840.113549.1.9.4'), set_of(der(4, hashlib.sha256(content).digest())))]
    signature = signer.sign(set_of(*signed), padding.PKCS1v15(), hashes.SHA256())
    serial = certificate.serial_number
    sha256 = seq(oid(SHA['sha256']), NULL)
    info = seq(der(2, b'\1'),
               seq(certificate.issuer.public_bytes(), der(2, serial.to_bytes(serial.bit_length() // 8 + 1, 'big'))),
               sha256, der(0xa0, *sorted(signed)), seq(oid('1.2.840.113549.1.1.1'), NULL), der(4, signature))
    certificates = [c.public_bytes(serialization.Encoding.DER) for c in (certificate, authority)]
    data = seq(der(2, b'\1'), der(0x31, sha256), seq(kind, der(0xa0, seq(content))), der(0xa0, *certificates), der(0x31, info))
    return seq(oid('1.2.840.113549.1.7.2'), der(0xa0, data))


def make_certificate(subject, key, issuer, issuer_key, authority):
    now = datetime.datetime.now(datetime.timezone.utc)
    name = lambda text: x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, text)])
    builder = (x509.CertificateBuilder().subject_name(name(subject)).issuer_name(name(issuer))
               .public_key(key.public_key()).serial_number(x509.random_serial_number())
               .not_valid_before(now - datetime.timedelta(days=2)).not_valid_after(now + datetime.timedelta(days=3650))
               .add_extension(x509.BasicConstraints(authority, None), True))
    if not authority:
        builder = builder.add_extension(x509.ExtendedKeyUsage([ExtendedKeyUsageOID.CODE_SIGNING]), False)
    return builder.sign(issuer_key, hashes.SHA256())


def main():
    image, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)
    data = image.read_bytes()
    data += b'\0' * (-len(data) % 8)
    root_key, key = (rsa.generate_private_key(65537, 2048) for _ in range(2))
    root = make_certificate('Prueba NT6, no de confianza', root_key, 'Prueba NT6, no de confianza', root_key, True)
    signer = make_certificate('Editor de prueba NT6', key, 'Prueba NT6, no de confianza', root_key, False)
    (out / 'miembro.exe').write_bytes(data)
    (out / 'root.cer').write_bytes(root.public_bytes(serialization.Encoding.DER))
    (out / 'prueba.cat').write_bytes(catalog(image_digest(data, 'sha1'), 'sha1', key, signer, root))
    (out / 'prueba256.cat').write_bytes(catalog(image_digest(data, 'sha256'), 'sha256', key, signer, root))


main()
