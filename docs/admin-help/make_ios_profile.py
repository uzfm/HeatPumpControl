# -*- coding: utf-8 -*-
"""Convert one public CA certificate to an installable iOS root profile. Never reads a private key."""
import argparse
import plistlib
import uuid
from pathlib import Path
from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ca', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path, help='New output directory (must not exist)')
    args = parser.parse_args()
    raw = args.ca.read_bytes()
    if b'PRIVATE KEY' in raw:
        parser.error('Input contains a private key. Supply the public CA certificate only.')
    cert = x509.load_pem_x509_certificate(raw) if b'-----BEGIN CERTIFICATE-----' in raw else x509.load_der_x509_certificate(raw)
    if not cert.extensions.get_extension_for_class(x509.BasicConstraints).value.ca:
        parser.error('This is a leaf certificate, not a CA.')
    sha = cert.fingerprint(hashes.SHA256()).hex()
    name = cert.subject.get_attributes_for_oid(x509.NameOID.COMMON_NAME)[0].value
    prefix = 'uk.softgroup.heatpump.ca.' + sha[:24]
    def uid(suffix):
        return str(uuid.uuid5(uuid.NAMESPACE_URL, prefix + suffix)).upper()
    payload = dict(PayloadType='com.apple.security.root', PayloadVersion=1,
                   PayloadIdentifier=prefix+'.root', PayloadUUID=uid('.root'),
                   PayloadDisplayName=name, PayloadContent=cert.public_bytes(serialization.Encoding.DER))
    profile = dict(PayloadType='Configuration', PayloadVersion=1,
                   PayloadIdentifier=prefix+'.profile', PayloadUUID=uid('.profile'),
                   PayloadDisplayName=name, PayloadOrganization='SoftGroup',
                   PayloadDescription='Public root CA for local HeatPump HTTPS settings. Full trust must be enabled manually.',
                   PayloadRemovalDisallowed=False, PayloadContent=[payload])
    args.output.mkdir(parents=True, exist_ok=False)
    (args.output/'HeatPump-Local-CA.mobileconfig').write_bytes(plistlib.dumps(profile))
    (args.output/'HeatPump-Local-CA.crt').write_bytes(cert.public_bytes(serialization.Encoding.DER))
    (args.output/'SHA256.txt').write_text(sha+'\n',encoding='ascii')
    print('Created public iOS profile and Android CA in', args.output)
    print('Certificate SHA256:',sha)

if __name__ == '__main__':
    main()
