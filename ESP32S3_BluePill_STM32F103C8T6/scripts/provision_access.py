"""One-time per-device provisioning. Secrets stay under ignored private/."""
from pathlib import Path
import datetime,hashlib,ipaddress,json,secrets
from cryptography import x509
from cryptography.hazmat.primitives import serialization,hashes
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.x509.oid import NameOID

P=Path(__file__).resolve().parent.parent/'private'
P.mkdir(exist_ok=True)
access=P/'device_access.json'
if not access.exists():
    now=datetime.datetime.utcnow()
    ca_key=ec.generate_private_key(ec.SECP256R1())
    issuer=x509.Name([x509.NameAttribute(NameOID.COMMON_NAME,'SoftGroup HeatPump Local CA')])
    ca=x509.CertificateBuilder().subject_name(issuer).issuer_name(issuer).public_key(ca_key.public_key()).serial_number(x509.random_serial_number()).not_valid_before(now-datetime.timedelta(days=1)).not_valid_after(now+datetime.timedelta(days=3650)).add_extension(x509.BasicConstraints(ca=True,path_length=0),True).add_extension(x509.KeyUsage(False,False,False,False,False,True,True,False,False),True).sign(ca_key,hashes.SHA256())
    key=ec.generate_private_key(ec.SECP256R1())
    leaf=x509.CertificateBuilder().subject_name(x509.Name([x509.NameAttribute(NameOID.COMMON_NAME,'heatpump.local')])).issuer_name(issuer).public_key(key.public_key()).serial_number(x509.random_serial_number()).not_valid_before(now-datetime.timedelta(days=1)).not_valid_after(now+datetime.timedelta(days=365)).add_extension(x509.BasicConstraints(ca=False,path_length=None),True).add_extension(x509.SubjectAlternativeName([x509.DNSName('heatpump.local'),x509.IPAddress(ipaddress.ip_address('192.168.0.21')),x509.IPAddress(ipaddress.ip_address('192.168.4.1'))]),False).add_extension(x509.ExtendedKeyUsage([x509.oid.ExtendedKeyUsageOID.SERVER_AUTH]),False).sign(ca_key,hashes.SHA256())
    for name,k in [('device_ca.key.pem',ca_key),('device_tls.key.pem',key)]:P.joinpath(name).write_bytes(k.private_bytes(serialization.Encoding.PEM,serialization.PrivateFormat.PKCS8,serialization.NoEncryption()))
    P.joinpath('device_ca.pem').write_bytes(ca.public_bytes(serialization.Encoding.PEM))
    P.joinpath('device_tls.pem').write_bytes(leaf.public_bytes(serialization.Encoding.PEM))
    pw="1234";salt=secrets.token_bytes(16);bridge=secrets.token_hex(32)
    d={'local_url':'https://192.168.0.21:81/settings','password':pw,'salt':salt.hex(),'hash':hashlib.pbkdf2_hmac('sha256',pw.encode(),salt,4096).hex(),'iterations':4096,'bridge_key':bridge,'bridge_hash':hashlib.sha256(bridge.encode()).hexdigest(),'ca_sha256':ca.fingerprint(hashes.SHA256()).hex()}
    access.write_text(json.dumps(d,indent=2),encoding='utf-8')
d=json.loads(access.read_text())
def arr(name,value):return 'static const unsigned char '+name+'[]={'+','.join('0x'+value[i:i+2] for i in range(0,len(value),2))+'};\n'
P.joinpath('device_access_private.h').write_text('#pragma once\n#define HP_PASSWORD_ITERATIONS 4096\n'+arr('initial_salt',d['salt'])+arr('initial_hash',d['hash']))
print('Per-device TLS and credentials prepared in private/. No secrets printed.')
