#!/usr/bin/env python3
# gen_ca.py : certificats racine du PC (paquet Debian ca-certificates) -> en-tete C (DER bout a bout).
# Usage : python3 -I gen_ca.py /etc/ssl/certs/ca-certificates.crt build/ca_der.h
import base64, re, sys

pem = open(sys.argv[1]).read()
certs = [base64.b64decode(m) for m in re.findall(r"-----BEGIN CERTIFICATE-----(.*?)-----END CERTIFICATE-----", pem, re.S)]
if not certs:
    sys.exit("aucun certificat dans " + sys.argv[1])
off = [0]
for c in certs:
    off.append(off[-1] + len(c))
blob = b"".join(certs)
with open(sys.argv[2], "w") as f:
    f.write("/* genere par tools/gen_ca.py : %d certificats racine, %d octets */\n" % (len(certs), len(blob)))
    f.write("#define CA_N %d\n" % len(certs))
    f.write("static const int ca_off[CA_N + 1] = {%s};\n" % ",".join(map(str, off)))
    f.write("static const unsigned char ca_der[] = {\n")
    for i in range(0, len(blob), 24):
        f.write(",".join(map(str, blob[i:i + 24])) + ",\n")
    f.write("};\n")
