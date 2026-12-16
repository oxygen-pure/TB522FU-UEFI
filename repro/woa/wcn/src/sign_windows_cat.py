#!/usr/bin/env python3
"""Re-sign a Windows New-FileCatalog unsigned .cat with a local test cert.

Usage: sign_windows_cat.py <unsigned.cat> <out.cat> <cert.pem> <key.pem>

Needed when an INF has to be edited (e.g. adding CatalogFile=) and the vendor
catalog can no longer match the INF hash: generate an unsigned catalog on
Windows with `New-FileCatalog -CatalogVersion 2.0`, copy it back, and sign it
here. Requires the repo's make_cat.py helpers and Python asn1crypto/cryptography.
"""
import hashlib, sys, importlib.util
from pathlib import Path
from asn1crypto import x509
from cryptography import x509 as cx509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding

HERE = Path(__file__).resolve().parent
MAKE_CAT = HERE.parents[1] / "ufs-winpe/src/make_cat.py"
spec = importlib.util.spec_from_file_location("mc", str(MAKE_CAT))
mc = importlib.util.module_from_spec(spec); spec.loader.exec_module(mc)

def der_len(data, i):
    l = data[i]; i += 1
    if l < 0x80: return l, i
    n = l & 0x7f
    return int.from_bytes(data[i:i+n], 'big'), i + n

def der_tlv(data, i):
    tag = data[i]; i += 1
    l, i = der_len(data, i)
    return tag, data[i:i+l], i + l

def find_ctl_payload(data):
    _, content, _ = der_tlv(data, 0)            # outer seq
    _, oid, p = der_tlv(content, 0)             # OID pkcs7-signedData
    _, wrap, _ = der_tlv(content, p)            # [0]
    _, sd, _ = der_tlv(wrap, 0)                 # SignedData seq
    q = 0
    _, _, q = der_tlv(sd, q)                    # version
    _, _, q = der_tlv(sd, q)                    # digestAlgorithms
    _, eci, _ = der_tlv(sd, q)                  # encapContentInfo
    r = 0
    _, _, r = der_tlv(eci, r)                   # OID
    tag, ewrap, _ = der_tlv(eci, r)             # [0]
    assert tag == 0xA0, hex(tag)
    tag, ctl, _ = der_tlv(ewrap, 0)             # CTL seq
    assert tag == 0x30, hex(tag)
    return ctl

def main():
    inp, outp, certp, keyp = sys.argv[1:5]
    data = open(inp, 'rb').read()
    ctl_payload = find_ctl_payload(data)
    cert_der = cx509.load_pem_x509_certificate(open(certp, 'rb').read()).public_bytes(serialization.Encoding.DER)
    key = serialization.load_pem_private_key(open(keyp, 'rb').read(), password=None)
    cert = x509.Certificate.load(cert_der)
    issuer_der = cert['tbs_certificate']['issuer'].dump()
    serial_der = cert['tbs_certificate']['serial_number'].dump()
    seq, tlv, oid, setof, der_int, octet = mc.seq, mc.tlv, mc.oid, mc.setof, mc.der_int, mc.octet
    cat_list_val = ctl_payload
    cat_list = seq(cat_list_val)
    encap = seq(oid("1.3.6.1.4.1.311.10.1"), tlv(0xA0, cat_list))
    sha256_alg = seq(oid("2.16.840.1.101.3.4.2.1"), b"\x05\x00")
    def attr(oidstr, values): return seq(oid(oidstr), setof(values))
    signed_attrs = setof([
        attr("1.2.840.113549.1.9.3", [oid("1.3.6.1.4.1.311.10.1")]),
        attr("1.3.6.1.4.1.311.2.1.12", [bytes.fromhex("3008a0028000a1028000")]),
        attr("1.3.6.1.4.1.311.2.1.11", [seq(oid("1.3.6.1.4.1.311.2.1.21"))]),
        attr("1.2.840.113549.1.9.4", [octet(hashlib.sha256(cat_list_val).digest())]),
    ])
    signature = key.sign(signed_attrs, padding.PKCS1v15(), hashes.SHA256())
    signed_attrs_implicit = b"\xA0" + signed_attrs[1:]
    signer_info = seq(der_int(1), seq(issuer_der, serial_der), sha256_alg,
                      signed_attrs_implicit, seq(oid("1.2.840.113549.1.1.1"), b"\x05\x00"),
                      octet(signature))
    signed_data = seq(der_int(1), setof([sha256_alg]), encap, tlv(0xA0, cert_der), setof([signer_info]))
    out = seq(oid("1.2.840.113549.1.7.2"), tlv(0xA0, signed_data))
    open(outp, 'wb').write(out)
    print("wrote", outp, len(out), "sha256", hashlib.sha256(out).hexdigest())

if __name__ == '__main__': main()
