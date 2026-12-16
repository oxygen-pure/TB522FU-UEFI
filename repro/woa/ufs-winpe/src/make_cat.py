#!/usr/bin/env python3
"""Build and sign a Windows catalog (.cat) for a small driver package.

Usage: make_cat.py <catalog.cat> <cert.pem> <key.pem> <file1> [file2 ...]

Replicates the catalog layout produced by Windows New-FileCatalog -CatalogVersion 2.0
(SHA1 + SHA256 member entries, SpcCatalogData/CTL), then signs the CTL with an
RSA PKCS#1 v1.5 SHA-256 Authenticode catalog signature.
"""
import hashlib
import os
import struct
import sys
import time

from asn1crypto import x509
from cryptography import x509 as cx509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding


def dlen(n: int) -> bytes:
    if n < 0x80:
        return bytes([n])
    b = n.to_bytes((n.bit_length() + 7) // 8, "big")
    return bytes([0x80 | len(b)]) + b


def tlv(tag, val: bytes) -> bytes:
    if isinstance(tag, int):
        tag = bytes([tag])
    return tag + dlen(len(val)) + val


def seq(*items: bytes) -> bytes:
    return tlv(0x30, b"".join(items))


def setof(items) -> bytes:
    return tlv(0x31, b"".join(sorted(items)))


def der_int(n: int) -> bytes:
    if n == 0:
        return tlv(0x02, b"\x00")
    b = n.to_bytes((n.bit_length() + 8) // 8, "big")
    return tlv(0x02, b)


def octet(b: bytes) -> bytes:
    return tlv(0x04, b)


def oid(s: str) -> bytes:
    parts = [int(x) for x in s.split(".")]
    out = bytearray([40 * parts[0] + parts[1]])
    for v in parts[2:]:
        enc = [v & 0x7F]
        v >>= 7
        while v:
            enc.append((v & 0x7F) | 0x80)
            v >>= 7
        out.extend(reversed(enc))
    return tlv(0x06, bytes(out))


def utctime(ts: float) -> bytes:
    return tlv(0x17, time.strftime("%y%m%d%H%M%SZ", time.gmtime(ts)).encode("ascii"))


def pe_digest_bytes(data: bytes, alg: str) -> bytes:
    """Authenticode-style PE digest: skip CheckSum, security directory entry,
    and the attribute certificate table (catalog member digests use this)."""
    if len(data) < 0x40 or data[:2] != b"MZ":
        return hashlib.new(alg, data).digest()
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if pe + 24 + 120 > len(data) or data[pe:pe+4] != b"PE\0\0":
        return hashlib.new(alg, data).digest()
    opt = pe + 24
    magic = struct.unpack_from("<H", data, opt)[0]
    if magic != 0x20B:
        return hashlib.new(alg, data).digest()
    csum = opt + 64
    sec = opt + 112 + 4 * 8
    cert_off, cert_sz = struct.unpack_from("<II", data, sec)
    end = cert_off if 0 < cert_off <= len(data) else len(data)
    if cert_sz and cert_off + cert_sz <= len(data):
        tail = data[cert_off + cert_sz:]
    else:
        tail = b""
    h = hashlib.new(alg)
    h.update(data[:csum])
    h.update(data[csum + 4:sec])
    h.update(data[sec + 8:end])
    h.update(tail)
    return h.digest()


def make_member(path: str, alg: str, with_indirect: bool, is_pe: bool) -> bytes:
    data = open(path, "rb").read()
    digest = pe_digest_bytes(data, alg) if is_pe else hashlib.new(alg, data).digest()
    fname = os.path.basename(path)
    tag = 0x80 if is_pe else 0x82  # CAT_MEMBERINFO2: PE image vs INF
    attrs = []

    # CAT_MEMBERINFO2_OBJID: empty context-specific [0] (PE) / [2] (INF)
    attrs.append(seq(oid("1.3.6.1.4.1.311.12.2.3"), setof([tlv(tag, b"")])))

    # CAT_NAMEVALUE_OBJID: BMPString "FilePath", DWORD flags, UTF-16LE filename\0 padded to 4
    name = fname.encode("utf-16-le") + b"\x00\x00"
    while len(name) % 4:
        name += b"\x00"
    nv = seq(tlv(0x1E, "FilePath".encode("utf-16-be")), der_int(0x10010001), octet(name))
    attrs.append(seq(oid("1.3.6.1.4.1.311.12.2.1"), setof([nv])))

    if with_indirect:
        if is_pe:
            # SpcPeImageData { flags BIT STRING 05 a0, file SpcLink { moniker [2] {} } }
            attr_type = seq(
                oid("1.3.6.1.4.1.311.2.1.15"),
                bytes.fromhex("300a030205a0a004a2028000"),
            )
        else:
            # Non-PE file (INF) uses SpcCabData-style empty value as emitted by New-FileCatalog
            attr_type = seq(oid("1.3.6.1.4.1.311.2.1.25"), bytes.fromhex("a2028000"))
        digest_info = seq(
            seq(oid("2.16.840.1.101.3.4.2.1"), b"\x05\x00"),
            octet(digest),
        )
        indirect = seq(attr_type, digest_info)
        attrs.append(seq(oid("1.3.6.1.4.1.311.2.1.4"), setof([indirect])))

    return seq(octet(digest), setof(attrs))


def main():
    if len(sys.argv) < 5:
        raise SystemExit("usage: make_cat.py <out.cat> <cert.pem> <key.pem> <file>...")
    outp, certp, keyp = sys.argv[1:4]
    files = sys.argv[4:]

    cert_der = cx509.load_pem_x509_certificate(open(certp, "rb").read()).public_bytes(
        serialization.Encoding.DER
    )
    key = serialization.load_pem_private_key(open(keyp, "rb").read(), password=None)
    cert = x509.Certificate.load(cert_der)
    issuer_der = cert["tbs_certificate"]["issuer"].dump()
    serial_der = cert["tbs_certificate"]["serial_number"].dump()

    members = []
    for f in files:
        is_pe = f.lower().endswith((".sys", ".dll", ".exe"))
        # Legacy SHA1 entry (no indirect data) and SHA256 entry (with indirect data)
        members.append(make_member(f, "sha1", False, is_pe))
        members.append(make_member(f, "sha256", True, is_pe))

    cat_list_val = b"".join(
        [
            seq(oid("1.3.6.1.4.1.311.12.1.1")),
            octet(os.urandom(16)),
            utctime(time.time()),
            seq(oid("1.3.6.1.4.1.311.12.1.3"), b"\x05\x00"),
            seq(*members),
        ]
    )
    cat_list = seq(cat_list_val)
    encap = seq(oid("1.3.6.1.4.1.311.10.1"), tlv(0xA0, cat_list))

    sha256_alg = seq(oid("2.16.840.1.101.3.4.2.1"), b"\x05\x00")

    def attr(oidstr, values):
        return seq(oid(oidstr), setof(values))

    signed_attrs = setof(
        [
            attr("1.2.840.113549.1.9.3", [oid("1.3.6.1.4.1.311.10.1")]),
            attr(
                "1.3.6.1.4.1.311.2.1.12",
                [bytes.fromhex("3008a0028000a1028000")],
            ),
            attr(
                "1.3.6.1.4.1.311.2.1.11",
                [seq(oid("1.3.6.1.4.1.311.2.1.21"))],
            ),
            attr(
                "1.2.840.113549.1.9.4",
                [octet(hashlib.sha256(cat_list_val).digest())],
            ),
        ]
    )
    signature = key.sign(signed_attrs, padding.PKCS1v15(), hashes.SHA256())
    signed_attrs_implicit = b"\xA0" + signed_attrs[1:]

    signer_info = seq(
        der_int(1),
        seq(issuer_der, serial_der),
        sha256_alg,
        signed_attrs_implicit,
        seq(oid("1.2.840.113549.1.1.1"), b"\x05\x00"),
        octet(signature),
    )
    signed_data = seq(
        der_int(1),
        setof([sha256_alg]),
        encap,
        tlv(0xA0, cert_der),
        setof([signer_info]),
    )
    out = seq(oid("1.2.840.113549.1.7.2"), tlv(0xA0, signed_data))
    open(outp, "wb").write(out)
    print(f"wrote {outp}: {len(out)} bytes sha256={hashlib.sha256(out).hexdigest()}")


if __name__ == "__main__":
    main()
